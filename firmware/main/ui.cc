#include "ui.h"
#include "ultra.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

#include <esp_log.h>
#include <esp_system.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "assets/fonts.h"
#include "diag.h"
#include "look.h"

namespace ui {
namespace {

constexpr char kTag[] = "ui";
constexpr int kMaxDepth = 6;
constexpr float kPi = 3.14159265f;

// ------------------------------------------------------------ page stack ----
Page* stack[kMaxDepth];
int depth = 0;
const Overlay* overlay = nullptr;
int64_t overlay_at = 0;      // when it last changed
const PowerHooks* power = nullptr;
TaskHandle_t ui_task = nullptr;
Spring transition;      // pixels: 0 = settled, kWidth = top page fully off to the right
// Through-black transition (Page::FadeTransition): the old page darkens, then
// the new one comes up from black. transitions.dev quick/fast durations.
constexpr float kFadeOut = 0.15f;
constexpr float kFadeIn = 0.25f;
float fade_t = -1.0f;      // seconds into the fade; < 0: none
bool fade_pop = false;     // closing (the leaving page darkens first)
Page* fade_from = nullptr; // opening: the page that darkens first
bool popping = false;
Page* leaving = nullptr;
Spring peek;            // Back press preview
Spring bump_x;
Spring bump_y;
Spring scroll;          // horizontal scroll of the top page
Page* scroll_owner = nullptr;
bool full_redraw = true;

// --------------------------------------------------------------- cursor ----
Spring edge[4];         // left, top, right, bottom (screen pixels)
Motion edge_motion[4] = {kSnappy, kSnappy, kSnappy, kSnappy};
Spring press;
int cursor_focus = -1;
Page* cursor_page = nullptr;
Rect last_cursor{};
bool cursor_shown = false;

// ---------------------------------------------------------------- toast ----
char toast_text[64];
bool toast_failure = false;
Spring toast_y;
int64_t toast_hide_at = 0;

// ----------------------------------------------------------------- jobs ----
struct JobSlot {
    JobFn fn = nullptr;
    void* context = nullptr;
    int focus = -1;
    Page* owner = nullptr;
    int64_t started = 0;
    int64_t finished = 0;
    esp_err_t result = ESP_OK;
    std::atomic<JobState> state{JobState::kIdle};
    bool reported = false;
};
JobSlot job;
SemaphoreHandle_t job_signal = nullptr;
std::atomic<bool> cancel_flag{false};

// ------------------------------------------------------------- commands ----
QueueHandle_t commands = nullptr;
CommandHandler command_handler = nullptr;

FrameStats stats{};

Page* Top() { return depth ? stack[depth - 1] : nullptr; }

void JobTask(void*) {
    while (true) {
        xSemaphoreTake(job_signal, portMAX_DELAY);
        const esp_err_t result = job.fn(job.context);
        job.result = result;
        job.finished = esp_timer_get_time();
        job.state.store(result == ESP_OK ? JobState::kSucceeded : JobState::kFailed);
    }
}

Rect TargetCursor(Page* page, int offset_x) {
    Rect r = page->FocusRect(page->focus);
    r.x += offset_x - static_cast<int>(std::lround(page == scroll_owner ? scroll.value : 0.0f));
    return r;
}

void RetargetCursor(bool snap) {
    Page* top = Top();
    if (!top || top->FocusCount() == 0) return;
    const Rect r = TargetCursor(top, 0);
    const float targets[4] = {static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.Right()),
                              static_cast<float>(r.Bottom())};
    for (int i = 0; i < 4; ++i) {
        if (snap) {
            edge[i].Snap(targets[i]);
            continue;
        }
        // The edge that leads the motion is quick, the trailing edge lags:
        // the cursor stretches toward its target and then settles.
        const float delta = targets[i] - edge[i].target;
        const bool leading = (i < 2) ? delta < 0 : delta > 0;
        edge_motion[i] = leading ? Motion{0.13f, 0.86f} : Motion{0.26f, 0.90f};
        edge[i].target = targets[i];
    }
}

void UpdateScrollTarget(Page* page) {
    if (page->ContentWidth() <= gfx::kWidth || page->FocusCount() == 0) {
        scroll.target = 0;
        return;
    }
    // Bento sections are whole screens: show the screen holding the focus.
    const Rect r = page->FocusRect(page->focus);
    const float target = static_cast<float>((std::max(0, r.x) / gfx::kWidth) * gfx::kWidth);
    scroll.target = std::clamp(target, 0.0f, static_cast<float>(page->ContentWidth() - gfx::kWidth));
}

// Android-style focus search: candidates in the pressed direction, those
// overlapping the beam first, scored by 13 * major^2 + minor^2.
int FindFocus(Page* page, int dx, int dy) {
    const Rect cur = page->FocusRect(page->focus);
    const float cx = cur.x + cur.w / 2.0f;
    const float cy = cur.y + cur.h / 2.0f;
    int best = -1;
    float best_score = 1e18f;
    bool best_in_beam = false;
    for (int i = 0; i < page->FocusCount(); ++i) {
        if (i == page->focus) continue;
        const Rect c = page->FocusRect(i);
        const float ccx = c.x + c.w / 2.0f;
        const float ccy = c.y + c.h / 2.0f;
        float major;
        float minor;
        bool in_beam;
        if (dx > 0) {
            if (ccx <= cx + 1) continue;
            major = std::max(0, c.x - cur.Right());
            minor = ccy - cy;
            in_beam = c.y < cur.Bottom() && c.Bottom() > cur.y;
        } else if (dx < 0) {
            if (ccx >= cx - 1) continue;
            major = std::max(0, cur.x - c.Right());
            minor = ccy - cy;
            in_beam = c.y < cur.Bottom() && c.Bottom() > cur.y;
        } else if (dy > 0) {
            if (ccy <= cy + 1) continue;
            major = std::max(0, c.y - cur.Bottom());
            minor = ccx - cx;
            in_beam = c.x < cur.Right() && c.Right() > cur.x;
        } else {
            if (ccy >= cy - 1) continue;
            major = std::max(0, cur.y - c.Bottom());
            minor = ccx - cx;
            in_beam = c.x < cur.Right() && c.Right() > cur.x;
        }
        const float score = 13.0f * major * major + minor * minor;
        if ((in_beam && !best_in_beam) || (in_beam == best_in_beam && score < best_score)) {
            best = i;
            best_score = score;
            best_in_beam = in_beam;
        }
    }
    return best;
}

bool IsOk(uint32_t key) { return key == hw::kKeyActA || key == hw::kKeyPwrA; }
bool IsBack(uint32_t key) { return key == hw::kKeyActB || key == hw::kKeyPwrB; }

void HandleKey(const hw::KeyEvent& event) {
    if (event.pressed) ultra::Stop();   // a key always silences a sound transfer
    Page* top = Top();
    if (!top || transition.target != 0.0f) return;
    if (top->HandleKey(event)) {
        full_redraw = true;
        return;
    }
    if (IsOk(event.key)) {
        if (top->FocusCount() == 0) return;
        if (event.pressed) {
            press.target = 3.0f;
        } else {
            press.target = 0.0f;
            top->Activate(top->focus);
            full_redraw = true;
        }
        return;
    }
    if (IsBack(event.key)) {
        const bool busy = job.state.load() == JobState::kRunning && job.owner == top;
        if (event.pressed) {
            if (!busy) peek.target = depth > 1 ? 14.0f : 5.0f;
            return;
        }
        peek.target = 0.0f;
        if (busy) {
            RequestCancel();
            Toast("Cancelling");
        } else if (depth > 1 && top->CanGoBack()) {
            Pop();
        }
        return;
    }
    if (!event.pressed) return;
    int dx = 0;
    int dy = 0;
    if (event.key == hw::kKeyLeft) dx = -1;
    else if (event.key == hw::kKeyRight) dx = 1;
    else if (event.key == hw::kKeyUp) dy = -1;
    else if (event.key == hw::kKeyDown) dy = 1;
    else return;
    if (top->FocusCount() == 0) return;
    const int next = FindFocus(top, dx, dy);
    if (next < 0) {
        Bump(dx * 7, dy * 7);
        return;
    }
    top->focus = next;
    UpdateScrollTarget(top);
    RetargetCursor(false);
}

int ScrollOf(Page* page) {
    return static_cast<int>(std::lround(page == scroll_owner ? scroll.value : page->saved_scroll));
}

void DrawPage(Page* page, int offset_x, int offset_y = 0) {
    const int scroll_px = ScrollOf(page);
    gfx::SetOrigin(offset_x - scroll_px + static_cast<int>(std::lround(bump_x.value)),
                   offset_y + static_cast<int>(std::lround(bump_y.value)));
    gfx::SetClip({0, 0, gfx::kWidth, gfx::kHeight});
    page->Draw();
}

void DrawToast() {
    if (toast_y.value >= gfx::kHeight - 1) return;
    gfx::ResetView();
    // A sonner toast: card surface, hairline border, 8 px corners.
    const int w = std::min(gfx::kWidth - 2 * look::kInset, gfx::TextWidth(kFontUi, toast_text) + 28);
    const int x = (gfx::kWidth - w) / 2;
    const int y = static_cast<int>(std::lround(toast_y.value));
    gfx::RoundFill(x, y, w, 26, 8, look::kCard);
    gfx::RoundOutline(x, y, w, 26, 8, toast_failure ? look::kMuted : look::kBorder);
    gfx::TextFit(kFontUi, x + 14, y + 5, toast_text, w - 28, look::kFg);
}

}  // namespace

bool Spring::Step(float dt, float response, float damping) {
    if (value == target && velocity == 0.0f) return false;
    const float omega = 2.0f * kPi / response;
    const float k = omega * omega;
    const float c = 2.0f * damping * omega;
    // Semi-implicit Euler in 4 ms sub-steps keeps stiff springs stable.
    float remaining = dt;
    while (remaining > 0.0f) {
        const float h = std::min(remaining, 0.004f);
        const float accel = -k * (value - target) - c * velocity;
        velocity += accel * h;
        value += velocity * h;
        remaining -= h;
    }
    if (std::fabs(value - target) < 0.25f && std::fabs(velocity) < 2.0f) {
        value = target;
        velocity = 0.0f;
        return false;
    }
    return true;
}

void Push(Page* page, bool animate) {
    if (depth >= kMaxDepth || page == Top()) return;
    // A page is on the stack at most once (one object, one state): pushing
    // one that is already below goes back to it, closing what covers it.
    for (int i = 0; i < depth - 1; ++i) {
        if (stack[i] != page) continue;
        std::printf("HC ui push=%s again: back to depth=%d\n", page->Name(), i + 1);
        while (depth > i + 2) {
            Top()->Leave();
            Top()->Removed();
            --depth;
        }
        Pop(animate);
        return;
    }
    if (Page* top = Top()) {
        top->saved_scroll = scroll.value;
        top->Leave();
    }
    stack[depth++] = page;
    gfx::TrimCache();
    std::printf("HC ui push=%s depth=%d\n", page->Name(), depth);
    diag::Record(diag::Event::kPush, static_cast<uint8_t>(depth), 0, 0, page->Name());
    page->Enter();
    scroll_owner = page;
    scroll.Snap(0);
    UpdateScrollTarget(page);
    scroll.Snap(scroll.target);
    const bool fade = animate && page->FadeTransition();
    fade_t = fade ? 0.0f : -1.0f;
    fade_pop = false;
    fade_from = fade && depth > 1 ? stack[depth - 2] : nullptr;
    transition.Snap(animate && !fade ? static_cast<float>(gfx::kWidth) : 0.0f);
    transition.target = 0.0f;
    popping = false;
    cursor_focus = -1;
    full_redraw = true;
}

Page* TopPage() { return Top(); }

void SetOverlay(const Overlay* o) { overlay = o; }
bool Above() { return toast_y.value < gfx::kHeight - 1 || toast_y.target < gfx::kHeight - 1 || esp_timer_get_time() - overlay_at < 250000; }
void SetPowerHooks(const PowerHooks* hooks) { power = hooks; }

void Wake() {
    if (ui_task) xTaskNotifyGive(ui_task);
}

void DumpFrame() {
    static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const gfx::Color* fb = gfx::Framebuffer();
    std::printf("HC shot begin w=%d h=%d format=rgb565le\n", gfx::kWidth, gfx::kHeight);
    char line[1300];
    static uint8_t runs[3 * gfx::kWidth];
    for (int y = 0; y < gfx::kHeight; ++y) {
        const gfx::Color* row = fb + y * gfx::kWidth;
        // A row like the one above is "=", a row of long runs is "~" and triples (count, colour); so a game's picture takes two seconds.
        if (y && std::memcmp(row, row - gfx::kWidth, gfx::kWidth * 2) == 0) {
            std::printf("HC shot r=%d =\n", y);
            continue;
        }
        int m = 0;
        for (int x = 0; x < gfx::kWidth;) {
            int k = 1;
            while (k < 255 && x + k < gfx::kWidth && row[x + k] == row[x]) ++k;
            runs[m++] = static_cast<uint8_t>(k);
            runs[m++] = static_cast<uint8_t>(row[x]);
            runs[m++] = static_cast<uint8_t>(row[x] >> 8);
            x += k;
        }
        const bool packed = m < gfx::kWidth * 2;
        const uint8_t* bytes = packed ? runs : reinterpret_cast<const uint8_t*>(row);
        const int n = packed ? m : gfx::kWidth * 2;
        int o = 0;
        for (int i = 0; i < n; i += 3) {
            const uint32_t v = (bytes[i] << 16) | ((i + 1 < n ? bytes[i + 1] : 0) << 8) | (i + 2 < n ? bytes[i + 2] : 0);
            line[o++] = kB64[(v >> 18) & 63];
            line[o++] = kB64[(v >> 12) & 63];
            line[o++] = i + 1 < n ? kB64[(v >> 6) & 63] : '=';
            line[o++] = i + 2 < n ? kB64[v & 63] : '=';
        }
        line[o] = '\0';
        std::printf("HC shot r=%d %s%s\n", y, packed ? "~" : "", line);
    }
    std::printf("HC shot end\n");
}

bool Contains(const Page* page) {
    for (int i = 0; i < depth; ++i) {
        if (stack[i] == page) return true;
    }
    return false;
}

void DescribeStack(char* out, size_t size) {
    size_t used = 0;
    out[0] = '\0';
    for (int i = 0; i < depth && used < size; ++i) {
        const int n = std::snprintf(out + used, size - used, "%s%s", i ? " > " : "", stack[i] ? stack[i]->Name() : "?");
        if (n < 0) break;
        used += static_cast<size_t>(n);
    }
}

void Pop(bool animate) {
    if (depth <= 1 || popping) return;
    if (!animate) {
        Top()->Leave();
        Top()->Removed();
        --depth;
        gfx::TrimCache();
        std::printf("HC ui pop depth=%d\n", depth);
        diag::Record(diag::Event::kPop, static_cast<uint8_t>(depth), 0, 0, Top()->Name());
        transition.Snap(0.0f);
        peek.Snap(0.0f);
        Page* top = Top();
        top->Enter();
        scroll_owner = top;
        scroll.Snap(top->saved_scroll);
        UpdateScrollTarget(top);
        RetargetCursor(true);
        cursor_focus = -1;
        full_redraw = true;
        return;
    }
    popping = true;
    leaving = Top();
    transition.Snap(0.0f);
    if (leaving->FadeTransition()) {
        // The pop completes at black (see the frame loop); no slide.
        fade_t = 0.0f;
        fade_pop = true;
        fade_from = nullptr;
        transition.target = 0.0f;
    } else {
        transition.target = static_cast<float>(gfx::kWidth);
    }
    full_redraw = true;
}

void PopToRoot() {
    while (depth > 1) {
        Top()->Leave();
        Top()->Removed();
        --depth;
    }
    gfx::TrimCache();
    diag::Record(diag::Event::kPop, static_cast<uint8_t>(depth), 0, 0, Top()->Name());
    popping = false;
    leaving = nullptr;
    transition.Snap(0.0f);
    peek.Snap(0.0f);
    Page* top = Top();
    top->Enter();
    scroll_owner = top;
    scroll.Snap(top->saved_scroll);
    UpdateScrollTarget(top);
    cursor_focus = -1;
    full_redraw = true;
}

int Depth() { return depth; }

void SetFocus(Page* page, int index) {
    page->focus = index;
    if (page == Top()) {
        UpdateScrollTarget(page);
        RetargetCursor(false);
    }
}

char pending_toast[64];
bool pending_toast_failure = false;

void Toast(const char* text, bool failure) {
    if (!job_signal) {  // before Run(): show once the runtime starts
        std::snprintf(pending_toast, sizeof(pending_toast), "%s", text);
        pending_toast_failure = failure;
        return;
    }
    std::snprintf(toast_text, sizeof(toast_text), "%s", text);
    toast_failure = failure;
    if (toast_y.value >= gfx::kHeight) toast_y.Snap(gfx::kHeight + 2);
    toast_y.target = gfx::kHeight - 32;
    toast_hide_at = esp_timer_get_time() + 1800000;
}

void RequestFullRedraw() { full_redraw = true; }

void Bump(int dx, int dy) {
    bump_x.velocity += dx * 40.0f;
    bump_y.velocity += dy * 40.0f;
    bump_x.target = bump_y.target = 0.0f;
}

bool StartJob(JobFn fn, void* context, int focus_index, Page* owner) {
    if (job.state.load() == JobState::kRunning) return false;
    job.fn = fn;
    job.context = context;
    job.focus = focus_index;
    job.owner = owner ? owner : Top();
    job.started = esp_timer_get_time();
    job.reported = false;
    cancel_flag.store(false);
    job.state.store(JobState::kRunning);
    // The job task (hardware-check work) is created on first use; the
    // product pages never start one, and its stack is better spent on TLS.
    static bool job_task = false;
    if (!job_task) job_task = xTaskCreate(JobTask, "ui_job", 10240, nullptr, 4, nullptr) == pdPASS;
    xSemaphoreGive(job_signal);
    return true;
}

JobState Job() { return job.state.load(); }
Page* JobOwner() { return job.owner; }
int JobFocus() { return job.focus; }
uint32_t JobElapsedMs() { return static_cast<uint32_t>((esp_timer_get_time() - job.started) / 1000); }
esp_err_t JobResult() { return job.result; }
void JobAcknowledge() {
    if (job.state.load() != JobState::kRunning) job.state.store(JobState::kIdle);
}
bool CancelRequested() { return cancel_flag.load(); }
void RequestCancel() { cancel_flag.store(true); }

void SetCommandHandler(CommandHandler handler) { command_handler = handler; }

// Console lines for the UI task (room for a command and an AID).
constexpr size_t kCommandSize = 192;

bool OnTask() { return ui_task && xTaskGetCurrentTaskHandle() == ui_task; }

void PostCommand(const char* command) {
    if (!commands) return;
    char item[kCommandSize];
    std::snprintf(item, sizeof(item), "%s", command);
    if (xQueueSend(commands, item, 0) != pdTRUE) std::printf("HC ui command dropped (queue full): %.24s\n", command);
}

FrameStats Stats() { return stats; }

int corner_radius = 20;
int ScreenCornerRadius() { return corner_radius; }
void SetScreenCornerRadius(int radius) {
    corner_radius = std::clamp(radius, 0, 48);
    full_redraw = true;
}

int TileRadius(const Rect& r, int base) {
    const int x = ((r.x % gfx::kWidth) + gfx::kWidth) % gfx::kWidth;
    const int right = x + r.w;
    const bool at_left = x <= kMargin;
    const bool at_right = right >= gfx::kWidth - kMargin;
    const bool at_top = r.y <= kMargin;
    const bool at_bottom = r.Bottom() >= gfx::kHeight - kMargin;
    if ((at_left || at_right) && (at_top || at_bottom)) return std::max(base, corner_radius - kMargin);
    return base;
}

void DrawTile(const Rect& r, gfx::Color fill, int radius) {
    // The standard tile is a shadcn card: dark surface with a hairline border.
    if (fill == gfx::kGray900) {
        gfx::RoundFill(r.x, r.y, r.w, r.h, radius, look::kCard);
        gfx::RoundOutline(r.x, r.y, r.w, r.h, radius, look::kBorder);
        return;
    }
    gfx::RoundFill(r.x, r.y, r.w, r.h, radius, fill);
}

void DrawLoadingDots(int cx, int cy, gfx::Color color) {
    const float t = esp_timer_get_time() / 1e6f;
    for (int i = 0; i < 3; ++i) {
        const float phase = std::sin((t * 6.0f) - i * 0.9f);
        const int r = phase > 0.3f ? 3 : 2;
        gfx::Disc(cx + (i - 1) * 10, cy, r, color);
    }
}

void DrawButton(const Rect& r, const char* label, const uint8_t* icon, int focus_index, const Page* page) {
    DrawTile(r, gfx::kGray900, TileRadius(r, 10));
    const bool mine = job.owner == page && job.focus == focus_index;
    const JobState state = job.state.load();
    const int cx = r.x + r.w / 2;
    const int cy = r.y + r.h / 2;
    if (mine && state == JobState::kRunning) {
        if (JobElapsedMs() > 150) DrawLoadingDots(cx, cy, gfx::kWhite);
        return;
    }
    if (mine && state == JobState::kSucceeded) {
        gfx::TextCentered(kFontTitle, cx, cy - kFontTitle.height / 2, "\x05", gfx::kWhite);
        return;
    }
    if (mine && state == JobState::kFailed) {
        gfx::TextCentered(kFontTitle, cx, cy - kFontTitle.height / 2, "\x06", look::kMuted);
        return;
    }
    if (icon && r.h >= 60) {
        gfx::Mask(cx - 11, cy - 20, 22, 22, icon, gfx::kWhite);
        const anet_font_t& font = gfx::TextWidth(kFontUi, label) <= r.w - 12 ? kFontUi : kFontSmall;
        gfx::TextCentered(font, cx, cy + 6, label, gfx::kWhite);
        return;
    }
    const anet_font_t* font = &kFontUi;
    int icon_w = icon ? 22 + 5 : 0;
    if (gfx::TextWidth(*font, label) + icon_w > r.w - 12) font = &kFontSmall;
    if (gfx::TextWidth(*font, label) + icon_w > r.w - 12) icon_w = 0;
    const int text_w = gfx::TextWidth(*font, label);
    const int x = r.x + (r.w - text_w - icon_w) / 2;
    if (icon_w) gfx::Mask(x, cy - 11, 22, 22, icon, gfx::kWhite);
    gfx::Text(*font, x + icon_w, cy - font->height / 2, label, gfx::kWhite);
}

void DrawHeader(const char* title, const char* right) { look::Header(title, right); }

namespace {

// UI stall watchdog: the frame loop beats at least every 500 ms, screen on or
// off. A loop that stops for kStallUs (a driver call that never returns, a
// lock that is never released) is turned into a panic, so the card restarts
// and keeps a core dump of every task instead of freezing until the battery
// is unplugged.
std::atomic<int64_t> heartbeat_us{0};
constexpr int64_t kStallUs = 25 * 1000000LL;

void WatchdogTask(void*) {
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        const int64_t beat = heartbeat_us.load();
        const int64_t stalled = esp_timer_get_time() - beat;
        if (beat && stalled > kStallUs) {
            Page* top = depth > 0 ? stack[depth - 1] : nullptr;
            std::printf("HC ui stalled ms=%lld page=%s\n", static_cast<long long>(stalled / 1000), top ? top->Name() : "-");
            // Kept across the restart (the journal is in LP RAM).
            diag::Record(diag::Event::kStall, 0, 0, static_cast<uint32_t>(stalled / 1000), top ? top->Name() : nullptr);
            vTaskDelay(pdMS_TO_TICKS(100));   // let the line reach the console
            esp_system_abort("ui stalled");
        }
    }
}

// ------------------------------------------------------------ panel audit ----
// What the panel shows, as a hash per 16 px tile of the frame last sent there
// (0: unknown, a tile only partly sent). When the loop is idle the frame is
// compared with it: a tile that differs is stale on the panel (a page that
// changed outside the rectangle it reported, or a transfer that failed). The
// journal records it and the next frame is sent whole.
constexpr int kTile = 16;
constexpr int kTilesX = gfx::kWidth / kTile;
constexpr int kTilesY = (gfx::kHeight + kTile - 1) / kTile;
uint32_t panel_hash[kTilesX * kTilesY];

uint32_t TileHash(int tx, int ty) {
    const gfx::Color* fb = gfx::Framebuffer();
    const int y0 = ty * kTile;
    const int rows = std::min(kTile, gfx::kHeight - y0);
    uint32_t h = 2166136261u;
    for (int y = 0; y < rows; ++y) {
        const auto* p = reinterpret_cast<const uint32_t*>(fb + (y0 + y) * gfx::kWidth + tx * kTile);
        for (int i = 0; i < kTile / 2; ++i) h = (h ^ p[i]) * 16777619u;
    }
    return h | 1u;
}

void NoteFlushed(const Rect& r) {
    for (int ty = 0; ty < kTilesY; ++ty) {
        for (int tx = 0; tx < kTilesX; ++tx) {
            const Rect t{tx * kTile, ty * kTile, kTile, std::min(kTile, gfx::kHeight - ty * kTile)};
            const Rect in = gfx::Intersect(t, r);
            uint32_t& h = panel_hash[ty * kTilesX + tx];
            if (in.Empty()) continue;
            h = (in.w == t.w && in.h == t.h) ? TileHash(tx, ty) : 0u;
        }
    }
}

// Returns the number of stale tiles and their bounding box in tiles
// (x0 | y0 << 8 | x1 << 16 | y1 << 24).
int Audit(uint32_t* box) {
    int stale = 0;
    int x0 = kTilesX, y0 = kTilesY, x1 = -1, y1 = -1;
    for (int ty = 0; ty < kTilesY; ++ty) {
        for (int tx = 0; tx < kTilesX; ++tx) {
            const uint32_t h = panel_hash[ty * kTilesX + tx];
            if (!h || TileHash(tx, ty) == h) continue;
            ++stale;
            x0 = std::min(x0, tx);
            y0 = std::min(y0, ty);
            x1 = std::max(x1, tx);
            y1 = std::max(y1, ty);
        }
    }
    if (stale) *box = x0 | (y0 << 8) | (x1 << 16) | (static_cast<uint32_t>(y1) << 24);
    return stale;
}

void StartWatchdog() {
    heartbeat_us = esp_timer_get_time();
    // Its stack lives in the LP RAM, which nothing else uses: the DMA-capable
    // RAM is what the Wi-Fi driver's buffers need.
    if (xTaskCreateWithCaps(WatchdogTask, "ui_watch", 2048, nullptr, 12, nullptr, MALLOC_CAP_RTCRAM | MALLOC_CAP_8BIT) !=
        pdPASS) {
        xTaskCreate(WatchdogTask, "ui_watch", 2048, nullptr, 12, nullptr);
    }
}

}  // namespace

void PanelTaken() { std::fill(std::begin(panel_hash), std::end(panel_hash), 0u); }

void Run(Page* root, Page* first) {
    ui_task = xTaskGetCurrentTaskHandle();
    // The loop runs on app_main's task, which starts at priority 1: below the
    // hub cycle, sync and network tasks (2..3) and the voice work (5). A TLS
    // handshake there held the processor for seconds and froze the screen
    // mid-frame (journal: slow_frame draw=2996 ms). At 5 the interface shares
    // the processor with the voice work and stays above everything that only
    // waits for the network; recording (6) and playback (7) stay above it.
    vTaskPrioritySet(nullptr, kTaskPriority);
    StartWatchdog();
    job_signal = xSemaphoreCreateBinary();
    commands = xQueueCreate(8, kCommandSize);
    stack[0] = root;
    depth = 1;
    scroll_owner = root;
    root->Enter();
    UpdateScrollTarget(root);
    scroll.Snap(scroll.target);
    RetargetCursor(true);
    cursor_focus = root->focus;
    cursor_page = root;
    toast_y.Snap(gfx::kHeight + 2);
    if (first) Push(first, false);
    if (pending_toast[0]) Toast(pending_toast, pending_toast_failure);
    int64_t last = esp_timer_get_time();
    int64_t iteration_end = 0;     // when the previous iteration finished
    bool was_on = false;           // the screen during the previous iteration
    int64_t key_at = 0;            // a key waiting for its frame to reach the panel
    int64_t rendered_at = 0;       // the last frame sent
    bool audited = true;           // the panel has been checked since that frame
    while (true) {
        gfx::ServiceCache();
        const int64_t now = esp_timer_get_time();
        heartbeat_us.store(now, std::memory_order_relaxed);
        const float dt = std::clamp((now - last) / 1e6f, 0.0f, 0.05f);
        last = now;
        // The loop waits at most a few milliseconds while the screen is on:
        // a longer absence means other work held the processor.
        if (was_on && iteration_end && now - iteration_end > 250000) {
            Page* p = Top();
            diag::Record(diag::Event::kGap, 0, 0, static_cast<uint32_t>((now - iteration_end) / 1000),
                         p ? p->Name() : nullptr);
        }

        const bool screen_on = !power || power->tick(now);
        was_on = screen_on;
        const bool capturing = diag::Tick(now);
        char command[kCommandSize];
        while (commands && xQueueReceive(commands, command, 0) == pdTRUE) {
            if (command_handler) command_handler(command);
            full_redraw = true;
        }
        hw::KeyEvent event;
        while (hw::InputNextEvent(&event, 0)) {
            diag::Key(event);
            if (diag::SwallowKey(event)) {   // Start + Select: the user's mark
                press.target = 0.0f;
                peek.target = 0.0f;
                continue;
            }
            if (power && power->key(event)) continue;
            if (screen_on) {
                const int64_t t0 = esp_timer_get_time();
                Page* p = Top();
                HandleKey(event);
                const int64_t spent = esp_timer_get_time() - t0;
                if (spent > 80000) {
                    diag::Record(diag::Event::kSlowKey, 0, 0, static_cast<uint32_t>(spent / 1000), p ? p->Name() : nullptr);
                }
                if (event.pressed && !key_at) key_at = t0;
            }
        }
        if (capturing) {   // a screenshot is being written from the frame
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(8));
            full_redraw = true;
            iteration_end = esp_timer_get_time();
            continue;
        }
        if (!screen_on) {
            // Screen off: nothing to draw. Sleep until a key, a command or a
            // power event calls Wake(); the timeout keeps timers moving.
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
            last = esp_timer_get_time();
            full_redraw = true;
            key_at = 0;
            std::fill(std::begin(panel_hash), std::end(panel_hash), 0u);   // the panel was asleep
            iteration_end = esp_timer_get_time();
            continue;
        }

        Page* top = Top();
        // Job completion: report once to the owning page, then show the result briefly.
        const JobState state = job.state.load();
        if ((state == JobState::kSucceeded || state == JobState::kFailed) && !job.reported) {
            job.reported = true;
            if (state == JobState::kFailed && job.owner == top) Bump(6, 0);
            full_redraw = true;
        }
        if ((state == JobState::kSucceeded || state == JobState::kFailed) && now - job.finished > 900000) {
            job.state.store(JobState::kIdle);
            full_redraw = true;
        }

        bool animating = false;
        animating |= transition.Step(dt, kPage.response, kPage.damping);
        if (fade_t >= 0.0f) {
            fade_t += std::min(dt, 0.05f);   // a slow frame must not skip the black
            animating = true;
            if (fade_t >= kFadeOut + kFadeIn) {
                fade_t = -1.0f;
                fade_from = nullptr;
                fade_pop = false;
                full_redraw = true;
            }
        }
        const bool fade_holds_pop = popping && fade_pop && fade_t >= 0.0f && fade_t < kFadeOut;
        if (popping && !fade_holds_pop && transition.value >= transition.target && transition.velocity == 0.0f) {
            leaving->Leave();
            leaving->Removed();
            --depth;
            gfx::TrimCache();
            std::printf("HC ui pop depth=%d\n", depth);
            diag::Record(diag::Event::kPop, static_cast<uint8_t>(depth), 0, 0, Top()->Name());
            popping = false;
            leaving = nullptr;
            transition.Snap(0.0f);
            top = Top();
            top->Enter();
            scroll_owner = top;
            scroll.Snap(top->saved_scroll);
            UpdateScrollTarget(top);
            RetargetCursor(true);
            full_redraw = true;
        }
        animating |= scroll.Step(dt, kSmooth.response, kSmooth.damping);
        animating |= peek.Step(dt, kSnappy.response, kSnappy.damping);
        animating |= bump_x.Step(dt, kBouncy.response, kBouncy.damping);
        animating |= bump_y.Step(dt, kBouncy.response, kBouncy.damping);
        if (toast_hide_at && now > toast_hide_at) {
            toast_y.target = gfx::kHeight + 2;
            toast_hide_at = 0;
        }
        animating |= toast_y.Step(dt, kSnappy.response, kSnappy.damping);
        const bool page_motion = animating;
        Rect overlay_dirty{};
        const bool overlay_changed = overlay && overlay->update(dt, &overlay_dirty);
        if (overlay_changed) overlay_at = esp_timer_get_time();

        // Pages update first: an update may add focusable elements, push or
        // pop a page, and the cursor must follow in the same frame.
        const int64_t update_start = esp_timer_get_time();
        bool content = top->Update(dt);
        if (popping && leaving && leaving != top) content |= leaving->Update(dt);
        top = Top();

        // Cursor follows the focused element of the top page. When it was
        // hidden (new page, or focusable elements just appeared) it snaps to
        // the target and grows in, instead of travelling from a stale place.
        if (top->FocusCount() > 0 && top->CursorVisible()) {
            if (cursor_page != top || cursor_focus < 0 || !cursor_shown) {
                RetargetCursor(true);
                cursor_page = top;
                cursor_focus = top->focus;
                if (!cursor_shown) {
                    press.Snap(9.0f);
                    press.target = 0.0f;
                }
            } else if (cursor_focus != top->focus) {
                RetargetCursor(false);
                cursor_focus = top->focus;
            } else {
                // Keep the target aligned with scrolling and layout changes.
                const Rect r = TargetCursor(top, 0);
                edge[0].target = r.x;
                edge[1].target = r.y;
                edge[2].target = r.Right();
                edge[3].target = r.Bottom();
            }
        }
        bool cursor_moving = false;
        for (int i = 0; i < 4; ++i) cursor_moving |= edge[i].Step(dt, edge_motion[i].response, edge_motion[i].damping);
        cursor_moving |= press.Step(dt, kSnappy.response, 0.7f);

        if (!page_motion && !cursor_moving && !content && !full_redraw && !overlay_changed) {
            if (key_at && now - key_at > 400000) key_at = 0;   // a key that changed nothing
            // Idle: check that the panel shows the frame.
            if (!audited && now - rendered_at > 300000) {
                audited = true;
                uint32_t box = 0;
                const int stale = Audit(&box);
                if (stale) {
                    diag::Record(diag::Event::kStale, 0, static_cast<uint16_t>(stale), box, top->Name());
                    std::printf("HC ui stale tiles=%d page=%s\n", stale, top->Name());
                    diag::Capture(diag::Incident::kStale, true);
                    full_redraw = true;
                    iteration_end = esp_timer_get_time();
                    continue;
                }
            }
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(8));
            iteration_end = esp_timer_get_time();
            continue;
        }

        // ---- render ----
        gfx::NextFrame();
        gfx::ResetView();
        Page* darkening = fade_t >= 0.0f && fade_t < kFadeOut ? (fade_pop ? leaving : fade_from) : nullptr;
        if (fade_t >= 0.0f && fade_t < kFadeOut && !darkening) darkening = top;   // nothing below: hold the new page dark
        if (darkening) {
            gfx::Clear(darkening->Background());
            DrawPage(darkening, 0);
            darkening->DrawOverlay();
            gfx::ResetView();
            const float k = darkening == top && !fade_pop && !fade_from ? 1.0f : fade_t / kFadeOut;
            gfx::Dim(static_cast<uint8_t>(std::clamp(k, 0.0f, 1.0f) * 255.0f));
            if (overlay) {
                overlay->draw();
                gfx::ResetView();
            }
            const Rect whole{0, 0, gfx::kWidth, gfx::kHeight};
            if (gfx::FlushRect(whole) == ESP_OK) NoteFlushed(whole);
            else std::fill(std::begin(panel_hash), std::end(panel_hash), 0u);
            rendered_at = esp_timer_get_time();
            audited = false;
            full_redraw = true;   // the first frame after the black is whole
            iteration_end = esp_timer_get_time();
            vTaskDelay(1);
            continue;
        }
        gfx::Clear((popping ? leaving : top)->Background());
        const int width = gfx::kWidth;
        const int t_px = static_cast<int>(std::lround(transition.value));
        const int peek_px = static_cast<int>(std::lround(peek.value));
        Page* below = depth > 1 ? stack[depth - 2] : nullptr;
        Page* front = popping ? leaving : top;
        if (popping) below = top;
        const bool sliding = t_px != 0;
        const bool modal = front->Modal();
        int front_offset = t_px + peek_px;
        int front_offset_y = 0;
        if (modal && below) {
            // Dialogs rise from the bottom over the dimmed page below.
            DrawPage(below, 0);
            below->DrawOverlay();
            gfx::ResetView();
            gfx::Dim(static_cast<uint8_t>(std::clamp(150 - t_px * 150 / width, 0, 150)));
            front_offset = 0;
            front_offset_y = t_px * gfx::kHeight / width + peek_px / 2;
        } else if (below && (sliding || peek_px)) {
            const int below_offset = -width / 3 + (t_px + peek_px) / 3;
            DrawPage(below, below_offset);
            below->DrawOverlay();
        }
        DrawPage(front, front_offset, front_offset_y);
        // Cursor: inverts the focused tile in place.
        Rect cursor{};
        if (front->FocusCount() > 0 && front->CursorVisible()) {
            const float inset = press.value;
            if (sliding || front_offset_y) {
                Rect r = TargetCursor(front, 0);
                r.x += front_offset + static_cast<int>(std::lround(bump_x.value));
                r.y += front_offset_y + static_cast<int>(std::lround(bump_y.value));
                cursor = r;
            } else {
                cursor.x = static_cast<int>(std::lround(edge[0].value + inset)) + peek_px + static_cast<int>(std::lround(bump_x.value));
                cursor.y = static_cast<int>(std::lround(edge[1].value + inset)) + static_cast<int>(std::lround(bump_y.value));
                cursor.w = static_cast<int>(std::lround(edge[2].value - edge[0].value - 2 * inset));
                cursor.h = static_cast<int>(std::lround(edge[3].value - edge[1].value - 2 * inset));
            }
            gfx::ResetView();
            gfx::InvertRounded(cursor.x, cursor.y, cursor.w, cursor.h, front->FocusRadius(front->focus));
        }
        const int scroll_px = ScrollOf(front);
        gfx::SetOrigin(front_offset - scroll_px + static_cast<int>(std::lround(bump_x.value)),
                       front_offset_y + static_cast<int>(std::lround(bump_y.value)));
        front->DrawOverlay();
        DrawToast();
        gfx::ResetView();
        if (overlay) {
            overlay->draw();
            gfx::ResetView();
        }
        if (fade_t >= kFadeOut) {
            // Coming up from black (smooth-out curve).
            const float k = look::EaseOut(std::min(1.0f, (fade_t - kFadeOut) / kFadeIn));
            gfx::Dim(static_cast<uint8_t>((1.0f - k) * 255.0f));
        }

        Rect dirty{0, 0, gfx::kWidth, gfx::kHeight};
        if (!page_motion && !content && !full_redraw && !overlay_changed && cursor_moving && !last_cursor.Empty() &&
            !cursor.Empty()) {
            dirty = gfx::Union(last_cursor, cursor);
            dirty = {dirty.x - 3, dirty.y - 3, dirty.w + 6, dirty.h + 6};
        } else if (!page_motion && !full_redraw && !cursor_moving && (content || overlay_changed)) {
            // Animated content inside a known area (a sprite, a clock, the island).
            Rect page_rect{};
            const bool page_ok = !content || front->PartialDirty(&page_rect);
            if (page_ok) {
                Rect r = content ? page_rect : overlay_dirty;
                if (content && overlay_changed) r = gfx::Union(page_rect, overlay_dirty);
                r = gfx::Intersect(r, {0, 0, gfx::kWidth, gfx::kHeight});
                if (!r.Empty()) dirty = r;
            }
        }
        const int64_t flush_start = esp_timer_get_time();
        const esp_err_t flushed = gfx::FlushRect(dirty);
        const int64_t flush_end = esp_timer_get_time();
        stats.last_flush_us = static_cast<uint32_t>(flush_end - flush_start);
        if (flushed == ESP_OK) {
            NoteFlushed(dirty);
        } else {
            // Part of the panel kept the previous picture: send the next frame whole.
            diag::Record(diag::Event::kFlushError, 0, 0, static_cast<uint32_t>(flushed));
            std::printf("HC ui flush failed %s\n", esp_err_to_name(flushed));
            std::fill(std::begin(panel_hash), std::end(panel_hash), 0u);
        }
        if (flush_start - update_start > 100000 || flush_end - flush_start > 80000) {
            diag::Record(diag::Event::kSlowFrame, 0,
                         static_cast<uint16_t>(std::min<int64_t>((flush_start - update_start) / 1000, 0xFFFF)),
                         static_cast<uint32_t>((flush_end - flush_start) / 1000), front->Name());
        }
        if (key_at) {
            if (flush_end - key_at > 150000) {
                diag::Record(diag::Event::kLag, 0, 0, static_cast<uint32_t>((flush_end - key_at) / 1000), front->Name());
            }
            key_at = 0;
        }
        rendered_at = flush_end;
        audited = false;
        stats.frames++;
        stats.flushed_pixels += static_cast<uint32_t>(dirty.w * dirty.h);
        last_cursor = cursor;
        cursor_shown = !cursor.Empty();
        if (power && full_redraw && power->frame_shown) power->frame_shown();
        full_redraw = flushed != ESP_OK;
        iteration_end = esp_timer_get_time();
        vTaskDelay(1);
    }
}

}  // namespace ui
