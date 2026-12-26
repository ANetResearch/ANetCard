// ANet Card Hardware Check.
//
// Default path, in the manner of a device diagnostic: at power-on the card
// runs the automatic checks, then guides the operator through the checks that
// need eyes, ears and hands, offers the stress benchmark and ends on the
// results. Manual mode is a bento grid with one tile per module; every test
// there is triggered on its own. Each result is printed as one "HC ..." line.
#include "app.h"
#include "bootanim.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <sys/stat.h>

#include <esp_app_desc.h>
#include <esp_chip_info.h>
#include <esp_core_dump.h>
#include <esp_flash.h>
#include "config.h"
#include <esp_heap_caps.h>
#include <esp_mac.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs.h>

#include "assets/fonts.h"
#include "assets/icons.h"
#include "gfx.h"
#include "look.h"
#include "haptic.h"
#include "hw.h"
#include "nfc.h"
#include "stress.h"
#include "ui.h"

extern const uint8_t kBootImage[] asm("_binary_boot_320x172_runs_start");
extern const uint8_t kSplashImage[] asm("_binary_splash_320x172_runs_start");

namespace app {
namespace {

using gfx::Color;
using ui::Rect;

// =================================================================== checks ==

enum class Status { kNotRun, kPass, kWarn, kFail };

enum CheckId {
    kDisplay, kButtons, kVibration, kLights, kSpeaker, kMicrophones, kMotion,
    kBattery, kStorage, kNfc, kHaptic, kWifi, kSystem, kStress, kCheckCount
};

struct Check {
    const char* id;
    const char* title;
    const char* short_title;
    const uint8_t* icon;
    Status status;
    char detail[64];
};

Check checks[kCheckCount] = {
    {"display", "Display", "Display", kIconDisplay, Status::kNotRun, "Colours, corners, frame rate"},
    {"buttons", "Buttons", "Keys", kIconButtons, Status::kNotRun, "Eight keys"},
    {"vibration", "Vibration", "Motor", kIconVibration, Status::kNotRun, "ERM motor"},
    {"lights", "Lights", "LEDs", kIconLights, Status::kNotRun, "Status LED and chain"},
    {"speaker", "Speaker", "Speaker", kIconSpeaker, Status::kNotRun, "ES8311 and amplifier"},
    {"microphone", "Microphones", "Mics", kIconMicrophone, Status::kNotRun, "ES7210, two inputs"},
    {"motion", "Motion", "Motion", kIconMotion, Status::kNotRun, "QMI8658A"},
    {"battery", "Battery", "Battery", kIconBattery, Status::kNotRun, "Cell voltage"},
    {"storage", "TF card", "TF card", kIconStorage, Status::kNotRun, "Mount, write, read back"},
    {"nfc", "NFC", "NFC", kIconNfc, Status::kNotRun, "PN532, tags, card link"},
    {"haptic", "Haptic link", "Haptic", kIconHaptic, Status::kNotRun, "Motor to accelerometer"},
    {"wifi", "Wi-Fi", "Wi-Fi", kIconWifi, Status::kNotRun, "Radio and ANet hub"},
    {"system", "System", "System", kIconSystem, Status::kNotRun, "Chip, memory, I2C bus"},
    {"stress", "Stress", "Stress", kIconGauge, Status::kNotRun, "All modules at once"},
};

SemaphoreHandle_t results_lock = nullptr;
char device_id[5] = "0000";
bool audio_ok = false;
bool nfc_ok = false;
bool imu_ok = false;
char crash_summary[96] = "No crash record";
bool crash_present = false;

const char* StatusWord(Status status) {
    switch (status) {
        case Status::kPass: return "PASS";
        case Status::kWarn: return "CHECK";
        case Status::kFail: return "FAIL";
        default: return "NOT RUN";
    }
}

void SetResult(CheckId id, Status status, const char* format, ...) __attribute__((format(printf, 3, 4)));
void SetResult(CheckId id, Status status, const char* format, ...) {
    char detail[64];
    va_list args;
    va_start(args, format);
    std::vsnprintf(detail, sizeof(detail), format, args);
    va_end(args);
    if (results_lock) xSemaphoreTake(results_lock, portMAX_DELAY);
    Check& check = checks[id];
    check.status = status;
    std::memcpy(check.detail, detail, sizeof(detail));
    if (results_lock) xSemaphoreGive(results_lock);
    std::printf("HC check=%s status=%s detail=\"%s\"\n", check.id, StatusWord(status), detail);
    ui::RequestFullRedraw();
}

int CountStatus(Status status) {
    int n = 0;
    for (const Check& check : checks) n += check.status == status;
    return n;
}

const char* ResetReason() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON: return "power on";
        case ESP_RST_SW: return "software restart";
        case ESP_RST_PANIC: return "panic";
        case ESP_RST_INT_WDT: return "interrupt watchdog";
        case ESP_RST_TASK_WDT: return "task watchdog";
        case ESP_RST_WDT: return "watchdog";
        case ESP_RST_BROWNOUT: return "brownout";
        case ESP_RST_DEEPSLEEP: return "deep sleep";
        case ESP_RST_EXT: return "external";
        case ESP_RST_USB: return "USB";
        case ESP_RST_JTAG: return "JTAG";
        default: return "unknown";
    }
}

bool AbnormalReset() {
    const esp_reset_reason_t reason = esp_reset_reason();
    return reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT ||
           reason == ESP_RST_WDT || reason == ESP_RST_BROWNOUT;
}

void LoadCrashSummary() {
    crash_present = esp_core_dump_image_check() == ESP_OK;
    if (!crash_present) {
        std::snprintf(crash_summary, sizeof(crash_summary), "No crash record");
        return;
    }
    esp_core_dump_summary_t summary{};
    if (esp_core_dump_get_summary(&summary) == ESP_OK) {
#if __XTENSA__
        const uint32_t cause = summary.ex_info.exc_cause, address = summary.ex_info.exc_vaddr;
#else
        const uint32_t cause = summary.ex_info.mcause, address = summary.ex_info.mtval;
#endif
        std::snprintf(crash_summary, sizeof(crash_summary), "task %.15s pc 0x%08" PRIx32 " cause %" PRIu32 " tval 0x%08" PRIx32,
                      summary.exc_task, summary.exc_pc, cause, address);
    } else {
        std::snprintf(crash_summary, sizeof(crash_summary), "Crash record present (unreadable)");
    }
}

// ================================================================== drawing ==

constexpr int kBodyTop = 30;
constexpr int kActionTop = 128;
constexpr int kActionHeight = 36;

void FitText(const anet_font_t& font, int x, int y, const char* text, Color color, int max_w) {
    if (gfx::TextWidth(font, text) <= max_w) {
        gfx::Text(font, x, y, text, color);
        return;
    }
    char buffer[96];
    std::snprintf(buffer, sizeof(buffer), "%s", text);
    size_t n = std::strlen(buffer);
    const int dots = gfx::TextWidth(font, "...");
    while (n > 0) {
        buffer[--n] = '\0';
        if (gfx::TextWidth(font, buffer) + dots <= max_w) break;
    }
    std::strncat(buffer, "...", sizeof(buffer) - std::strlen(buffer) - 1);
    gfx::Text(font, x, y, buffer, color);
}

// Status mark with its right edge at `right`, vertically centred on cy.
void StatusMark(int right, int cy, Status status) {
    switch (status) {
        case Status::kPass:
            gfx::TextRight(kFontUi, right + 1, cy - kFontUi.height / 2, "\x05", gfx::kGray300);
            break;
        case Status::kWarn:
            gfx::RoundOutline(right - 9, cy - 4, 9, 9, 4, gfx::kRed500);
            gfx::RoundOutline(right - 8, cy - 3, 7, 7, 3, gfx::kRed500);
            break;
        case Status::kFail:
            gfx::Disc(right - 4, cy, 4, gfx::kRed500);
            break;
        default:
            gfx::Fill(right - 7, cy, 6, 2, gfx::kGray600);
            break;
    }
}

void LabelValue(const Rect& r, const char* label, const char* value, const anet_font_t& value_font = kFontUi) {
    ui::DrawTile(r, gfx::kGray900, ui::TileRadius(r, 10));
    FitText(kFontSmall, r.x + 9, r.y + 5, label, gfx::kGray400, r.w - 14);
    FitText(value_font, r.x + 9, r.y + 19, value, gfx::kWhite, r.w - 14);
}

void Paragraph(int x, int y, int max_w, const char* text, Color color, const anet_font_t& font = kFontUi) {
    // Greedy word wrap on spaces.
    char line[96] = "";
    const char* p = text;
    while (*p) {
        const char* space = std::strchr(p, ' ');
        const size_t len = space ? static_cast<size_t>(space - p) : std::strlen(p);
        char candidate[96];
        std::snprintf(candidate, sizeof(candidate), "%s%s%.*s", line, line[0] ? " " : "", static_cast<int>(len), p);
        if (line[0] && gfx::TextWidth(font, candidate) > max_w) {
            gfx::Text(font, x, y, line, color);
            y += font.height + 1;
            std::snprintf(line, sizeof(line), "%.*s", static_cast<int>(len), p);
        } else {
            std::snprintf(line, sizeof(line), "%s", candidate);
        }
        p += len;
        while (*p == ' ') ++p;
    }
    if (line[0]) gfx::Text(font, x, y, line, color);
}

void Wordmark(int x, int y) {
    const int a = gfx::Text(kFontTitle, x, y, "A", gfx::kRed500);
    gfx::Text(kFontTitle, x + a, y, "Net", gfx::kWhite);
}

// ================================================================ base page ==

struct Action {
    const char* label;
    const char* key;  // console name
    const uint8_t* icon;
};

int guided_index = 0;
int guided_total = 0;

class TestPage : public ui::Page {
public:
    TestPage(const char* title, int check) : title_(title), check_(check) {}
    const char* Name() const override { return title_; }

    // Called by whoever opens the page (home grid, flow, console).
    void Prepare(bool guided) {
        guided_ = guided;
        autostart_ = guided;
        focus = default_focus_;
        Reset();
    }

    void Enter() override {
        if (autostart_) {
            autostart_ = false;
            AutoStart();
        }
    }

    void Draw() override {
        DrawHeaderBar();
        DrawBody();
        for (int i = 0; i < action_count_; ++i) {
            ui::DrawButton(ActionRect(i), actions_[i].label, actions_[i].icon, i, this);
        }
    }

    int FocusCount() const override { return action_count_; }
    Rect FocusRect(int index) const override { return ActionRect(index); }
    int FocusRadius(int index) const override { return ui::TileRadius(ActionRect(index), 10); }

    int ActionIndex(const char* key) const {
        for (int i = 0; i < action_count_; ++i) {
            if (strcasecmp(actions_[i].key, key) == 0) return i;
        }
        return -1;
    }

protected:
    virtual void DrawBody() {}
    virtual void Reset() {}
    virtual void AutoStart() {}

    virtual Rect ActionRect(int index) const {
        const int w = (gfx::kWidth - 2 * ui::kMargin - (action_count_ - 1) * ui::kGap) / std::max(1, action_count_);
        return {ui::kMargin + index * (w + ui::kGap), kActionTop, w, kActionHeight};
    }

    void SetActions(std::initializer_list<Action> actions, int default_focus = 0) {
        action_count_ = 0;
        for (const Action& action : actions) {
            if (action_count_ < 5) actions_[action_count_++] = action;
        }
        default_focus_ = default_focus;
    }

    void DrawHeaderBar() {
        look::Header(title_);
        int right = gfx::kWidth - 22;
        if (check_ >= 0) {
            StatusMark(right, 14, checks[check_].status);
            right -= 16;
        }
        if (guided_) {
            char step[16];
            std::snprintf(step, sizeof(step), "%d / %d", guided_index + 1, guided_total);
            gfx::TextRight(kFontSmall, right, 8, step, gfx::kGray400);
        }
    }

    bool Busy() const { return ui::Job() == ui::JobState::kRunning && ui::JobOwner() == this; }

    bool Start(ui::JobFn fn, int action) {
        if (ui::StartJob(fn, this, action, this)) return true;
        ui::Toast("Another test is running", true);
        return false;
    }

    // Records an operator verdict and returns to the previous page.
    __attribute__((format(printf, 3, 4))) void Verdict(Status status, const char* format, ...) {
        char detail[64];
        va_list args;
        va_start(args, format);
        std::vsnprintf(detail, sizeof(detail), format, args);
        va_end(args);
        SetResult(static_cast<CheckId>(check_), status, "%s", detail);
        ui::Toast(status == Status::kPass ? "Recorded as passed" : "Recorded", status == Status::kFail);
        ui::Pop();
    }

    const char* title_;
    int check_;
    bool guided_ = false;
    bool autostart_ = false;
    Action actions_[5] = {};
    int action_count_ = 0;
    int default_focus_ = 0;
};

void OpenPage(CheckId id, bool guided);

// ============================================================ dialog (modal) ==

class ConfirmDialog : public ui::Page {
public:
    const char* Name() const override { return "Confirm"; }
    bool Modal() const override { return true; }
    void Open(const char* title, const char* message, const char* confirm, void (*on_confirm)(void*), void* context) {
        title_ = title;
        message_ = message;
        confirm_ = confirm;
        on_confirm_ = on_confirm;
        context_ = context;
        focus = 0;
        ui::Push(this);
    }
    void Draw() override {
        const Rect card = Card();
        ui::DrawTile(card, gfx::kGray800, ui::TileRadius(card, 14));
        gfx::Text(kFontTitle, card.x + 14, card.y + 8, title_, gfx::kWhite);
        Paragraph(card.x + 14, card.y + 32, card.w - 28, message_, gfx::kGray300, kFontSmall);
        ui::DrawButton(FocusRect(0), "Cancel", nullptr, 0, this);
        ui::DrawButton(FocusRect(1), confirm_, nullptr, 1, this);
    }
    int FocusCount() const override { return 2; }
    Rect FocusRect(int index) const override {
        const Rect card = Card();
        const int w = (card.w - 28 - ui::kGap) / 2;
        return {card.x + 14 + index * (w + ui::kGap), card.Bottom() - 42, w, 32};
    }
    int FocusRadius(int) const override { return 10; }
    void Activate(int index) override {
        ui::Pop();
        if (index == 1 && on_confirm_) on_confirm_(context_);
    }

private:
    static Rect Card() { return {ui::kMargin, 46, gfx::kWidth - 2 * ui::kMargin, gfx::kHeight - 46 - ui::kMargin}; }
    const char* title_ = "";
    const char* message_ = "";
    const char* confirm_ = "OK";
    void (*on_confirm_)(void*) = nullptr;
    void* context_ = nullptr;
};

ConfirmDialog dialog;

// =================================================================== about ==

class AboutPage : public ui::Page {
public:
    const char* Name() const override { return "About"; }
    bool CursorVisible() const override { return false; }
    void Draw() override {
        gfx::ImageRuns(0, 0, gfx::kWidth, gfx::kHeight, kSplashImage);
        char text[72];
        std::snprintf(text, sizeof(text), "Card %s  \x07  Firmware %s  \x07  Hardware Check", device_id,
                      esp_app_get_description()->version);
        gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 146, text, gfx::kGray500);
    }
    bool HandleKey(const hw::KeyEvent& event) override {
        if (!event.pressed && (event.key == hw::kKeyActA || event.key == hw::kKeyPwrA)) {
            ui::Pop();
            return true;
        }
        return false;
    }
};

AboutPage about_page;

// ================================================================= display ==

struct DisplayBench {
    bool measured = false;
    float full_fps = 0;       // render + flush, full screen
    float flush_ms = 0;       // flush only, full screen
    float render_ms = 0;
    float window_fps = 0;     // 96 x 64 window (cursor-sized)
    float window_ms = 0;
    float bus_mbps = 0;
};

DisplayBench display_bench;

class DisplayPage : public TestPage {
public:
    DisplayPage() : TestPage("Display", kDisplay) {
        SetActions({{"Colours", "colours", nullptr}, {"Corners", "corners", nullptr}, {"Measure", "measure", nullptr},
                    {"Pass", "pass", nullptr}, {"Fail", "fail", nullptr}});
    }
    bool CursorVisible() const override { return mode_ == Mode::kNone; }

    void Draw() override {
        if (mode_ == Mode::kColours) return DrawColours();
        if (mode_ == Mode::kCorners) return DrawCorners();
        TestPage::Draw();
    }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (mode_ == Mode::kNone || !event.pressed) return mode_ != Mode::kNone;
        const bool ok = event.key == hw::kKeyActA || event.key == hw::kKeyPwrA;
        const bool back = event.key == hw::kKeyActB || event.key == hw::kKeyPwrB;
        if (mode_ == Mode::kColours) {
            if (ok || event.key == hw::kKeyRight) ++step_;
            else if (event.key == hw::kKeyLeft) step_ = std::max(0, step_ - 1);
            if (back || step_ >= kSteps) {
                mode_ = Mode::kNone;
                ui::SetFocus(this, 3);
            }
        } else {
            if (event.key == hw::kKeyUp) radius_ = std::min(radius_ + 1, 48);
            else if (event.key == hw::kKeyDown) radius_ = std::max(radius_ - 1, 0);
            else if (ok) {
                ui::SetScreenCornerRadius(radius_);
                SaveCornerRadius(radius_);
                std::printf("HC display corner_radius=%d saved=1\n", radius_);
                mode_ = Mode::kNone;
                ui::Toast("Corner radius saved");
            } else if (back) {
                mode_ = Mode::kNone;
            }
        }
        return true;
    }

    void Activate(int index) override {
        switch (index) {
            case 0: mode_ = Mode::kColours; step_ = 0; break;
            case 1: mode_ = Mode::kCorners; radius_ = ui::ScreenCornerRadius(); break;
            case 2: Measure(); break;
            case 3: Verdict(Status::kPass, display_bench.measured ? "Confirmed; %.1f fps full frame" : "Confirmed by operator",
                            display_bench.full_fps); break;
            case 4: Verdict(Status::kFail, "Operator reported a display defect"); break;
        }
    }

    static void SaveCornerRadius(int radius) {
        nvs_handle_t handle;
        if (nvs_open("anetcard", NVS_READWRITE, &handle) == ESP_OK) {
            nvs_set_u8(handle, "corner_r", static_cast<uint8_t>(radius));
            nvs_commit(handle);
            nvs_close(handle);
        }
    }

protected:
    void Reset() override { mode_ = Mode::kNone; }
    void AutoStart() override {
        mode_ = Mode::kColours;
        step_ = 0;
    }

    void DrawBody() override {
        char value[24];
        char note[40];
        const Rect full{8, kBodyTop, 148, 92};
        ui::DrawTile(full, gfx::kGray900, 10);
        gfx::Text(kFontSmall, full.x + 10, full.y + 7, "Full frame, 320 x 172", gfx::kGray400);
        if (display_bench.measured) {
            std::snprintf(value, sizeof(value), "%.1f", display_bench.full_fps);
            const int w = gfx::Text(kFontBig, full.x + 9, full.y + 20, value, gfx::kWhite);
            gfx::Text(kFontUi, full.x + 13 + w, full.y + 36, "fps", gfx::kGray300);
            std::snprintf(note, sizeof(note), "Flush %.1f ms  \x07  draw %.1f ms", display_bench.flush_ms,
                          display_bench.render_ms);
            gfx::Text(kFontSmall, full.x + 10, full.y + 58, note, gfx::kGray300);
        } else {
            gfx::Text(kFontBig, full.x + 9, full.y + 20, "--", gfx::kGray600);
            gfx::Text(kFontSmall, full.x + 10, full.y + 58, "Select Measure", gfx::kGray500);
        }
        gfx::Text(kFontSmall, full.x + 10, full.y + 74, "PARLIO 2-lane, 40 MHz SCLK", gfx::kGray500);

        if (display_bench.measured) std::snprintf(value, sizeof(value), "%.0f fps", display_bench.window_fps);
        else std::snprintf(value, sizeof(value), "--");
        LabelValue({162, kBodyTop, 72, 43}, "Window", value);
        if (display_bench.measured) std::snprintf(value, sizeof(value), "%.1f Mb/s", display_bench.bus_mbps);
        else std::snprintf(value, sizeof(value), "--");
        LabelValue({162, kBodyTop + 49, 72, 43}, "Pixel rate", value);

        const Rect corner{240, kBodyTop, 72, 92};
        ui::DrawTile(corner, gfx::kGray900, 10);
        gfx::Text(kFontSmall, corner.x + 9, corner.y + 7, "Corner", gfx::kGray400);
        std::snprintf(value, sizeof(value), "%d", ui::ScreenCornerRadius());
        gfx::Text(kFontBig, corner.x + 8, corner.y + 20, value, gfx::kWhite);
        gfx::Text(kFontSmall, corner.x + 9, corner.y + 58, "px radius", gfx::kGray300);
        gfx::Text(kFontSmall, corner.x + 9, corner.y + 74, "Safe area", gfx::kGray500);
    }

private:
    enum class Mode { kNone, kColours, kCorners };
    static constexpr int kSteps = 7;

    void DrawColours() {
        const Color fields[] = {gfx::kPureRed, gfx::kPureGreen, gfx::kPureBlue, gfx::kWhite, gfx::kBlack};
        if (step_ < 5) {
            gfx::Fill(0, 0, gfx::kWidth, gfx::kHeight, fields[step_]);
            return;
        }
        if (step_ == 5) {
            for (int x = 0; x < gfx::kWidth; ++x) {
                const auto v = static_cast<uint8_t>(x * 255 / (gfx::kWidth - 1));
                gfx::Fill(x, 0, 1, gfx::kHeight / 2, gfx::Rgb(v, v, v));
                gfx::Fill(x, gfx::kHeight / 2, 1, gfx::kHeight / 2, gfx::Rgb(v, 0, 0));
            }
            return;
        }
        gfx::Fill(0, 0, gfx::kWidth, gfx::kHeight, gfx::kBlack);
        for (int y = 40; y < 132; y += 2) {
            for (int x = 60; x < 260; ++x) gfx::Pixel(x, y + (x & 1), gfx::kWhite);
        }
        gfx::Outline(0, 0, gfx::kWidth, gfx::kHeight, gfx::kWhite);
        gfx::Outline(2, 2, gfx::kWidth - 4, gfx::kHeight - 4, gfx::kRed500);
    }

    // Corner gauge: red marks the area outside a rounded rectangle of the
    // chosen radius, white its edge. Adjust until the red just disappears.
    void DrawCorners() {
        gfx::Fill(0, 0, gfx::kWidth, gfx::kHeight, gfx::kBlack);
        const int r = radius_;
        for (int corner = 0; corner < 4; ++corner) {
            for (int dy = 0; dy < r; ++dy) {
                for (int dx = 0; dx < r; ++dx) {
                    const float ex = r - (dx + 0.5f);
                    const float ey = r - (dy + 0.5f);
                    const float d = std::sqrt(ex * ex + ey * ey);
                    Color c;
                    if (d > r + 0.5f) c = gfx::kRed500;
                    else if (d > r - 1.0f) c = gfx::kWhite;
                    else continue;
                    const int x = corner & 1 ? gfx::kWidth - 1 - dx : dx;
                    const int y = corner & 2 ? gfx::kHeight - 1 - dy : dy;
                    gfx::Pixel(x, y, c);
                }
            }
        }
        gfx::Fill(r, 0, gfx::kWidth - 2 * r, 1, gfx::kWhite);
        gfx::Fill(r, gfx::kHeight - 1, gfx::kWidth - 2 * r, 1, gfx::kWhite);
        gfx::Fill(0, r, 1, gfx::kHeight - 2 * r, gfx::kWhite);
        gfx::Fill(gfx::kWidth - 1, r, 1, gfx::kHeight - 2 * r, gfx::kWhite);
        char text[32];
        std::snprintf(text, sizeof(text), "Corner radius %d px", r);
        gfx::TextCentered(kFontTitle, gfx::kWidth / 2, 56, text, gfx::kWhite);
        gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 84, "Raise the radius until no red remains visible.",
                          gfx::kGray300);
        gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 102, "\x01 \x02  Adjust     Start  Save     Select  Cancel",
                          gfx::kGray400);
    }

    static void DrawBenchFrame(int i) {
        gfx::ResetView();
        gfx::Clear(gfx::kCarbon);
        for (int k = 0; k < 6; ++k) {
            const Rect r{8 + (k % 3) * 104, 8 + (k / 3) * 80, 98, 74};
            ui::DrawTile(r, gfx::kGray900, ui::TileRadius(r));
        }
        const int x = 8 + (i * 9) % 250;
        gfx::RoundFill(x, 60, 52, 52, 14, gfx::kRed500);
        char text[24];
        std::snprintf(text, sizeof(text), "Frame %d", i + 1);
        gfx::TextCentered(kFontTitle, gfx::kWidth / 2, 20, text, gfx::kWhite);
    }

    void Measure() {
        constexpr int kFrames = 40;
        constexpr int kWindows = 60;
        int64_t render_us = 0;
        int64_t flush_us = 0;
        const int64_t start = esp_timer_get_time();
        for (int i = 0; i < kFrames; ++i) {
            const int64_t t0 = esp_timer_get_time();
            DrawBenchFrame(i);
            const int64_t t1 = esp_timer_get_time();
            gfx::Flush();
            render_us += t1 - t0;
            flush_us += esp_timer_get_time() - t1;
        }
        const int64_t total = esp_timer_get_time() - start;
        const int64_t w0 = esp_timer_get_time();
        for (int i = 0; i < kWindows; ++i) gfx::FlushRect({112, 54, 96, 64});
        const int64_t window_us = esp_timer_get_time() - w0;
        DisplayBench& b = display_bench;
        b.measured = true;
        b.full_fps = kFrames * 1e6f / total;
        b.flush_ms = flush_us / 1000.0f / kFrames;
        b.render_ms = render_us / 1000.0f / kFrames;
        b.window_ms = window_us / 1000.0f / kWindows;
        b.window_fps = 1000.0f / b.window_ms;
        b.bus_mbps = gfx::kWidth * gfx::kHeight * 16.0f / (b.flush_ms * 1000.0f);
        std::printf("HC display full_fps=%.1f flush_ms=%.2f render_ms=%.2f window_96x64_fps=%.1f window_ms=%.2f "
                    "pixel_mbps=%.2f ideal_line_ms=22.02\n",
                    b.full_fps, b.flush_ms, b.render_ms, b.window_fps, b.window_ms, b.bus_mbps);
        ui::RequestFullRedraw();
        char toast[40];
        std::snprintf(toast, sizeof(toast), "%.1f fps full frame", b.full_fps);
        ui::Toast(toast);
    }

    Mode mode_ = Mode::kNone;
    int step_ = 0;
    int radius_ = 20;
};

// ================================================================= buttons ==

class ButtonsPage : public TestPage {
public:
    ButtonsPage() : TestPage("Buttons", kButtons) {}
    int FocusCount() const override { return 0; }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (event.injected) {
            if (event.pressed && (event.key == hw::kKeyActB || event.key == hw::kKeyLeft)) ui::Pop();
            return true;
        }
        if (event.pressed) {
            seen_ |= event.key;
            std::printf("HC key=%s state=down ladder_mv=%d\n", hw::KeyName(event.key), hw::InputDpadMillivolts());
            if (event.key == hw::kKeyActB) hold_start_ = esp_timer_get_time();
        } else if (event.key == hw::kKeyActB) {
            hold_start_ = 0;
        }
        return true;
    }

    bool Update(float) override {
        const uint32_t down = hw::InputKeysDown();
        bool changed = down != last_down_;
        last_down_ = down;
        const int64_t now = esp_timer_get_time();
        if (!finished_ && seen_ == hw::kKeyAll) {
            finished_ = true;
            finish_at_ = now + 700000;
            SetResult(kButtons, Status::kPass, "All 8 keys registered");
            ui::Toast("All eight keys registered");
        }
        if (finished_ && now > finish_at_ && finish_at_) {
            finish_at_ = 0;
            ui::Pop();
        }
        if (hold_start_ && !finished_) {
            changed = true;
            if (now - hold_start_ > 2000000) {
                hold_start_ = 0;
                finished_ = true;
                char missing[56] = "Missing:";
                for (int bit = 0; bit < 8; ++bit) {
                    if (!(seen_ & (1u << bit))) {
                        std::strncat(missing, " ", sizeof(missing) - std::strlen(missing) - 1);
                        std::strncat(missing, hw::KeyName(1u << bit), sizeof(missing) - std::strlen(missing) - 1);
                    }
                }
                SetResult(kButtons, seen_ == hw::kKeyAll ? Status::kPass : Status::kFail, "%s", missing);
                ui::Pop();
            }
        }
        return changed;
    }

protected:
    void Reset() override {
        seen_ = 0;
        hold_start_ = 0;
        finished_ = false;
        finish_at_ = 0;
        hw::InputFlush();
    }

    void DrawBody() override {
        struct KeyBox { uint32_t key; Rect r; const char* label; };
        const KeyBox boxes[] = {
            {hw::kKeyUp, {58, 34, 40, 28}, "\x01"},     {hw::kKeyLeft, {14, 66, 40, 28}, "\x03"},
            {hw::kKeyRight, {102, 66, 40, 28}, "\x04"}, {hw::kKeyDown, {58, 98, 40, 28}, "\x02"},
            // As on the board: Start and Select between the D-pad and A/B.
            {hw::kKeyActA, {154, 40, 56, 26}, "Start"},  {hw::kKeyActB, {154, 94, 56, 26}, "Select"},
            // A sits low and B high on this board.
            {hw::kKeyPwrA, {222, 76, 40, 40}, "A"},      {hw::kKeyPwrB, {266, 48, 40, 40}, "B"},
        };
        const uint32_t down = hw::InputKeysDown();
        for (const KeyBox& box : boxes) {
            const bool is_down = down & box.key;
            const bool was_seen = seen_ & box.key;
            const Color fill = is_down ? gfx::kWhite : (was_seen ? gfx::kGray700 : gfx::kGray900);
            const Color text = is_down ? gfx::kCarbon : (was_seen ? gfx::kWhite : gfx::kGray400);
            gfx::RoundFill(box.r.x, box.r.y, box.r.w, box.r.h, box.r.w == box.r.h ? box.r.w / 2 : 9, fill);
            const anet_font_t& font = gfx::TextWidth(kFontUi, box.label) > box.r.w - 8 ? kFontSmall : kFontUi;
            gfx::TextCentered(font, box.r.x + box.r.w / 2, box.r.y + (box.r.h - font.height) / 2, box.label, text);
        }
        char info[48];
        std::snprintf(info, sizeof(info), "%d of 8 keys", __builtin_popcount(seen_));
        gfx::TextRight(kFontSmall, gfx::kWidth - 40, 8, info, gfx::kGray400);
        if (hold_start_ && !finished_) {
            const int64_t held = esp_timer_get_time() - hold_start_;
            const int w = static_cast<int>(std::min<int64_t>(held, 2000000) * 200 / 2000000);
            gfx::RoundFill(60, 148, 200, 4, 2, gfx::kGray800);
            gfx::RoundFill(60, 148, std::max(4, w), 4, 2, gfx::kRed500);
        } else {
            gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 142, "Press every key once. Hold Select for 2 s to finish.",
                              gfx::kGray400);
        }
    }

private:
    uint32_t seen_ = 0;
    uint32_t last_down_ = 0;
    int64_t hold_start_ = 0;
    bool finished_ = false;
    int64_t finish_at_ = 0;
};

// =============================================================== vibration ==

class VibrationPage : public TestPage {
public:
    VibrationPage() : TestPage("Vibration", kVibration) {
        SetActions({{"Pulse", "pulse", kIconVibration}, {"Pass", "pass", nullptr}, {"Fail", "fail", nullptr}});
    }
    void Activate(int index) override {
        if (index == 0) Start(PulseJob, 0);
        else if (index == 1) Verdict(Status::kPass, "Three pulses felt");
        else Verdict(Status::kFail, "No vibration felt");
    }
    bool Update(float) override { return Busy(); }

protected:
    void AutoStart() override { Start(PulseJob, 0); ui::SetFocus(this, 1); }
    void DrawBody() override {
        const Rect r{8, kBodyTop, 304, 92};
        ui::DrawTile(r, gfx::kGray900, 10);
        gfx::Text(kFontUi, r.x + 12, r.y + 10, "The motor pulses three times.", gfx::kWhite);
        gfx::Text(kFontSmall, r.x + 12, r.y + 30, "Hold the card in your hand. 110 ms per pulse.", gfx::kGray400);
        const int pulse = pulse_;
        for (int i = 0; i < 3; ++i) {
            const bool active = Busy() && i == pulse;
            const int cx = r.x + 112 + i * 40;
            gfx::Disc(cx, r.y + 66, active ? 9 : 6, active ? gfx::kWhite : (i < pulse ? gfx::kGray400 : gfx::kGray700));
        }
    }

private:
    static esp_err_t PulseJob(void* context) {
        auto* page = static_cast<VibrationPage*>(context);
        esp_err_t result = ESP_OK;
        for (int i = 0; i < 3 && result == ESP_OK; ++i) {
            page->pulse_ = i;
            result = hw::MotorPulse(110);
            vTaskDelay(pdMS_TO_TICKS(330));
        }
        page->pulse_ = 3;
        if (result != ESP_OK) SetResult(kVibration, Status::kFail, "Motor control error: %s", esp_err_to_name(result));
        return result;
    }
    volatile int pulse_ = 3;
};

// ================================================================== lights ==

class LightsPage : public TestPage {
public:
    LightsPage() : TestPage("Lights", kLights) {
        SetActions({{"Pass", "pass", nullptr}, {"Fail", "fail", nullptr}});
    }
    void Enter() override {
        TestPage::Enter();
        started_ = esp_timer_get_time();
        step_ = -1;
    }
    void Leave() override { hw::LedsOff(); }
    void Activate(int index) override {
        hw::LedsOff();
        if (index == 0) Verdict(Status::kPass, "Status LED and 5-LED chain confirmed");
        else Verdict(Status::kFail, "Operator reported an LED fault");
    }
    bool Update(float) override {
        const int step = static_cast<int>((esp_timer_get_time() - started_) / 250000);
        if (step == step_) return false;
        step_ = step;
        const uint8_t l = hw::kLedChannelLimit;
        const uint8_t status[4][3] = {{l, 0, 0}, {0, l, 0}, {0, 0, l}, {l, l, l}};
        const int s = (step / 4) % 4;
        std::memcpy(status_, status[s], 3);
        hw::LedStatus(status_[0], status_[1], status_[2]);
        const int phase = step % 16;
        std::memset(chain_, 0, sizeof(chain_));
        for (int i = 0; i < 5; ++i) {
            if (phase < 5) { if (i == phase) chain_[3 * i] = l; }
            else if (phase < 10) chain_[3 * i + 1] = l;
            else chain_[3 * i + 2] = l;
        }
        if (hw::LedArray(chain_) != ESP_OK && !error_) {
            error_ = true;
            SetResult(kLights, Status::kFail, "RMT transmit error");
        }
        return true;
    }

protected:
    void DrawBody() override {
        const Rect r{8, kBodyTop, 304, 92};
        ui::DrawTile(r, gfx::kGray900, 10);
        gfx::Text(kFontSmall, r.x + 12, r.y + 8, "Status LED", gfx::kGray400);
        gfx::Text(kFontSmall, r.x + 104, r.y + 8, "LED chain", gfx::kGray400);
        gfx::Disc(r.x + 40, r.y + 44, 12, Scale(status_));
        for (int i = 0; i < 5; ++i) gfx::Disc(r.x + 120 + i * 36, r.y + 44, 12, Scale(chain_ + 3 * i));
        gfx::Text(kFontSmall, r.x + 12, r.y + 70, "Does every LED show every colour shown here?", gfx::kGray300);
    }

private:
    static Color Scale(const uint8_t* rgb) {
        if (!rgb[0] && !rgb[1] && !rgb[2]) return gfx::kGray800;
        return gfx::Rgb(rgb[0] ? 255 : 0, rgb[1] ? 255 : 0, rgb[2] ? 255 : 0);
    }
    int64_t started_ = 0;
    int step_ = -1;
    bool error_ = false;
    uint8_t status_[3] = {};
    uint8_t chain_[15] = {};
};

// ================================================================= speaker ==

class SpeakerPage : public TestPage {
public:
    SpeakerPage() : TestPage("Speaker", kSpeaker) {
        SetActions({{"Play", "play", kIconSpeaker}, {"Pass", "pass", nullptr}, {"Fail", "fail", nullptr}});
    }
    void Activate(int index) override {
        if (index == 0) {
            if (!audio_ok) ui::Toast("Audio codec did not start", true);
            else Start(PlayJob, 0);
        } else if (index == 1) {
            Verdict(Status::kPass, "Three tones heard");
        } else {
            Verdict(Status::kFail, "Tones not heard or distorted");
        }
    }
    bool Update(float) override { return Busy(); }

protected:
    void AutoStart() override {
        if (audio_ok) Start(PlayJob, 0);
        ui::SetFocus(this, 1);
    }
    void DrawBody() override {
        const Rect r{8, kBodyTop, 304, 92};
        ui::DrawTile(r, gfx::kGray900, 10);
        gfx::Text(kFontUi, r.x + 12, r.y + 10, audio_ok ? "Three rising tones: C5, E5, G5." : "Audio codec did not start.",
                  audio_ok ? gfx::kWhite : gfx::kRed400);
        const int note = note_;
        for (int i = 0; i < 3; ++i) {
            const int h = 14 + i * 10;
            const bool active = Busy() && i == note;
            gfx::RoundFill(r.x + 120 + i * 24, r.y + 80 - h, 14, h, 4,
                           active ? gfx::kWhite : (i < note ? gfx::kGray400 : gfx::kGray700));
        }
    }

private:
    static esp_err_t PlayJob(void* context) {
        auto* page = static_cast<SpeakerPage*>(context);
        const float notes[] = {523.25f, 659.25f, 783.99f};
        esp_err_t result = ESP_OK;
        for (int i = 0; i < 3 && result == ESP_OK; ++i) {
            page->note_ = i;
            result = hw::AudioPlayTone(notes[i], 280, 0.35f);
        }
        page->note_ = 3;
        if (result != ESP_OK) SetResult(kSpeaker, Status::kFail, "Playback error: %s", esp_err_to_name(result));
        return result;
    }
    volatile int note_ = 3;
};

// ============================================================= microphones ==

class MicrophonePage : public TestPage {
public:
    MicrophonePage() : TestPage("Microphones", kMicrophones) {
        SetActions({{"Record", "record", kIconMicrophone}, {"Pass", "pass", nullptr}, {"Fail", "fail", nullptr}});
    }
    void Activate(int index) override {
        if (index == 0) {
            if (!audio_ok) ui::Toast("Audio codec did not start", true);
            else Start(RecordJob, 0);
        } else if (index == 1) {
            if (!recorded_) {
                Verdict(Status::kWarn, "Confirmed without a recording");
            } else if (left_peak_ < -55.0f || right_peak_ < -55.0f) {
                Verdict(Status::kWarn, "Voice heard; %s input silent (%.0f dBFS)", left_peak_ < -55.0f ? "left" : "right",
                        std::min(left_peak_, right_peak_));
            } else {
                Verdict(Status::kPass, "Both inputs live: L %.0f, R %.0f dBFS", left_peak_, right_peak_);
            }
        } else {
            Verdict(Status::kFail, "Voice not heard: L %.0f, R %.0f dBFS", left_peak_, right_peak_);
        }
    }
    bool Update(float) override { return Busy(); }

protected:
    void Reset() override {
        recorded_ = false;
        left_ = -96.0f;
        right_ = -96.0f;
    }
    void AutoStart() override {
        if (audio_ok) Start(RecordJob, 0);
        ui::SetFocus(this, 1);
    }
    void DrawBody() override {
        const Rect r{8, kBodyTop, 304, 92};
        ui::DrawTile(r, gfx::kGray900, 10);
        const char* line = !audio_ok ? "Audio codec did not start."
                           : phase_ == 1 ? "Speak now. Recording 2 seconds."
                           : phase_ == 2 ? "Playing the recording back."
                                         : "Records 2 seconds, then plays it back.";
        gfx::Text(kFontUi, r.x + 12, r.y + 8, line, audio_ok ? gfx::kWhite : gfx::kRed400);
        Meter(r.x + 12, r.y + 36, "L", phase_ == 1 ? left_ : left_peak_);
        Meter(r.x + 12, r.y + 56, "R", phase_ == 1 ? right_ : right_peak_);
        if (recorded_) {
            char text[48];
            std::snprintf(text, sizeof(text), "Peaks  L %.0f dBFS   R %.0f dBFS", left_peak_, right_peak_);
            gfx::Text(kFontSmall, r.x + 12, r.y + 74, text, gfx::kGray400);
        }
    }

private:
    static void Meter(int x, int y, const char* label, float dbfs) {
        gfx::Text(kFontSmall, x, y, label, gfx::kGray400);
        const int w = 260;
        gfx::RoundFill(x + 16, y + 3, w, 8, 4, gfx::kGray800);
        const float clamped = std::clamp(dbfs, -60.0f, 0.0f);
        const int fill = static_cast<int>((clamped + 60.0f) / 60.0f * w);
        if (fill > 3) gfx::RoundFill(x + 16, y + 3, fill, 8, 4, clamped > -6.0f ? gfx::kRed500 : gfx::kGray300);
    }
    static void OnLevel(float left, float right, void* context) {
        auto* page = static_cast<MicrophonePage*>(context);
        page->left_ = left;
        page->right_ = right;
    }
    static esp_err_t RecordJob(void* context) {
        auto* page = static_cast<MicrophonePage*>(context);
        size_t count = hw::kAudioSampleRate * 2;
        auto* samples = static_cast<int16_t*>(heap_caps_malloc(count * sizeof(int16_t), MALLOC_CAP_INTERNAL));
        if (!samples) {
            count = hw::kAudioSampleRate;
            samples = static_cast<int16_t*>(heap_caps_malloc(count * sizeof(int16_t), MALLOC_CAP_INTERNAL));
        }
        if (!samples) return ESP_ERR_NO_MEM;
        page->phase_ = 1;
        float left = -96.0f;
        float right = -96.0f;
        esp_err_t result = hw::AudioRecord(samples, count, OnLevel, page, &left, &right);
        if (result == ESP_OK) {
            page->left_peak_ = left;
            page->right_peak_ = right;
            page->recorded_ = true;
            int peak = 1;
            for (size_t i = 0; i < count; ++i) peak = std::max(peak, std::abs(static_cast<int>(samples[i])));
            int shift = 0;
            while (shift < 4 && (peak << (shift + 1)) < 24000) ++shift;
            page->phase_ = 2;
            hw::AudioPlayMono(samples, count, shift);
            std::printf("HC mic left_peak_dbfs=%.1f right_peak_dbfs=%.1f playback_gain_shift=%d\n", left, right, shift);
        } else {
            SetResult(kMicrophones, Status::kFail, "Capture error: %s", esp_err_to_name(result));
        }
        heap_caps_free(samples);
        page->phase_ = 0;
        return result;
    }
    volatile int phase_ = 0;
    volatile float left_ = -96.0f;
    volatile float right_ = -96.0f;
    float left_peak_ = -96.0f;
    float right_peak_ = -96.0f;
    bool recorded_ = false;
};

// ================================================================== motion ==

// Orientation and gyro bias of the QMI8658A relative to the screen. Two still
// poses define the device frame (+X right edge, +Y top edge, +Z out of the
// screen): lying flat screen up gives +Z, held upright facing the operator
// gives +Y, and X = Y x Z. The result snaps to a signed axis permutation.
constexpr char kImuCalKey[] = "imu_cal";

void LoadImuCalibration() {
    nvs_handle_t handle;
    if (nvs_open("anetcard", NVS_READONLY, &handle) != ESP_OK) return;
    hw::ImuCalibration cal{};
    size_t size = sizeof(cal);
    if (nvs_get_blob(handle, kImuCalKey, &cal, &size) == ESP_OK && size == sizeof(cal) && cal.valid) {
        hw::ImuSetCalibration(cal);
    }
    nvs_close(handle);
}

void SaveImuCalibration(const hw::ImuCalibration& cal) {
    nvs_handle_t handle;
    if (nvs_open("anetcard", NVS_READWRITE, &handle) != ESP_OK) return;
    nvs_set_blob(handle, kImuCalKey, &cal, sizeof(cal));
    nvs_commit(handle);
    nvs_close(handle);
}

void PrintImuCalibration(const char* label) {
    const hw::ImuCalibration c = hw::ImuGetCalibration();
    std::printf("HC imu_cal %s valid=%d map=%d,%d,%d gyro_bias=%.2f,%.2f,%.2f accel_scale=%.4f\n", label, c.valid,
                c.map[0], c.map[1], c.map[2], c.gyro_bias[0], c.gyro_bias[1], c.gyro_bias[2], c.accel_scale);
}

class MotionPage : public TestPage {
public:
    MotionPage() : TestPage("Motion", kMotion) {
        SetActions({{"Calibrate", "calibrate", nullptr}, {"Pass", "pass", nullptr}, {"Fail", "fail", nullptr}}, 1);
    }
    bool CanGoBack() const override { return phase_ == Phase::kIdle; }
    void Activate(int index) override {
        if (index == 0) {
            if (!imu_ok) {
                ui::Toast("Motion sensor not detected", true);
                return;
            }
            phase_ = Phase::kFlat;
            window_ = 0;
            return;
        }
        if (index == 2) {
            Verdict(Status::kFail, "Operator reported wrong motion readings");
        } else if (gravity_ok_ && max_rate_ > 90.0f) {
            Verdict(Status::kPass, "Gravity %.2f g, rotation %.0f dps%s", gravity_, max_rate_,
                    hw::ImuGetCalibration().valid ? "" : ", uncalibrated");
        } else {
            Verdict(Status::kWarn, "Confirmed without full motion (|a| %.2f g, %.0f dps)", gravity_, max_rate_);
        }
    }
    bool HandleKey(const hw::KeyEvent& event) override {
        // Back cancels a calibration in progress.
        const bool back = event.key == hw::kKeyActB || event.key == hw::kKeyPwrB;
        if (phase_ != Phase::kIdle && back && !event.pressed) {
            phase_ = Phase::kIdle;
            ui::Toast("Calibration cancelled");
            return true;
        }
        return phase_ != Phase::kIdle;
    }
    bool CursorVisible() const override { return phase_ == Phase::kIdle; }
    bool Update(float) override {
        if (!imu_ok) return false;
        const int64_t now = esp_timer_get_time();
        if (now - last_read_ < 20000) return false;
        last_read_ = now;
        hw::ImuSample s{};
        hw::ImuSample raw{};
        if (hw::ImuReadRaw(&raw) != ESP_OK) {
            ++errors_;
            return true;
        }
        hw::ImuCorrect(raw, &s);
        if (phase_ != Phase::kIdle) Calibrate(raw);
        sample_ = s;
        gravity_ = std::sqrt(s.ax * s.ax + s.ay * s.ay + s.az * s.az);
        const float rate = std::sqrt(s.gx * s.gx + s.gy * s.gy + s.gz * s.gz);
        if (std::isfinite(rate)) max_rate_ = std::max(max_rate_, rate);
        gravity_ok_ = gravity_ok_ || (gravity_ > 0.85f && gravity_ < 1.15f);
        // Spirit level: the bubble rises toward the higher edge (+X right, +Y up).
        const float k = 0.35f;
        bubble_x_ += k * (std::clamp(s.ax, -1.0f, 1.0f) - bubble_x_);
        bubble_y_ += k * (std::clamp(s.ay, -1.0f, 1.0f) - bubble_y_);
        return true;
    }

protected:
    void Reset() override {
        max_rate_ = 0.0f;
        gravity_ok_ = false;
        errors_ = 0;
        phase_ = Phase::kIdle;
    }
    void DrawBody() override {
        const Rect level{8, kBodyTop, 92, 92};
        ui::DrawTile(level, gfx::kGray900, 10);
        const int cx = level.x + 46;
        const int cy = level.y + 46;
        gfx::Disc(cx, cy, 36, gfx::kGray800);
        gfx::Disc(cx, cy, 12, gfx::kGray900);
        if (imu_ok) {
            const int bx = cx + static_cast<int>(bubble_x_ * 28);
            const int by = cy - static_cast<int>(bubble_y_ * 28);
            gfx::Disc(bx, by, 7, gfx::kRed500);
        }
        const Rect values{106, kBodyTop, 206, 92};
        ui::DrawTile(values, gfx::kGray900, 10);
        if (!imu_ok) {
            gfx::Text(kFontUi, values.x + 10, values.y + 10, "QMI8658A not detected.", gfx::kRed400);
            FitText(kFontSmall, values.x + 10, values.y + 30, checks[kMotion].detail, gfx::kGray400, values.w - 20);
            return;
        }
        if (phase_ != Phase::kIdle) {
            const bool flat = phase_ == Phase::kFlat;
            gfx::Text(kFontUi, values.x + 10, values.y + 6, flat ? "Step 1 of 2" : "Step 2 of 2", gfx::kWhite);
            Paragraph(values.x + 10, values.y + 26, values.w - 20,
                      flat ? "Place the card flat on a table, screen up, and keep it still."
                           : "Hold the card upright, screen facing you, and keep it still.",
                      gfx::kGray300, kFontSmall);
            const int filled = std::min(kWindow, window_) * (values.w - 20) / kWindow;
            gfx::RoundFill(values.x + 10, values.Bottom() - 14, values.w - 20, 6, 3, gfx::kGray800);
            if (filled > 6) gfx::RoundFill(values.x + 10, values.Bottom() - 14, filled, 6, 3, gfx::kRed500);
            return;
        }
        char text[48];
        std::snprintf(text, sizeof(text), "a %+.2f %+.2f %+.2f", sample_.ax, sample_.ay, sample_.az);
        gfx::Text(kFontMono, values.x + 10, values.y + 6, text, gfx::kWhite);
        std::snprintf(text, sizeof(text), "w %+4.0f %+4.0f %+4.0f", sample_.gx, sample_.gy, sample_.gz);
        gfx::Text(kFontMono, values.x + 10, values.y + 24, text, gfx::kWhite);
        std::snprintf(text, sizeof(text), "|a| %.2f g  \x07  peak %.0f dps  \x07  %s", gravity_, max_rate_,
                      hw::ImuGetCalibration().valid ? "calibrated" : "not calibrated");
        FitText(kFontSmall, values.x + 10, values.y + 44, text,
                hw::ImuGetCalibration().valid ? gfx::kGray400 : gfx::kRed400, values.w - 20);
        Indicator(values.x + 10, values.y + 64, "Gravity", gravity_ok_);
        Indicator(values.x + 100, values.y + 64, "Rotation", max_rate_ > 90.0f);
    }

private:
    enum class Phase { kIdle, kFlat, kUpright };
    static constexpr int kWindow = 60;  // 1.2 s of still samples at 50 Hz

    // Accumulates a still window of raw samples; restarts on movement.
    void Calibrate(const hw::ImuSample& raw) {
        const float a[3] = {raw.ax, raw.ay, raw.az};
        const float g[3] = {raw.gx, raw.gy, raw.gz};
        const float norm = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        bool still = norm > 0.85f && norm < 1.15f;
        if (window_ > 0) {
            for (int i = 0; i < 3; ++i) {
                still = still && std::fabs(a[i] - sum_a_[i] / window_) < 0.04f &&
                        std::fabs(g[i] - sum_g_[i] / window_) < 4.0f;
            }
        }
        if (!still) {
            window_ = 0;
        }
        if (window_ == 0) {
            for (int i = 0; i < 3; ++i) sum_a_[i] = sum_g_[i] = 0.0f;
            sum_norm_ = 0.0f;
        }
        for (int i = 0; i < 3; ++i) {
            sum_a_[i] += a[i];
            sum_g_[i] += g[i];
        }
        sum_norm_ += norm;
        if (++window_ < kWindow) return;

        // A still window is complete: find the axis that carries gravity.
        float mean[3];
        for (int i = 0; i < 3; ++i) mean[i] = sum_a_[i] / window_;
        int axis = 0;
        for (int i = 1; i < 3; ++i) {
            if (std::fabs(mean[i]) > std::fabs(mean[axis])) axis = i;
        }
        if (std::fabs(mean[axis]) < 0.8f) {  // not close enough to the requested pose
            window_ = 0;
            return;
        }
        const int sign = mean[axis] > 0 ? 1 : -1;
        if (phase_ == Phase::kFlat) {
            z_axis_ = axis;
            z_sign_ = sign;
            for (int i = 0; i < 3; ++i) bias_[i] = sum_g_[i] / window_;
            norm_flat_ = sum_norm_ / window_;
            phase_ = Phase::kUpright;
            window_ = 0;
            hw::MotorPulse(40);
            return;
        }
        if (axis == z_axis_) {  // still lying flat
            window_ = 0;
            return;
        }
        // X = Y x Z for signed unit axes.
        const int y_axis = axis;
        const int y_sign = sign;
        const int x_axis = 3 - y_axis - z_axis_;
        const bool cyclic = (y_axis + 1) % 3 == z_axis_;
        const int x_sign = y_sign * z_sign_ * (cyclic ? 1 : -1);
        hw::ImuCalibration cal{};
        cal.map[0] = static_cast<int8_t>(x_sign * (x_axis + 1));
        cal.map[1] = static_cast<int8_t>(y_sign * (y_axis + 1));
        cal.map[2] = static_cast<int8_t>(z_sign_ * (z_axis_ + 1));
        for (int i = 0; i < 3; ++i) cal.gyro_bias[i] = bias_[i];
        cal.accel_scale = 2.0f / (norm_flat_ + sum_norm_ / window_);
        cal.valid = true;
        hw::ImuSetCalibration(cal);
        SaveImuCalibration(cal);
        PrintImuCalibration("saved");
        phase_ = Phase::kIdle;
        window_ = 0;
        hw::MotorPulse(40);
        ui::Toast("Motion sensor calibrated");
    }

    static void Indicator(int x, int y, const char* label, bool ok) {
        gfx::Text(kFontSmall, x + 14, y, label, ok ? gfx::kWhite : gfx::kGray500);
        if (ok) gfx::Text(kFontSmall, x, y, "\x05", gfx::kGray300);
        else gfx::Disc(x + 4, y + 7, 3, gfx::kGray700);
    }
    hw::ImuSample sample_{};
    int64_t last_read_ = 0;
    float gravity_ = 0.0f;
    float max_rate_ = 0.0f;
    bool gravity_ok_ = false;
    int errors_ = 0;
    float bubble_x_ = 0.0f;
    float bubble_y_ = 0.0f;
    Phase phase_ = Phase::kIdle;
    int window_ = 0;
    float sum_a_[3] = {};
    float sum_g_[3] = {};
    float sum_norm_ = 0.0f;
    float norm_flat_ = 1.0f;
    float bias_[3] = {};
    int z_axis_ = 2;
    int z_sign_ = 1;
};

// ================================================================= battery ==

void EvaluateBattery() {
    int adc_mv = 0;
    int battery_mv = 0;
    if (hw::BatteryRead(&adc_mv, &battery_mv) != ESP_OK) {
        SetResult(kBattery, Status::kFail, "ADC read error");
        return;
    }
    const int percent = hw::BatteryPercentEstimate(battery_mv);
    if (battery_mv < 2500) SetResult(kBattery, Status::kFail, "%.2f V: no cell detected", battery_mv / 1000.0f);
    else if (battery_mv < 3450 || battery_mv > 4350)
        SetResult(kBattery, Status::kWarn, "%.2f V (about %d%%), outside normal range", battery_mv / 1000.0f, percent);
    else SetResult(kBattery, Status::kPass, "%.2f V, about %d%%", battery_mv / 1000.0f, percent);
}

class BatteryPage : public TestPage {
public:
    BatteryPage() : TestPage("Battery", kBattery) { SetActions({{"Record result", "record", kIconBattery}}); }
    void Activate(int) override {
        EvaluateBattery();
        ui::Toast("Battery reading recorded");
    }
    bool Update(float) override {
        const int64_t now = esp_timer_get_time();
        if (now - last_ < 500000) return false;
        last_ = now;
        ok_ = hw::BatteryRead(&adc_mv_, &battery_mv_) == ESP_OK;
        return true;
    }

protected:
    void DrawBody() override {
        const Rect r{8, kBodyTop, 304, 92};
        ui::DrawTile(r, gfx::kGray900, 10);
        if (!ok_) {
            gfx::Text(kFontUi, r.x + 12, r.y + 10, "Battery ADC unavailable.", gfx::kRed400);
            return;
        }
        char text[48];
        std::snprintf(text, sizeof(text), "%.2f V", battery_mv_ / 1000.0f);
        gfx::Text(kFontBig, r.x + 12, r.y + 4, text, gfx::kWhite);
        const int percent = hw::BatteryPercentEstimate(battery_mv_);
        std::snprintf(text, sizeof(text), "About %d%%", percent);
        gfx::TextRight(kFontUi, r.Right() - 14, r.y + 18, text, gfx::kGray300);
        gfx::RoundFill(r.x + 12, r.y + 46, 280, 10, 5, gfx::kGray800);
        gfx::RoundFill(r.x + 12, r.y + 46, std::max(10, 280 * percent / 100), 10, 5,
                       percent < 15 ? gfx::kRed500 : gfx::kGray300);
        std::snprintf(text, sizeof(text), "ADC pin %d mV, divider 2/3. Charge state is not observable.", adc_mv_);
        FitText(kFontSmall, r.x + 12, r.y + 66, text, gfx::kGray400, r.w - 24);
    }

private:
    int64_t last_ = 0;
    bool ok_ = false;
    int adc_mv_ = 0;
    int battery_mv_ = 0;
};

// ================================================================= storage ==

hw::StorageReport storage_report{};

void EvaluateStorage() {
    hw::StorageReport report{};
    const esp_err_t result = hw::StorageCheck(&report);
    storage_report = report;
    if (result == ESP_OK) {
        SetResult(kStorage, Status::kPass, "%.1f GB, write %" PRIu32 " KB/s, read %" PRIu32 " KB/s",
                  report.capacity_bytes / 1e9, report.write_kbps, report.read_kbps);
    } else if (result == ESP_ERR_INVALID_CRC) {
        SetResult(kStorage, Status::kFail, "Read-back mismatch");
    } else {
        SetResult(kStorage, Status::kFail, "No card or mount failed (%s)", esp_err_to_name(result));
    }
}

class StoragePage : public TestPage {
public:
    StoragePage() : TestPage("TF card", kStorage) { SetActions({{"Run test", "test", kIconStorage}}); }
    void Activate(int) override { Start(Job, 0); }

protected:
    void DrawBody() override {
        const hw::StorageReport& s = storage_report;
        char value[32];
        if (s.capacity_bytes) std::snprintf(value, sizeof(value), "%.1f GB", s.capacity_bytes / 1e9);
        else std::snprintf(value, sizeof(value), "--");
        LabelValue({8, kBodyTop, 98, 43}, "Capacity", value);
        if (s.capacity_bytes) std::snprintf(value, sizeof(value), "%.1f GB", s.free_bytes / 1e9);
        LabelValue({112, kBodyTop, 98, 43}, "Free", value);
        LabelValue({216, kBodyTop, 96, 43}, "Card", s.name[0] ? s.name : "--");
        if (s.write_kbps) std::snprintf(value, sizeof(value), "%" PRIu32 " KB/s", s.write_kbps);
        else std::snprintf(value, sizeof(value), "--");
        LabelValue({8, kBodyTop + 49, 98, 43}, "Write", value);
        if (s.read_kbps) std::snprintf(value, sizeof(value), "%" PRIu32 " KB/s", s.read_kbps);
        LabelValue({112, kBodyTop + 49, 98, 43}, "Read", value);
        LabelValue({216, kBodyTop + 49, 96, 43}, "Verify", s.read_kbps ? (s.verified ? "CRC match" : "Mismatch") : "--");
    }

private:
    static esp_err_t Job(void*) {
        EvaluateStorage();
        return checks[kStorage].status == Status::kPass ? ESP_OK : ESP_FAIL;
    }
};

// ===================================================================== NFC ==

struct NfcOutcome {
    char title[24] = "Ready";
    char lines[3][64] = {"Read or write a tag, or link two cards.", "", ""};
    bool failure = false;
};

void FormatUid(const nfc::Tag& target, char* out, size_t size) {
    size_t n = 0;
    out[0] = '\0';
    for (int i = 0; i < target.uid_length && n + 3 < size; ++i) {
        n += std::snprintf(out + n, size - n, "%02X%s", target.uid[i], i + 1 < target.uid_length ? ":" : "");
    }
}

// Cancel from the page (Select) for the NFC calls, which take an atomic flag.
std::atomic_bool nfc_cancel{false};

// The YaKa NFC test (ChatChatTech/yaka, sync/hi-yaka-v3): a tag is searched
// for 10 s in 250 ms polls, and every outcome of the driver is reported.
esp_err_t WaitForTag(nfc::Tag* target) {
    nfc_cancel = false;
    const int64_t deadline = esp_timer_get_time() + 10000000;
    while (esp_timer_get_time() < deadline) {
        if (ui::CancelRequested()) return ESP_ERR_INVALID_STATE;
        if (nfc::Poll(target, 250, nfc_cancel) == ESP_OK) return ESP_OK;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    return ESP_ERR_NOT_FOUND;
}

// Mirrors ui::CancelRequested into the flag while a long NFC call runs.
void WatchCancel(void*) {
    while (!nfc_cancel.load()) {
        if (ui::CancelRequested()) nfc_cancel = true;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    vTaskDelete(nullptr);
}

const char* NdefReason(nfc::Ndef status, bool writing, bool initializing = false) {
    switch (status) {
        case nfc::Ndef::kOk: return writing ? "Written and read back." : "";
        case nfc::Ndef::kEmpty: return "The tag holds no NDEF content.";
        case nfc::Ndef::kUnformatted: return "The tag is not formatted for NDEF.";
        case nfc::Ndef::kUnsupported:
            return writing ? "Writing is not supported for this tag type." : "Reading is not supported for this tag type.";
        case nfc::Ndef::kReadOnly: return "The tag is read-only or write-protected.";
        case nfc::Ndef::kOccupied:
            return initializing ? "Not confirmed blank; nothing was written." : "The tag already holds content; nothing was written.";
        case nfc::Ndef::kTooLarge: return "The content exceeds the tag's capacity.";
        case nfc::Ndef::kIoError: return writing ? "Writing or reading back failed." : "Reading failed.";
        case nfc::Ndef::kIncomplete: return "Writing was interrupted; the tag may be partly initialised.";
        case nfc::Ndef::kBusy: return "The NFC controller is busy.";
    }
    return "Unknown result.";
}

const char* NdefName(nfc::Ndef status) {
    static const char* const kNames[] = {"ok", "empty", "unformatted", "unsupported", "read_only",
                                         "occupied", "too_large", "io_error", "incomplete", "busy"};
    return kNames[static_cast<int>(status)];
}

class NfcPage : public TestPage {
public:
    NfcPage() : TestPage("NFC", kNfc) {
        SetActions({{"Read tag", "read", kIconNfc}, {"Write tag", "write", nullptr}, {"Emulate", "emulate", nullptr},
                    {"Diagnose", "diagnose", nullptr}});
    }
    void Activate(int index) override {
        if (!nfc_ok) {
            ui::Toast("PN532 did not respond", true);
            return;
        }
        static constexpr esp_err_t (*kJobs[])(void*) = {ReadJob, WriteJob, EmulateJob, DiagnoseJob};
        Start(kJobs[index], index);
        static const char* const kHints[][2] = {
            {"Hold a tag or card near the antenna.", "Searching for 10 seconds."},
            {"Hold an empty NDEF tag near the antenna.", "Tags with content are not overwritten."},
            {"This card presents an NDEF text tag;", "read it with a phone. Power off fully if the card stops responding."},
            {"Reading the controller status and polling", "ISO 14443A, ISO 14443B and FeliCa."},
        };
        Show("Working", false, kHints[index][0], kHints[index][1], "Select cancels.");
    }
    bool Update(float) override {
        if (!Busy() && confirm_pending_.exchange(false)) ConfirmInitialize();
        return Busy();
    }

protected:
    Rect ActionRect(int index) const override {
        const int w = 72;
        const int h = (gfx::kHeight - 2 * ui::kMargin - ui::kGap) / 2 - 14;
        return {162 + (index % 2) * (w + ui::kGap), kBodyTop + (index / 2) * (h + ui::kGap), w,
                index / 2 ? gfx::kHeight - ui::kMargin - (kBodyTop + h + ui::kGap) : h};
    }
    void DrawBody() override {
        const Rect r{8, kBodyTop, 148, gfx::kHeight - ui::kMargin - kBodyTop};
        ui::DrawTile(r, gfx::kGray900, ui::TileRadius(r));
        gfx::Text(kFontUi, r.x + 12, r.y + 8, outcome_.title, outcome_.failure ? gfx::kRed400 : gfx::kWhite);
        for (int i = 0; i < 3; ++i) {
            Paragraph(r.x + 12, r.y + 30 + i * 32, r.w - 24, outcome_.lines[i], i == 0 ? gfx::kGray300 : gfx::kGray400,
                      kFontSmall);
        }
        char id[24];
        std::snprintf(id, sizeof(id), "This card %s", device_id);
        gfx::TextRight(kFontSmall, gfx::kWidth - 40, 8, id, gfx::kGray500);
    }

private:
    void Show(const char* title, bool failure, const char* a, const char* b = "", const char* c = "") {
        std::snprintf(outcome_.title, sizeof(outcome_.title), "%s", title);
        std::snprintf(outcome_.lines[0], sizeof(outcome_.lines[0]), "%s", a);
        std::snprintf(outcome_.lines[1], sizeof(outcome_.lines[1]), "%s", b);
        std::snprintf(outcome_.lines[2], sizeof(outcome_.lines[2]), "%s", c);
        outcome_.failure = failure;
        ui::RequestFullRedraw();
    }

    // "ATQA 0044  SAK 00  UID 7 B", as the YaKa test shows it.
    static void Fields(const nfc::Tag& t, char* out, size_t size) {
        std::snprintf(out, size, "ATQA %04X  SAK %02X  UID %u B", t.atqa, t.sak, t.uid_length);
    }

    static bool Found(NfcPage* page, esp_err_t result) {
        if (result == ESP_OK) return true;
        nfc::Sleep();
        page->Show(result == ESP_ERR_INVALID_STATE ? "Cancelled" : "No tag", result != ESP_ERR_INVALID_STATE,
                   result == ESP_ERR_INVALID_STATE ? "The search was cancelled." : "No tag was detected within 10 seconds.",
                   "Diagnose shows whether the reader transmits.");
        std::printf("HC nfc_read result=%s\n", result == ESP_ERR_INVALID_STATE ? "cancelled" : "no_tag");
        return false;
    }

    static esp_err_t ReadJob(void* context) {
        auto* page = static_cast<NfcPage*>(context);
        nfc::Tag target{};
        if (!Found(page, WaitForTag(&target))) return ESP_ERR_NOT_FOUND;
        nfc::NdefInfo info{};
        const nfc::Ndef status = nfc::ReadNdef(target, &info);
        nfc::Sleep();
        char uid[40], fields[48];
        FormatUid(target, uid, sizeof(uid));
        Fields(target, fields, sizeof(fields));
        const char* type = info.card_type[0] ? info.card_type : target.type;
        std::printf("HC nfc_read uid=%s atqa=%04X sak=%02X type=\"%s\" ndef=%s records=%u content_type=\"%s\"\n", uid,
                    target.atqa, target.sak, type, NdefName(status), info.records, info.content_type);
        SetResult(kNfc, Status::kPass, "Tag read: %s", type);
        char head[64], body[64];
        if (status == nfc::Ndef::kOk) {
            if (info.records > 1) std::snprintf(head, sizeof(head), "%s, %u records", type, info.records);
            else std::snprintf(head, sizeof(head), "%s %s", type, info.content_type);
            std::snprintf(body, sizeof(body), "%s", info.content);
        } else {
            std::snprintf(head, sizeof(head), "%s", type);
            std::snprintf(body, sizeof(body), "%s", NdefReason(status, false));
        }
        page->Show("Tag read", false, head, body, fields);
        return ESP_OK;
    }

    static esp_err_t WriteJob(void* context) {
        auto* page = static_cast<NfcPage*>(context);
        nfc::Tag target{};
        if (!Found(page, WaitForTag(&target))) return ESP_ERR_NOT_FOUND;
        char text[24];
        std::snprintf(text, sizeof(text), "ANet Card %s", device_id);
        const nfc::Ndef status = nfc::WriteNdef(target, text);
        const bool blank = status == nfc::Ndef::kUnformatted && nfc::IsFactoryBlankClassic(target);
        nfc::Sleep();
        char fields[48];
        Fields(target, fields, sizeof(fields));
        std::printf("HC nfc_write type=\"%s\" result=%s factory_blank=%d\n", target.type, NdefName(status), blank);
        if (status == nfc::Ndef::kOk) {
            SetResult(kNfc, Status::kPass, "Tag written and read back: %s", target.type);
            char line[48];
            std::snprintf(line, sizeof(line), "\"%s\"", text);
            page->Show("Write verified", false, "Written and read back.", line, fields);
            return ESP_OK;
        }
        if (blank) {
            // A factory-blank MIFARE Classic: formatted only after confirmation,
            // and only if the same card is presented again.
            confirm_tag = target;
            page->Show("Blank MIFARE Classic", false, "The card is in its factory state.", "Confirm to format it for NDEF.",
                       fields);
            page->confirm_pending_ = true;   // the dialog opens on the UI task (Update)
            return ESP_OK;
        }
        page->Show("Not written", true, target.type, NdefReason(status, true), fields);
        return ESP_FAIL;
    }

    static esp_err_t InitializeJob(void* context) {
        auto* page = static_cast<NfcPage*>(context);
        nfc::Tag target{};
        if (!Found(page, WaitForTag(&target))) return ESP_ERR_NOT_FOUND;
        char text[24];
        std::snprintf(text, sizeof(text), "ANet Card %s", device_id);
        const bool same = target.uid_length == confirm_tag.uid_length &&
                          std::memcmp(target.uid, confirm_tag.uid, target.uid_length) == 0;
        const nfc::Ndef status = same ? nfc::InitializeClassic(confirm_tag, text) : nfc::Ndef::kOccupied;
        nfc::Sleep();
        std::printf("HC nfc_initialize same_tag=%d result=%s\n", same, NdefName(status));
        if (status == nfc::Ndef::kOk) {
            SetResult(kNfc, Status::kPass, "MIFARE Classic formatted and written");
            page->Show("Formatted", false, "The card now holds an NDEF text record.", text);
            return ESP_OK;
        }
        page->Show("Not formatted", true, same ? NdefReason(status, true, true) : "A different card was presented.");
        return ESP_FAIL;
    }

    static esp_err_t EmulateJob(void* context) {
        auto* page = static_cast<NfcPage*>(context);
        char text[48];
        std::snprintf(text, sizeof(text), "ANet Card %s", device_id);
        // The screen cannot refresh while the tag is presented (the bus is the
        // PN532's); draw the instructions first.
        page->Show("Presenting tag", false, "Read this card with a phone within 15 seconds.",
                   "The screen refreshes every few seconds meanwhile.", "Select cancels.");
        vTaskDelay(pdMS_TO_TICKS(150));
        nfc_cancel = false;
        xTaskCreate(WatchCancel, "nfc_cancel", 2048, nullptr, 3, nullptr);
        // Target mode is off in the product firmware; the test allows it for this run.
        const bool allowed = nfc::TargetModeAllowed();
        nfc::AllowTargetMode(true);
        const esp_err_t result = nfc::Emulate(text, 15000, nfc_cancel);
        nfc::AllowTargetMode(allowed);
        nfc_cancel = true;
        nfc::Sleep();
        std::printf("HC nfc_emulate result=%s\n", esp_err_to_name(result));
        if (result == ESP_OK) {
            SetResult(kNfc, Status::kPass, "Tag emulation read by a reader");
            page->Show("Read by a reader", false, "A reader received the tag's content.", text);
            return ESP_OK;
        }
        page->Show(result == ESP_ERR_INVALID_STATE ? "Cancelled" : result == ESP_ERR_TIMEOUT ? "Timed out" : "Emulation failed",
                   result != ESP_ERR_INVALID_STATE,
                   result == ESP_ERR_TIMEOUT ? "No reader read the tag within 15 seconds." : esp_err_to_name(result));
        return result;
    }

    static esp_err_t DiagnoseJob(void* context) {
        auto* page = static_cast<NfcPage*>(context);
        nfc::ScanReport r{};
        const esp_err_t result = nfc::Scan(&r);
        if (result != ESP_OK || !r.status_ok) {
            page->Show("Controller error", true, "The PN532 did not report its status.", esp_err_to_name(result));
            return ESP_FAIL;
        }
        const bool tx = r.regs_ok && (r.tx_control & 0x03) == 0x03;
        char a[64], b[64], c[64];
        std::snprintf(a, sizeof(a), "Antenna drivers %s (TxControl %02X)", tx ? "on" : "off", r.tx_control);
        std::snprintf(b, sizeof(b), "Targets: 14443A %u  14443B %u  FeliCa %u/%u", r.found[0], r.found[1], r.found[2],
                      r.found[3]);
        std::snprintf(c, sizeof(c), "Error %02X  external field %s", r.error, r.external_field ? "present" : "absent");
        const int targets = r.found[0] + r.found[1] + r.found[2] + r.found[3];
        page->Show(targets ? "Card detected" : tx ? "Transmitting, no card" : "Not transmitting", !tx, a, b, c);
        return tx ? ESP_OK : ESP_FAIL;
    }

    static inline nfc::Tag confirm_tag{};
    NfcOutcome outcome_;
    std::atomic<bool> confirm_pending_{false};

public:
    // The confirmation dialog for formatting a blank MIFARE Classic (UI task).
    void ConfirmInitialize() {
        dialog.Open("Format MIFARE Classic", "The card is formatted for NDEF and a text record is written.", "Format",
                    [](void* page) { static_cast<NfcPage*>(page)->Start(InitializeJob, 1); }, this);
    }
};

// ============================================================= haptic link ==

haptic::Monitor haptic_monitor;

class HapticPage : public TestPage {
public:
    HapticPage() : TestPage("Haptic link", kHaptic) {
        SetActions({{"Send", "send", kIconHaptic}, {"Receive", "receive", nullptr}, {"Loopback", "loopback", nullptr}});
    }
    void Activate(int index) override {
        if (!imu_ok && index != 0) {
            ui::Toast("Motion sensor not available", true);
            return;
        }
        mode_ = index;
        result_[0] = '\0';
        Start(index == 0 ? SendJob : index == 1 ? ReceiveJob : LoopbackJob, index);
    }
    bool Update(float) override { return Busy(); }

    static uint8_t Payload() { return static_cast<uint8_t>(std::strtoul(device_id + 2, nullptr, 16)); }

protected:
    void DrawBody() override {
        const Rect scope{8, kBodyTop, 208, 92};
        ui::DrawTile(scope, gfx::kGray900, 10);
        const haptic::Monitor& m = haptic_monitor;
        float top = std::max(0.05f, m.threshold * 2.0f);
        for (float v : m.scope) top = std::max(top, v);
        const int base = scope.Bottom() - 8;
        const int height = 60;
        for (int i = 0; i < 200; ++i) {
            const float v = m.scope[(m.write_index + i) % haptic::kScopeLength];
            const int h = static_cast<int>(std::min(1.0f, v / top) * height);
            if (h > 0) gfx::Fill(scope.x + 4 + i, base - h, 1, h, v > m.threshold ? gfx::kWhite : gfx::kGray600);
        }
        const int ty = base - static_cast<int>(std::min(1.0f, m.threshold / top) * height);
        for (int x = scope.x + 4; x < scope.x + 204; x += 4) gfx::Fill(x, ty, 2, 1, gfx::kGray400);
        const char* phases[] = {"Idle", mode_ == 0 ? "Sending preamble" : "Listening", mode_ == 0 ? "Sending data" : "Locked, decoding", "Done"};
        char text[48];
        std::snprintf(text, sizeof(text), "%s  %d / 12", phases[std::clamp(static_cast<int>(m.phase), 0, 3)], m.progress);
        gfx::Text(kFontSmall, scope.x + 10, scope.y + 6, Busy() ? text : "Accelerometer energy, 2 s", gfx::kGray400);

        const Rect info{222, kBodyTop, 90, 92};
        ui::DrawTile(info, gfx::kGray900, 10);
        gfx::Text(kFontSmall, info.x + 9, info.y + 6, "Payload", gfx::kGray400);
        std::snprintf(text, sizeof(text), "0x%02X", Payload());
        gfx::Text(kFontTitle, info.x + 9, info.y + 20, text, gfx::kWhite);
        gfx::Text(kFontSmall, info.x + 9, info.y + 44, "Result", gfx::kGray400);
        FitText(kFontUi, info.x + 9, info.y + 58, result_[0] ? result_ : "--", failed_ ? gfx::kRed400 : gfx::kWhite,
                info.w - 14);
    }

private:
    static bool Cancel() { return ui::CancelRequested(); }
    void Finish(esp_err_t result, uint8_t value, bool receive) {
        failed_ = result != ESP_OK;
        if (!receive) {
            std::snprintf(result_, sizeof(result_), result == ESP_OK ? "Sent" : "Stopped");
            return;
        }
        if (result == ESP_OK) std::snprintf(result_, sizeof(result_), "0x%02X", value);
        else if (result == ESP_ERR_INVALID_CRC) std::snprintf(result_, sizeof(result_), "Check bits");
        else if (result == ESP_ERR_TIMEOUT) std::snprintf(result_, sizeof(result_), "No signal");
        else std::snprintf(result_, sizeof(result_), "Stopped");
    }
    static esp_err_t SendJob(void* context) {
        auto* page = static_cast<HapticPage*>(context);
        const esp_err_t result = haptic::Send(Payload(), &haptic_monitor, Cancel);
        page->Finish(result, 0, false);
        return result;
    }
    static esp_err_t ReceiveJob(void* context) {
        auto* page = static_cast<HapticPage*>(context);
        uint8_t value = 0;
        const esp_err_t result = haptic::Receive(&value, &haptic_monitor, 30000, Cancel);
        page->Finish(result, value, true);
        if (result == ESP_OK) SetResult(kHaptic, Status::kPass, "Received 0x%02X from the other card", value);
        else if (result == ESP_ERR_INVALID_CRC) SetResult(kHaptic, Status::kFail, "Frame received, check bits wrong");
        else if (result == ESP_ERR_TIMEOUT) SetResult(kHaptic, Status::kWarn, "No preamble within 30 s");
        return result;
    }
    static void LoopbackSender(void* done) {
        vTaskDelay(pdMS_TO_TICKS(400));
        haptic::Send(Payload(), nullptr, Cancel);
        xSemaphoreGive(static_cast<SemaphoreHandle_t>(done));
        vTaskDelete(nullptr);
    }
    static esp_err_t LoopbackJob(void* context) {
        auto* page = static_cast<HapticPage*>(context);
        SemaphoreHandle_t done = xSemaphoreCreateBinary();
        if (!done) return ESP_ERR_NO_MEM;
        if (xTaskCreate(LoopbackSender, "haptic_tx", 3072, done, 5, nullptr) != pdPASS) {
            vSemaphoreDelete(done);
            return ESP_ERR_NO_MEM;
        }
        uint8_t value = 0;
        esp_err_t result = haptic::Receive(&value, &haptic_monitor, 8000, Cancel);
        xSemaphoreTake(done, pdMS_TO_TICKS(8000));
        vSemaphoreDelete(done);
        if (result == ESP_OK && value != Payload()) result = ESP_ERR_INVALID_RESPONSE;
        page->Finish(result, value, true);
        if (result == ESP_OK) SetResult(kHaptic, Status::kPass, "Loopback 0x%02X decoded on this card", value);
        else SetResult(kHaptic, Status::kFail, "Loopback failed (%s)", esp_err_to_name(result));
        return result;
    }

    int mode_ = 0;
    char result_[16] = "";
    bool failed_ = false;
};

// =================================================================== Wi-Fi ==

hw::WifiAp aps[6];
int ap_count = 0;
int ap_total = 0;
char wifi_status[48] = "";

void EvaluateWifi() {
    ap_total = 0;
    const esp_err_t result = hw::NetScan(aps, 6, &ap_total);
    ap_count = std::min(ap_total, 6);
    if (result != ESP_OK) SetResult(kWifi, Status::kFail, "Scan error: %s", esp_err_to_name(result));
    else if (ap_total == 0) SetResult(kWifi, Status::kWarn, "Radio up, no networks found");
    else SetResult(kWifi, Status::kPass, "%d networks, strongest %d dBm", ap_total, aps[0].rssi);
}

class WifiPage : public TestPage {
public:
    WifiPage() : TestPage("Wi-Fi", kWifi) {
        SetActions({{"Scan", "scan", kIconWifi}, {"Connect and check hub", "connect", nullptr}});
    }
    void Activate(int index) override {
        if (index == 0) {
            Start(ScanJob, 0);
        } else if (!hw::NetHasCredentials()) {
            ui::Toast("No credentials stored", true);
        } else {
            Start(ConnectJob, 1);
        }
    }

protected:
    void DrawBody() override {
        const Rect list{8, kBodyTop, 196, 92};
        ui::DrawTile(list, gfx::kGray900, 10);
        char text[64];
        std::snprintf(text, sizeof(text), "%d networks in range", ap_total);
        gfx::Text(kFontSmall, list.x + 10, list.y + 6, text, gfx::kGray400);
        for (int i = 0; i < std::min(ap_count, 4); ++i) {
            std::snprintf(text, sizeof(text), "%4d  %.20s", aps[i].rssi, aps[i].ssid);
            FitText(kFontSmall, list.x + 10, list.y + 24 + i * 16, text, gfx::kGray300, list.w - 20);
        }
        const Rect status{210, kBodyTop, 102, 92};
        ui::DrawTile(status, gfx::kGray900, 10);
        gfx::Text(kFontSmall, status.x + 9, status.y + 6, "Credentials", gfx::kGray400);
        gfx::Text(kFontUi, status.x + 9, status.y + 20, hw::NetHasCredentials() ? "Stored" : "None", gfx::kWhite);
        gfx::Text(kFontSmall, status.x + 9, status.y + 42, "ANet hub", gfx::kGray400);
        Paragraph(status.x + 9, status.y + 56, status.w - 16, wifi_status[0] ? wifi_status : "Not checked",
                  gfx::kWhite, kFontSmall);
    }

private:
    static esp_err_t ScanJob(void*) {
        EvaluateWifi();
        return checks[kWifi].status == Status::kFail ? ESP_FAIL : ESP_OK;
    }
    static esp_err_t ConnectJob(void*) {
        char ip[16] = "";
        esp_err_t result = hw::NetConnect(20000, ip, sizeof(ip));
        if (result != ESP_OK) {
            std::snprintf(wifi_status, sizeof(wifi_status), "Connection failed");
            SetResult(kWifi, Status::kFail, "Connection failed: %s", esp_err_to_name(result));
            return result;
        }
        hw::HubReport hub{};
        result = hw::NetHubCheck(&hub);
        std::printf("HC hub status=%d elapsed_ms=%" PRIu32 " body=%s\n", hub.http_status, hub.elapsed_ms, hub.body);
        if (result == ESP_OK) {
            std::snprintf(wifi_status, sizeof(wifi_status), "OK in %" PRIu32 " ms", hub.elapsed_ms);
            SetResult(kWifi, Status::kPass, "%s, ANet hub OK in %" PRIu32 " ms", ip, hub.elapsed_ms);
        } else {
            std::snprintf(wifi_status, sizeof(wifi_status), "HTTP %d", hub.http_status);
            SetResult(kWifi, Status::kWarn, "%s, hub check failed (%d)", ip, hub.http_status);
        }
        return result;
    }
};

// ================================================================== system ==

hw::I2cDevice i2c_devices[5];

void EvaluateSystem() {
    const int present = hw::ProbeI2cDevices(i2c_devices);
    if (present == 5) {
        SetResult(kSystem, Status::kPass, "All 5 I2C devices present");
        return;
    }
    char missing[48] = "Missing:";
    for (const auto& device : i2c_devices) {
        if (!device.present) {
            std::strncat(missing, " ", sizeof(missing) - std::strlen(missing) - 1);
            std::strncat(missing, device.name, sizeof(missing) - std::strlen(missing) - 1);
        }
    }
    SetResult(kSystem, Status::kWarn, "%s", missing);
}

void PrintReportImpl();

class SystemPage : public TestPage {
public:
    SystemPage() : TestPage("System", kSystem) {
        SetActions({{"About", "about", kIconSystem}, {"Print report", "report", nullptr}});
    }
    void Activate(int index) override {
        if (index == 0) {
            ui::Push(&about_page);
        } else {
            PrintReportImpl();
            ui::Toast("Report printed on the console");
        }
    }

protected:
    void DrawBody() override {
        esp_chip_info_t chip;
        esp_chip_info(&chip);
        uint32_t flash = 0;
        esp_flash_get_size(nullptr, &flash);
        char a[40];
        char b[40];
        std::snprintf(a, sizeof(a), YAKA_CHIP_NAME " v%d.%d", chip.revision / 100, chip.revision % 100);
        std::snprintf(b, sizeof(b), "%" PRIu32 " MB flash, no PSRAM", flash >> 20);
        Tile({8, kBodyTop, 148, 43}, "Chip", a, b);
        std::snprintf(a, sizeof(a), "%u KB free", heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024);
        std::snprintf(b, sizeof(b), "Lowest %u KB", heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024);
        Tile({162, kBodyTop, 150, 43}, "Memory", a, b);
        const esp_app_desc_t* app = esp_app_get_description();
        std::snprintf(a, sizeof(a), "%s %s", "ANet Card", app->version);
        std::snprintf(b, sizeof(b), "ESP-IDF %.16s", app->idf_ver);
        Tile({8, kBodyTop + 49, 148, 43}, "Firmware", a, b);
        std::snprintf(a, sizeof(a), "%s", ResetReason());
        Tile({162, kBodyTop + 49, 150, 43}, "Last reset", a, crash_present ? "Crash record stored" : "No crash record",
             AbnormalReset() || crash_present);
    }

private:
    static void Tile(const Rect& r, const char* label, const char* a, const char* b, bool alert = false) {
        ui::DrawTile(r, gfx::kGray900, 10);
        gfx::Text(kFontSmall, r.x + 9, r.y + 4, label, gfx::kGray400);
        FitText(kFontUi, r.x + 9, r.y + 16, a, alert ? gfx::kRed400 : gfx::kWhite, r.w - 16);
        FitText(kFontSmall, r.x + 9, r.y + 31, b, gfx::kGray400, r.w - 16);
    }
};

// ================================================================== stress ==

struct StressResult {
    bool valid = false;
    float render_fps = 0;
    float video_fps = 0;
    float video_display_fps = 0;
    float load_fps = 0;
    float load_display_fps = 0;
    uint32_t load_frame_max_ms = 0;
    uint32_t tf_read_kbps = 0;
    stress::BackgroundStats bg{};
    stress::VideoStats video{};
};

StressResult stress_result;

esp_err_t AppendBenchCsv(void*) {
    esp_err_t result = hw::StorageMount();
    if (result != ESP_OK) return result;
    char path[48];
    std::snprintf(path, sizeof(path), "%s/ANETCARD/BENCH.CSV", hw::kStorageRoot);
    struct stat info;
    const bool exists = stat(path, &info) == 0;
    FILE* file = fopen(path, "a");
    if (!file) {
        hw::StorageUnmount();
        return ESP_FAIL;
    }
    const StressResult& r = stress_result;
    const stress::BackgroundStats& b = r.bg;
    if (!exists) {
        fprintf(file, "workload,firmware,card,uptime_s,video_source,render_fps,video_fps,load_fps,load_display_fps,frame_max_ms,"
                      "tf_read_kbps,audio_blocks,audio_tx_xrun,audio_rx_xrun,audio_gap_max_ms,imu_hz,imu_late,"
                      "imu_late_max_us,nfc_polls,nfc_errors,wifi_scans,wifi_errors,led_fps,battery_start_mv,"
                      "battery_min_mv,temp_start_c,temp_max_c,heap_min_kb,cpu_idle_pct\n");
    }
    const float seconds = std::max<uint32_t>(1, b.elapsed_ms) / 1000.0f;
    fprintf(file, "%s,%s,%s,%lld,%s,%.1f,%.1f,%.1f,%.1f,%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32
                  ",%.1f,%.0f,%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32
                  ",%.1f,%d,%d,%.1f,%.1f,%" PRIu32 ",%.1f\n",
            stress::kWorkload, esp_app_get_description()->version, device_id, esp_timer_get_time() / 1000000,
            r.video.synthetic ? "synthetic" : "tf", r.render_fps, r.video_fps, r.load_fps, r.load_display_fps, r.load_frame_max_ms, r.tf_read_kbps,
            b.audio.blocks_out, b.audio.tx_underruns, b.audio.rx_overruns, b.audio.max_gap_us / 1000.0f,
            b.imu_samples / seconds, b.imu_late, b.imu_max_late_us, b.nfc_polls, b.nfc_errors, b.wifi_scans,
            b.wifi_errors, b.led_frames / seconds, b.battery_start_mv, b.battery_min_mv, b.temp_start_c, b.temp_max_c,
            b.heap_min_free / 1024, b.idle_permille / 10.0f);
    fclose(file);
    hw::StorageUnmount();
    std::printf("HC bench csv=%s appended=1\n", path);
    return ESP_OK;
}

class StressPage : public TestPage {
public:
    StressPage() : TestPage("Stress benchmark", kStress) {
        SetActions({{"Start", "start", kIconGauge}, {"Done", "done", nullptr}});
    }
    bool CursorVisible() const override { return phase_ == Phase::kIdle; }
    int FocusCount() const override { return phase_ == Phase::kIdle ? action_count_ : 0; }

    void Activate(int index) override {
        if (index == 1) {
            ui::Pop();
            return;
        }
        if (phase_ != Phase::kIdle) return;
        percent_ = 0;
        phase_ = Phase::kPrepare;
        std::printf("HC bench start workload=%s\n", stress::kWorkload);
        if (!ui::StartJob(PrepareJob, this, -1, this)) {
            phase_ = Phase::kIdle;
            ui::Toast("Another test is running", true);
        }
    }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (phase_ == Phase::kIdle) return false;
        if (event.pressed && (event.key == hw::kKeyActB || event.key == hw::kKeyPwrB)) {
            Abort("Benchmark stopped");
        }
        return true;
    }
    bool CanGoBack() const override { return phase_ == Phase::kIdle; }
    void Leave() override {
        if (phase_ != Phase::kIdle && phase_ != Phase::kPrepare) Abort(nullptr);
    }

    bool Update(float) override {
        const int64_t now = esp_timer_get_time();
        switch (phase_) {
            case Phase::kIdle:
                return false;
            case Phase::kPrepare:
                if (ui::Job() == ui::JobState::kRunning) return true;
                if (ui::JobResult() != ESP_OK) ui::Toast("No TF card: synthetic video", true);
                Begin(Phase::kRender, now);
                return true;
            default:
                break;
        }
        const int64_t elapsed = now - phase_start_;
        if (last_frame_) frame_max_us_ = std::max<int64_t>(frame_max_us_, now - last_frame_);
        last_frame_ = now;
        ++frames_;
        if (phase_ == Phase::kRender) {
            if (elapsed > 4000000) {
                stress_result.render_fps = frames_ * 1e6f / elapsed;
                if (stress::VideoStart() != ESP_OK) {
                    Abort("Video playback failed");
                    return true;
                }
                Begin(Phase::kVideo, now);
            }
            return true;
        }
        bool fresh = false;
        frame_ = stress::VideoAcquire(&fresh);
        if (fresh) ++unique_;
        if (phase_ == Phase::kVideo && elapsed > 6000000) {
            stress_result.video_fps = unique_ * 1e6f / elapsed;
            stress_result.video_display_fps = frames_ * 1e6f / elapsed;
            stress::BackgroundStart(audio_ok, nfc_ok, true);
            Begin(Phase::kLoad, now);
        } else if (phase_ == Phase::kLoad && elapsed > 20000000) {
            stress_result.load_fps = unique_ * 1e6f / elapsed;
            stress_result.load_display_fps = frames_ * 1e6f / elapsed;
            stress_result.load_frame_max_ms = static_cast<uint32_t>(frame_max_us_ / 1000);
            stress::BackgroundStop(&stress_result.bg);
            stress::VideoStop(&stress_result.video);
            frame_ = nullptr;
            Report();
        } else if (phase_ == Phase::kLoad && now - live_at_ > 500000) {
            live_at_ = now;
            stress::BackgroundLive(&live_);
        }
        return true;
    }

    void Draw() override {
        if (phase_ == Phase::kIdle) return TestPage::Draw();
        if (phase_ == Phase::kPrepare) {
            DrawHeaderBar();
            const Rect r{8, kBodyTop, 304, 134};
            ui::DrawTile(r, gfx::kGray900, ui::TileRadius(r));
            gfx::Text(kFontUi, r.x + 14, r.y + 12, "Preparing the benchmark video on the TF card.", gfx::kWhite);
            ui::DrawLoadingDots(gfx::kWidth / 2, r.y + 64, gfx::kWhite);
            char text[16];
            std::snprintf(text, sizeof(text), "%d%%", static_cast<int>(percent_));
            gfx::TextCentered(kFontSmall, gfx::kWidth / 2, r.y + 84, text, gfx::kGray400);
            return;
        }
        if (phase_ == Phase::kRender) DrawRenderFrame();
        else DrawVideoFrame();
        DrawHud();
    }

protected:
    void Reset() override {}
    void AutoStart() override { Activate(0); }

    void DrawBody() override {
        if (!stress_result.valid) {
            const Rect r{8, kBodyTop, 304, 92};
            ui::DrawTile(r, gfx::kGray900, 10);
            gfx::Text(kFontUi, r.x + 12, r.y + 8, "All modules at once, about 35 seconds.", gfx::kWhite);
            Paragraph(r.x + 12, r.y + 30, r.w - 24,
                      "Video streams to the display (from the TF card, or generated in memory without one) while "
                      "the speaker plays a repeating four-note test pattern and the microphones record, the motion "
                      "sensor runs at 1 kHz, NFC polls, Wi-Fi scans and the LEDs animate.",
                      gfx::kGray400, kFontSmall);
            return;
        }
        const StressResult& s = stress_result;
        const float seconds = std::max<uint32_t>(1, s.bg.elapsed_ms) / 1000.0f;
        char v[24];
        std::snprintf(v, sizeof(v), "%.1f fps", s.render_fps);
        Metric(0, "Render", v, s.render_fps >= 20 ? Status::kPass : Status::kWarn);
        std::snprintf(v, sizeof(v), "%.1f fps", s.video_fps);
        Metric(1, s.video.synthetic ? "Video (RAM)" : "TF video", v, s.video_fps >= 15 ? Status::kPass : Status::kWarn);
        std::snprintf(v, sizeof(v), "%.1f fps", s.load_fps);
        Metric(2, "Full load", v, LoadStatus());
        std::snprintf(v, sizeof(v), "%" PRIu32 " xrun", s.bg.audio.tx_underruns + s.bg.audio.rx_overruns);
        Metric(3, "Audio", s.bg.audio_ran ? v : "Off", AudioStatus());
        std::snprintf(v, sizeof(v), "%.0f Hz", s.bg.imu_samples / seconds);
        Metric(4, "IMU 1 kHz", v, ImuStatus());
        std::snprintf(v, sizeof(v), "%.0f%% idle", s.bg.idle_permille / 10.0f);
        Metric(5, "CPU", v, s.bg.heap_min_free > 16384 ? Status::kPass : Status::kWarn);
    }

private:
    enum class Phase { kIdle, kPrepare, kRender, kVideo, kLoad };

    void Begin(Phase phase, int64_t now) {
        phase_ = phase;
        phase_start_ = now;
        frames_ = 0;
        unique_ = 0;
        frame_max_us_ = 0;
        last_frame_ = 0;
        live_ = {};
        static const char* names[] = {"idle", "prepare", "render", "video", "load"};
        std::printf("HC bench phase=%s\n", names[static_cast<int>(phase)]);
    }

    void Abort(const char* toast) {
        if (phase_ == Phase::kLoad) {
            stress::BackgroundStats ignored;
            stress::BackgroundStop(&ignored);
        }
        stress::VideoStop(nullptr);
        frame_ = nullptr;
        phase_ = Phase::kIdle;
        std::printf("HC bench aborted=1\n");
        if (toast) ui::Toast(toast, true);
    }

    static esp_err_t PrepareJob(void* context) {
        auto* page = static_cast<StressPage*>(context);
        return stress::VideoPrepare(&page->percent_);
    }

    Status LoadStatus() const {
        const float f = stress_result.load_fps;
        return f >= 15 ? Status::kPass : f >= 8 ? Status::kWarn : Status::kFail;
    }
    Status AudioStatus() const {
        const auto& a = stress_result.bg.audio;
        if (!stress_result.bg.audio_ran) return Status::kNotRun;
        return a.tx_underruns + a.rx_overruns == 0 ? Status::kPass : Status::kFail;
    }
    Status ImuStatus() const {
        const float hz = stress_result.bg.imu_samples / (std::max<uint32_t>(1, stress_result.bg.elapsed_ms) / 1000.0f);
        return hz >= 900 ? Status::kPass : hz >= 500 ? Status::kWarn : Status::kFail;
    }

    void Report() {
        StressResult& s = stress_result;
        s.valid = true;
        s.tf_read_kbps = s.video.read_us && !s.video.synthetic ? static_cast<uint32_t>(s.video.bytes * 1000000ull / 1024 / s.video.read_us) : 0;
        const stress::BackgroundStats& b = s.bg;
        const float seconds = std::max<uint32_t>(1, b.elapsed_ms) / 1000.0f;
        std::printf("HC bench workload=%s fw=%s card=%s video_source=%s render_fps=%.1f video_fps=%.1f "
                    "video_display_fps=%.1f load_fps=%.1f load_display_fps=%.1f frame_max_ms=%" PRIu32
                    " tf_read_kbps=%" PRIu32 " tf_stalls=%" PRIu32 "\n",
                    stress::kWorkload, esp_app_get_description()->version, device_id,
                    s.video.synthetic ? "synthetic" : "tf", s.render_fps, s.video_fps,
                    s.video_display_fps, s.load_fps, s.load_display_fps, s.load_frame_max_ms, s.tf_read_kbps,
                    s.video.stalls);
        std::printf("HC bench audio_ran=%d audio_blocks_out=%" PRIu32 " audio_blocks_in=%" PRIu32 " audio_tx_xrun=%" PRIu32
                    " audio_rx_xrun=%" PRIu32 " audio_gap_max_ms=%.1f mic_peak_dbfs=%.1f\n",
                    b.audio_ran, b.audio.blocks_out, b.audio.blocks_in, b.audio.tx_underruns, b.audio.rx_overruns,
                    b.audio.max_gap_us / 1000.0f, b.audio.mic_peak_dbfs);
        std::printf("HC bench imu_hz=%.0f imu_late=%" PRIu32 " imu_late_max_us=%" PRIu32 " imu_errors=%" PRIu32
                    " imu_bus_busy=%" PRIu32 " nfc_polls=%" PRIu32 " nfc_errors=%" PRIu32 " nfc_tags=%" PRIu32
                    " wifi_scans=%" PRIu32 " wifi_errors=%" PRIu32 " led_fps=%.1f motor_pulses=%" PRIu32 "\n",
                    b.imu_samples / seconds, b.imu_late, b.imu_max_late_us, b.imu_errors, b.imu_bus_busy, b.nfc_polls,
                    b.nfc_errors,
                    b.nfc_tags, b.wifi_scans, b.wifi_errors, b.led_frames / seconds, b.motor_pulses);
        std::printf("HC bench battery_start_mv=%d battery_min_mv=%d temp_start_c=%.1f temp_max_c=%.1f "
                    "heap_min_kb=%" PRIu32 " cpu_idle_pct=%.1f duration_s=%.1f\n",
                    b.battery_start_mv, b.battery_min_mv, b.temp_start_c, b.temp_max_c, b.heap_min_free / 1024,
                    b.idle_permille / 10.0f, seconds);
        for (int i = 0; i < b.task_count; ++i) {
            std::printf("HC bench cpu task=%s pct=%.1f\n", b.tasks[i].name, b.tasks[i].permille / 10.0f);
        }
        Status overall = LoadStatus();
        auto worse = [&](Status st) {
            if (st == Status::kFail || (st == Status::kWarn && overall == Status::kPass)) overall = st;
        };
        worse(AudioStatus() == Status::kNotRun ? Status::kWarn : AudioStatus());
        worse(ImuStatus());
        if (b.nfc_errors || b.wifi_errors || b.imu_errors) worse(Status::kWarn);
        if (b.heap_min_free < 16384) worse(Status::kWarn);
        SetResult(kStress, overall, "Load %.1f fps, audio %" PRIu32 " xrun, IMU %.0f Hz, idle %.0f%%", s.load_fps,
                  b.audio.tx_underruns + b.audio.rx_overruns, b.imu_samples / seconds, b.idle_permille / 10.0f);
        phase_ = Phase::kIdle;
        ui::SetFocus(this, 1);
        if (!s.video.synthetic) ui::StartJob(AppendBenchCsv, nullptr, -1, this);
        else std::printf("HC bench csv=skipped reason=no_tf_card\n");
    }

    void Metric(int index, const char* label, const char* value, Status status) {
        const int w = 98;
        const Rect r{8 + (index % 3) * (w + 5), kBodyTop + (index / 3) * 49, index % 3 == 2 ? 98 : w, 43};
        ui::DrawTile(r, gfx::kGray900, 10);
        gfx::Text(kFontSmall, r.x + 9, r.y + 5, label, gfx::kGray400);
        FitText(kFontUi, r.x + 9, r.y + 20, value, gfx::kWhite, r.w - 18);
        StatusMark(r.Right() - 8, r.y + 12, status);
    }

    void DrawRenderFrame() {
        const float t = (esp_timer_get_time() - phase_start_) / 1e6f;
        for (int k = 0; k < 6; ++k) {
            const Rect r{8 + (k % 3) * 104, 8 + (k / 3) * 80, 98, 74};
            ui::DrawTile(r, k == frames_ % 6 ? gfx::kGray800 : gfx::kGray900, ui::TileRadius(r));
        }
        const int x = 30 + static_cast<int>((std::sin(t * 2.4f) * 0.5f + 0.5f) * 210);
        const int y = 40 + static_cast<int>((std::cos(t * 1.7f) * 0.5f + 0.5f) * 60);
        gfx::RoundFill(x, y, 48, 48, 14, gfx::kRed500);
    }

    void DrawVideoFrame() {
        const uint16_t* src = frame_;
        if (!src) return;
        gfx::Color* dst = gfx::Framebuffer();
        for (int y = 0; y < stress::kVideoHeight; ++y) {
            const uint16_t* row = src + y * stress::kVideoWidth;
            gfx::Color* d0 = dst + (2 * y) * gfx::kWidth;
            gfx::Color* d1 = d0 + gfx::kWidth;
            for (int x = 0; x < stress::kVideoWidth; ++x) {
                d0[2 * x] = d0[2 * x + 1] = d1[2 * x] = d1[2 * x + 1] = row[x];
            }
        }
    }

    void DrawHud() {
        const int64_t elapsed = esp_timer_get_time() - phase_start_;
        const float fps = elapsed > 0 ? (phase_ == Phase::kRender ? frames_ : unique_) * 1e6f / elapsed : 0.0f;
        const char* names[] = {"", "", "Render", "TF video", "Full load"};
        const int total = phase_ == Phase::kRender ? 4 : phase_ == Phase::kVideo ? 6 : 20;
        char text[64];
        std::snprintf(text, sizeof(text), "%s  %.1f fps  %d s", names[static_cast<int>(phase_)], fps,
                      std::max(0, total - static_cast<int>(elapsed / 1000000)));
        const int w = gfx::TextWidth(kFontUi, text) + 24;
        gfx::RoundFill((gfx::kWidth - w) / 2, 8, w, 24, 12, gfx::kCarbon);
        gfx::TextCentered(kFontUi, gfx::kWidth / 2, 12, text, gfx::kWhite);
        if (phase_ != Phase::kLoad) return;
        const float seconds = std::max<uint32_t>(1, live_.elapsed_ms) / 1000.0f;
        std::snprintf(text, sizeof(text), "IMU %.0f Hz  \x07  NFC %" PRIu32 "  \x07  Wi-Fi %" PRIu32 "  \x07  %.0f C",
                      live_.imu_samples / seconds, live_.nfc_polls, live_.wifi_scans, live_.temp_max_c);
        const int w2 = gfx::TextWidth(kFontSmall, text) + 20;
        gfx::RoundFill((gfx::kWidth - w2) / 2, 140, w2, 20, 10, gfx::kCarbon);
        gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 143, text, gfx::kGray300);
    }

    Phase phase_ = Phase::kIdle;
    volatile int percent_ = 0;
    int64_t phase_start_ = 0;
    int64_t last_frame_ = 0;
    int64_t frame_max_us_ = 0;
    int64_t live_at_ = 0;
    uint32_t frames_ = 0;
    uint32_t unique_ = 0;
    const uint16_t* frame_ = nullptr;
    stress::BackgroundStats live_{};
};

// ================================================================= summary ==

void DrawSummary() {
    const Rect score{8, kBodyTop, 104, 92};
    ui::DrawTile(score, gfx::kGray900, 10);
    char text[48];
    std::snprintf(text, sizeof(text), "%d/%d", CountStatus(Status::kPass), kCheckCount);
    gfx::Text(kFontBig, score.x + 10, score.y + 10, text, gfx::kWhite);
    gfx::Text(kFontSmall, score.x + 12, score.y + 48, "checks passed", gfx::kGray400);
    std::snprintf(text, sizeof(text), "%d to review", CountStatus(Status::kWarn) + CountStatus(Status::kFail));
    gfx::Text(kFontSmall, score.x + 12, score.y + 66, text,
              CountStatus(Status::kFail) ? gfx::kRed400 : gfx::kGray500);

    const Rect list{118, kBodyTop, 194, 92};
    ui::DrawTile(list, gfx::kGray900, 10);
    int row = 0;
    for (const Check& check : checks) {
        if (check.status == Status::kPass || row >= 5) continue;
        const int y = list.y + 6 + row * 17;
        gfx::Text(kFontSmall, list.x + 10, y, check.title, gfx::kWhite);
        gfx::TextRight(kFontSmall, list.Right() - 24, y, StatusWord(check.status),
                       check.status == Status::kFail ? gfx::kRed400 : gfx::kGray400);
        StatusMark(list.Right() - 8, y + 6, check.status);
        ++row;
    }
    if (row == 0) gfx::Text(kFontUi, list.x + 10, list.y + 10, "Every module passed.", gfx::kWhite);
}

class SummaryPage : public TestPage {
public:
    SummaryPage() : TestPage("Summary", -1) { SetActions({{"Print report", "report", kIconList}}); }
    void Activate(int) override {
        PrintReportImpl();
        ui::Toast("Report printed on the console");
    }

protected:
    void DrawBody() override { DrawSummary(); }
};

// ============================================================ page objects ==

DisplayPage display_page;
ButtonsPage buttons_page;
VibrationPage vibration_page;
LightsPage lights_page;
SpeakerPage speaker_page;
MicrophonePage microphone_page;
MotionPage motion_page;
BatteryPage battery_page;
StoragePage storage_page;
NfcPage nfc_page;
HapticPage haptic_page;
WifiPage wifi_page;
SystemPage system_page;
StressPage stress_page;
SummaryPage summary_page;

TestPage* const kPages[kCheckCount] = {
    &display_page, &buttons_page, &vibration_page, &lights_page, &speaker_page, &microphone_page, &motion_page,
    &battery_page, &storage_page, &nfc_page, &haptic_page, &wifi_page, &system_page, &stress_page,
};

void OpenPage(CheckId id, bool guided) {
    kPages[id]->Prepare(guided);
    ui::Push(kPages[id]);
}

// ======================================================= automatic checks ==

volatile int auto_step = -1;
constexpr int kAutoSteps = 7;
const char* const kAutoLabels[kAutoSteps] = {
    "Checking the I2C bus", "Checking the battery", "Checking the motion sensor", "Checking NFC",
    "Starting the audio codecs", "Testing the TF card", "Scanning Wi-Fi",
};
const CheckId kAutoChecks[kAutoSteps] = {kSystem, kBattery, kMotion, kNfc, kSpeaker, kStorage, kWifi};

esp_err_t RunAutomaticChecks(void*) {
    for (int step = 0; step < kAutoSteps; ++step) {
        if (ui::CancelRequested()) {
            auto_step = -1;
            return ESP_ERR_INVALID_STATE;
        }
        auto_step = step;
        switch (step) {
            case 0: EvaluateSystem(); break;
            case 1: EvaluateBattery(); break;
            case 2: {
                uint8_t who = 0;
                uint8_t revision = 0;
                const esp_err_t imu = hw::ImuInit(&who, &revision);
                imu_ok = imu == ESP_OK;
                if (imu_ok) {
                    hw::ImuSample s{};
                    vTaskDelay(pdMS_TO_TICKS(30));
                    hw::ImuRead(&s);
                    const float g = std::sqrt(s.ax * s.ax + s.ay * s.ay + s.az * s.az);
                    SetResult(kMotion, g > 0.8f && g < 1.2f ? Status::kPass : Status::kWarn,
                              "WHO_AM_I %02X rev %02X, |a| %.2f g", who, revision, g);
                } else {
                    SetResult(kMotion, Status::kFail, "QMI8658A not responding (%s)", esp_err_to_name(imu));
                }
                break;
            }
            case 3: {
                const esp_err_t result = nfc::Init();
                nfc_ok = result == ESP_OK;
                const uint32_t v = nfc::FirmwareVersion();
                if (nfc_ok) SetResult(kNfc, Status::kPass, "PN5%02lX firmware %lu.%lu ready",
                                      static_cast<unsigned long>((v >> 24) & 0xFF), static_cast<unsigned long>((v >> 16) & 0xFF),
                                      static_cast<unsigned long>((v >> 8) & 0xFF));
                else SetResult(kNfc, Status::kFail, "PN532 not responding (%s)", esp_err_to_name(result));
                break;
            }
            case 4: {
                const esp_err_t audio = hw::AudioInit();
                audio_ok = audio == ESP_OK;
                if (!audio_ok) {
                    SetResult(kSpeaker, Status::kFail, "Codec start failed (%s)", esp_err_to_name(audio));
                    SetResult(kMicrophones, Status::kFail, "Codec start failed (%s)", esp_err_to_name(audio));
                }
                break;
            }
            case 5: EvaluateStorage(); break;
            case 6: EvaluateWifi(); break;
        }
    }
    auto_step = kAutoSteps;
    PrintReportImpl();
    return ESP_OK;
}

// ==================================================================== flow ==

const CheckId kGuided[] = {kDisplay, kButtons, kVibration, kLights, kSpeaker, kMicrophones, kMotion};
constexpr int kGuidedCount = sizeof(kGuided) / sizeof(kGuided[0]);

class FlowPage : public TestPage {
public:
    FlowPage() : TestPage("Diagnostics", -1) {}

    void Restart() {
        auto_step = -1;
        state_ = State::kAuto;
        started_ = false;
        step_ = 0;
        focus = 0;
        SetActionsFor();
    }

    void Enter() override {
        if (state_ == State::kAuto && !started_) {
            started_ = true;
            std::printf("HC flow state=automatic\n");
            if (!ui::StartJob(RunAutomaticChecks, nullptr, -1, this)) ui::Toast("Another test is running", true);
        }
        if (state_ == State::kGuided) {
            // Returned from a guided page: advance after a short pause.
            ++step_;
            next_at_ = esp_timer_get_time() + 450000;
        }
        if (state_ == State::kStressRun) {
            state_ = State::kDone;
            Announce();
            SetActionsFor();
        }
    }

    bool Update(float) override {
        const int64_t now = esp_timer_get_time();
        if (state_ == State::kAuto) {
            const ui::JobState job = ui::Job();
            if (started_ && ui::JobOwner() == this && job != ui::JobState::kRunning && auto_step >= kAutoSteps) {
                state_ = State::kGuidedIntro;
                Announce();
                SetActionsFor();
                return true;
            }
            return job == ui::JobState::kRunning;
        }
        if (state_ == State::kGuided && next_at_ && now > next_at_) {
            next_at_ = 0;
            if (step_ >= kGuidedCount) {
                state_ = State::kStressIntro;
                Announce();
                SetActionsFor();
            } else {
                guided_index = step_;
                guided_total = kGuidedCount;
                OpenPage(kGuided[step_], true);
            }
            return true;
        }
        return next_at_ != 0;
    }

    void Activate(int index) override {
        switch (state_) {
            case State::kGuidedIntro:
                if (index == 0) {
                    state_ = State::kGuided;
                    step_ = 0;
                    next_at_ = esp_timer_get_time() + 50000;
                    action_count_ = 0;
                } else {
                    state_ = State::kStressIntro;
                    SetActionsFor();
                }
                Announce();
                break;
            case State::kStressIntro:
                if (index == 0) {
                    state_ = State::kStressRun;
                    guided_index = kGuidedCount;
                    guided_total = kGuidedCount + 1;
                    OpenPage(kStress, true);
                } else {
                    state_ = State::kDone;
                    SetActionsFor();
                }
                Announce();
                break;
            case State::kDone:
                if (index == 0) ui::Pop();
                else if (index == 1) {
                    PrintReportImpl();
                    ui::Toast("Report printed on the console");
                } else {
                    Restart();
                    Enter();
                }
                break;
            default:
                break;
        }
    }

protected:
    void DrawBody() override {
        char right[32];
        switch (state_) {
            case State::kAuto: {
                gfx::TextRight(kFontSmall, gfx::kWidth - 22, 8, "Automatic checks", gfx::kGray400);
                DrawModuleGrid();
                const int step = std::clamp(static_cast<int>(auto_step), 0, kAutoSteps);
                gfx::TextCentered(kFontUi, gfx::kWidth / 2, 128, step < kAutoSteps ? kAutoLabels[step] : "Complete",
                                  gfx::kWhite);
                gfx::RoundFill(60, 152, 200, 4, 2, gfx::kGray800);
                gfx::RoundFill(60, 152, std::max(4, 200 * step / kAutoSteps), 4, 2, gfx::kRed500);
                break;
            }
            case State::kGuidedIntro:
                DrawMessage("Automatic checks complete.",
                            "Seven checks need you: look at the screen, press the keys, feel the motor, listen and "
                            "speak. Each takes a few seconds; Select skips a check.");
                break;
            case State::kGuided:
                std::snprintf(right, sizeof(right), "Step %d of %d", std::min(step_ + 1, kGuidedCount), kGuidedCount);
                gfx::TextRight(kFontSmall, gfx::kWidth - 22, 8, right, gfx::kGray400);
                DrawModuleGrid();
                if (step_ < kGuidedCount) {
                    std::snprintf(right, sizeof(right), "Next: %s", checks[kGuided[step_]].title);
                    gfx::TextCentered(kFontUi, gfx::kWidth / 2, 132, right, gfx::kWhite);
                }
                break;
            case State::kStressIntro:
                DrawMessage("Stress benchmark", "Runs every module at once for about 35 seconds and records frame "
                                                "rate, audio continuity, sensor timing and CPU load. Results are "
                                                "appended to ANETCARD/BENCH.CSV on the TF card.");
                break;
            case State::kStressRun:
                DrawModuleGrid();
                break;
            case State::kDone:
                DrawSummary();
                break;
        }
    }

private:
    enum class State { kAuto, kGuidedIntro, kGuided, kStressIntro, kStressRun, kDone };

    void SetActionsFor() {
        switch (state_) {
            case State::kGuidedIntro:
                SetActions({{"Begin", "begin", nullptr}, {"Skip to benchmark", "skip", nullptr}});
                break;
            case State::kStressIntro:
                SetActions({{"Run benchmark", "run", kIconGauge}, {"Skip", "skip", nullptr}});
                break;
            case State::kDone:
                SetActions({{"Modules", "modules", nullptr}, {"Report", "report", kIconList},
                            {"Run again", "again", kIconRefresh}});
                break;
            default:
                action_count_ = 0;
                break;
        }
        focus = 0;
        ui::RequestFullRedraw();
    }

    void Announce() {
        static const char* names[] = {"automatic", "guided_intro", "guided", "stress_intro", "stress", "done"};
        std::printf("HC flow state=%s passed=%d total=%d\n", names[static_cast<int>(state_)],
                    CountStatus(Status::kPass), kCheckCount);
    }

    void DrawMessage(const char* title, const char* text) {
        const Rect r{8, kBodyTop, 304, 92};
        ui::DrawTile(r, gfx::kGray900, 10);
        gfx::Text(kFontUi, r.x + 12, r.y + 8, title, gfx::kWhite);
        Paragraph(r.x + 12, r.y + 30, r.w - 24, text, gfx::kGray400, kFontSmall);
    }

    // 14 module tiles in a 7 x 2 grid with live status.
    void DrawModuleGrid() {
        const int w = 38;
        const int h = 42;
        const int gap = (gfx::kWidth - 2 * ui::kMargin - 7 * w) / 6;
        const bool running = ui::Job() == ui::JobState::kRunning && state_ == State::kAuto;
        const int step = auto_step;
        for (int i = 0; i < kCheckCount; ++i) {
            const Rect r{ui::kMargin + (i % 7) * (w + gap), kBodyTop + (i / 7) * (h + 6), w, h};
            const Check& check = checks[i];
            const bool active = running && step >= 0 && step < kAutoSteps && kAutoChecks[step] == i;
            ui::DrawTile(r, active ? gfx::kGray800 : gfx::kGray900, 9);
            gfx::Mask(r.x + 8, r.y + 5, 22, 22, check.icon,
                      check.status == Status::kNotRun && !active ? gfx::kGray600 : gfx::kWhite);
            if (active) ui::DrawLoadingDots(r.x + r.w / 2, r.y + 34, gfx::kWhite);
            else StatusMark(r.x + r.w / 2 + 4, r.y + 34, check.status);
        }
    }

    State state_ = State::kAuto;
    bool started_ = false;
    int step_ = 0;
    int64_t next_at_ = 0;
};

FlowPage flow_page;

// ========================================================== boot animation ==

class BootAnimPage : public ui::Page {
public:
    const char* Name() const override { return "Boot animation"; }

    void Enter() override {
        count_ = std::min(bootanim::Count(), kMaxItems - 1);
        for (int i = 0; i < count_; ++i) {
            if (!bootanim::Describe(i, &info_[i])) std::snprintf(info_[i].name, sizeof(info_[i].name), "#%d", i + 1);
        }
        selected_ = bootanim::Selected();
        focus = selected_ == bootanim::kNone ? count_ : selected_;
    }

    int FocusCount() const override { return count_ + 1; }
    Rect FocusRect(int index) const override { return ItemRect(index); }
    int FocusRadius(int index) const override { return ui::TileRadius(ItemRect(index), 10); }

    void Activate(int index) override {
        char toast[48];
        if (index < count_) {
            bootanim::Stats stats;
            bootanim::Play(index, true, &stats);
            bootanim::PrintStats("preview", index, stats);
            if (stats.result == ESP_OK && !stats.skipped) {
                measured_fps_[index] = stats.fps;
                vTaskDelay(pdMS_TO_TICKS(500));
            }
            bootanim::Select(index);
            selected_ = index;
            std::snprintf(toast, sizeof(toast), "Boot animation: %s", info_[index].name);
        } else {
            bootanim::Select(bootanim::kNone);
            selected_ = bootanim::kNone;
            std::snprintf(toast, sizeof(toast), "Boot animation off");
        }
        hw::InputFlush();
        ui::RequestFullRedraw();
        ui::Toast(toast);
    }

    void Draw() override {
        ui::DrawHeader("Boot animation", count_ == 0 ? "No animation pack" : "Start  Preview and use");
        for (int i = 0; i <= count_; ++i) {
            const Rect r = ItemRect(i);
            ui::DrawTile(r, gfx::kGray900, ui::TileRadius(r, 10));
            const bool in_use = i < count_ ? selected_ == i : selected_ == bootanim::kNone;
            const char* name = i < count_ ? info_[i].name : "Off";
            FitText(kFontUi, r.x + 8, r.y + 4, name, gfx::kWhite, r.w - 22);
            char detail[24];
            if (in_use) {
                std::snprintf(detail, sizeof(detail), "In use");
            } else if (i == count_) {
                std::snprintf(detail, sizeof(detail), "Static page");
            } else if (measured_fps_[i] > 0) {
                std::snprintf(detail, sizeof(detail), "%.0f fps", measured_fps_[i]);
            } else {
                std::snprintf(detail, sizeof(detail), "%.1f s", info_[i].duration_ms / 1000.0f);
            }
            FitText(kFontSmall, r.x + 8, r.y + 22, detail, in_use ? gfx::kWhite : gfx::kGray400, r.w - 12);
            if (in_use) gfx::Disc(r.Right() - 10, r.y + 12, 4, gfx::kRed500);
        }
    }

private:
    static constexpr int kMaxItems = 12;
    static Rect ItemRect(int index) {
        constexpr int kCols = 4;
        constexpr int kTop = 32;
        constexpr int kW = (gfx::kWidth - 2 * ui::kMargin - (kCols - 1) * ui::kGap) / kCols;
        constexpr int kH = 40;
        const int col = index % kCols;
        const int row = index / kCols;
        return {ui::kMargin + col * (kW + ui::kGap), kTop + row * (kH + ui::kGap), kW, kH};
    }

    int count_ = 0;
    int selected_ = bootanim::kNone;
    bootanim::Info info_[kMaxItems] = {};
    float measured_fps_[kMaxItems] = {};
};

BootAnimPage boot_anim_page;

// ==================================================================== home ==

class HomePage : public ui::Page {
public:
    const char* Name() const override { return "Modules"; }
    int ContentWidth() const override { return 2 * gfx::kWidth; }
    int FocusCount() const override { return kTileCount; }
    Rect FocusRect(int index) const override { return TileRect(index); }
    int FocusRadius(int index) const override { return ui::TileRadius(TileRect(index)); }

    void Activate(int index) override {
        const Tile& tile = kTiles[index];
        if (tile.kind == Kind::kBrand) {
            ui::Push(&about_page);
        } else if (tile.kind == Kind::kDiagnostics) {
            flow_page.Restart();
            ui::Push(&flow_page);
        } else if (tile.kind == Kind::kSummary) {
            summary_page.Prepare(false);
            ui::Push(&summary_page);
        } else if (tile.kind == Kind::kAnimation) {
            ui::Push(&boot_anim_page);
        } else {
            OpenPage(tile.check, false);
        }
    }

    void Draw() override {
        for (int i = 0; i < kTileCount; ++i) {
            const Tile& tile = kTiles[i];
            const Rect r = TileRect(i);
            ui::DrawTile(r, gfx::kGray900, ui::TileRadius(r));
            switch (tile.kind) {
                case Kind::kBrand: DrawBrand(r); break;
                case Kind::kDiagnostics: DrawDiagnostics(r); break;
                case Kind::kSummary: DrawSummaryTile(r); break;
                case Kind::kAnimation: DrawAnimationTile(r); break;
                default: DrawCheck(r, checks[tile.check]); break;
            }
        }
    }

    void DrawOverlay() override {
        const Rect r = TileRect(0);
        gfx::ImageAlpha(r.x + 12, r.y + 12, ANET_SMILEY40_W, 40, kSmiley40Rgb, kSmiley40Alpha);
    }

private:
    enum class Kind { kCheck, kBrand, kDiagnostics, kSummary, kAnimation };
    struct Tile {
        Kind kind;
        CheckId check;
        int col, row, cols, rows;
    };
    static constexpr int kTileCount = 17;
    static constexpr Tile kTiles[kTileCount] = {
        {Kind::kBrand, kSystem, 0, 0, 2, 2},       {Kind::kCheck, kDisplay, 2, 0, 2, 1},
        {Kind::kCheck, kButtons, 4, 0, 1, 1},      {Kind::kCheck, kVibration, 2, 1, 1, 1},
        {Kind::kCheck, kLights, 3, 1, 1, 1},       {Kind::kCheck, kSpeaker, 4, 1, 1, 1},
        {Kind::kCheck, kMicrophones, 0, 2, 2, 1},  {Kind::kCheck, kMotion, 2, 2, 2, 1},
        {Kind::kCheck, kBattery, 4, 2, 1, 1},      {Kind::kCheck, kNfc, 5, 0, 2, 2},
        {Kind::kCheck, kHaptic, 7, 0, 2, 1},       {Kind::kCheck, kWifi, 9, 0, 1, 1},
        {Kind::kCheck, kStorage, 7, 1, 1, 1},      {Kind::kCheck, kStress, 8, 1, 2, 1},
        {Kind::kDiagnostics, kSystem, 5, 2, 2, 1}, {Kind::kSummary, kSystem, 7, 2, 2, 1},
        {Kind::kAnimation, kSystem, 9, 2, 1, 1},
    };

    static Rect TileRect(int index) {
        constexpr int kCellW = 56;
        constexpr int kCellH = 48;
        const Tile& t = kTiles[index];
        const int screen = t.col / 5;
        const int col = t.col % 5;
        return {screen * gfx::kWidth + ui::kMargin + col * (kCellW + ui::kGap), ui::kMargin + t.row * (kCellH + ui::kGap),
                t.cols * kCellW + (t.cols - 1) * ui::kGap, t.rows * kCellH + (t.rows - 1) * ui::kGap};
    }

    static void DrawAnimationTile(const Rect& r) {
        gfx::Mask(r.x + 8, r.y + 6, 22, 22, kIconPlay, gfx::kWhite);
        FitText(kFontSmall, r.x + 8, r.y + 31, "Boot", gfx::kWhite, r.w - 12);
    }

    static void DrawCheck(const Rect& r, const Check& check) {
        if (r.w < 80) {
            gfx::Mask(r.x + 8, r.y + 6, 22, 22, check.icon, gfx::kWhite);
            StatusMark(r.Right() - 7, r.y + 13, check.status);
            FitText(kFontSmall, r.x + 8, r.y + 31, check.short_title, gfx::kWhite, r.w - 12);
            return;
        }
        if (r.h < 60) {
            gfx::Mask(r.x + 10, r.y + 13, 22, 22, check.icon, gfx::kWhite);
            FitText(kFontUi, r.x + 40, r.y + 7, check.title, gfx::kWhite, r.w - 62);
            FitText(kFontSmall, r.x + 40, r.y + 26, check.detail, gfx::kGray400, r.w - 48);
            StatusMark(r.Right() - 9, r.y + 15, check.status);
            return;
        }
        gfx::Mask(r.x + 12, r.y + 12, 22, 22, check.icon, gfx::kWhite);
        StatusMark(r.Right() - 12, r.y + 20, check.status);
        gfx::Text(kFontTitle, r.x + 12, r.y + 42, check.title, gfx::kWhite);
        Paragraph(r.x + 12, r.y + 64, r.w - 22, check.detail, gfx::kGray400, kFontSmall);
    }

    static void DrawBrand(const Rect& r) {
        Wordmark(r.x + 58, r.y + 12);
        gfx::Text(kFontTitle, r.x + 58, r.y + 30, "Card", gfx::kWhite);
        char text[16];
        std::snprintf(text, sizeof(text), "%d/%d", CountStatus(Status::kPass), kCheckCount);
        gfx::Text(kFontBig, r.x + 12, r.y + 52, text, gfx::kWhite);
        gfx::Text(kFontSmall, r.x + 13, r.y + 86, "passed", gfx::kGray400);
        gfx::TextRight(kFontSmall, r.Right() - 12, r.y + 86, device_id, gfx::kGray500);
    }

    static void DrawDiagnostics(const Rect& r) {
        gfx::Mask(r.x + 10, r.y + 13, 22, 22, kIconRefresh, gfx::kWhite);
        gfx::Text(kFontUi, r.x + 40, r.y + 7, "Diagnostics", gfx::kWhite);
        gfx::Text(kFontSmall, r.x + 40, r.y + 26, "Run the full sequence", gfx::kGray400);
    }

    static void DrawSummaryTile(const Rect& r) {
        gfx::Mask(r.x + 10, r.y + 13, 22, 22, kIconList, gfx::kWhite);
        gfx::Text(kFontUi, r.x + 40, r.y + 7, "Summary", gfx::kWhite);
        // One segment per check.
        const int seg = (r.w - 40 - 14 - (kCheckCount - 1) * 2) / kCheckCount;
        for (int i = 0; i < kCheckCount; ++i) {
            const Status s = checks[i].status;
            const Color c = s == Status::kPass ? gfx::kGray300 : s == Status::kFail ? gfx::kRed500
                            : s == Status::kWarn ? gfx::kRed600 : gfx::kGray700;
            gfx::RoundFill(r.x + 40 + i * (seg + 2), r.y + 30, seg, 6, 2, c);
        }
    }
};

HomePage home_page;

// ================================================================ commands ==

struct Route {
    const char* name;
    int check;  // CheckId, or -1 for special pages
};

const Route kRoutes[] = {
    {"display", kDisplay}, {"buttons", kButtons}, {"vibration", kVibration}, {"lights", kLights},
    {"speaker", kSpeaker}, {"microphone", kMicrophones}, {"motion", kMotion}, {"battery", kBattery},
    {"storage", kStorage}, {"nfc", kNfc}, {"haptic", kHaptic}, {"wifi", kWifi}, {"system", kSystem},
    {"stress", kStress},
};

void HandleCommandImpl(const char* line) {
    char page[24] = "";
    char action[24] = "";
    std::sscanf(line, "%23s %23s", page, action);
    ui::PopToRoot();
    if (strcasecmp(page, "home") == 0 || page[0] == '\0') return;
    if (strcasecmp(page, "diag") == 0) {
        flow_page.Restart();
        ui::Push(&flow_page);
        return;
    }
    if (strcasecmp(page, "summary") == 0) {
        summary_page.Prepare(false);
        ui::Push(&summary_page);
        return;
    }
    if (strcasecmp(page, "about") == 0) {
        ui::Push(&about_page);
        return;
    }
    if (strcasecmp(page, "bootanim") == 0) {
        ui::Push(&boot_anim_page);
        if (action[0]) {
            const int index = std::atoi(action) - 1;
            if (index >= 0 && index <= bootanim::Count()) {
                boot_anim_page.focus = index;
                boot_anim_page.Activate(index);
            } else {
                std::printf("HC run error=unknown_action page=%s action=%s\n", page, action);
            }
        }
        return;
    }
    for (const Route& route : kRoutes) {
        if (strcasecmp(page, route.name) != 0) continue;
        TestPage* target = kPages[route.check];
        target->Prepare(false);
        ui::Push(target);
        if (action[0]) {
            const int index = target->ActionIndex(action);
            if (index >= 0) {
                target->focus = index;
                target->Activate(index);
            } else {
                std::printf("HC run error=unknown_action page=%s action=%s\n", page, action);
            }
        }
        return;
    }
    std::printf("HC run error=unknown_page page=%s\n", page);
}

void PrintReportImpl() {
    std::printf("HC report begin card=%s firmware=%s passed=%d total=%d reset=%s\n", device_id,
                esp_app_get_description()->version, CountStatus(Status::kPass), kCheckCount, ResetReason());
    for (const Check& check : checks) {
        std::printf("HC check=%s status=%s detail=\"%s\"\n", check.id, StatusWord(check.status), check.detail);
    }
    std::printf("HC crash present=%d summary=\"%s\"\n", crash_present, crash_summary);
    std::printf("HC report end\n");
}

void BootProgress(const char* text) {
    gfx::ResetView();
    gfx::ImageRuns(0, 0, gfx::kWidth, gfx::kHeight, kBootImage);
    gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 146, text, gfx::kGray500);
    gfx::Flush();
}

}  // namespace

void PrintReport() { PrintReportImpl(); }

const char* DeviceId() { return device_id; }

void PrintCrash() {
    LoadCrashSummary();
    std::printf("HC crash present=%d summary=\"%s\"\n", crash_present, crash_summary);
}

esp_err_t EraseCrash() {
    const esp_err_t result = esp_core_dump_image_erase();
    LoadCrashSummary();
    return result;
}

void HandleCommand(const char* line) { HandleCommandImpl(line); }

ui::Page* HardwareCheck() { return &home_page; }

ui::Page* BootAnimations() { return &boot_anim_page; }

void Prepare() {
    static bool prepared = false;
    if (prepared) return;
    prepared = true;
    results_lock = xSemaphoreCreateMutex();
    uint8_t mac[8] = {};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    std::snprintf(device_id, sizeof(device_id), "%02X%02X", mac[4], mac[5]);

    nvs_handle_t handle;
    if (nvs_open("anetcard", NVS_READONLY, &handle) == ESP_OK) {
        uint8_t radius = 0;
        if (nvs_get_u8(handle, "corner_r", &radius) == ESP_OK) ui::SetScreenCornerRadius(radius);
        nvs_close(handle);
    }

    LoadImuCalibration();
    PrintImuCalibration("boot");
    // The product needs the motion sensor (lift to wake, the haptic link,
    // calibration) without a hardware-check run first.
    uint8_t who = 0, revision = 0;
    imu_ok = hw::ImuInit(&who, &revision) == ESP_OK;
    std::printf("HC init step=imu result=%d who=%02X\n", imu_ok, who);
    LoadCrashSummary();
    std::printf("HC boot card=%s firmware=%s reset=%s corner_radius=%d\n", device_id,
                esp_app_get_description()->version, ResetReason(), ui::ScreenCornerRadius());
    std::printf("HC crash present=%d summary=\"%s\"\n", crash_present, crash_summary);
}

void Run(bool boot_animation_shown) {
    Prepare();
    char version[32];
    std::snprintf(version, sizeof(version), "Firmware %s", esp_app_get_description()->version);
    if (boot_animation_shown) {
        // The animation ends on the brand marks, which stay unobstructed; the
        // version is on the About page and in the report.
        vTaskDelay(pdMS_TO_TICKS(300));
    } else {
        BootProgress(version);
        hw::DisplayBacklight(true);
        vTaskDelay(pdMS_TO_TICKS(900));
    }

    if (AbnormalReset() || crash_present) {
        char toast[48];
        std::snprintf(toast, sizeof(toast), "Last reset: %s", crash_present && !AbnormalReset() ? "crash record" : ResetReason());
        ui::Toast(toast, true);
    }
    ui::SetCommandHandler(HandleCommandImpl);
    flow_page.Restart();
    ui::Run(&home_page, &flow_page);
}

}  // namespace app
