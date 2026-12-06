#include "ui.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "assets/fonts.h"

namespace ui {
namespace {

constexpr char kTag[] = "ui";
constexpr int kMaxDepth = 6;
constexpr float kPi = 3.14159265f;

// ------------------------------------------------------------ page stack ----
Page* stack[kMaxDepth];
int depth = 0;
const Overlay* overlay = nullptr;
const PowerHooks* power = nullptr;
TaskHandle_t ui_task = nullptr;
Spring transition;      // pixels: 0 = settled, kWidth = top page fully off to the right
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
    const int w = gfx::TextWidth(kFontUi, toast_text) + 28;
    const int x = (gfx::kWidth - w) / 2;
    const int y = static_cast<int>(std::lround(toast_y.value));
    gfx::RoundFill(x, y, w, 24, 12, toast_failure ? gfx::kRed600 : gfx::kGray800);
    gfx::Text(kFontUi, x + 14, y + 4, toast_text, gfx::kWhite);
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
    if (depth >= kMaxDepth) return;
    if (Page* top = Top()) {
        top->saved_scroll = scroll.value;
        top->Leave();
    }
    stack[depth++] = page;
    gfx::TrimCache();
    std::printf("HC ui push=%s depth=%d\n", page->Name(), depth);
    page->Enter();
    scroll_owner = page;
    scroll.Snap(0);
    UpdateScrollTarget(page);
    scroll.Snap(scroll.target);
    transition.Snap(animate ? static_cast<float>(gfx::kWidth) : 0.0f);
    transition.target = 0.0f;
    popping = false;
    cursor_focus = -1;
    full_redraw = true;
}

Page* TopPage() { return Top(); }

void SetOverlay(const Overlay* o) { overlay = o; }
void SetPowerHooks(const PowerHooks* hooks) { power = hooks; }

void Wake() {
    if (ui_task) xTaskNotifyGive(ui_task);
}

void DumpFrame() {
    static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const gfx::Color* fb = gfx::Framebuffer();
    std::printf("HC shot begin w=%d h=%d format=rgb565le\n", gfx::kWidth, gfx::kHeight);
    char line[900];
    for (int y = 0; y < gfx::kHeight; ++y) {
        const auto* bytes = reinterpret_cast<const uint8_t*>(fb + y * gfx::kWidth);
        const int n = gfx::kWidth * 2;
        int o = 0;
        for (int i = 0; i < n; i += 3) {
            const uint32_t v = (bytes[i] << 16) | ((i + 1 < n ? bytes[i + 1] : 0) << 8) | (i + 2 < n ? bytes[i + 2] : 0);
            line[o++] = kB64[(v >> 18) & 63];
            line[o++] = kB64[(v >> 12) & 63];
            line[o++] = i + 1 < n ? kB64[(v >> 6) & 63] : '=';
            line[o++] = i + 2 < n ? kB64[v & 63] : '=';
        }
        line[o] = '\0';
        std::printf("HC shot r=%d %s\n", y, line);
    }
    std::printf("HC shot end\n");
}

void Pop(bool animate) {
    if (depth <= 1 || popping) return;
    if (!animate) {
        Top()->Leave();
        Top()->Removed();
        --depth;
        gfx::TrimCache();
        std::printf("HC ui pop depth=%d\n", depth);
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
    transition.target = static_cast<float>(gfx::kWidth);
    full_redraw = true;
}

void PopToRoot() {
    while (depth > 1) {
        Top()->Leave();
        Top()->Removed();
        --depth;
    }
    gfx::TrimCache();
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
constexpr size_t kCommandSize = 96;

void PostCommand(const char* command) {
    if (!commands) return;
    char item[kCommandSize];
    std::snprintf(item, sizeof(item), "%s", command);
    xQueueSend(commands, item, 0);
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

void DrawTile(const Rect& r, gfx::Color fill, int radius) { gfx::RoundFill(r.x, r.y, r.w, r.h, radius, fill); }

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
        gfx::TextCentered(kFontTitle, cx, cy - kFontTitle.height / 2, "\x06", gfx::kRed400);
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

void DrawHeader(const char* title, const char* right) {
    gfx::Text(kFontTitle, 22, 5, title, gfx::kWhite);
    if (right) gfx::TextRight(kFontSmall, gfx::kWidth - 22, 9, right, gfx::kGray400);
}

void Run(Page* root, Page* first) {
    ui_task = xTaskGetCurrentTaskHandle();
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
    while (true) {
        gfx::ServiceCache();
        const int64_t now = esp_timer_get_time();
        const float dt = std::clamp((now - last) / 1e6f, 0.0f, 0.05f);
        last = now;

        const bool screen_on = !power || power->tick(now);
        char command[kCommandSize];
        while (commands && xQueueReceive(commands, command, 0) == pdTRUE) {
            if (command_handler) command_handler(command);
            full_redraw = true;
        }
        hw::KeyEvent event;
        while (hw::InputNextEvent(&event, 0)) {
            if (power && power->key(event)) continue;
            if (screen_on) HandleKey(event);
        }
        if (!screen_on) {
            // Screen off: nothing to draw. Sleep until a key, a command or a
            // power event calls Wake(); the timeout keeps timers moving.
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
            last = esp_timer_get_time();
            full_redraw = true;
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
        if (popping && transition.value >= transition.target && transition.velocity == 0.0f) {
            leaving->Leave();
            leaving->Removed();
            --depth;
            gfx::TrimCache();
            std::printf("HC ui pop depth=%d\n", depth);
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

        // Pages update first: an update may add focusable elements, push or
        // pop a page, and the cursor must follow in the same frame.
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
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(8));
            continue;
        }

        // ---- render ----
        gfx::ResetView();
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
        gfx::FlushRect(dirty);
        stats.last_flush_us = static_cast<uint32_t>(esp_timer_get_time() - flush_start);
        stats.frames++;
        stats.flushed_pixels += static_cast<uint32_t>(dirty.w * dirty.h);
        last_cursor = cursor;
        cursor_shown = !cursor.Empty();
        if (power && full_redraw && power->frame_shown) power->frame_shown();
        full_redraw = false;
        vTaskDelay(1);
    }
}

}  // namespace ui
