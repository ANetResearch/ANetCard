#include "card.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <strings.h>

#include <esp_app_desc.h>
#include <esp_heap_caps.h>
#ifdef CONFIG_HEAP_TASK_TRACKING
#include <esp_heap_task_info.h>
#endif
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs.h>

#include "anet.h"
#include "battlog.h"
#include "app.h"
#include "assets/fonts.h"
#include "assets/icons.h"
#include "bootanim.h"
#include "fx.h"
#include "hero.h"
#include "i18n.h"
#include "hlink.h"
#include "gfx.h"
#include "hw.h"
#include "island.h"
#include "look.h"
#include "morph.h"
#include "blelink.h"
#include "nearby.h"
#include "ctx.h"
#include "mind.h"
#include "passing.h"
#include "wake.h"
#include "pairlab.h"
#include "ultra.h"
#include "json.h"
#include "memmode.h"
#include "mm.h"
#include "macpair.h"
#include "nfc.h"
#include "anode.h"
#include "ota.h"
#include "cardsync.h"
#include "diag.h"
#include "social.h"
#include "store.h"
#include "pair.h"
#include "power.h"
#include "alarm.h"
#include "arcade_page.h"
#include "emu_page.h"
#include "standby.h"
#include "avatar_page.h"
#include "celebrate.h"
#include "pager.h"
#include "portal.h"
#include "readfont.h"
#include "rec.h"
#include "rec_page.h"
#include "setup_page.h"
#include "tasks.h"
#include "ui.h"
#include "uianim.h"
#include "voice.h"

namespace card {
namespace {

using gfx::Rect;

// Key grammar (docs/interaction.rst). The input layer swaps the keys in the
// product, so PWR A reads as kKeyActA and PWR B as kKeyActB here.
constexpr int64_t kHoldTalkUs = 350000;     // PWR A held: talk
constexpr int64_t kGapUs = 280000;          // a second PWR A press within this: double tap or tap-hold
constexpr int64_t kTapHoldUs = 450000;      // the second press held this long: capture
constexpr int64_t kLockHoldUs = 800000;     // PWR B held: lock
constexpr int64_t kComboUs = 600000;        // PWR A + PWR B held together: pairing
constexpr int64_t kComboSkewUs = 250000;    // both pressed within this of each other
constexpr int64_t kUnlockUs = 600000;       // ▲ held this long unlocks
constexpr int kSmiley = 76;

// --------------------------------------------------------------- prefs ----
// How long the screen stays on when nothing happens, and how long after it
// goes dark the card still wakes to the page it showed instead of the lock
// screen (Settings; stored). Voice activity, an answer being read and a
// running job keep the screen on regardless.
// 0 keeps the screen on (常亮); it is last so that stored indices stay valid.
constexpr uint32_t kScreenChoicesMs[] = {15000, 30000, 60000, 120000, 300000, 600000, 0};
constexpr hero::Word kScreenNames[] = {{"15 s", "15 秒"}, {"30 s", "30 秒"}, {"1 min", "1 分钟"}, {"2 min", "2 分钟"},
                                       {"5 min", "5 分钟"}, {"10 min", "10 分钟"}, {"Always on", "常亮"}};
constexpr uint32_t kLockChoicesS[] = {0, 60, 300, 900, 3600};
constexpr hero::Word kLockNames[] = {{"Screen off", "熄屏时"}, {"1 min after", "熄屏 1 分钟后"}, {"5 min after", "熄屏 5 分钟后"},
                                     {"15 min after", "熄屏 15 分钟后"}, {"1 h after", "熄屏 1 小时后"}};
constexpr int kScreenChoices = sizeof(kScreenChoicesMs) / sizeof(kScreenChoicesMs[0]);
constexpr int kLockChoices = sizeof(kLockChoicesS) / sizeof(kLockChoicesS[0]);
constexpr char kPrefsNamespace[] = "cardprefs";
int screen_choice = 1;   // 30 seconds
int lock_choice = 2;     // 5 minutes after the screen goes dark
int64_t screen_off_at = 0;
std::atomic<bool> lock_requested{false};   // B held: lock now, not after the delay

uint32_t ScreenTimeoutMs() { return kScreenChoicesMs[screen_choice]; }
uint32_t LockDelayS() { return kLockChoicesS[lock_choice]; }

void LoadPrefs() {
    nvs_handle_t h;
    if (nvs_open(kPrefsNamespace, NVS_READONLY, &h) != ESP_OK) return;
    uint8_t v = 0;
    if (nvs_get_u8(h, "screen", &v) == ESP_OK && v < kScreenChoices) screen_choice = v;
    if (nvs_get_u8(h, "lock", &v) == ESP_OK && v < kLockChoices) lock_choice = v;
    nvs_close(h);
}

void SavePref(const char* key, int value) {
    nvs_handle_t h;
    if (nvs_open(kPrefsNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, key, static_cast<uint8_t>(value));
    nvs_commit(h);
    nvs_close(h);
}

// ------------------------------------------------------------- helpers ----

int battery_percent = -1;
int64_t battery_at = 0;
std::atomic<bool> voice_dirty{false};
std::atomic<bool> a_talking{false};

struct Pending {
    tasks::Task task;
    bool loud;
};
Pending pending[4];
int pending_count = 0;
// The inbox entry the island is announcing; the island clears once it has
// been read or removed.
char notice_id[24] = "";
// Notices leave the island on their own: what is still open shows as an icon
// on the lock screen and at home.
int64_t notice_until = 0;
SemaphoreHandle_t pending_lock = nullptr;

void Battery() {
    const int64_t now = esp_timer_get_time();
    if (battery_percent >= 0 && now - battery_at < 60000000) return;
    int adc = 0, mv = 0;
    if (hw::BatteryRead(&adc, &mv) == ESP_OK) battery_percent = hw::BatteryPercentEstimate(mv);
    battery_at = now;
}

bool LocalTime(struct tm* out) {
    if (!hw::TimeValid()) return false;
    const time_t now = time(nullptr);
    localtime_r(&now, out);
    return true;
}

void FormatClock(char* out, size_t n) {
    struct tm t;
    if (LocalTime(&t)) std::snprintf(out, n, "%02d:%02d", t.tm_hour, t.tm_min);
    else std::snprintf(out, n, "--:--");
}

void FormatDate(char* out, size_t n) {
    static const char* kDays[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    struct tm t;
    if (LocalTime(&t)) std::snprintf(out, n, "%d月%d日 %s", t.tm_mon + 1, t.tm_mday, kDays[t.tm_wday]);
    else std::snprintf(out, n, "时间未同步");
}

int Minute() {
    struct tm t;
    return LocalTime(&t) ? t.tm_hour * 60 + t.tm_min : -1;
}

void FormatDuration(uint32_t ms, char* out, size_t n) {
    const uint32_t s = ms / 1000;
    if (s >= 3600) std::snprintf(out, n, "%lu:%02lu:%02lu", static_cast<unsigned long>(s / 3600),
                                 static_cast<unsigned long>(s / 60 % 60), static_cast<unsigned long>(s % 60));
    else std::snprintf(out, n, "%02lu:%02lu", static_cast<unsigned long>(s / 60), static_cast<unsigned long>(s % 60));
}

// "15:00", "Tomorrow 15:00" or "Dec 8, 15:00" ("明天 15:00", "12月8日 15:00").
// zh: Chinese whatever the interface language (text that is spoken).
void FormatDue(uint32_t due, char* out, size_t n, bool zh = i18n::Zh()) {
    if (!due) {
        out[0] = '\0';
        return;
    }
    const time_t when = due;
    struct tm t, today;
    localtime_r(&when, &t);
    const time_t now = time(nullptr);
    localtime_r(&now, &today);
    const int days = (t.tm_year - today.tm_year) * 366 + t.tm_yday - today.tm_yday;
    if (days == 0) std::snprintf(out, n, "%02d:%02d", t.tm_hour, t.tm_min);
    else if (days == 1) std::snprintf(out, n, zh ? "明天 %02d:%02d" : "Tomorrow %02d:%02d", t.tm_hour, t.tm_min);
    else if (zh) std::snprintf(out, n, "%d月%d日 %02d:%02d", t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min);
    else std::snprintf(out, n, "%s %d, %02d:%02d", hero::kMonths[t.tm_mon], t.tm_mday, t.tm_hour, t.tm_min);
}

// The label an inbox row shows on the right.
void TaskBadge(const tasks::Task& t, char* out, size_t n) {
    if (t.status == tasks::Status::kTodo && t.due && !t.fired) FormatDue(t.due, out, n);
    else if (t.status == tasks::Status::kTodo && t.fired) std::snprintf(out, n, "%s", T("Reminded", "已提醒"));
    else std::snprintf(out, n, "%s", tasks::StatusLabel(t.status));
}

// Battery and Wi-Fi at the top right, right-aligned to `right`.
void DrawStatus(int right, int y) {
    Battery();
    char text[8];
    if (battery_percent >= 0) std::snprintf(text, sizeof(text), "%d%%", battery_percent);
    else std::snprintf(text, sizeof(text), "--");
    gfx::TextRight(kFontSmall, right - 22, y, text, look::kMuted);
    // Battery outline with its fill.
    const int bx = right - 18, by = y + 2;
    gfx::RoundOutline(bx, by, 16, 9, 2, look::kMuted);
    gfx::Fill(bx + 16, by + 3, 2, 3, look::kMuted);
    const int fill = battery_percent > 0 ? std::max(1, battery_percent * 12 / 100) : 0;
    gfx::Fill(bx + 2, by + 2, fill, 5, look::kFg);
    // Wi-Fi: three bars by signal, grey when disconnected.
    char ssid[33];
    int rssi = -100;
    const bool link = hw::NetLink(ssid, sizeof(ssid), &rssi);
    const int bars = !link ? 0 : rssi > -60 ? 3 : rssi > -72 ? 2 : 1;
    const int wx = right - 22 - gfx::TextWidth(kFontSmall, text) - 16;
    for (int i = 0; i < 3; ++i) {
        const int h = 3 + i * 3;
        gfx::Fill(wx + i * 4, y + 11 - h, 3, h, i < bars ? look::kFg : look::kBorder);
    }
    // While a computer reads the memory, and for some seconds after.
    if (ctx::Reading()) {
        const char* const mark = T("memory in use", "记忆使用中");
        const int w = look::PillWidth(mark);
        look::Pill(wx - 10 - w, y - 3, mark, look::Badge::kOutline);
    }
}

// The state the big smiley shows, from voice first, then the inbox.
const char* SmileyState() {
    const voice::Status v = voice::Get();
    switch (v.mode) {
        case voice::Mode::kTalk:
        case voice::Mode::kListen:
        case voice::Mode::kConversation:
            if (v.replying) return "speak";
            if (v.busy && !v.hearing) return "think";
            return "listen";
        case voice::Mode::kCapture:
        case voice::Mode::kMessage:
            return "rec";
        case voice::Mode::kIdle:
            break;
    }
    const tasks::Summary s = tasks::Summarize();
    if (s.ask) return "ask";
    if (s.working) return "work";
    return "idle";
}

void Headline(char* out, size_t n) {
    const int h = tasks::Headline();
    if (h >= 0) {
        const tasks::Task& t = tasks::At(h);
        if (t.status == tasks::Status::kTodo) {
            char due[24];
            FormatDue(t.due, due, sizeof(due));
            std::snprintf(out, n, "%s%s%s", t.fired ? T("Reminder · ", "提醒 · ") : due, t.fired || !due[0] ? "" : " · ",
                          t.title);
            return;
        }
        std::snprintf(out, n, "%s · %s", tasks::StatusLabel(t.status), t.title);
        return;
    }
    std::snprintf(out, n, "%s", T("Nothing pending", "没有待处理的事"));
}

void SummaryLine(char* out, size_t n) {
    const tasks::Summary s = tasks::Summarize();
    if (!s.working && !s.ask && !s.done_unread && !s.todo) {
        std::snprintf(out, n, "%s",
                      voice::Configured() ? T("Ready to talk", "随时可以说话") : T("AI service not configured", "未配置 AI 服务"));
        return;
    }
    char* p = out;
    size_t left = n;
    auto add = [&](const char* label, int count) {
        if (!count) return;
        const int w = std::snprintf(p, left, "%s%s %d", p == out ? "" : " · ", label, count);
        if (w > 0 && static_cast<size_t>(w) < left) {
            p += w;
            left -= w;
        }
    };
    add(hero::Reply(), s.ask);
    add(hero::Results(), s.done_unread);
    add(hero::Working(), s.working);
    add(hero::Todo(), s.todo);
}

// Smiley player shared by the lock screen, home and the voice page; it keeps
// its state between pages so the face never jumps.
uianim::Player* face = nullptr;
const char* face_state = "";

// Plays `state`, chaining wake -> idle and keeping a terminal frame.
bool FaceUpdate(float dt) {
    const char* want = SmileyState();
    if (std::strcmp(face_state, "wake") == 0 || std::strcmp(face_state, "happy") == 0) {
        if (face->Settled() && std::strcmp(want, "idle") == 0) {
            face_state = "idle";
            face->Play("idle", true);
            return true;
        }
        if (std::strcmp(want, "idle") != 0 && std::strcmp(want, face_state) != 0) {
            face_state = want;
            face->Play(want, true);
            return true;
        }
    } else if (std::strcmp(want, face_state) != 0 && std::strcmp(face_state, "unlock") != 0) {
        face_state = want;
        face->Play(want, true);
        return true;
    }
    return face->Update(dt);
}

void FacePlay(const char* state) {
    face_state = state;
    face->Play(state, true);
}

// ------------------------------------------------------------- signals ----
// What the lock screen and home show as icons instead of words: each open
// matter is one icon with its count, and can be opened for a closer look.

enum class Sig : uint8_t { kRec, kMessages, kTodo, kBell, kAlarm, kCloud, kUpdate, kOffline, kBattery };

struct Signal {
    Sig kind;
    int count;   // 0: no number
};

constexpr int kMaxSignals = 6;
bool demo_signals = false;   // console "uidemo signals": a fixed set for layout checks

int CollectSignals(Signal* out) {
    int n = 0;
    if (demo_signals) {
        const Signal demo[] = {{Sig::kMessages, 3}, {Sig::kTodo, 2}, {Sig::kCloud, 1}, {Sig::kUpdate, 0}, {Sig::kBell, 1}};
        for (const Signal& s : demo) out[n++] = s;
        return n;
    }
    auto add = [&](Sig kind, int count) {
        if (n < kMaxSignals) out[n++] = {kind, count};
    };
    const voice::Status v = voice::Get();
    const tasks::Summary s = tasks::Summarize();
    if (v.mode == voice::Mode::kCapture) add(Sig::kRec, 0);
    if (const int unread = store::UnreadTotal()) add(Sig::kMessages, unread);
    if (const int open = s.ask + s.done_unread + s.todo) add(Sig::kTodo, open);
    if (s.fired) add(Sig::kBell, s.fired);
    char next_alarm[8];
    alarms::NextClockText(next_alarm, sizeof(next_alarm));
    if (next_alarm[0]) add(Sig::kAlarm, 0);
    const rec::Progress rp = rec::GetProgress();
    if (const int cloud = s.working + rp.queued + (rp.id[0] ? 1 : 0)) add(Sig::kCloud, cloud);
    const ota::Phase op = ota::Get().phase;
    if (op == ota::Phase::kAvailable || op == ota::Phase::kInstalling || op == ota::Phase::kReady) add(Sig::kUpdate, 0);
    char ssid[33];
    int rssi = 0;
    if (!hw::NetLink(ssid, sizeof(ssid), &rssi)) add(Sig::kOffline, 0);
    if (battery_percent >= 0 && battery_percent < 15) add(Sig::kBattery, battery_percent);
    return n;
}

const uint8_t* SignalIcon(Sig k) {
    switch (k) {
        case Sig::kRec: return kIconRec;
        case Sig::kMessages: return kIconMessage;
        case Sig::kTodo: return kIconTodo;
        case Sig::kBell: return kIconBell;
        case Sig::kAlarm: return kIconAlarm;
        case Sig::kCloud: return kIconCloud;
        case Sig::kUpdate: return kIconUpdate;
        case Sig::kOffline: return kIconWifiOff;
        case Sig::kBattery: return kIconBatteryLow;
    }
    return kIconSummary;
}

const uint8_t* SignalIconBig(Sig k) {
    switch (k) {
        case Sig::kRec: return kIconRecBig;
        case Sig::kMessages: return kIconMessageBig;
        case Sig::kTodo: return kIconTodoBig;
        case Sig::kBell: return kIconBellBig;
        case Sig::kAlarm: return kIconAlarmBig;
        case Sig::kCloud: return kIconCloudBig;
        case Sig::kUpdate: return kIconUpdateBig;
        case Sig::kOffline: return kIconWifiOffBig;
        case Sig::kBattery: return nullptr;
    }
    return nullptr;
}

// Recording is the one signal in brand red (it is live); the rest are text-coloured.
gfx::Color SignalColor(Sig k) { return k == Sig::kRec ? look::kPrimary : k == Sig::kOffline ? look::kMuted : look::kFg; }

const char* SignalWord(Sig k) {
    switch (k) {
        case Sig::kRec: return hero::Recording();
        case Sig::kMessages: return hero::Unread();
        case Sig::kTodo: return hero::Todo();
        case Sig::kBell: return hero::Reminder();
        case Sig::kAlarm: {
            // The word is the next alarm's time.
            static char text[24];
            char next[8];
            alarms::NextClockText(next, sizeof(next));
            std::snprintf(text, sizeof(text), "%s %s", T("Alarm", "闹钟"), next);
            return text;
        }
        case Sig::kCloud: return hero::Cloud();
        case Sig::kUpdate: return hero::Update();
        case Sig::kOffline: return hero::Offline();
        case Sig::kBattery: return hero::Battery();
    }
    return "";
}

// Opens the page behind a signal (defined after the pages).
void OpenSignal(Sig kind);
void UnlockTo(Sig kind);

// The hold-▲ gesture shared by the lock screen and the peek: a progress bar
// along the bottom edge (shadcn Progress).
void DrawHoldBar(float p, int dy = 0) {
    if (p <= 0.0f) return;
    look::Progress(look::kInset, gfx::kHeight - 12 + dy, gfx::kWidth - 2 * look::kInset, 4, p);
}

// The date line: "Tue, Dec 8" or "12月8日 周二".
void FormatDate(const struct tm& t, char* out, size_t size) {
    if (i18n::Zh()) {
        std::snprintf(out, size, "%d月%d日 %s", t.tm_mon + 1, t.tm_mday, hero::kWeekdays[t.tm_wday].zh);
    } else {
        std::snprintf(out, size, "%s, %s %d", hero::kWeekdays[t.tm_wday].en, hero::kMonths[t.tm_mon], t.tm_mday);
    }
}

// Text fading in: the colour from the background toward `to` (no alpha on
// glyphs, and the background is black).
gfx::Color Fade(gfx::Color to, float a) {
    a = std::clamp(a, 0.0f, 1.0f);
    const int r = ((to >> 11) & 31) * a, g = ((to >> 5) & 63) * a, b = (to & 31) * a;
    return static_cast<gfx::Color>((r << 11) | (g << 5) | b);
}

// ---------------------------------------------------------------- peek ----
// A full-screen look at one signal from the lock screen: its icon and word
// in large type, the count, and up to three lines. Holding ▲ unlocks
// straight into the matter; B goes back. Opens as a modal does on
// transitions.dev: 250 ms, rising 8 px while it fades in.

class PeekPage : public ui::Page {
public:
    const char* Name() const override { return "peek"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return ScreenTimeoutMs(); }
    bool CursorVisible() const override { return false; }

    void Open(const Signal& s) {
        signal_ = s;
        lines_ = 0;
        held_ = 0;
        Fill();
    }

    void Enter() override {
        clock_ = 0.0f;
        fx::Play(fx::Cue::kAccent, 0x404040);
    }

    bool Update(float dt) override {
        bool changed = clock_ < look::kFast;
        clock_ += dt;
        if (held_) {
            if (hw::InputKeysDown() & hw::kKeyUp) {
                const float p = std::min(1.0f, static_cast<float>(esp_timer_get_time() - held_) / kUnlockUs);
                fx::UnlockProgress(p);
                if (p >= 1.0f) {
                    held_ = 0;
                    fx::UnlockProgress(-1.0f);
                    UnlockTo(signal_.kind);
                    return true;
                }
            } else {
                held_ = 0;
                fx::UnlockProgress(-1.0f);
            }
            changed = true;
        }
        return changed;
    }

    void Draw() override {
        const float e = look::EaseOut(clock_ / look::kFast);
        const int rise = static_cast<int>((1.0f - e) * look::kTravel);
        const gfx::Color fg = Fade(look::kFg, e), muted = Fade(look::kMuted, e);
        // Icon, word, count.
        const int y = 22 + rise;
        int x = look::kInset;
        if (const uint8_t* big = SignalIconBig(signal_.kind)) {
            gfx::Mask(x, y, ANET_BIG_ICON_SIZE, ANET_BIG_ICON_SIZE, big, Fade(SignalColor(signal_.kind), e));
            x += ANET_BIG_ICON_SIZE + 12;
        }
        const char* word = SignalWord(signal_.kind);
        gfx::Text(kFontBig, x, y + (ANET_BIG_ICON_SIZE - kFontBig.height) / 2, word, fg);
        x += gfx::TextWidth(kFontBig, word) + 10;
        if (signal_.count && e > 0.5f) look::Count(x, y + (ANET_BIG_ICON_SIZE - 16) / 2, signal_.count);
        look::Separator(look::kInset, y + ANET_BIG_ICON_SIZE + 10, gfx::kWidth - 2 * look::kInset);
        // Lines.
        for (int i = 0; i < lines_; ++i) {
            const int ly = y + ANET_BIG_ICON_SIZE + 20 + i * 24;
            gfx::TextFit(kFontUi, look::kInset, ly, text_[i], gfx::kWidth - 2 * look::kInset, i ? muted : fg);
        }
        DrawHoldBar(held_ ? static_cast<float>(esp_timer_get_time() - held_) / kUnlockUs : 0.0f);
    }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (event.key == hw::kKeyUp) {
            if (event.pressed && signal_.kind != Sig::kBattery) held_ = esp_timer_get_time();
            return true;
        }
        if (event.key == hw::kKeyActB || event.key == hw::kKeyPwrB) {
            if (!event.pressed) ui::Pop();
            return true;
        }
        return true;   // nothing else acts on a locked card
    }

private:
    void Add(const char* text) {
        if (lines_ < 3) std::snprintf(text_[lines_++], sizeof(text_[0]), "%s", text);
    }

    void Fill() {
        char line[72];
        switch (signal_.kind) {
            case Sig::kRec: {
                const voice::Status v = voice::Get();
                char d[16];
                FormatDuration(v.elapsed_ms, d, sizeof(d));
                std::snprintf(line, sizeof(line), T("Recorded %s", "已录 %s"), d);
                Add(line);
                Add(v.archive ? T("Saved to the TF card", "保存在 TF 卡") : T("No TF card: transcription only", "未插 TF 卡，仅在线转写"));
                break;
            }
            case Sig::kMessages:
                for (int i = 0; i < store::ContactCount() && lines_ < 3; ++i) {
                    store::Contact c{};
                    if (!store::ContactAt(i, &c) || !c.unread) continue;
                    std::snprintf(line, sizeof(line), T("%s · %d new", "%s · %d 条"), c.name[0] ? c.name : c.card, c.unread);
                    Add(line);
                }
                break;
            case Sig::kTodo:
            case Sig::kBell:
            case Sig::kCloud:
                for (int i = 0; i < tasks::Count() && lines_ < 3; ++i) {
                    const tasks::Task& t = tasks::At(i);
                    const bool fits = signal_.kind == Sig::kCloud ? t.status == tasks::Status::kWorking
                                      : signal_.kind == Sig::kBell ? (t.status == tasks::Status::kTodo && t.fired)
                                                                   : (t.status == tasks::Status::kAsk || t.unread ||
                                                                      t.status == tasks::Status::kTodo);
                    if (fits) Add(t.title);
                }
                if (signal_.kind == Sig::kCloud) {
                    const rec::Progress p = rec::GetProgress();
                    if (p.id[0]) {
                        std::snprintf(line, sizeof(line), T("Recording: %d of %d parts", "录音 %d / %d 段"),
                                      p.segments_done, p.segments_total);
                        Add(line);
                    }
                    if (p.queued) {
                        std::snprintf(line, sizeof(line), T("%d recordings queued", "%d 条录音等待整理"), p.queued);
                        Add(line);
                    }
                }
                break;
            case Sig::kUpdate: {
                const ota::Status st = ota::Get();
                std::snprintf(line, sizeof(line), "%s → %s", st.current, st.available[0] ? st.available : "?");
                Add(line);
                Add(st.phase == ota::Phase::kReady        ? T("Downloaded; applies on restart", "已下载，重启后生效")
                    : st.phase == ota::Phase::kInstalling ? T("Downloading", "正在下载")
                                                          : T("Available", "可以更新"));
                break;
            }
            case Sig::kOffline:
                Add(hw::NetHasCredentials() ? T("No saved network in range", "已保存的网络都不在范围内")
                                            : T("No Wi-Fi saved", "还没有保存 Wi-Fi"));
                break;
            case Sig::kBattery:
                std::snprintf(line, sizeof(line), T("%d%% remaining", "剩余 %d%%"), battery_percent);
                Add(line);
                break;
            case Sig::kAlarm: {
                char next[8];
                alarms::NextClockText(next, sizeof(next));
                std::snprintf(line, sizeof(line), T("Next alarm at %s", "下一个闹钟 %s"), next);
                Add(line);
                std::snprintf(line, sizeof(line), T("Standby: %s", "待机：%s"), standby::Name(standby::Get()));
                Add(line);
                break;
            }
        }
    }

    Signal signal_{};
    char text_[3][64] = {};
    int lines_ = 0;
    int64_t held_ = 0;
    float clock_ = 0.0f;
};

PeekPage peek_page;

// ---------------------------------------------------------------- lock ----
// Standby: the face lives on the left and moves on its own; the time, the
// date and the open matters as icons on the right, centred on the screen's
// height. No instructions: hold ▲ to unlock (a bar fills along the bottom),
// ◀ ▶ pick an icon, A or Start looks at it, hold A to talk.

class LockPage : public ui::Page {
public:
    const char* Name() const override { return "lock"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return unlocking_ ? 0 : ScreenTimeoutMs(); }
    bool CursorVisible() const override { return false; }

    void Enter() override {
        exit_.Snap(0.0f);
        unlocking_ = false;
        up_down_ = 0;
        minute_ = Minute();
        signals_at_ = 0;
    }

    void Woken(power::Reason reason) {
        exit_.Snap(0.0f);
        unlocking_ = false;
        up_down_ = 0;
        minute_ = Minute();
        selected_ = -1;
        signals_at_ = 0;
        if (reason == power::Reason::kMotion || reason == power::Reason::kKey || reason == power::Reason::kBoot) {
            FacePlay("wake");
        }
        next_whim_ = esp_timer_get_time() + 12000000;
    }

    bool Update(float dt) override {
        bool changed = false;
        only_face_ = true;
        clock_ += dt;
        const int minute = Minute();
        if (minute != minute_) {
            minute_ = minute;
            changed = true;
            only_face_ = false;
        }
        if (swap_ < look::kQuick * 2) {
            swap_ += dt;
            changed = true;
            only_face_ = false;
        }
        const int64_t now = esp_timer_get_time();
        // Signals: on a change, or twice a second.
        if (tasks::TakeChanged() || voice_dirty.exchange(false) || now - signals_at_ > 500000) {
            signals_at_ = now;
            Signal fresh[kMaxSignals];
            const int n = CollectSignals(fresh);
            bool same = n == count_;
            for (int i = 0; same && i < n; ++i) same = fresh[i].kind == signals_[i].kind && fresh[i].count == signals_[i].count;
            if (!same) {
                std::memcpy(signals_, fresh, sizeof(Signal) * n);
                count_ = n;
                if (selected_ >= count_) selected_ = count_ - 1;
                changed = true;
                only_face_ = false;
            }
        }
        if (selected_ >= 0 && now - selected_at_ > 8000000) {   // the pick lapses after a while
            Select(-1);
            changed = true;
            only_face_ = false;
        }
        if (up_down_ && !unlocking_) {
            if (hw::InputKeysDown() & hw::kKeyUp) {
                const float p = std::min(1.0f, static_cast<float>(now - up_down_) / kUnlockUs);
                face_state = "unlock";
                face->Progress("unlock", p);
                fx::UnlockProgress(p);
                changed = true;
                only_face_ = false;
                if (p >= 1.0f) Unlock();
            } else {
                up_down_ = 0;
                face_state = "";
                fx::UnlockProgress(-1.0f);
                changed = true;
                only_face_ = false;
            }
        } else {
            // A whim now and then: the face is alive, not a picture.
            if (now > next_whim_ && std::strcmp(face_state, "idle") == 0) {
                next_whim_ = now + 18000000 + (esp_random() % 16000000);
                FacePlay("happy");
            }
            changed |= FaceUpdate(dt);
            if (DriftX() != drawn_dx_ || DriftY() != drawn_dy_) changed = true;
        }
        if (unlocking_) {
            changed = true;
            only_face_ = false;
            exit_.Step(dt, 0.30f, 1.0f);
            if (exit_.value > 0.97f) {
                unlocking_ = false;
                ui::Pop(false);
            }
        }
        return changed;
    }

    bool PartialDirty(Rect* r) const override {
        if (!only_face_) return false;
        *r = {kFaceX - kDriftX - 1, kFaceY - kDriftY - 1 + Offset(), kFace + 2 * kDriftX + 2, kFace + 2 * kDriftY + 2};
        return true;
    }

    void Draw() override {
        const int dy = Offset();
        drawn_dx_ = DriftX();
        drawn_dy_ = DriftY();
        face->Draw(kFaceX + drawn_dx_, kFaceY + drawn_dy_ + dy);
        // The right column (time, date or the picked icon's word, icons) is
        // centred on the screen's height, whatever it holds.
        char text[40];
        struct tm t;
        const bool dated = LocalTime(&t);
        const bool line = selected_ >= 0 || dated;
        constexpr int kClockH = 46, kLineH = 26, kIconsH = 22, kGapA = 6, kGapB = 16;
        const int height = kClockH + (line ? kGapA + kLineH : 0) + (count_ ? kGapB + kIconsH : 0);
        int y = (gfx::kHeight - height) / 2 + dy;
        FormatClock(text, sizeof(text));
        // Inter's figures sit low in the line box: lift the clock to its ink.
        gfx::Text(kFontClock, kRightX - 3, y - 12, text, look::kFg);
        y += kClockH;
        if (line) {
            y += kGapA;
            // transitions.dev text swap: the new line rises 4 px as it fades in.
            const float e = look::EaseInOut(std::min(1.0f, swap_ / look::kQuick));
            const int lift = static_cast<int>((1.0f - e) * 4);
            if (selected_ >= 0) {
                const Signal& s = signals_[selected_];
                const char* word = SignalWord(s.kind);
                gfx::Text(kFontBig, kRightX, y + lift + (kLineH - kFontBig.height) / 2, word, Fade(look::kFg, e));
                if (s.count && s.kind != Sig::kBattery) {
                    look::Count(kRightX + gfx::TextWidth(kFontBig, word) + 8, y + lift + (kLineH - 16) / 2, s.count);
                }
            } else {
                FormatDate(t, text, sizeof(text));
                gfx::Text(kFontUi, kRightX, y + lift + (kLineH - kFontUi.height) / 2, text, Fade(look::kMuted, e));
            }
            y += kLineH;
        }
        // Open matters as icons.
        if (count_) {
            y += kGapB;
            for (int i = 0; i < count_; ++i) {
                const Signal& s = signals_[i];
                look::StatusIcon(kRightX + 2 + i * 34, y, SignalIcon(s.kind), s.kind == Sig::kBattery ? 0 : s.count,
                                 i == selected_, SignalColor(s.kind));
            }
        }
        DrawHoldBar(up_down_ ? static_cast<float>(esp_timer_get_time() - up_down_) / kUnlockUs : 0.0f, dy);
    }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (unlocking_) return true;
        if (event.key == hw::kKeyUp) {
            if (event.pressed) up_down_ = esp_timer_get_time();
            return true;
        }
        if (event.key == hw::kKeyLeft || event.key == hw::kKeyRight) {
            if (!event.pressed) return true;
            if (count_ == 0) {
                ui::Bump(event.key == hw::kKeyLeft ? -4 : 4, 0);
                return true;
            }
            const int step = event.key == hw::kKeyRight ? 1 : -1;
            Select(selected_ < 0 ? (step > 0 ? 0 : count_ - 1) : (selected_ + step + count_) % count_);
            fx::Play(fx::Cue::kAccent, 0x404040);
            return true;
        }
        if (event.key == hw::kKeyDown) {
            if (event.pressed && selected_ >= 0) Select(-1);
            return true;
        }
        if (!event.pressed) {
            const bool look_closer = event.key == hw::kKeyActA || event.key == hw::kKeyPwrA;
            if (look_closer && selected_ >= 0) {
                peek_page.Open(signals_[selected_]);
                selected_at_ = esp_timer_get_time();
                ui::Push(&peek_page);
            } else if (event.key == hw::kKeyActA) {
                voice::Listen();
            } else if (event.key == hw::kKeyActB || event.key == hw::kKeyPwrB) {
                if (selected_ >= 0) Select(-1);
                else power::RequestSleep();
            }
            return true;
        }
        return true;
    }

private:
    static constexpr int kFace = 76;   // the face's native size: drawn 1:1, sharp
    static constexpr int kFaceX = 22;
    static constexpr int kFaceY = (gfx::kHeight - kFace) / 2;
    static constexpr int kDriftX = 5;
    static constexpr int kDriftY = 4;
    static constexpr int kRightX = 132;

    int Offset() const { return -static_cast<int>(std::lround(exit_.value * gfx::kHeight)); }
    int DriftX() const { return static_cast<int>(std::lround(kDriftX * std::sin(clock_ * 0.70f))); }
    int DriftY() const { return static_cast<int>(std::lround(kDriftY * std::sin(clock_ * 1.05f + 1.0f))); }

    void Select(int index) {
        if (index == selected_) return;
        selected_ = index;
        selected_at_ = esp_timer_get_time();
        swap_ = 0.0f;
    }

    void Unlock() {
        unlocking_ = true;
        up_down_ = 0;
        fx::UnlockProgress(-1.0f);
        fx::Play(fx::Cue::kUnlock);
        FacePlay("happy");
        exit_.target = 1.0f;
        std::printf("HC card unlock\n");
    }

    ui::Spring exit_;
    bool unlocking_ = false;
    bool only_face_ = false;
    int64_t up_down_ = 0;
    int minute_ = -1;
    float clock_ = 0.0f;
    float swap_ = 1.0f;
    int drawn_dx_ = 0, drawn_dy_ = 0;
    int64_t next_whim_ = 0;
    Signal signals_[kMaxSignals] = {};
    int count_ = 0;
    int selected_ = -1;
    int64_t selected_at_ = 0;
    int64_t signals_at_ = 0;
};

LockPage lock_page;

// --------------------------------------------------------------- voice ----

class VoicePage : public ui::Page {
public:
    const char* Name() const override { return "voice"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return ScreenTimeoutMs(); }
    bool FadeTransition() const override { return true; }

    void Enter() override {
        idle_since_ = 0;
        reply_id_ = ~0u;
        volume_until_ = 0;
        level_at_ = 0;
        for (float& l : levels_) l = 0.0f;
        body_.SetText("");
        shown_ = pending_ = Phase::kReady;
        shown_at_ = pending_at_ = esp_timer_get_time();
        swap_ = 1.0f;
    }

    bool Update(float dt) override {
        const voice::Status v = voice::Get();
        const int64_t now = esp_timer_get_time();
        clock_ += dt;
        bool changed = voice_dirty.exchange(false);
        // A new answer: large type, following the voice.
        if (v.reply_id != reply_id_ && v.reply[0]) {
            reply_id_ = v.reply_id;
            body_.SetText(v.reply);
            body_.SetAuto(true, false);
            changed = true;
        }
        // The state shown changes only once the new one has held for a
        // moment: a breath between words, or a click the gate refuses, no
        // longer flips the page between listening and thinking.
        const Phase raw = RawPhase(v);
        if (raw != pending_) {
            pending_ = raw;
            pending_at_ = now;
        }
        if (pending_ != shown_) {
            const bool at_once = pending_ == Phase::kAnswering || pending_ == Phase::kDone;
            const int64_t hold = at_once ? 0 : pending_ == Phase::kThinking ? 250000 : 150000;
            if (now - pending_at_ >= hold && (at_once || now - shown_at_ >= 400000)) {
                shown_ = pending_;
                shown_at_ = now;
                swap_ = 0.0f;
                changed = true;
            }
        }
        if (swap_ < look::kQuick) {
            swap_ += dt;
            changed = true;
        }
        if (!ShowsReply(v)) changed |= FaceUpdate(dt);
        if (ShowsReply(v)) {
            if (v.replying) {
                const float total_ms = v.total_ms ? static_cast<float>(v.total_ms)
                                                  : std::max(1, body_.Lines()) * 9.0f * 240.0f;
                body_.Follow(std::min(1.0f, (v.played_ms + 500.0f) / std::max(1.0f, total_ms)));
            } else {
                body_.Follow(-1.0f);
            }
            changed |= body_.Update(dt);
        }
        // The voice line: what the microphone hears, or the answer's voice
        // (one step per 60 ms).
        if (now - level_at_ > 60000) {
            level_at_ = now;
            std::memmove(levels_, levels_ + 1, sizeof(levels_) - sizeof(levels_[0]));
            float level = 0.0f;
            if (shown_ == Phase::kAnswering) level = std::clamp(v.play_level, 0.0f, 1.0f);
            else if (shown_ == Phase::kReady || shown_ == Phase::kHearing) level = std::clamp((v.level_db + 58.0f) / 46.0f, 0.0f, 1.0f);
            levels_[kBars - 1] = level;
            changed |= !ShowsReply(v);
        }
        if (shown_ == Phase::kThinking) changed = true;   // the line's sweep
        if (volume_until_ && now > volume_until_) {
            volume_until_ = 0;
            changed = true;
        }
        // Leave the answer readable, longer when it is long.
        if (v.mode == voice::Mode::kIdle && !v.busy && !v.replying) {
            if (!idle_since_) idle_since_ = now;
            const int64_t linger = body_.Overflows() ? 4000000 + body_.Lines() * 1500000LL : 6000000;
            if (now - idle_since_ > linger) ui::Pop();
        } else {
            idle_since_ = 0;
        }
        if (v.mode == voice::Mode::kCapture && ui::TopPage() == this) ui::Pop();
        return changed;
    }

    void Draw() override {
        const voice::Status v = voice::Get();
        if (ShowsReply(v)) {
            DrawReply(v);
            DrawVolume();
            return;
        }
        // The face where the lock screen has it; the state in display type
        // at the right, one line of guidance, what was heard, and the voice
        // line at the bottom.
        if (face) face->Draw(kFaceX, kFaceY);
        const float e = look::EaseInOut(std::min(1.0f, swap_ / look::kQuick));
        const int lift = static_cast<int>((1.0f - e) * 4);
        const char* title = hero::Voice(hero::VoiceWord::kListening);
        const char* hint = T("Speak now", "请说话");
        switch (shown_) {
            case Phase::kReady:
                hint = v.mode == voice::Mode::kConversation ? T("Ask a follow-up, or B to end", "可继续提问，按 B 结束")
                       : v.note[0]                          ? v.note
                                                            : T("Speak now", "请说话");
                break;
            case Phase::kHearing:
                hint = T("Sends after a pause", "停顿后自动发送");
                break;
            case Phase::kThinking:
                title = hero::Voice(hero::VoiceWord::kThinking);
                hint = T("B to cancel", "按 B 取消");
                break;
            case Phase::kAnswering:
                title = hero::Voice(hero::VoiceWord::kAnswering);
                hint = T("B to stop", "按 B 停止");
                break;
            case Phase::kDone:
                title = hero::Voice(v.note[0] ? hero::VoiceWord::kNoAnswer : hero::VoiceWord::kNoSpeech);
                hint = v.note[0] ? v.note : T("Hold A to speak again", "按住 A 再说一句");
                break;
        }
        const int room = gfx::kWidth - kRightX - look::kInset;
        const anet_font_t& display = gfx::TextWidth(kFontHero, title) <= room ? kFontHero : kFontBig;
        gfx::Text(display, kRightX, kTitleY + lift, title, Fade(look::kFg, e));
        if (v.transcript[0] && (shown_ == Phase::kThinking || shown_ == Phase::kAnswering)) {
            // What was heard takes the guidance line while it is answered
            // (the last two lines).
            const anet_font_t& font = readfont::Get();
            gfx::Span lines[6];
            const int n = gfx::Wrap(font, room, v.transcript, lines, 6);
            const int first = std::max(0, n - 2);
            for (int i = first; i < n; ++i) {
                gfx::TextSpan(font, kRightX, kHintY - 4 + lift + (i - first) * (font.height + 2), v.transcript, lines[i],
                              Fade(look::kMuted, e));
            }
        } else {
            gfx::TextFit(kFontUi, kRightX, kHintY + lift, hint, room, Fade(look::kMuted, e));
        }
        DrawVoiceLine();
        DrawVolume();
    }

    bool HandleKey(const hw::KeyEvent& event) override {
        idle_since_ = 0;
        if (!event.pressed) {
            if (event.key == hw::kKeyActB || event.key == hw::kKeyPwrB) {
                voice::Stop();
                ui::Pop();
            }
            return true;
        }
        if (event.key == hw::kKeyUp || event.key == hw::kKeyDown) {
            voice::SetVolume(voice::Volume() + (event.key == hw::kKeyUp ? 1 : -1));
            fx::Play(fx::Cue::kVolume, voice::Volume());
            volume_until_ = esp_timer_get_time() + 1500000;
            voice_dirty = true;
        } else if (event.key == hw::kKeyRight || event.key == hw::kKeyLeft) {
            const int before = body_.First();
            body_.Scroll(event.key == hw::kKeyRight ? pager::kVisibleLines - 1 : -(pager::kVisibleLines - 1));
            if (body_.First() == before) ui::Bump(event.key == hw::kKeyLeft ? 4 : -4, 0);
            voice_dirty = true;
        }
        return true;
    }

private:
    enum class Phase : uint8_t { kReady, kHearing, kThinking, kAnswering, kDone };
    static constexpr int kBars = 26;
    static constexpr int kFaceX = 22;                       // as on the lock screen
    static constexpr int kFaceY = (gfx::kHeight - 76) / 2;
    static constexpr int kRightX = 124;
    // The right column centres on the face: title, a line, the voice line.
    static constexpr int kTitleY = 30;
    static constexpr int kHintY = 68;
    static constexpr int kLineY = 136;                      // the voice line's middle

    static Phase RawPhase(const voice::Status& v) {
        if (v.replying) return Phase::kAnswering;
        if (v.mode == voice::Mode::kIdle) return v.busy ? Phase::kThinking : Phase::kDone;
        if (v.hearing) return Phase::kHearing;
        if (v.busy) return Phase::kThinking;
        return Phase::kReady;
    }

    bool ShowsReply(const voice::Status& v) const {
        if (!v.reply[0]) return false;
        return shown_ == Phase::kAnswering || shown_ == Phase::kDone ||
               (shown_ == Phase::kReady && v.mode == voice::Mode::kConversation);
    }

    // One line of capsules, mirrored about its middle. Listening: the
    // microphone's level, bright once speech is being recorded. Thinking: a
    // soft sweep. Answering: the voice of the answer. No other ornament.
    void DrawVoiceLine() const {
        constexpr int kPitch = 7;
        constexpr int kHalfMax = 12;
        for (int i = 0; i < kBars; ++i) {
            const int x = kRightX + i * kPitch;
            if (x + 3 > gfx::kWidth - look::kInset) break;
            int half = 1;
            gfx::Color c = look::kFaint;
            switch (shown_) {
                case Phase::kReady:
                    half = 1 + static_cast<int>(levels_[i] * kHalfMax * 0.6f);
                    c = look::kFaint;
                    break;
                case Phase::kHearing:
                case Phase::kAnswering:
                    half = 1 + static_cast<int>(levels_[i] * kHalfMax);
                    c = levels_[i] > 0.12f ? look::kFg : look::kFaint;
                    break;
                case Phase::kThinking: {
                    const float head = std::fmod(clock_ / 1.2f, 1.0f) * (kBars + 8) - 4;
                    const float k = std::max(0.0f, 1.0f - std::fabs(i - head) / 4.0f);
                    half = 1 + static_cast<int>(k * 3);
                    c = k > 0.05f ? Fade(look::kFg, 0.35f + 0.65f * k) : look::kFaint;
                    break;
                }
                case Phase::kDone:
                    break;
            }
            gfx::RoundFill(x, kLineY - half, 3, half * 2 + 1, 1, c);
        }
    }

    void DrawReply(const voice::Status& v) {
        char meta[24] = "";
        if (body_.Overflows()) {
            std::snprintf(meta, sizeof(meta), "%d / %d", std::min(body_.Lines(), body_.First() + pager::kVisibleLines),
                          body_.Lines());
        }
        const pager::Tone tone = v.replying ? pager::Tone::kSpeak : pager::Tone::kNeutral;
        pager::DrawHeader(v.replying ? T("Answering", "正在回答") : T("Answer", "回答"), meta, tone, clock_, v.replying);
        // Under the header: how much of the answer has been read out.
        pager::DrawAccent(pager::Tone::kNeutral, clock_);
        if (v.replying && v.total_ms) {
            const float played = std::clamp(static_cast<float>(v.played_ms) / v.total_ms, 0.0f, 1.0f);
            gfx::Fill(0, pager::kHeaderH, static_cast<int>(gfx::kWidth * played), 2, look::kMuted);
        }
        body_.Draw(gfx::kWhite);
        body_.DrawScrollbar();
    }

    void DrawVolume() const {
        const int64_t now = esp_timer_get_time();
        if (!volume_until_ || now >= volume_until_) return;
        // A card over the bottom while the volume changes.
        const int level = voice::Volume();
        constexpr int kY = 128, kH = 36;
        look::Card(look::kInset, kY, gfx::kWidth - 2 * look::kInset, kH);
        const char* label = T("Volume", "音量");
        const int text_y = kY + (kH - kFontUi.height) / 2;
        gfx::Text(kFontUi, look::kInset + 12, text_y, label, look::kMuted);
        const int x0 = look::kInset + 12 + gfx::TextWidth(kFontUi, label) + 12;
        const int w = gfx::kWidth - look::kInset - 40 - x0;
        look::Progress(x0, kY + kH / 2 - 2, w, 4, static_cast<float>(level) / voice::kVolumeMax);
        char text[8];
        std::snprintf(text, sizeof(text), "%d", level);
        gfx::TextRight(kFontUi, gfx::kWidth - look::kInset - 12, text_y, text, look::kFg);
    }

    pager::Body body_;
    uint32_t reply_id_ = ~0u;
    float levels_[kBars] = {};
    float clock_ = 0.0f;
    float swap_ = 1.0f;
    Phase shown_ = Phase::kReady;
    Phase pending_ = Phase::kReady;
    int64_t shown_at_ = 0;
    int64_t pending_at_ = 0;
    int64_t level_at_ = 0;
    int64_t idle_since_ = 0;
    int64_t volume_until_ = 0;
};

VoicePage voice_page;

// ------------------------------------------------------------- capture ----

class CapturePage : public ui::Page {
public:
    const char* Name() const override { return "capture"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return ScreenTimeoutMs(); }

    bool Update(float dt) override {
        const voice::Status v = voice::Get();
        const uint32_t second = v.elapsed_ms / 1000;
        const bool rec = v.mode == voice::Mode::kCapture;
        const bool structural = voice_dirty.exchange(false) || rec != rec_;
        bool changed = structural || second != second_;
        second_ = second;
        if (rec != rec_) {
            rec_ = rec;
            focus = 0;
        }
        level_ = v.level_db;
        changed |= rec;   // level meter
        partial_ = !structural;
        return changed;
    }

    bool PartialDirty(Rect* r) const override {
        if (!partial_) return false;
        *r = {0, 30, gfx::kWidth, 92};
        return true;
    }

    void Draw() override {
        const voice::Status v = voice::Get();
        look::Header(T("Record", "记录"));
        gfx::TextRight(kFontSmall, gfx::kWidth - look::kInset - 2, look::kHeaderY + 4,
                       v.archive || !rec_ ? T("Saved to the TF card", "保存到 TF 卡") : T("TF card unavailable", "TF 卡不可用"),
                       v.archive || !rec_ ? look::kMuted : look::kFg);
        char d[16];
        FormatDuration(rec_ ? v.elapsed_ms : 0, d, sizeof(d));
        const int w = gfx::TextWidth(kFontClock, d);
        gfx::Text(kFontClock, (gfx::kWidth - w) / 2 + 10, 34, d, rec_ ? gfx::kWhite : gfx::kGray600);
        if (rec_ && (v.elapsed_ms / 600) % 2 == 0) gfx::Disc((gfx::kWidth - w) / 2 - 8, 60, 6, gfx::kRed500);
        char line[64];
        if (rec_) {
            std::snprintf(line, sizeof(line), T("Parts %d · Marks %d · Speech %lu s", "片段 %d · 标记 %d · 说话 %lu 秒"),
                          v.segments, v.marks,
                          static_cast<unsigned long>(v.speech_ms / 1000));
        } else {
            std::snprintf(line, sizeof(line), "%s", T("Local recording; processed when online", "本地录音，结束后联网自动整理"));
        }
        gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 92, line, gfx::kGray400);
        if (rec_) {
            const int bars = std::clamp(static_cast<int>((level_ + 60.0f) * 160.0f / 60.0f), 0, 160);
            gfx::RoundFill(80, 112, 160, 4, 2, gfx::kGray800);
            if (bars) gfx::RoundFill(80, 112, bars, 4, 2, v.speech ? gfx::kWhite : gfx::kGray500);
        }
        if (rec_) {
            ui::DrawButton(Button(0), T("Mark", "标记"), nullptr, 0, this);
            ui::DrawButton(Button(1), T("Stop", "结束"), nullptr, 1, this);
        } else {
            ui::DrawButton(Button(0), T("Start recording", "开始录音"), nullptr, 0, this);
            ui::DrawButton(Button(1), T("Recordings", "录音列表"), nullptr, 1, this);
        }
    }

    int FocusCount() const override { return 2; }
    Rect FocusRect(int index) const override { return Button(index); }
    int FocusRadius(int) const override { return 12; }

    void Activate(int index) override {
        if (!rec_) {
            if (index == 0) voice::ToggleCapture(false);
            else ui::Push(rec_page::List());
        } else if (index == 0) {
            voice::Mark();
        } else {
            voice::ToggleCapture(false);
        }
    }

private:
    Rect Button(int index) const { return {index == 0 ? 40 : 166, 126, 114, 36}; }
    uint32_t second_ = 0;
    bool rec_ = false;
    bool partial_ = false;
    float level_ = -90.0f;
};

CapturePage capture_page;

// --------------------------------------------------------------- inbox ----

class TaskPage : public ui::Page {
public:
    const char* Name() const override { return "task"; }
    uint32_t IdleTimeoutMs() const override { return ScreenTimeoutMs(); }
    gfx::Color Background() const override { return gfx::kBlack; }

    void Open(const char* id) {
        std::snprintf(id_, sizeof(id_), "%s", id);
        tasks::MarkRead(id);
    }

    bool Update(float) override { return tasks::TakeChanged() || voice_dirty.exchange(false); }

    void Draw() override {
        const int i = tasks::Find(id_);
        if (i < 0) {
            gfx::TextCentered(kFontUi, gfx::kWidth / 2, 76, T("Item deleted", "此项已删除"), gfx::kGray500);
            return;
        }
        const tasks::Task& t = tasks::At(i);
        const gfx::Color chip = t.status == tasks::Status::kAsk ? gfx::kRed500 : gfx::kGray800;
        const char* label = tasks::StatusLabel(t.status);
        const int cw = gfx::TextWidth(kFontSmall, label) + 14;
        gfx::RoundFill(24, 14, cw, 18, 9, chip);
        gfx::Text(kFontSmall, 31, 16, label, gfx::kWhite);
        char when[40] = "";
        if (t.status == tasks::Status::kTodo && t.due) {
            char due[24];
            FormatDue(t.due, due, sizeof(due));
            std::snprintf(when, sizeof(when), "%s %s", t.fired ? T("Reminded", "已于") : T("Due", "提醒"), due);
        } else if (t.updated && hw::TimeValid()) {
            const time_t at = t.updated;
            struct tm tm;
            localtime_r(&at, &tm);
            if (i18n::Zh()) {
                std::snprintf(when, sizeof(when), "%d月%d日 %02d:%02d", tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
            } else {
                std::snprintf(when, sizeof(when), "%s %d, %02d:%02d", hero::kMonths[tm.tm_mon], tm.tm_mday, tm.tm_hour,
                              tm.tm_min);
            }
        }
        if (when[0]) gfx::Text(kFontSmall, 24 + cw + 10, 16, when, gfx::kGray400);
        gfx::TextWrap(kFontUi, 24, 40, gfx::kWidth - 48, t.title, gfx::kWhite, 2, 21);
        gfx::TextWrap(kFontUi, 24, 84, gfx::kWidth - 48, t.detail, gfx::kGray300, 3, 19);
        gfx::Text(kFontSmall, 24, 150,
                  t.status == tasks::Status::kTodo ? T("▼ Complete and remove · B Back", "▼ 完成并删除 · B 返回")
                                                   : T("▼ Delete · B Back", "▼ 删除 · B 返回"),
                  gfx::kGray500);
    }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (event.key == hw::kKeyDown && !event.pressed) {
            const int i = tasks::Find(id_);
            const bool todo = i >= 0 && tasks::At(i).status == tasks::Status::kTodo;
            tasks::Remove(id_);
            ui::Toast(todo ? T("Completed", "已完成") : T("Deleted", "已删除"));
            ui::Pop();
            return true;
        }
        return false;
    }

private:
    char id_[24] = "";
};

TaskPage task_page;

class InboxPage : public ui::Page {
public:
    const char* Name() const override { return "inbox"; }
    uint32_t IdleTimeoutMs() const override { return ScreenTimeoutMs(); }
    gfx::Color Background() const override { return gfx::kBlack; }

    bool Update(float) override {
        // Four rows fit; the list pages so the focused row stays visible.
        const int first = std::max(0, std::min(focus - 3, tasks::Count() - 4));
        const bool moved = first != first_;
        first_ = first;
        return tasks::TakeChanged() || moved;
    }

    void Draw() override {
        look::Header(hero::Todo());
        if (tasks::Count() > 4) {
            char page[16];
            std::snprintf(page, sizeof(page), "%d / %d", focus + 1, tasks::Count());
            gfx::TextRight(kFontSmall, gfx::kWidth - look::kInset - 2, look::kHeaderY + 4, page, gfx::kGray500);
        }
        const int n = tasks::Count();
        if (n == 0) {
            gfx::TextCentered(kFontUi, gfx::kWidth / 2, 70, T("No items", "暂无内容"), gfx::kGray500);
            gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 94,
                              T("To-dos, reminders and summaries appear here", "待办、提醒与记录摘要会出现在这里"), gfx::kGray600);
            return;
        }
        for (int i = first_; i < std::min(n, first_ + 4); ++i) {
            const Rect r = Row(i);
            const tasks::Task& t = tasks::At(i);
            ui::DrawTile(r, gfx::kGray900, 10);
            if (t.unread || t.status == tasks::Status::kAsk) gfx::Disc(r.x + 10, r.y + r.h / 2, 3, gfx::kRed500);
            char label[24];
            TaskBadge(t, label, sizeof(label));
            const int lw = gfx::TextWidth(kFontSmall, label);
            gfx::TextFit(kFontUi, r.x + 20, r.y + 7, t.title, r.w - 20 - lw - 20, gfx::kWhite);
            gfx::Text(kFontSmall, r.Right() - 10 - lw, r.y + 9, label,
                      t.status == tasks::Status::kAsk ? gfx::kRed400 : gfx::kGray400);
        }
    }

    int FocusCount() const override { return tasks::Count(); }
    Rect FocusRect(int index) const override { return Row(index); }
    int FocusRadius(int) const override { return 10; }

    void Activate(int index) override {
        if (index < 0 || index >= tasks::Count()) return;
        task_page.Open(tasks::At(index).id);
        ui::Push(&task_page);
    }

private:
    Rect Row(int i) const { return {16, 40 + (i - first_) * 31, gfx::kWidth - 32, 28}; }
    int first_ = 0;
};

InboxPage inbox_page;

// ------------------------------------------------------------ settings ----

void PairAction();

class SettingsPage : public ui::Page {
public:
    const char* Name() const override { return "settings"; }
    uint32_t IdleTimeoutMs() const override { return ScreenTimeoutMs(); }
    gfx::Color Background() const override { return gfx::kBlack; }

    bool Update(float) override {
        if (restart_at_ && esp_timer_get_time() > restart_at_) esp_restart();
        // Keep the focused row in view.
        if (focus < first_) first_ = focus;
        if (focus >= first_ + kVisible) first_ = focus - kVisible + 1;
        const bool scrolled = first_ != drawn_first_;
        const int64_t now = esp_timer_get_time();
        if (scrolled || now - refreshed_ > 2000000) {
            refreshed_ = now;
            return true;
        }
        return false;
    }

    void Draw() override {
        drawn_first_ = first_;
        char text[16];
        std::snprintf(text, sizeof(text), "%d / %d", focus + 1, kRows);
        look::Header(T("Settings", "设置"), text);
        char value[64];
        for (int i = first_; i < std::min<int>(kRows, first_ + kVisible); ++i) {
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, Label(i), look::kFg);
            const int toggle = Toggle(i);
            if (toggle >= 0) {
                look::Switch(r.Right() - 12 - look::kSwitchW, r.y + (r.h - look::kSwitchH) / 2, toggle == 1);
                continue;
            }
            Value(i, value, sizeof(value));
            if (i == kVolume) {
                // The level as a slider (shadcn): track, range, thumb.
                const int w = 70, x0 = r.Right() - 12 - w;
                look::Progress(x0, r.y + r.h / 2 - 2, w, 4, static_cast<float>(voice::Volume()) / voice::kVolumeMax);
                gfx::Disc(x0 + w * voice::Volume() / voice::kVolumeMax, r.y + r.h / 2, 5, look::kFg);
                gfx::TextRight(kFontSmall, x0 - 10, r.y + (r.h - kFontSmall.height) / 2, value, look::kMuted);
            } else {
                gfx::TextRight(kFontSmall, r.Right() - 12, r.y + (r.h - kFontSmall.height) / 2, value, look::kMuted);
            }
        }
        // Scroll indicator.
        if (kRows > kVisible) {
            const int track = kVisible * kRowH;
            const int h = track * kVisible / kRows;
            const int y = kTop + (track - h) * first_ / (kRows - kVisible);
            gfx::RoundFill(gfx::kWidth - 7, y, 3, h, 1, gfx::kGray700);
        }
    }

    int FocusCount() const override { return kRows; }
    Rect FocusRect(int index) const override { return Row(index); }
    int FocusRadius(int) const override { return 9; }

    bool HandleKey(const hw::KeyEvent& event) override {
        // Rows with a value: left and right adjust it in place.
        if (!event.pressed || (event.key != hw::kKeyLeft && event.key != hw::kKeyRight)) return false;
        const int step = event.key == hw::kKeyRight ? 1 : -1;
        switch (focus) {
            case kLanguage:
                ToggleLanguage();
                break;
            case kStyle:
                fx::SetStyle(fx::GetStyle() == fx::Style::kActive ? fx::Style::kQuiet : fx::Style::kActive);
                break;
            case kVolume:
                voice::SetVolume(voice::Volume() + step);
                fx::Play(fx::Cue::kVolume, voice::Volume());
                break;
            case kReadout:
                voice::SetReadout(static_cast<voice::Readout>((static_cast<int>(voice::GetReadout()) + 3 + step) % 3));
                cardsync::MarkDirty();
                break;
            case kScreen:
                screen_choice = std::clamp(screen_choice + step, 0, kScreenChoices - 1);
                SavePref("screen", screen_choice);
                cardsync::MarkDirty();
                break;
            case kLock:
                lock_choice = std::clamp(lock_choice + step, 0, kLockChoices - 1);
                SavePref("lock", lock_choice);
                cardsync::MarkDirty();
                break;
            case kStandby:
                standby::Set(static_cast<standby::Level>(std::clamp(static_cast<int>(standby::Get()) + step, 0, 2)));
                break;
            case kMode:
                memmode::Set(static_cast<memmode::Setting>(std::clamp(static_cast<int>(memmode::Get()) + step, 0, 2)));
                break;
            default:
                return false;
        }
        refreshed_ = 0;
        return true;
    }

    void Activate(int index) override {
        switch (index) {
            case kLanguage:
                ToggleLanguage();
                break;
            case kVolume:
                voice::SetVolume(voice::Volume() >= voice::kVolumeMax ? voice::kVolumeMin : voice::Volume() + 1);
                fx::Play(fx::Cue::kVolume, voice::Volume());
                voice::Say("音量已调整。");
                break;
            case kReadout:
                voice::SetReadout(static_cast<voice::Readout>((static_cast<int>(voice::GetReadout()) + 1) % 3));
                cardsync::MarkDirty();
                break;
            case kScreen:
                screen_choice = (screen_choice + 1) % kScreenChoices;
                SavePref("screen", screen_choice);
                cardsync::MarkDirty();
                break;
            case kLock:
                lock_choice = (lock_choice + 1) % kLockChoices;
                SavePref("lock", lock_choice);
                cardsync::MarkDirty();
                break;
            case kStandby:
                standby::Set(static_cast<standby::Level>((static_cast<int>(standby::Get()) + 1) % 3));
                ui::Toast(standby::Get() == standby::Level::kStandard
                              ? T("Standard: messages arrive at once", "标准：消息即时送达")
                          : standby::Get() == standby::Level::kLong
                              ? T("Long: messages every 30 min; B wakes the card", "长待机：每 30 分钟收消息，按 B 唤醒")
                              : T("Ultra-long: alarms only; B wakes the card", "超长待机：仅保留闹钟，按 B 唤醒"));
                break;
            case kMode:
                memmode::Set(static_cast<memmode::Setting>((static_cast<int>(memmode::Get()) + 1) % 3));
                ui::Toast(memmode::Get() == memmode::Setting::kAuto
                              ? T("Automatic: responsive with a TF card, lean without", "自动：插有 TF 卡时体验优先，否则稳定优先")
                          : memmode::Get() == memmode::Setting::kResponsive
                              ? T("Responsive: voice stays ready after use, using more memory", "体验优先：语音在使用后保持就绪，占用更多内存")
                              : T("Lean: memory is released soon after use; messages come first", "稳定优先：使用后尽快释放内存，消息收发优先"));
                break;
            case kNetwork: {
                const anet::Stats st = anet::GetStats();
                char text[96];
                if (!st.configured) {
                    std::snprintf(text, sizeof(text), "%s",
                                  T("No ANet gateway: pair in ANet Local on the Mac",
                                    "尚未连接 ANet 网关：在 Mac 的 ANet Local 中配对"));
                } else {
                    std::snprintf(text, sizeof(text), T("%s · %d calls since start%s", "%s · 本次开机调用 %d 次%s"),
                                  NetworkName(), st.calls, st.failures ? T(", with failures", "，有失败") : "");
                }
                ui::Toast(text, st.configured && st.failures > 0);
                break;
            }
            case kLights:
                fx::SetLights(!fx::Lights());
                ui::Toast(fx::Lights() ? T("Light feedback on", "灯光反馈已开启") : T("Light feedback off", "灯光反馈已关闭"));
                break;
            case kAvatar:
                ui::Push(avatar_page::Editor());
                break;
            case kStyle:
                fx::SetStyle(fx::GetStyle() == fx::Style::kActive ? fx::Style::kQuiet : fx::Style::kActive);
                ui::Toast(fx::GetStyle() == fx::Style::kActive
                              ? T("Active lights: every state shows on the light bar", "积极灯光：状态均以灯条显示")
                              : T("Quiet lights: none while recording", "静默灯光：录音不亮灯，其余仅轻微呼吸"));
                break;
            case kBrain:
                ui::Push(ctx::Page());
                break;
            case kHaptics:
                fx::SetHaptics(!fx::Haptics());
                if (fx::Haptics()) fx::Play(fx::Cue::kHold);
                ui::Toast(fx::Haptics() ? T("Haptics on", "振动反馈已开启") : T("Haptics off", "振动反馈已关闭"));
                break;
            case kBreath:
                fx::SetBreathing(!fx::Breathing());
                ui::Toast(fx::Breathing() ? T("Standby light on", "待机呼吸灯已开启") : T("Standby light off", "待机呼吸灯已关闭"));
                break;
            case kCapture:
                voice::SetAlwaysCapture(!voice::AlwaysCapture());
                ui::Toast(voice::AlwaysCapture() ? T("Always-on recording on", "随身记录已开启")
                                                 : T("Always-on recording off", "随身记录已关闭"));
                break;
            case kCall:
                if (!pair::PeerCount()) {
                    PairAction();
                } else {
                    const int last = pair::PeerCount() - 1;
                    char text[48];
                    std::snprintf(text, sizeof(text),
                                  pair::Ping(last) ? T("Called %s", "已呼叫 %s") : T("Offline: cannot call %s", "未连接网络，无法呼叫 %s"),
                                  pair::Peer(last));
                    ui::Toast(text);
                }
                break;
            case kPairNew:
                PairAction();
                break;
            case kBoot:
                ui::Push(app::BootAnimations());
                break;
            case kWifi:
                setup_page::Open(portal::Mode::kSetup);
                break;
            case kCheck:
                ui::Push(app::HardwareCheck());
                break;
            case kUpdate: {
                const ota::Status st = ota::Get();
                if (st.phase == ota::Phase::kAvailable) {
                    ui::Toast(ota::Install() ? T("Downloading and verifying the update", "正在下载并验证新版本")
                                             : T("Cannot start the installation now", "暂时无法开始安装"), false);
                } else if (st.phase == ota::Phase::kReady) {
                    ui::Toast(T("Restarting", "正在重新启动"));
                    restart_at_ = esp_timer_get_time() + 1500000;
                } else if (st.phase == ota::Phase::kChecking || st.phase == ota::Phase::kInstalling) {
                    ui::Toast(T("Update in progress", "更新正在进行"));
                } else if (!ota::Check(false)) {
                    ui::Toast(ota::Get().error[0] ? ota::Get().error : T("Cannot check for updates now", "暂时无法检查更新"), true);
                }
                break;
            }
            case kAbout: {
                char text[64];
                std::snprintf(text, sizeof(text), "ANet Card %s · %s", app::DeviceId(), esp_app_get_description()->version);
                ui::Toast(text);
                break;
            }
            default:
                break;
        }
        refreshed_ = 0;
    }

private:
    enum Row_ {
        kLanguage, kAvatar, kVolume, kReadout, kScreen, kLock, kStandby, kMode, kLights, kStyle, kHaptics, kBreath, kCapture, kBrain,
        kNetwork, kCall, kPairNew, kBoot, kWifi, kAi, kCheck, kUpdate, kAbout, kRows
    };
    static constexpr int kVisible = 5;
    static constexpr int kTop = 40;
    static constexpr int kRowH = 26;
    static constexpr hero::Word kLabels[kRows] = {
        {"Language", "语言"}, {"Avatar", "卡片头像"}, {"Volume", "音量"}, {"Read answers aloud", "朗读回答"},
        {"Screen timeout", "熄屏时间"}, {"Auto-lock", "自动锁定"}, {"Standby", "待机"}, {"Operating mode", "运行模式"},
        {"Light feedback", "灯光反馈"},
        {"Light style", "灯光风格"}, {"Haptics", "振动反馈"}, {"Standby light", "待机呼吸灯"},
        {"Always-on recording", "随身记录"}, {"Second brain", "第二大脑"}, {"ANet gateway", "ANet 网关"}, {"Call paired card", "呼叫已配对卡片"},
        {"Pair new card", "配对新卡片"}, {"Boot animation", "开机动画"}, {"Wi-Fi", "Wi-Fi"}, {"AI service", "AI 服务"},
        {"Hardware check", "硬件检测"}, {"System update", "系统更新"}, {"About", "关于"}};
    static const char* Label(int i) { return hero::Pick(kLabels[i]); }

    // On/off rows draw a switch: 1 on, 0 off, -1 not a switch.
    static int Toggle(int i) {
        switch (i) {
            case kLights: return fx::Lights();
            case kHaptics: return fx::Haptics();
            case kBreath: return fx::Breathing();
            case kCapture: return voice::AlwaysCapture();
            default: return -1;
        }
    }

    void ToggleLanguage() {
        i18n::Set(i18n::Zh() ? i18n::Lang::kEn : i18n::Lang::kZh);
        std::printf("HC i18n set=%s\n", i18n::Zh() ? "zh" : "en");
        cardsync::MarkDirty();
    }

    // The gateway this card is connected to, by name (never a model provider).
    static const char* NetworkName() {
        const char* name = macpair::GatewayName();
        return name && name[0] ? name : T("Configured gateway", "已设置的网关");
    }

    Rect Row(int i) const { return {16, kTop + (i - first_) * kRowH, gfx::kWidth - 32, kRowH - 3}; }

    void Value(int i, char* out, size_t n) const {
        switch (i) {
            case kLanguage:
                std::snprintf(out, n, "\x03 %s \x04", i18n::Name(i18n::Get()));
                break;
            case kVolume:
                std::snprintf(out, n, "%d", voice::Volume());
                break;
            case kStyle:
                std::snprintf(out, n, "\x03 %s \x04",
                              fx::GetStyle() == fx::Style::kActive ? T("Active", "积极") : T("Quiet", "静默"));
                break;
            case kAvatar:
                avatar_page::Describe(out, n);
                break;
            case kBrain:
                std::snprintf(out, n, "%s", ctx::GetSettings().on ? T("For AI programs", "供 AI 工具使用") : T("Off", "关闭"));
                break;
            case kCall:
                if (pair::PeerCount()) std::snprintf(out, n, "%s", pair::Peer(pair::PeerCount() - 1));
                else std::snprintf(out, n, "%s", T("Not paired", "尚未配对"));
                break;
            case kPairNew:
                std::snprintf(out, n, "%s", T("Or hold A and B", "或同时按住 A 与 B"));
                break;
            case kBoot: {
                bootanim::Info info{};
                const int s = bootanim::Selected();
                if (s >= 0 && bootanim::Describe(s, &info)) std::snprintf(out, n, "%s", info.name);
                else std::snprintf(out, n, "%s", T("Still image", "静态页"));
                break;
            }
            case kWifi: {
                char ssid[33];
                int rssi = 0;
                if (hw::NetLink(ssid, sizeof(ssid), &rssi)) std::snprintf(out, n, "%s  %d dBm", ssid, rssi);
                else std::snprintf(out, n, "%s", T("Not connected · set up by phone", "未连接 · 用手机配置"));
                break;
            }
            case kReadout: {
                static constexpr hero::Word kNames[] = {{"Always", "始终"}, {"Screen off only", "仅熄屏时"}, {"Off", "关闭"}};
                std::snprintf(out, n, "\x03 %s \x04", hero::Pick(kNames[static_cast<int>(voice::GetReadout())]));
                break;
            }
            case kScreen:
                std::snprintf(out, n, "\x03 %s \x04", hero::Pick(kScreenNames[screen_choice]));
                break;
            case kLock:
                std::snprintf(out, n, "\x03 %s \x04", hero::Pick(kLockNames[lock_choice]));
                break;
            case kStandby:
                std::snprintf(out, n, "\x03 %s \x04", standby::Name(standby::Get()));
                break;
            case kMode: {
                const char* effect = memmode::Responsive() ? T("responsive", "体验优先") : T("lean", "稳定优先");
                if (memmode::Get() == memmode::Setting::kAuto) {
                    std::snprintf(out, n, "\x03 %s · %s \x04", T("Auto", "自动"), effect);
                } else {
                    std::snprintf(out, n, "\x03 %s \x04", memmode::Responsive() ? T("Responsive", "体验优先") : T("Lean", "稳定优先"));
                }
                break;
            }
            case kNetwork: {
                const anet::Stats st = anet::GetStats();
                if (!st.configured) std::snprintf(out, n, "%s", T("Not connected", "未连接"));
                else std::snprintf(out, n, "%.30s%s", NetworkName(), st.last_error[0] ? T(" · error", " · 异常") : "");
                break;
            }
            case kAi:
                std::snprintf(out, n, "%s", voice::Configured() ? T("Configured", "已配置") : T("Not configured", "未配置"));
                break;
            case kCheck:
                std::snprintf(out, n, "%s", T("Modules and stress tests", "模块与压力测试"));
                break;
            case kUpdate: {
                const ota::Status st = ota::Get();
                switch (st.phase) {
                    case ota::Phase::kChecking: std::snprintf(out, n, "%s", T("Checking", "正在检查")); break;
                    case ota::Phase::kUpToDate: std::snprintf(out, n, "%s", T("Up to date", "已是最新版本")); break;
                    case ota::Phase::kAvailable: std::snprintf(out, n, T("Install %s", "可安装 %s"), st.available); break;
                    case ota::Phase::kInstalling:
                        std::snprintf(out, n, T("Installing %lu%%", "正在安装 %lu%%"),
                                      static_cast<unsigned long>(st.size ? 100ull * st.done / st.size : 0));
                        break;
                    case ota::Phase::kReady: std::snprintf(out, n, "%s", T("Restart to finish", "重新启动以完成")); break;
                    case ota::Phase::kFailed: std::snprintf(out, n, "%.40s", st.error); break;
                    default:
                        std::snprintf(out, n, "%s",
                                      st.pending_verify ? T("Verifying this version", "正在验证当前版本") : T("Check for updates", "检查更新"));
                        break;
                }
                break;
            }
            default:
                std::snprintf(out, n, "%s", esp_app_get_description()->version);
                break;
        }
    }

    int first_ = 0;
    int drawn_first_ = -1;
    int64_t refreshed_ = 0;
    int64_t restart_at_ = 0;
};

SettingsPage settings_page;

// ---------------------------------------------------------------- pair ----

class PairPage : public ui::Page {
public:
    const char* Name() const override { return "pair"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    bool FadeTransition() const override { return true; }   // through black, like the voice page
    uint32_t IdleTimeoutMs() const override { return std::max<uint32_t>(ScreenTimeoutMs(), 180000); }
    bool CursorVisible() const override { return false; }

    void Enter() override {
        clock_ = 0.0f;
        mood_ = nullptr;
        done_at_ = 0;
        confirmed_ = false;
        // Finding the other card and the tune can take longer than the
        // screen timeout; the screen stays on while this page shows.
        power::KeepAwake("pair", true);
    }
    void Leave() override { power::KeepAwake("pair", false); }

    bool Update(float dt) override {
        clock_ += dt;
        const pairlab::Status st = pairlab::Get();
        // The smiley says what is going on: looking around while it searches,
        // listening (or singing) while the cards confirm, happy at the end.
        const char* mood = "search";
        if (st.phase == pairlab::Phase::kTesting) mood = st.leader ? "speak" : "listen";
        else if (st.phase == pairlab::Phase::kDone) mood = Paired(st) ? "happy" : "ask";
        else if (st.phase == pairlab::Phase::kNotFound) mood = "error";
        if (mood != mood_) {
            mood_ = mood;
            FacePlay(mood);
        }
        face->Update(dt);
        // About 30 frames a second: smooth, and the sound task keeps its time.
        const int64_t now = esp_timer_get_time();
        const bool frame = now - drawn_at_ >= 33000;
        if (frame) drawn_at_ = now;
        // Paired by sound: the friend is added without a question, and the
        // celebration leads into the chat.
        if (st.phase == pairlab::Phase::kDone && Paired(st) && !confirmed_) {
            if (!done_at_) done_at_ = esp_timer_get_time();
            if (esp_timer_get_time() - done_at_ > 1300000) {
                confirmed_ = true;
                pair::Cancel();
                if (!pairlab::Confirm()) ui::Toast(T("Friend not added", "未能添加好友"), true);
            }
        }
        return frame;   // the ripples never stop
    }

    void Draw() override {
        const pair::Status lan = pair::Get();
        if (lan.phase == pair::Phase::kMac || lan.phase == pair::Phase::kMacDone ||
            (lan.phase == pair::Phase::kFailed && macpair::Get().state == macpair::State::kFailed)) {
            DrawMac(lan);
            return;
        }
        const pairlab::Status st = pairlab::Get();
        const bool sound = st.phase == pairlab::Phase::kTesting &&
                           st.result[static_cast<int>(pairlab::Step::kSound)] == pairlab::Result::kRunning;
        const bool paired = st.phase == pairlab::Phase::kDone && Paired(st);
        Ripples(st.phase == pairlab::Phase::kNotFound ? 0.0f : sound ? 1.7f : paired ? 2.4f : 0.55f,
                st.phase == pairlab::Phase::kSearching || st.phase == pairlab::Phase::kOff ? 0.45f : 0.8f);
        if (sound) Notes();
        if (paired) Burst();
        face->Draw(kCx - kFace / 2, kCy - kFace / 2);
        // One line under the smiley, one faint hint at the bottom.
        char line[48] = "";
        const char* hint = nullptr;
        const char* who = st.name[0] ? st.name : st.card;
        switch (st.phase) {
            case pairlab::Phase::kOff:
            case pairlab::Phase::kSearching:
                std::snprintf(line, sizeof(line), "%s", T("Looking nearby", "正在寻找"));
                hint = T("Hold A+B on the other card too", "另一张卡片也长按 A+B");
                break;
            case pairlab::Phase::kTesting: std::snprintf(line, sizeof(line), "%s", who); break;
            case pairlab::Phase::kDone:
                if (paired) {
                    std::snprintf(line, sizeof(line), "%s", who);
                } else {
                    // Not confirmed by sound: the people compare the code.
                    std::snprintf(line, sizeof(line), "%s  %04d", who, st.code);
                    hint = T("Same number on both? A to add", "两张卡片号码相同时按 A 添加");
                }
                break;
            case pairlab::Phase::kNotFound:
                std::snprintf(line, sizeof(line), "%s", T("Not found", "没有找到"));
                hint = T("A Try again  ·  B Back", "A 重试  ·  B 返回");
                break;
        }
        const float e = look::EaseOut(std::min(1.0f, clock_ / look::kFast));
        gfx::TextCentered(kFontUi, kCx, 124, line, Fade(look::kFg, e));
        if (hint) gfx::TextCentered(kFontSmall, kCx, 150, hint, look::kFaint);
    }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (event.pressed) return true;
        const bool a = event.key == hw::kKeyActA || event.key == hw::kKeyPwrA;
        const bool b = event.key == hw::kKeyActB || event.key == hw::kKeyPwrB;
        const pair::Status lan = pair::Get();
        if (lan.phase == pair::Phase::kMac) {
            if (a) pair::Confirm();
        } else if (a) {
            const pairlab::Status st = pairlab::Get();
            if (st.phase == pairlab::Phase::kDone && !confirmed_) {
                confirmed_ = true;
                pair::Cancel();
                if (!pairlab::Confirm()) ui::Toast(T("Friend not added", "未能添加好友"), true);
            } else if (st.phase == pairlab::Phase::kNotFound) {
                Enter();
                PairAction();
            }
        }
        if (b) {
            pairlab::Cancel();
            pair::Cancel();
            ui::Pop();
        }
        return true;
    }

private:
    static constexpr int kFace = 76;          // drawn 1:1, sharp
    static constexpr int kCx = gfx::kWidth / 2;
    static constexpr int kCy = 62;

    static bool Paired(const pairlab::Status& st) {
        return st.result[static_cast<int>(pairlab::Step::kSound)] == pairlab::Result::kPassed;
    }

    // Rings leaving the smiley: `rate` rings a second, brightest near it.
    void Ripples(float rate, float strength) const {
        if (rate <= 0.0f) return;
        constexpr int kRings = 4;
        for (int k = 0; k < kRings; ++k) {
            const float f = std::fmod(clock_ * rate / kRings + static_cast<float>(k) / kRings, 1.0f);
            const int r = kFace / 2 + 4 + static_cast<int>(look::EaseOut(f) * 150);
            gfx::Ring(kCx, kCy, r, Fade(look::kMuted, (1.0f - f) * (1.0f - f) * strength));
        }
    }

    // Notes drifting out while the tune plays (and the other card listens).
    void Notes() const {
        constexpr int kNotes = 7;
        for (int k = 0; k < kNotes; ++k) {
            const float life = 2.2f;
            const float t = std::fmod(clock_ + k * life / kNotes, life) / life;
            const float angle = -2.6f + k * 0.83f + 0.25f * std::sin(clock_ * 0.7f + k);   // fanned around the top half
            const float r = kFace / 2 + 6 + t * 120;
            const int x = kCx + static_cast<int>(std::cos(angle) * r * 1.35f);
            const int y = kCy + static_cast<int>(std::sin(angle) * r * 0.75f) - static_cast<int>(t * 10);
            const float a = t < 0.15f ? t / 0.15f : 1.0f - (t - 0.15f) / 0.85f;
            const int size = 14 + static_cast<int>(4 * std::sin(t * 3.14159f));
            gfx::MaskScaled(x - size / 2, y - size / 2, size, size, kIconMusic, ANET_ICON_SIZE, ANET_ICON_SIZE,
                            Fade(look::kFg, a * 0.9f));
        }
    }

    // A ring of dots thrown out once, when the cards are paired.
    void Burst() const {
        if (!done_at_) return;
        const float t = (esp_timer_get_time() - done_at_) / 1000000.0f;
        if (t > 1.2f) return;
        const float f = look::EaseOut(t / 1.2f);
        for (int k = 0; k < 16; ++k) {
            const float angle = k * 0.3927f;
            const int r = kFace / 2 + 6 + static_cast<int>(f * 70);
            gfx::Disc(kCx + static_cast<int>(std::cos(angle) * r * 1.3f), kCy + static_cast<int>(std::sin(angle) * r),
                      2, Fade(look::kFg, 1.0f - f));
        }
    }

    static void Footer(const char* left, const char* right) {
        gfx::Text(kFontSmall, look::kInset + 4, 152, left, look::kFaint);
        if (right) gfx::TextRight(kFontSmall, gfx::kWidth - look::kInset - 4, 152, right, look::kFaint);
    }

    void DrawMac(const pair::Status& st) {
        look::Header(T("Pairing with Mac", "与 Mac 配对"));
        const macpair::Status m = macpair::Get();
        char text[80];
        if (st.phase == pair::Phase::kMac && m.state != macpair::State::kCode) {
            gfx::Text(kFontUi, 24, 62, T("Connecting to Mac", "正在连接 Mac"), look::kFg);
            gfx::TextWrap(kFontSmall, 24, 88, gfx::kWidth - 48, m.name, look::kMuted, 2, 16);
            Footer(T("B Cancel", "B 取消"), nullptr);
        } else if (st.phase == pair::Phase::kMac) {
            std::snprintf(text, sizeof(text), "%06d", m.code);
            gfx::TextCentered(kFontClock, gfx::kWidth / 2, 40, text, look::kFg);
            std::snprintf(text, sizeof(text), T("Check this code on %s and confirm", "在 %s 上核对此代码并确认"), m.name);
            gfx::TextWrap(kFontSmall, 24, 112, gfx::kWidth - 48, text, look::kMuted, 2, 16);
            Footer(T("B Cancel", "B 取消"), nullptr);
        } else if (st.phase == pair::Phase::kMacDone) {
            gfx::Mask(look::kInset + 8, 56, 22, 22, kIconCheck, look::kFg);
            gfx::Text(kFontUi, 48, 58, T("Mac connected", "已连接 Mac"), look::kFg);
            gfx::TextWrap(kFontSmall, 48, 84, gfx::kWidth - 64, m.name, look::kMuted, 2, 16);
            gfx::Text(kFontSmall, 48, 118, T("ANet services run through this Mac", "通过这台 Mac 使用 ANet 服务"), look::kMuted);
            Footer(T("B Close", "B 关闭"), nullptr);
        } else {
            const char* why = T("Start pairing again on the Mac", "请在 Mac 上重新开始配对");
            if (std::strstr(m.error, "closed")) why = T("The pairing window on the Mac was closed", "Mac 上的配对窗口已关闭");
            else if (std::strstr(m.error, "declined")) why = T("This card was declined on the Mac", "已在 Mac 上拒绝此卡片");
            else if (std::strstr(m.error, "in time")) why = T("The Mac did not confirm in time", "Mac 上未在规定时间内确认");
            else if (std::strstr(m.error, "no answer")) why = T("Cannot reach this Mac", "无法连接这台 Mac");
            gfx::Text(kFontUi, 24, 70, T("Not connected to the Mac", "没有连接到 Mac"), look::kFg);
            gfx::Text(kFontSmall, 24, 96, why, look::kMuted);
            Footer(T("B Close", "B 关闭"), nullptr);
        }
    }

    float clock_ = 0.0f;
    const char* mood_ = nullptr;
    int64_t drawn_at_ = 0;
    int64_t done_at_ = 0;
    bool confirmed_ = false;
};

PairPage pair_page;

void OnPing(const char* from) {
    fx::Play(fx::Cue::kPing);
    char title[48];
    std::snprintf(title, sizeof(title), T("%s is calling", "%s 在呼叫你"), from);
    island::Show(island::Kind::kHappy, title, T("Paired card", "已配对的卡片"), 6000);
    if (!power::ScreenOn()) power::RequestWake(power::Reason::kNotify);
}

// ---------------------------------------------------------------- home ----

// The home screens: the first holds the four most used functions (chosen for
// the user; editable in ANet Local), the second the rest.
// kAlarm (0.6) follows the eight of the Mac's layout (home_screens), which
// ANet Local arranges, and so do the games; the cartridges only on YaKa v4.0
// and later.
enum Action : uint8_t {
    kMessages, kRecord, kContacts, kTodo, kAsk, kToday, kNetwork, kSettings, kAlarm, kMemory,
    kGames,
#if !CONFIG_IDF_TARGET_ESP32C6
    kCartridges,
#endif
    kActions
};
#if CONFIG_IDF_TARGET_ESP32C6
#define WITH_CARTRIDGES(...)
#else
#define WITH_CARTRIDGES(...) __VA_ARGS__
#endif
Action home_screens[2][4] = {{kMessages, kRecord, kContacts, kTodo}, {kAsk, kToday, kNetwork, kSettings}};
uint16_t use_counts[kActions] = {};   // opens per function, shown in ANet Local; never uploaded elsewhere

void CountUse(Action a) {
    if (use_counts[a] < 0xFFFF) ++use_counts[a];
}

// Sets the first screen; the second keeps the remaining functions in their usual order.
void SetFirstScreen(const Action first[4]) {
    bool used[kActions] = {};
    for (int i = 0; i < 4; ++i) {
        if (first[i] >= kActions || used[first[i]]) return;   // invalid: keep the current layout
        used[first[i]] = true;
    }
    int n = 0;
    for (int i = 0; i < 4; ++i) home_screens[0][i] = first[i];
    for (int a = 0; a < kActions && n < 4; ++a) {
        if (!used[a]) home_screens[1][n++] = static_cast<Action>(a);
    }
}

// Functions in the order of the Mac's layout (first screen, then the rest),
// shown one at a time in large type; the icon morphs from one to the next.
const uint8_t* const kActionIconsSmall[kActions] = {kIconMessage, kIconRec,     kIconFriends, kIconTodo, kIconAsk,
                                                    kIconToday,   kIconNetwork, kIconGear,    kIconAlarm, kIconMemory,
                                                    kIconGames, WITH_CARTRIDGES(kIconCartridge)};
const uint8_t* const kActionIconsBig[kActions] = {kIconMessageBig, kIconRecBig,     kIconFriendsBig,
                                                  kIconTodoBig,    kIconAskBig,     kIconTodayBig,
                                                  kIconNetworkBig, kIconGearBig,    kIconAlarmBig, kIconMemoryBig,
                                                  kIconGamesBig, WITH_CARTRIDGES(kIconCartridgeBig)};
const anet_outline_t* const kActionOutlines[kActions] = {&kOutlineMessage, &kOutlineRec,     &kOutlineFriends,
                                                         &kOutlineTodo,    &kOutlineAsk,     &kOutlineToday,
                                                         &kOutlineNetwork, &kOutlineGear,    &kOutlineAlarm, &kOutlineMemory,
                                                         &kOutlineGames, WITH_CARTRIDGES(&kOutlineCartridge)};

class HomePage : public ui::Page {
public:
    const char* Name() const override { return "home"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return ScreenTimeoutMs(); }
    bool CursorVisible() const override { return false; }

    void Enter() override {
        minute_ = Minute();
        if (!icon_.Moving()) icon_.Set(kActionOutlines[At(index_)]);
    }

    bool Update(float dt) override {
        only_face_ = true;
        bool changed = FaceUpdate(dt);
        bool moving = icon_.Step(dt);
        if (swap_ < look::kFast) {
            swap_ += dt;
            moving = true;
        }
        if (moving || store::TakeChanged()) {
            changed = true;
            only_face_ = false;
        }
        const int minute = Minute();
        const voice::Status v = voice::Get();
        const uint32_t second = v.mode == voice::Mode::kCapture ? v.elapsed_ms / 1000 : 0;
        if (minute != minute_ || second != second_ || tasks::TakeChanged() || voice_dirty.exchange(false)) {
            minute_ = minute;
            second_ = second;
            changed = true;
            only_face_ = false;
        }
        return changed;
    }

    bool PartialDirty(Rect* r) const override {
        if (!only_face_) return false;
        *r = {kFaceX, kFaceY, kFace, kFace};
        return true;
    }

    void Draw() override {
        char text[24];
        FormatClock(text, sizeof(text));
        gfx::Text(kFontTitle, look::kInset, 8, text, look::kFg);
        DrawStatus(gfx::kWidth - look::kInset, 11);
        // Left: the face, small; under it what it is doing (nothing when idle).
        face->DrawScaled(kFaceX, kFaceY, kFace);
        const voice::Status v = voice::Get();
        const tasks::Summary s = tasks::Summarize();
        const char* state = nullptr;
        look::Badge variant = look::Badge::kSecondary;
        if (v.mode == voice::Mode::kCapture) state = hero::Recording(), variant = look::Badge::kPrimary;
        else if (s.ask) state = hero::Waiting();
        else if (s.working) state = hero::Working();
        if (state) {
            const int w = look::PillWidth(state);
            look::Pill(std::max(4, kFaceX + (kFace - w) / 2), kFaceY + kFace + 8, state, variant);
        }
        DrawCarousel(v, s);
    }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (!event.pressed) return false;
        int step = 0;
        if (event.key == hw::kKeyDown || event.key == hw::kKeyRight) step = 1;
        else if (event.key == hw::kKeyUp || event.key == hw::kKeyLeft) step = -1;
        else if (event.key == hw::kKeyActB && index_ != 0) step = -index_;
        if (!step) return false;
        Turn(step);
        return true;
    }

    int FocusCount() const override { return 1; }
    Rect FocusRect(int) const override { return {kIconX, kRowY, gfx::kWidth - kIconX - 16, ANET_BIG_ICON_SIZE}; }

    void Activate(int) override {
        const Action a = At(index_);
        CountUse(a);
        switch (a) {
            case kMessages: ui::Push(social::MessagesPage()); break;
            case kRecord: ui::Push(&capture_page); break;
            case kContacts: ui::Push(social::ContactsPage()); break;
            case kTodo: ui::Push(&inbox_page); break;
            case kAsk: voice::Listen(); break;
            case kToday: ui::Push(social::TodayPage()); break;
            case kNetwork: ui::Push(social::NetworkPage()); break;
            case kSettings: ui::Push(&settings_page); break;
            case kAlarm: ui::Push(alarms::ListPage()); break;
            case kMemory: ui::Push(mind::Page()); break;
            case kGames: ui::Push(arcade_page::Page()); break;
            WITH_CARTRIDGES(case kCartridges: ui::Push(emu_page::Page()); break;)
            case kActions: break;
        }
    }

private:
    static constexpr int kFace = 60;
    static constexpr int kFaceX = 12;
    static constexpr int kFaceY = 50;
    static constexpr int kIconX = 90;          // the carousel's left edge
    static constexpr int kWordX = kIconX + 56;
    static constexpr int kRowY = 64;           // the current function's icon
    static constexpr int kCount = kActions;

    static Action At(int i) {
        const int k = (i + kCount) % kCount;
        return k < 8 ? home_screens[k / 4][k % 4] : static_cast<Action>(k);
    }

    int Badge(Action a, const tasks::Summary& s) const {
        if (a == kMessages) return store::UnreadTotal();
        if (a == kTodo) return s.ask + s.done_unread;
        return 0;
    }

    void Turn(int step) {
        index_ = (index_ + step + kCount) % kCount;
        direction_ = step > 0 ? 1 : -1;
        swap_ = 0.0f;
        icon_.To(kActionOutlines[At(index_)]);
        fx::Play(fx::Cue::kAccent, 0x303030);
    }

    // A neighbour above or below: a small icon and the word in capitals.
    void Neighbour(int i, int y, float e) const {
        const Action a = At(i);
        const gfx::Color c = Fade(look::kFaint, e);
        gfx::Mask(kIconX + 11, y, ANET_ICON_SIZE, ANET_ICON_SIZE, kActionIconsSmall[a], c);
        const anet_font_t& font = i18n::Zh() ? kFontSmall : kFontCaps;
        gfx::Text(font, kWordX, y + (ANET_ICON_SIZE - font.height) / 2, hero::Action(a), c);
    }

    void DrawCarousel(const voice::Status& v, const tasks::Summary& s) const {
        // transitions.dev: the new word arrives 8 px from where the list
        // moved, fading in, over 250 ms on the smooth-out curve.
        const float e = look::EaseOut(std::min(1.0f, swap_ / look::kFast));
        const int shift = static_cast<int>((1.0f - e) * look::kTravel * direction_);
        Neighbour(index_ - 1, 28 + shift, e);
        Neighbour(index_ + 1, 122 + shift, e);
        const Action a = At(index_);
        if (icon_.Moving()) icon_.Draw(kIconX, kRowY, ANET_BIG_ICON_SIZE, 1.75f, look::kFg);
        else gfx::Mask(kIconX, kRowY, ANET_BIG_ICON_SIZE, ANET_BIG_ICON_SIZE, kActionIconsBig[a], look::kFg);
        char word[16];
        std::snprintf(word, sizeof(word), "%s", hero::Action(a));
        if (a == kRecord && v.mode == voice::Mode::kCapture) FormatDuration(v.elapsed_ms, word, sizeof(word));
        const int room = gfx::kWidth - kWordX - 12;   // the dots sit in the last 8 px
        const anet_font_t& font = gfx::TextWidth(kFontHero, word) <= room ? kFontHero : kFontBig;
        gfx::Text(font, kWordX, kRowY + (ANET_BIG_ICON_SIZE - font.height) / 2 + shift, word, Fade(look::kFg, e));
        // Unread work: a count at the icon's corner (brand red).
        if (const int badge = Badge(a, s)) look::Count(kIconX + ANET_BIG_ICON_SIZE - 8, kRowY - 8, badge);
        // Where in the list: one dot per function along the right edge.
        const int top = (gfx::kHeight - (kCount - 1) * 11) / 2;
        for (int i = 0; i < kCount; ++i) {
            const bool on = i == index_;
            gfx::RoundFill(gfx::kWidth - 8, top + i * 11 - (on ? 2 : 0), 3, on ? 8 : 4, 1, on ? look::kFg : look::kBorder);
        }
    }

    int index_ = 0;
    int direction_ = 1;
    float swap_ = 1.0f;
    morph::Morph icon_;
    int minute_ = -1;
    uint32_t second_ = 0;
    bool only_face_ = false;
};

HomePage home_page;

// ------------------------------------------------------- signal targets ----

void OpenSignal(Sig kind) {
    switch (kind) {
        case Sig::kRec: ui::Push(&capture_page); break;
        case Sig::kMessages: ui::Push(social::MessagesPage()); break;
        case Sig::kTodo:
        case Sig::kBell: ui::Push(&inbox_page); break;
        case Sig::kAlarm: ui::Push(alarms::ListPage()); break;
        case Sig::kCloud: {
            const rec::Progress p = rec::GetProgress();
            if (p.id[0] || p.queued) ui::Push(rec_page::List());
            else ui::Push(&inbox_page);
            break;
        }
        case Sig::kUpdate:
        case Sig::kOffline: ui::Push(&settings_page); break;
        case Sig::kBattery: break;
    }
}

void UnlockTo(Sig kind) {
    fx::Play(fx::Cue::kUnlock);
    FacePlay("happy");
    std::printf("HC card unlock to=%d\n", static_cast<int>(kind));
    ui::PopToRoot();
    OpenSignal(kind);
}

// -------------------------------------------------------------- glue ----

bool IsProductPage(const ui::Page* page) {
    return page == &home_page || page == &lock_page || page == &peek_page || page == &voice_page || page == &capture_page ||
           page == &inbox_page || page == &task_page || page == &settings_page || page == &pair_page ||
           social::IsSocialPage(page) || setup_page::IsSetupPage(page) || rec_page::IsRecPage(page) || mind::IsMindPage(page) ||
           alarms::IsAlarmPage(page) || arcade_page::IsArcadePage(page) || emu_page::IsEmuPage(page) || avatar_page::IsAvatarPage(page) || celebrate::IsCelebratePage(page);
}

// ------------------------------------------------------------ social env ----

char display_name[32] = "";   // set from the Mac (state document); empty until then

const char* DisplayName() { return display_name; }
const char* OwnIdentity() { return anode::Aid(); }

void NetStatus(social::NetStatus* out) {
    std::memset(out, 0, sizeof(*out));
    const anode::Status node = anode::Get();
    const size_t n = std::strlen(node.aid);
    if (n) std::snprintf(out->identity, sizeof(out->identity), "…%s", n > 6 ? node.aid + n - 6 : node.aid);
    out->registered = node.registered;
    const anet::Stats st = anet::GetStats();
    out->path = !hw::NetConnected() ? hero::Offline()
                : st.configured       ? T("LAN direct", "局域网直连")
                : node.registered     ? T("ANet relay", "ANet 中继")
                                      : T("Not connected", "未连接");
    const char* home = macpair::GatewayName();
    std::snprintf(out->home, sizeof(out->home), "%s", home && home[0] ? home : "");
    out->calls_today = st.calls;
}

void SendMessage(const store::Message& m) {
    // A friend within radio range gets it directly; otherwise (or when that fails) the relay.
    const bool direct = nearby::Offer(m);
    std::printf("HC social send id=%s kind=%u peer=%.12s… (queued, %s)\n", m.id, static_cast<unsigned>(m.kind), m.peer,
                direct ? "direct" : "relay");
    if (!direct) anode::Kick();
}

void ContactChanged(const store::Contact& c, bool added) {
    std::printf("HC social contact %s card=%s aid=%.16s…\n", added ? "added" : "removed", c.card, c.aid);
    anode::Kick();
    if (added) cardsync::MarkDirty();
    else cardsync::ContactRemoved(c.aid);
}

bool PlayClip(const char* path) { return voice::PlayFile(path); }

const char* AvatarCode() { return avatar_page::MineText(); }

void Celebrate(const store::Contact& c) {
    avatar::Code peer{};
    const bool has = (c.flags & store::kContactAvatar) != 0;
    if (has) std::memcpy(peer.v, c.avatar, sizeof(peer.v));
    while (ui::TopPage() == &lock_page) ui::Pop(false);
    celebrate::Show(c.name, c.card, has ? &peer : nullptr, avatar_page::Mine(), c.aid);
}

// Pairing in person (both cards hold PWR A + PWR B on the same network) also
// adds the other card as a contact when it has an ANet identity.
const char* PairIdentity(char* name) {
    if (name) std::snprintf(name, 40, "%s", display_name);
    return anode::Aid();
}

void OnPaired(const char* card, const char* aid, const char* name) {
    if (!aid || !aid[0]) {
        std::printf("HC pair contact skipped card=%s (no identity)\n", card);
        return;
    }
    // The same card paired again (for example after a reset gave it a new
    // identity, or an earlier pairing stored an incomplete one): replaced.
    for (int i = store::ContactCount() - 1; i >= 0; --i) {
        store::Contact old{};
        if (store::ContactAt(i, &old) && std::strcmp(old.card, card) == 0 && std::strcmp(old.aid, aid) != 0) {
            store::RemoveContact(old.aid);
            ContactChanged(old, false);
        }
    }
    if (store::FindContact(aid) >= 0) {
        std::printf("HC pair contact exists card=%s\n", card);
        return;
    }
    store::Contact c{};
    std::snprintf(c.aid, sizeof(c.aid), "%s", aid);
    std::snprintf(c.name, sizeof(c.name), "%s", name && name[0] ? name : card);
    std::snprintf(c.card, sizeof(c.card), "%s", card);
    c.added = static_cast<uint32_t>(time(nullptr));
    if (store::SaveContact(c) == ESP_OK) {
        ContactChanged(c, true);
        social::SendText(c.aid, T("Added as a contact", "已添加为联系人"));
        std::printf("HC pair contact added card=%s aid=%.20s\n", card, aid);
        char cmd[96];
        std::snprintf(cmd, sizeof(cmd), "celebrate %s", c.aid);
        ui::PostCommand(cmd);
    }
}

// --------------------------------------------------------- state sync ----

constexpr const char* kActionKeys[kActions] = {"messages", "records", "contacts", "todos", "ask",
                                                "today",    "anet",    "settings", "alarm", "memory", "games", WITH_CARTRIDGES("cartridges")};
char network_setting[8] = "ask";   // Mac offline: use ANet network services (ask, allow, deny)

void SaveSyncedPrefs() {
    nvs_handle_t h;
    if (nvs_open(kPrefsNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, "name", display_name);
    nvs_set_str(h, "network", network_setting);
    uint8_t home[4];
    for (int i = 0; i < 4; ++i) home[i] = home_screens[0][i];
    nvs_set_blob(h, "home", home, sizeof(home));
    char phrases[cardsync::kMaxPhrases * 40] = "";
    size_t n = 0;
    for (int i = 0; i < social::QuickCount(); ++i) {
        n += std::snprintf(phrases + n, sizeof(phrases) - n, "%s\n", social::QuickAt(i));
    }
    nvs_set_str(h, "phrases", phrases);
    nvs_commit(h);
    nvs_close(h);
}

void LoadSyncedPrefs() {
    nvs_handle_t h;
    if (nvs_open(kPrefsNamespace, NVS_READONLY, &h) != ESP_OK) return;
    size_t size = sizeof(display_name);
    nvs_get_str(h, "name", display_name, &size);
    size = sizeof(network_setting);
    nvs_get_str(h, "network", network_setting, &size);
    uint8_t home[4];
    size = sizeof(home);
    if (nvs_get_blob(h, "home", home, &size) == ESP_OK) {
        Action first[4];
        for (int i = 0; i < 4; ++i) first[i] = static_cast<Action>(home[i]);
        SetFirstScreen(first);
    }
    static char phrases[cardsync::kMaxPhrases * 40];
    size = sizeof(phrases);
    if (nvs_get_str(h, "phrases", phrases, &size) == ESP_OK && phrases[0]) {
        const char* list[cardsync::kMaxPhrases];
        int count = 0;
        for (char* p = phrases; *p && count < cardsync::kMaxPhrases;) {
            list[count++] = p;
            char* end = std::strchr(p, '\n');
            if (!end) break;
            *end = '\0';
            p = end + 1;
        }
        social::SetQuick(list, count);
    }
    nvs_close(h);
}

void ReadState(cardsync::State* s) {
    std::snprintf(s->name, sizeof(s->name), "%s", display_name);
    for (int i = 0; i < 4; ++i) std::snprintf(s->home[i], sizeof(s->home[i]), "%s", kActionKeys[home_screens[0][i]]);
    // Built-in quick replies follow the interface language and are not
    // written to the Mac (ANet Local keeps phrases of at most 12 characters).
    s->phrase_count = social::QuickCustom() ? std::min(social::QuickCount(), cardsync::kMaxPhrases) : 0;
    for (int i = 0; i < s->phrase_count; ++i) std::snprintf(s->phrases[i], sizeof(s->phrases[i]), "%s", social::QuickAt(i));
    static constexpr const char* kReadoutKeys[] = {"always", "screen_off", "never"};
    std::snprintf(s->readout, sizeof(s->readout), "%s", kReadoutKeys[static_cast<int>(voice::GetReadout())]);
    s->screen_off_s = static_cast<int>(kScreenChoicesMs[screen_choice] / 1000);
    s->auto_lock_s = static_cast<int>(kLockChoicesS[lock_choice]);
    s->volume = voice::Volume();
    std::snprintf(s->network, sizeof(s->network), "%s", network_setting);
}

// Values from the Mac. Called from the sync task: plain stores, no UI calls.
void ApplyState(const cardsync::State& s) {
    std::snprintf(display_name, sizeof(display_name), "%s", s.name);
    Action first[4];
    bool valid = true;
    for (int i = 0; i < 4; ++i) {
        int a = 0;
        while (a < kActions && std::strcmp(kActionKeys[a], s.home[i]) != 0) ++a;
        valid &= a < kActions;
        first[i] = static_cast<Action>(a);
    }
    if (valid) SetFirstScreen(first);
    if (s.phrase_count > 0) {
        const char* list[cardsync::kMaxPhrases];
        for (int i = 0; i < s.phrase_count; ++i) list[i] = s.phrases[i];
        social::SetQuick(list, s.phrase_count);
    }
    const voice::Readout readout = std::strcmp(s.readout, "always") == 0       ? voice::Readout::kAlways
                                   : std::strcmp(s.readout, "screen_off") == 0 ? voice::Readout::kScreenOff
                                                                               : voice::Readout::kNever;
    if (readout != voice::GetReadout()) voice::SetReadout(readout);
    for (int i = 0; i < kScreenChoices; ++i) {
        if (static_cast<int>(kScreenChoicesMs[i] / 1000) == s.screen_off_s && i != screen_choice) {
            screen_choice = i;
            SavePref("screen", i);
        }
    }
    for (int i = 0; i < kLockChoices; ++i) {
        if (static_cast<int>(kLockChoicesS[i]) == s.auto_lock_s && i != lock_choice) {
            lock_choice = i;
            SavePref("lock", i);
        }
    }
    if (s.volume >= voice::kVolumeMin && s.volume <= voice::kVolumeMax && s.volume != voice::Volume()) {
        voice::SetVolume(s.volume);
    }
    if (s.network[0]) std::snprintf(network_setting, sizeof(network_setting), "%s", s.network);
    SaveSyncedPrefs();
    ui::Wake();
}

int UseCounts(char* json, size_t size) {
    size_t n = 0;
    for (int a = 0; a < kActions; ++a) {
        if (!use_counts[a]) continue;
        n += std::snprintf(json + n, size - n, "%s\"%s\":%u", n ? "," : "", kActionKeys[a], use_counts[a]);
        if (n >= size) break;
    }
    return static_cast<int>(n);
}

island::Kind KindFor(tasks::Status status) {
    switch (status) {
        case tasks::Status::kDone: return island::Kind::kDone;
        case tasks::Status::kAsk: return island::Kind::kAsk;
        case tasks::Status::kError: return island::Kind::kError;
        case tasks::Status::kWorking: return island::Kind::kWork;
        case tasks::Status::kTodo: return island::Kind::kAsk;
    }
    return island::Kind::kNone;
}

// Voice state -> island, outside the pages that show the voice themselves.
void SyncIsland() {
    const voice::Status v = voice::Get();
    static voice::Mode last = voice::Mode::kIdle;
    if (v.mode == voice::Mode::kCapture) {
        char d[16], title[32];
        FormatDuration(v.elapsed_ms, d, sizeof(d));
        std::snprintf(title, sizeof(title), T("Recording %s", "记录 %s"), d);
        if (island::Current() != island::Kind::kRec) island::Show(island::Kind::kRec, title, "", 0);
        else island::SetText(title);
    } else if (last == voice::Mode::kCapture && island::Current() == island::Kind::kRec) {
        island::Clear();
    }
    last = v.mode;
}

void Tick(float) {
    ui::Page* top = ui::TopPage();
    const bool product = IsProductPage(top);
    power::SetDiagnostics(!product);
    // The product reads PWR A / PWR B as its main keys; the hardware check
    // reads every key as labelled and drives the LEDs itself.
    hw::InputSetSwap(product);
    fx::Suspend(!product || arcade_page::WantsKeys() || emu_page::WantsKeys());      // the lamps belong to the game
    island::SetHidden(!product || top == &voice_page || top == &capture_page || (emu_page::WantsKeys() && !island::Expanded()));
    // Voice pages follow the voice mode.
    const voice::Mode m = voice::Current();
    // Not after B: the session is winding down and the user has left the page.
    if ((m == voice::Mode::kTalk || m == voice::Mode::kListen || m == voice::Mode::kConversation) && power::ScreenOn() &&
        top != &voice_page && product && !voice::Dismissed()) {
        ui::Push(&voice_page);
    }
    power::KeepAwake("voice", m == voice::Mode::kTalk || m == voice::Mode::kListen || m == voice::Mode::kConversation ||
                                  voice::Get().replying);
    SyncIsland();
    // Notifications queued by the voice tasks.
    if (pending_lock && xSemaphoreTake(pending_lock, 0) == pdTRUE) {
        for (int i = 0; i < pending_count; ++i) {
            const Pending& p = pending[i];
            std::snprintf(notice_id, sizeof(notice_id), "%s", p.task.id);
            if (p.loud && alarms::IsAlarm(p.task) && p.task.fired) {
                if (!power::ScreenOn()) power::RequestWake(power::Reason::kNotify);
                alarms::Ring(p.task);
            } else if (p.loud) {
                char title[88];   // the prefix and a full title (tasks::Task::title is 72 bytes)
                std::snprintf(title, sizeof(title), "%s%s",
                              p.task.status == tasks::Status::kTodo ? T("Reminder: ", "提醒：") : "", p.task.title);
                island::Show(KindFor(p.task.status), title, p.task.detail, 6000);
                notice_until = esp_timer_get_time() + 12000000;
                if (!power::ScreenOn()) power::RequestWake(power::Reason::kNotify);
            } else if (power::ScreenOn()) {
                island::Show(KindFor(p.task.status), p.task.title, p.task.detail, 3500);
                notice_until = esp_timer_get_time() + 6000000;
            }
        }
        pending_count = 0;
        xSemaphoreGive(pending_lock);
    }
    const island::Kind shown = island::Current();
    const bool notice_kind = shown == island::Kind::kDone || shown == island::Kind::kAsk ||
                             shown == island::Kind::kError || shown == island::Kind::kWork;
    if (notice_id[0] && voice::Current() != voice::Mode::kCapture) {
        const int i = tasks::Find(notice_id);
        if (i < 0 || !tasks::At(i).unread) {
            notice_id[0] = '\0';
            if (notice_kind) island::Clear();
        }
    }
    // A notice has had its moment (a finished recording "being processed"
    // used to stay at the top until it was read).
    if (notice_until && esp_timer_get_time() > notice_until) {
        notice_until = 0;
        if (notice_kind) island::Clear();
    }
}

bool OverlayUpdate(float dt, Rect* dirty) {
    Tick(dt);
    return island::Update(dt, dirty);
}

void OverlayDraw() { island::Draw(); }

const ui::Overlay overlay = {OverlayUpdate, OverlayDraw};

void OnSleep() {
    diag::Record(diag::Event::kScreen, 0);
    diag::Flush();   // the journal goes to the TF card while the card rests
    // Low-power Wi-Fi with the screen off (wakes every third beacon); a voice
    // session keeps the fast setting until it ends. (The screen still counts
    // as on during this callback.)
    if (voice::Current() == voice::Mode::kIdle && !voice::Get().busy && !hw::NetApActive()) {
        esp_wifi_set_ps(ctx::OnNet() ? WIFI_PS_MIN_MODEM : WIFI_PS_MAX_MODEM);      // a card that computers may ask over the network listens to every beacon
    }
    nearby::Listen(false);
    if (voice::Current() == voice::Mode::kIdle) fx::Play(fx::Cue::kLock);
    // The lock page is the product: its key layout and lights apply in the dark.
    power::SetDiagnostics(false);
    hw::InputSetSwap(true);
    fx::Suspend(false);
    if (standby::Dark()) fx::Mute(true);   // a timed wake from standby stays dark and silent
    pair::Cancel();
    ui::Page* top = ui::TopPage();
    if (top == &voice_page) {
        ui::Pop(false);
        top = ui::TopPage();
    }
    screen_off_at = esp_timer_get_time();
    // Lock now, or when the card next wakes after the lock delay (OnWake).
    // A page outside the product (hardware check) always locks.
    const bool now = lock_requested.exchange(false);
    if (top != &lock_page && (now || LockDelayS() == 0 || !IsProductPage(top))) ui::Push(&lock_page, false);
}

void OnWake(power::Reason reason) {
    diag::Record(diag::Event::kScreen, 1, static_cast<uint16_t>(reason));
    standby::Woken();
    fx::Mute(false);
    // Interactive: round trips without the beacon wait (a TLS handshake drops
    // from about three seconds to well under one).
    nearby::Listen(true);
    voice::UpdateWifiPower();
    fx::Poke();
    const int64_t dark_us = esp_timer_get_time() - screen_off_at;
    if (ui::TopPage() != &lock_page && screen_off_at && dark_us > static_cast<int64_t>(LockDelayS()) * 1000000) {
        ui::Push(&lock_page, false);
        std::printf("HC card locked dark_s=%lld\n", dark_us / 1000000);
    }
    if (ui::TopPage() == &lock_page) lock_page.Woken(reason);
}


// What the LEDs show (fx task).
fx::State FeedbackState() {
    fx::State st{};
    st.screen_on = power::ScreenOn();
    const voice::Status v = voice::Get();
    const bool session = v.mode == voice::Mode::kTalk || v.mode == voice::Mode::kListen ||
                         v.mode == voice::Mode::kConversation;
    if (v.mode == voice::Mode::kCapture) {
        st.ambient = fx::Ambient::kCapture;
        st.capture_ms = v.elapsed_ms;
    } else if (pair::Active() && pair::Get().phase != pair::Phase::kPaired) {
        st.ambient = fx::Ambient::kPair;
    } else if (v.replying) {
        st.ambient = fx::Ambient::kSpeak;
        st.level = v.play_level;
    } else if (a_talking.load() || (session && v.speech)) {
        st.ambient = fx::Ambient::kHear;
        st.level = std::clamp((v.level_db + 48.0f) / 38.0f, 0.0f, 1.0f);
    } else if (v.busy && (session || st.screen_on)) {
        st.ambient = fx::Ambient::kThink;
    } else if (session) {
        st.ambient = fx::Ambient::kListen;
    } else {
        st.ambient = st.screen_on ? fx::Ambient::kOff : fx::Ambient::kStandby;
    }
    if (st.ambient == fx::Ambient::kStandby) {
        const tasks::Summary s = tasks::Summarize();
        st.mood = s.fired                    ? fx::Mood::kReminder
                  : s.ask || s.done_unread   ? fx::Mood::kUnread
                  : battery_percent >= 0 && battery_percent < 15 ? fx::Mood::kLowBattery
                                                                 : fx::Mood::kCalm;
    }
    return st;
}

fx::Cue CueNamed(const char* name) {
    static const char* const kNames[] = {"key", "hold", "release", "unlock", "lock", "capture_start", "capture_end",
                                         "capture_chosen", "mark", "answered", "done", "notice", "reminder", "error",
                                         "volume"};
    for (size_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); ++i) {
        if (strcasecmp(name, kNames[i]) == 0) return static_cast<fx::Cue>(i);
    }
    return fx::Cue::kKey;
}

// ------------------------------------------------------------ gestures ----
// PWR A   hold: talk · tap: quick question (wakes in the dark) · double tap:
//         read the newest message · tap then hold: silent capture on/off
// PWR B   tap: back / stop · hold: lock
// both    held together: pairing
enum class GA { kIdle, kDown, kTalking, kGap, kSecond, kWaitUp };
enum class GB { kIdle, kDown, kWaitUp };
GA ga = GA::kIdle;
GB gb = GB::kIdle;
int64_t ga_at = 0;
int64_t gb_at = 0;
bool combo = false;
bool combo_fired = false;
int64_t combo_at = 0;
esp_timer_handle_t gesture_timer = nullptr;
bool gesture_timer_on = false;

// While a gesture is open the UI loop runs every 20 ms, screen on or off.
void GestureTimer(bool on) {
    if (on == gesture_timer_on) return;
    if (!gesture_timer) {
        esp_timer_create_args_t args{};
        args.callback = [](void*) { ui::Wake(); };
        args.dispatch_method = ESP_TIMER_TASK;
        args.name = "gesture";
        esp_timer_create(&args, &gesture_timer);
    }
    gesture_timer_on = on;
    if (on) esp_timer_start_periodic(gesture_timer, 20000);
    else esp_timer_stop(gesture_timer);
}

// Voice message in progress (hold A on a conversation or a contact).
struct Memo {
    bool active;
    char aid[72];
    char id[24];
    char path[48];
    char reply[24];   // a question answered by voice, or ""
} memo{};

bool MemoStart() {
    char aid[72], reply[24];
    if (!power::ScreenOn() || !social::VoiceTarget(ui::TopPage(), aid, sizeof(aid), reply, sizeof(reply))) return false;
    social::NewId(memo.id, sizeof(memo.id));
    store::VoicePath(memo.id, memo.path, sizeof(memo.path));
    if (!voice::MessageBegin(memo.path)) {
        ui::Toast(T("Cannot record now", "暂时无法录音"), true);
        return true;
    }
    std::snprintf(memo.aid, sizeof(memo.aid), "%s", aid);
    std::snprintf(memo.reply, sizeof(memo.reply), "%s", reply);
    memo.active = true;
    fx::Play(fx::Cue::kHold);
    std::printf("HC card gesture=memo\n");
    return true;
}

// A recorded message waits (at most 12 s) for its words from speech-to-text,
// then goes out with them; without the service or the network it goes at once.
struct MemoOut {
    bool waiting;
    char aid[72];
    char id[24];
    char reply[24];
    uint32_t ms;
    char text[sizeof(store::Message::text)];
    std::atomic<bool> ready;
} memo_out{};
esp_timer_handle_t memo_timer = nullptr;

void MemoSend() {   // UI task
    if (!memo_out.waiting) return;
    memo_out.waiting = false;
    if (memo_timer) esp_timer_stop(memo_timer);
    social::VoiceRecorded(memo_out.aid, memo_out.id, memo_out.ms, memo_out.ready.load() ? memo_out.text : "", memo_out.reply);
    std::printf("HC card memo sent ms=%lu text=%u\n", static_cast<unsigned long>(memo_out.ms),
                static_cast<unsigned>(memo_out.ready.load() ? std::strlen(memo_out.text) : 0));
}

void MemoText(const char* text, bool ok) {   // voice task
    if (!memo_out.waiting) return;
    std::snprintf(memo_out.text, sizeof(memo_out.text), "%s", ok ? text : "");
    memo_out.ready = ok && text[0];
    ui::PostCommand("memosent");
}

void MemoStop() {
    memo.active = false;
    const uint32_t ms = voice::MessageEnd();
    if (ms < 800) {
        unlink(memo.path);
        ui::Toast(ms ? T("Too short; not sent", "录音过短，未发送") : T("Recording not saved", "录音未能保存"), ms == 0);
        return;
    }
    fx::Play(fx::Cue::kRelease);
    std::printf("HC card gesture=memo_end ms=%lu\n", static_cast<unsigned long>(ms));
    if (memo_out.waiting) MemoSend();   // the one before goes as it is
    std::snprintf(memo_out.aid, sizeof(memo_out.aid), "%s", memo.aid);
    std::snprintf(memo_out.id, sizeof(memo_out.id), "%s", memo.id);
    std::snprintf(memo_out.reply, sizeof(memo_out.reply), "%s", memo.reply);
    memo_out.ms = ms;
    memo_out.text[0] = '\0';
    memo_out.ready = false;
    memo_out.waiting = true;
    social::VoicePending(memo.aid, ms, memo.reply);
    if (!voice::MessageText(memo.path, MemoText)) {
        MemoSend();
        return;
    }
    if (!memo_timer) {
        esp_timer_create_args_t args{};
        args.callback = [](void*) { ui::PostCommand("memosent"); };
        args.dispatch_method = ESP_TIMER_TASK;
        args.name = "memo";
        esp_timer_create(&args, &memo_timer);
    }
    esp_timer_stop(memo_timer);
    esp_timer_start_once(memo_timer, 12000000);
}

void TalkStart() {
    a_talking = true;
    if (!power::ScreenOn()) power::RequestWake(power::Reason::kTalk);
    power::KeepAwake("talk", true);
    if (MemoStart()) return;
    if (voice::Current() != voice::Mode::kCapture) fx::Play(fx::Cue::kHold);
    voice::TalkBegin();
    std::printf("HC card gesture=talk\n");
}

void TalkStop() {
    if (memo.active) {
        MemoStop();
        power::KeepAwake("talk", false);
        a_talking = false;
        return;
    }
    voice::TalkEnd();
    if (voice::Current() == voice::Mode::kTalk) fx::Play(fx::Cue::kRelease);
    power::KeepAwake("talk", false);
    a_talking = false;
    std::printf("HC card gesture=talk_end\n");
}

// PWR A tap: wakes the dark screen; on screen, cuts an answer short (the
// conversation goes on) or acts as select (the lock screen and home start a
// quick question).
void TapAction() {
    std::printf("HC card gesture=tap\n");
    if (!power::ScreenOn()) {
        power::RequestWake(power::Reason::kKey);
    } else if (voice::Get().replying) {
        voice::Interrupt();
    } else {
        hw::InputInject(hw::kKeyActA);
    }
}

// PWR A double tap: the newest message, read aloud.
void MessagesAction() {
    std::printf("HC card gesture=messages\n");
    if (!power::ScreenOn()) power::RequestWake(power::Reason::kKey);
    const int n = tasks::Count();
    int pick = -1;
    int unread = 0;
    for (int i = 0; i < n; ++i) {
        if (tasks::At(i).unread) {
            if (pick < 0) pick = i;
            ++unread;
        }
    }
    char text[200];
    if (pick < 0) {
        const tasks::Summary s = tasks::Summarize();
        if (s.next_due) {
            char due[24];
            FormatDue(s.next_due, due, sizeof(due), true);   // spoken: Chinese
            std::snprintf(text, sizeof(text), "没有新消息。下一个提醒在%s。", due);
        } else {
            std::snprintf(text, sizeof(text), "%s", "没有新消息。");
        }
        fx::Play(fx::Cue::kNotice);
    } else {
        const tasks::Task t = tasks::At(pick);
        std::snprintf(text, sizeof(text), "%s%s。%s", unread > 1 ? "有几条新消息。最新一条：" : "", t.title, t.detail);
        tasks::MarkRead(t.id);
        task_page.Open(t.id);
        while (ui::TopPage() == &lock_page) ui::Pop(false);
        if (ui::TopPage() != &task_page) ui::Push(&task_page);
        fx::Play(fx::Cue::kDone);
    }
    voice::Say(text);
}

void CaptureAction() {
    std::printf("HC card gesture=capture\n");
    voice::ToggleCapture(!power::ScreenOn());
}

// PWR B tap: back (the page decides: stop an answer, leave a page, lock from
// the lock screen); in the dark, a glance at the lock screen.
void BackAction() {
    std::printf("HC card gesture=back\n");
    const voice::Status v = voice::Get();
    // Speech that is playing stops first, on whatever page, lit or dark (a
    // reminder or a message read aloud); a capture keeps recording. On the
    // voice page the page itself stops the session and goes back.
    if (v.replying && (!power::ScreenOn() || ui::TopPage() != &voice_page)) {
        if (v.mode == voice::Mode::kCapture) voice::Hush();
        else voice::Stop();
        fx::Play(fx::Cue::kKey);
        return;
    }
    if (!power::ScreenOn()) power::RequestWake(power::Reason::kKey);
    else hw::InputInject(hw::kKeyActB);
}

void LockAction() {
    std::printf("HC card gesture=lock\n");
    if (!power::ScreenOn()) return;
    lock_requested = true;   // locks at once, whatever the lock delay
    if (voice::Current() != voice::Mode::kIdle && voice::Current() != voice::Mode::kCapture) voice::Stop();
    power::RequestSleep();
}

void PairAction() {
    std::printf("HC card gesture=pair\n");
    if (!power::ScreenOn()) power::RequestWake(power::Reason::kKey);
    const voice::Mode m = voice::Current();
    if (m != voice::Mode::kIdle && m != voice::Mode::kCapture) voice::Stop();
    pair::Start();   // the Mac (ANet Local) answers on the local network
    static char line[176];
    std::snprintf(line, sizeof(line), "anet-card:1;aid=%s;card=%s;name=%s;av=%s", anode::Aid(), app::DeviceId(), display_name,
                  AvatarCode());
    pairlab::Start(line);   // the other card: radio, then every channel in turn
    if (ui::TopPage() != &pair_page) ui::Push(&pair_page);
}

void GestureTick(int64_t now) {
    if (ga == GA::kIdle && gb == GB::kIdle && !combo) return;
    const uint32_t down = hw::InputKeysDown();
    const bool a_held = down & hw::kKeyActA;
    const bool b_held = down & hw::kKeyActB;
    if (combo) {
        if (a_held && b_held && !combo_fired && now - combo_at >= kComboUs) {
            combo_fired = true;
            PairAction();
        }
        if (!a_held && !b_held) {
            combo = combo_fired = false;
            ga = GA::kIdle;
            gb = GB::kIdle;
        }
    } else {
        switch (ga) {
            case GA::kDown:
                if (a_held && now - ga_at >= kHoldTalkUs) {
                    ga = GA::kTalking;
                    TalkStart();
                }
                break;
            case GA::kGap:
                if (now - ga_at >= kGapUs) {
                    ga = GA::kIdle;
                    TapAction();
                }
                break;
            case GA::kSecond:
                if (a_held && now - ga_at >= kTapHoldUs) {
                    ga = GA::kWaitUp;
                    CaptureAction();
                }
                break;
            default:
                break;
        }
        if (gb == GB::kDown && b_held && now - gb_at >= kLockHoldUs) {
            gb = GB::kWaitUp;
            LockAction();
        }
    }
    if (ga == GA::kIdle && gb == GB::kIdle && !combo) GestureTimer(false);
}

// External power probe (hw::UartRxHigh): changes and time spent low, so one
// unplug test shows whether the signal is usable for a separate setting.
struct RxProbe {
    bool level = true;
    uint32_t changes = 0;
    int64_t low_us = 0;
    int64_t since = 0;
    int64_t next = 0;
} rx_probe;

void ProbeRx(int64_t now) {
    if (now < rx_probe.next) return;
    rx_probe.next = now + 1000000;
    const bool level = hw::UartRxHigh();
    if (level != rx_probe.level) {
        if (!rx_probe.level) rx_probe.low_us += now - rx_probe.since;
        rx_probe.level = level;
        rx_probe.since = now;
        ++rx_probe.changes;
    }
}

// Wi-Fi that does not work: a card without any saved network opens the setup
// portal once it is unlocked; a card whose saved networks cannot be reached
// for a minute offers it once per boot.
void WifiWatch(int64_t now) {
    static int64_t checked = 0;
    static int64_t down_since = 0;
    static bool offered = false;
    static bool has_credentials = true;
    if (offered || now - checked < 2000000) return;
    checked = now;
    if (hw::NetConnected()) {
        down_since = 0;
        return;
    }
    has_credentials = hw::NetHasCredentials();
    if (!down_since) down_since = now;
    if (!power::ScreenOn() || ui::TopPage() != &home_page || portal::Active() || voice::Current() != voice::Mode::kIdle) {
        return;
    }
    if (!has_credentials) {
        offered = true;
        std::printf("HC wifi none saved: opening setup\n");
        setup_page::Open(portal::Mode::kSetup);
    } else if (now - down_since > 60000000) {
        offered = true;
        std::printf("HC wifi unreachable: offering setup\n");
        setup_page::OfferSetup();
    }
}

int PortalBattery() { return battery_percent; }
const char* PortalName() {
    static char name[48];
    std::snprintf(name, sizeof(name), "%s", display_name[0] ? display_name : "");
    if (!name[0]) std::snprintf(name, sizeof(name), "ANet Card %s", app::DeviceId());
    return name;
}

// The volume wheel (YaKa v4.0): the volume everywhere, except in the game that is played with it.
void WheelTick() {
    const int notches = hw::WheelTake();
    if (!notches) return;
    if (arcade_page::WantsWheel()) { arcade_page::Turn(notches); return; }
    if (emu_page::WantsWheel()) { emu_page::Turn(notches); return; }
    if (!power::ScreenOn()) return;
    power::Touch();
    voice::SetVolume(std::clamp(voice::Volume() + notches, voice::kVolumeMin, voice::kVolumeMax));
    fx::Play(fx::Cue::kVolume, voice::Volume());
    char text[24];
    std::snprintf(text, sizeof(text), T("Volume %d", "音量 %d"), voice::Volume());
    ui::Toast(text);
}

void OnTick(int64_t now) {
    WheelTick();
    GestureTick(now);
    pair::Poll(now);
    passing::Poll(now);
    {
        static int64_t mode_at = 0;
        if (now - mode_at > 5 * 1000000LL) {
            mode_at = now;
            memmode::Poll();   // a TF card that came or went changes the automatic mode
        }
    }
    battlog::Poll();   // runs screen on and off, at least every 500 ms
    ProbeRx(now);
    ota::Tick(now);
    // An update check or installation has the network to itself: no new hub
    // cycle or sync starts, but a cycle that has ended is still finished here,
    // or the update would wait for it (ota.cc, QuietNetwork) until its limit.
    // The setup portal needs the memory and a quiet radio as well.
    const bool updating = ota::Active() || portal::Busy();
    // On the ESP32-C6 the game has the memory of a handshake; what came
    // meanwhile is fetched when it is closed.
    const bool network = standby::NetworkAllowed() && !arcade_page::Playing();
    anode::Tick(now, !updating && network);
    if (!updating && network) cardsync::Tick(now);
    rec::SetPaused(updating);
    WifiWatch(now);
    alarms::Tick();
    standby::Tick(now);   // last: it may not return (deep sleep)
}

bool OnKey(const hw::KeyEvent& event, bool screen_on) {
    if (event.injected) return false;
    if (screen_on && (arcade_page::WantsKeys() || emu_page::WantsKeys())) return false;   // a game needs its keys at once
    const bool a = event.key == hw::kKeyActA;
    const bool b = event.key == hw::kKeyActB;
    if (event.pressed && (a || b || screen_on)) fx::Play(fx::Cue::kKey);
    if (!a && !b) return false;   // A, B, the pad: the pages (or a wake in the dark)
    const int64_t now = esp_timer_get_time();
    if (event.pressed) {
        GestureTimer(true);
        // Both main keys together.
        const bool other = a ? gb == GB::kDown : ga == GA::kDown;
        const int64_t other_at = a ? gb_at : ga_at;
        if (!combo && other && now - other_at < kComboSkewUs) {
            combo = true;
            combo_fired = false;
            combo_at = now;
            ga = GA::kWaitUp;
            gb = GB::kWaitUp;
            return true;
        }
        if (a) {
            if (ga == GA::kGap) {
                ga = GA::kSecond;
                ga_at = now;
            } else if (ga == GA::kIdle) {
                ga = GA::kDown;
                ga_at = now;
                // The speech-to-text handshake overlaps the hold; on a
                // conversation the hold records a voice message instead.
                char target[72];
                if (!social::VoiceTarget(ui::TopPage(), target, sizeof(target))) voice::Prepare();
            }
        } else if (gb == GB::kIdle) {
            gb = GB::kDown;
            gb_at = now;
        }
        return true;
    }
    // Release.
    if (combo) return true;   // GestureTick ends the combo once both are up
    if (a) {
        switch (ga) {
            case GA::kDown:
                ga = GA::kGap;   // a tap, unless a second press follows
                ga_at = now;
                break;
            case GA::kTalking:
                ga = GA::kIdle;
                TalkStop();
                break;
            case GA::kSecond:
                ga = GA::kIdle;
                MessagesAction();
                break;
            case GA::kWaitUp:
                ga = GA::kIdle;
                break;
            default:
                break;
        }
    } else {
        if (gb == GB::kDown) BackAction();
        gb = GB::kIdle;
    }
    return true;
}

void OnVoiceChanged() {
    voice_dirty = true;
    fx::Poke();
    ui::Wake();
}

void OnNotify(const tasks::Task& task, bool loud) {
    if (!pending_lock) return;
    xSemaphoreTake(pending_lock, portMAX_DELAY);
    if (pending_count < 4) pending[pending_count++] = {task, loud};
    xSemaphoreGive(pending_lock);
    if (!(loud && alarms::IsAlarm(task))) {   // an alarm's own page rings
        fx::Play(loud ? fx::Cue::kReminder : task.status == tasks::Status::kDone ? fx::Cue::kDone : fx::Cue::kNotice);
    }
    // The UI tick that shows it only runs with the screen on.
    if (loud && !power::ScreenOn()) power::RequestWake(power::Reason::kNotify);
    ui::Wake();
}

// Console lines posted to the UI task.
void UiCommand(const char* line) {
    // "wake": a wake datagram from the gateway (wake.h).
    if (std::strcmp(line, "wake") == 0) {
        wake::Process();
        return;
    }
    // "choose <n>": option n on the approval page on top, as its button would
    // (tests of arbitration without a hand on the card).
    if (std::strncmp(line, "choose ", 7) == 0) {
        ui::Page* top = ui::TopPage();
        if (top && std::strcmp(top->Name(), "approval") == 0) top->Activate(std::atoi(line + 7));
        else std::printf("HC social choose no approval page\n");
        return;
    }
    if (std::strncmp(line, "speak ", 6) == 0) {
        std::printf("HC social speak answered=%d\n", social::AnswerSpoken(line + 6));
        return;
    }
    // "decide <id> <aid>": an agent's request for a decision (social::Received).
    if (std::strncmp(line, "decide ", 7) == 0) {
        social::Decide(line + 7);
        return;
    }
    // "converse <aid | aid prefix | card>": opens the chat with a friend (tests).
    if (std::strncmp(line, "converse ", 9) == 0) {
        const char* want = line + 9;
        const size_t n = std::strlen(want);
        for (int i = 0; i < store::ContactCount(); ++i) {
            store::Contact c{};
            if (!store::ContactAt(i, &c)) continue;
            if (std::strncmp(c.aid, want, n) == 0 || strcasecmp(c.card, want) == 0) {
                social::OpenConversation(c.aid);
                return;
            }
        }
        social::OpenConversation(want);
        return;
    }
    char page[24] = "";
    char action[24] = "";
    std::sscanf(line, "%23s %23s", page, action);
    if (strcasecmp(page, "games") == 0) {
        arcade_page::Command(line + 5);
        return;
    }
    if (strcasecmp(page, "emu") == 0) {
        emu_page::Command(line + 3);
        return;
    }
    if (strcasecmp(page, "shot") == 0) {
        if (!mind::MayShow(ui::TopPage())) { std::printf("HC shot: not of the memory pages\n"); return; }
        arcade_page::Show();
        ui::DumpFrame();   // about 13 s at 115200 baud
        power::Touch();
        return;
    }
    if (strcasecmp(page, "memosent") == 0) {
        MemoSend();
        return;
    }
    if (strcasecmp(page, "pairmode") == 0) {
        power::Touch();   // as the A+B hold would
        PairAction();
        return;
    }
    if (strcasecmp(page, "celebrate") == 0) {
        // celebrate <aid>: the new-friend page for a stored contact; "demo": a sample.
        power::Touch();
        store::Contact c{};
        const int i = action[0] ? store::FindContact(line + 10) : -1;
        if (i >= 0 && store::ContactAt(i, &c)) {
            Celebrate(c);
        } else {
            std::snprintf(c.name, sizeof(c.name), "%s", "陈");
            std::snprintf(c.card, sizeof(c.card), "%s", "AA74");
            avatar::Code demo = avatar::Default();
            avatar::Decode("a1-0000610304", &demo);
            std::memcpy(c.avatar, demo.v, sizeof(c.avatar));
            c.flags = store::kContactAvatar;
            Celebrate(c);
        }
        return;
    }
    if (strcasecmp(page, "avatar") == 0) {
        while (ui::TopPage() == &lock_page) ui::Pop(false);
        ui::Push(avatar_page::Editor());
        return;
    }
    if (strcasecmp(page, "standbynow") == 0) {
        standby::SleepNow();   // on the UI task, like the timed entry
        return;
    }
    if (strcasecmp(page, "alarms") == 0) {
        while (ui::TopPage() == &lock_page) ui::Pop(false);
        ui::Push(alarms::ListPage());
        return;
    }
    if (strcasecmp(page, "mindask") == 0) {
        ctx::Ask();
        return;
    }
    if (strcasecmp(page, "mindrest") == 0) {
        mind::Rest();
        return;
    }
    if (strcasecmp(page, "ctxmark") == 0) {
        ui::RequestFullRedraw();
        return;
    }
    if (strcasecmp(page, "mindpage") == 0) {
        if (!mind::IsMindPage(ui::TopPage())) ui::Push(mind::Page());
        return;
    }
    if (strcasecmp(page, "voicepage") == 0) {
        while (ui::TopPage() == &lock_page) ui::Pop(false);
        if (ui::TopPage() != &voice_page) ui::Push(&voice_page);
        return;
    }
    if (strcasecmp(page, "alarmtest") == 0) {
        // Rings a test alarm now (the inbox is not touched).
        tasks::Task t{};
        std::snprintf(t.id, sizeof(t.id), "A%s", "TEST");
        std::snprintf(t.title, sizeof(t.title), "%s", action[0] ? action : "测试闹钟");
        t.status = tasks::Status::kTodo;
        t.fired = true;
        while (ui::TopPage() == &lock_page) ui::Pop(false);
        alarms::Ring(t);
        return;
    }
    if (strcasecmp(page, "portal") == 0) {
        power::Touch();
        if (strcasecmp(action, "stop") == 0) {
            if (setup_page::IsSetupPage(ui::TopPage())) ui::Pop();
            else portal::Stop();
        } else {
            while (ui::TopPage() == &lock_page) ui::Pop(false);
            setup_page::Open(strcasecmp(action, "files") == 0 ? portal::Mode::kFiles : portal::Mode::kSetup);
        }
        return;
    }
    if (strcasecmp(page, "unlock") == 0) {
        while (ui::TopPage() == &lock_page) ui::Pop(false);
        return;
    }
    if (strcasecmp(page, "lock") == 0) {
        lock_requested.store(true);   // lock now, whatever the auto-lock delay
        OnSleep();
        return;
    }
    ui::Page* target = nullptr;
    if (strcasecmp(page, "home") == 0) {
        ui::PopToRoot();
        return;
    }
    if (strcasecmp(page, "inbox") == 0) target = &inbox_page;
    if (strcasecmp(page, "capture") == 0) target = &capture_page;
    if (strcasecmp(page, "settings") == 0) target = &settings_page;
    if (strcasecmp(page, "contacts") == 0) target = social::ContactsPage();
    if (strcasecmp(page, "addtap") == 0) target = social::TapToAdd();
    if (strcasecmp(page, "messages") == 0) target = social::MessagesPage();
    if (strcasecmp(page, "recordings") == 0) target = rec_page::List();
    if (strcasecmp(page, "task") == 0 && action[0]) {
        task_page.Open(action);
        target = &task_page;
    }
    if (target) {
        ui::PopToRoot();
        ui::Push(target, false);
        return;
    }
    // Everything else is a hardware-check route ("run display", ...).
    app::HandleCommand(line);
}

}  // namespace

// A test file for "anet filetest": a repeating pattern, read in pieces.
int PatternRead(void*, size_t offset, uint8_t* buf, size_t max) {
    for (size_t i = 0; i < max; ++i) buf[i] = static_cast<uint8_t>((offset + i) * 7 + 3);
    return static_cast<int>(max);
}

void PrintAnetResult(esp_err_t status, const anet::Result& r) {
    std::printf("HC anet result status=%s state=%s provider=\"%s\" task=%s attempts=%d ms=%d reason=\"%s\"\n",
                esp_err_to_name(status), r.state, r.provider, r.task_id[0] ? r.task_id : "-", r.attempts, r.elapsed_ms,
                r.reason);
    if (r.output && r.output_len) std::printf("HC anet output %.*s\n", 1500, r.output);
}

// anet                       status
// anet url <url|->           the bridge, e.g. http://10.7.7.62:47300
// anet key <hex|->           the card's secret (use @file; never echoed)
// anet whoami | find <skill> | call <skill> <json> | intent <text> | ask <aid> <text> | filetest <bytes>
void NfcConsoleTask(void* arg) {
    static const std::atomic_bool kNever{false};
    const char* rest = static_cast<const char*>(arg);
    char sub[12] = "";
    std::sscanf(rest, "%11s", sub);
    const char* text = rest + std::strlen(sub);
    while (*text == ' ') ++text;
    if (strcasecmp(sub, "poll") == 0) {
        nfc::Tag tag{};
        const esp_err_t r = nfc::Poll(&tag, 10000, kNever);
        char content[96] = "", kind[24] = "";
        const esp_err_t read = r == ESP_OK ? nfc::ReadText(tag, content, sizeof(content), kind, sizeof(kind)) : r;
        nfc::Sleep();
        std::printf("HC nfc poll result=%s type=\"%s\" sak=%02x ndef=%s kind=\"%s\" text=\"%s\"\n",
                    esp_err_to_name(r), tag.type, tag.sak, esp_err_to_name(read), kind, content);
    } else if (strcasecmp(sub, "scan") == 0) {
        std::printf("HC nfc scan result=%s\n", esp_err_to_name(nfc::Scan()));
    } else if (strcasecmp(sub, "target") == 0) {
        // nfc target on|off: allows tag emulation and the exchange (diagnostics; can hold the bus low).
        nfc::AllowTargetMode(std::strstr(rest + 6, "on") != nullptr);
        std::printf("HC nfc target_mode=%d\n", nfc::TargetModeAllowed());
    } else if (strcasecmp(sub, "emulate") == 0) {
        char line[64];
        std::snprintf(line, sizeof(line), "%s", *text ? text : "ANet Card");
        const esp_err_t r = nfc::Emulate(line, 15000, kNever);
        nfc::Sleep();
        std::printf("HC nfc emulate result=%s\n", esp_err_to_name(r));
    } else if (strcasecmp(sub, "exchange") == 0) {
        char mine[64], peer[176];
        std::snprintf(mine, sizeof(mine), "anet-card:1;card=%s;test=console", app::DeviceId());
        nfc::ExchangeResult result{};
        const esp_err_t r = nfc::Exchange(mine, peer, sizeof(peer), 30000, kNever, &result);
        std::printf("HC nfc exchange_done result=%s peer=\"%s\"\n", esp_err_to_name(r), peer);
    } else {
        std::printf("HC nfc ready=%d firmware=%08lx (nfc poll|emulate [text]|exchange)\n", nfc::Ready(),
                    static_cast<unsigned long>(nfc::FirmwareVersion()));
    }
    vTaskDelete(nullptr);
}

void AnetConsole(const char* rest) {
    char sub[12] = "";
    std::sscanf(rest, "%11s", sub);
    const char* arg = rest + std::strlen(sub);
    while (*arg == ' ') ++arg;
    if (!sub[0] || strcasecmp(sub, "status") == 0) {
        const anet::Stats s = anet::GetStats();
        std::printf("HC anet configured=%d url=%s calls=%d failures=%d last_skill=%s last_ms=%d last_error=\"%s\"\n",
                    s.configured, anet::Url()[0] ? anet::Url() : "-", s.calls, s.failures, s.last_skill[0] ? s.last_skill : "-",
                    s.last_ms, s.last_error);
        return;
    }
    if (strcasecmp(sub, "url") == 0) {
        const esp_err_t result = anet::SetUrl(std::strcmp(arg, "-") == 0 ? "" : arg);
        std::printf("HC anet url %s (%s)\n", esp_err_to_name(result), anet::Url()[0] ? anet::Url() : "-");
        return;
    }
    if (strcasecmp(sub, "key") == 0) {
        char key[80] = "";
        std::sscanf(arg, "%79s", key);
        const esp_err_t result = anet::SetKey(std::strcmp(key, "-") == 0 ? "" : key);
        std::printf("HC anet key %s (length %u)\n", esp_err_to_name(result), static_cast<unsigned>(std::strlen(key)));
        std::memset(key, 0, sizeof(key));
        return;
    }
    if (strcasecmp(sub, "whoami") == 0) {
        constexpr size_t kSize = 1024;
        auto* out = static_cast<char*>(std::malloc(kSize));
        if (!out) return;
        const esp_err_t result = anet::WhoAmI(out, kSize);
        std::printf("HC anet whoami %s %s\n", esp_err_to_name(result), result == ESP_OK ? out : "");
        std::free(out);
        return;
    }
    if (strcasecmp(sub, "find") == 0) {
        anet::Provider providers[anet::kMaxProviders];
        int count = 0;
        const esp_err_t result = anet::Find(arg, providers, anet::kMaxProviders, &count);
        std::printf("HC anet find %s count=%d\n", esp_err_to_name(result), count);
        for (int i = 0; i < count; ++i) std::printf("HC anet provider name=\"%s\" aid=%s\n", providers[i].name, providers[i].aid);
        return;
    }
    constexpr size_t kOut = 2048;
    auto* out = static_cast<char*>(std::malloc(kOut));
    if (!out) {
        std::printf("HC anet out of memory\n");
        return;
    }
    anet::Result r{};
    r.output = out;
    r.output_size = kOut;
    anet::Call call;
    esp_err_t status = ESP_ERR_INVALID_ARG;
    char skill[40] = "";
    if (strcasecmp(sub, "call") == 0) {
        std::sscanf(arg, "%39s", skill);
        const char* json_args = arg + std::strlen(skill);
        while (*json_args == ' ') ++json_args;
        call.skill = skill;
        call.args = json_args;
        status = anet::Invoke(call, &r);
    } else if (strcasecmp(sub, "intent") == 0) {
        // The arguments are built in the output buffer's upper half.
        char* args = out + kOut / 2;
        std::memcpy(args, "{\"text\":\"", 9);
        const int n = json::Escape(arg, args + 9, kOut / 2 - 12);
        if (n >= 0) {
            std::memcpy(args + 9 + n, "\"}", 3);
            r.output_size = kOut / 2;
            call.skill = "intent.classify";
            call.args = args;
            status = anet::Invoke(call, &r);
            const json::Value v = json::Parse(out, r.output_len);
            char mode[16] = "", meaning[48] = "";
            double p = 0;
            v.Get("mode").Str(mode, sizeof(mode));
            v.Get("meaning").Str(meaning, sizeof(meaning));
            v.Get("p").Num(&p);
            std::printf("HC anet intent mode=%s p=%.4f meaning=\"%s\" ms=%d\n", mode[0] ? mode : "-", p, meaning, r.elapsed_ms);
        }
    } else if (strcasecmp(sub, "ask") == 0) {
        char aid[80] = "";
        std::sscanf(arg, "%79s", aid);
        const char* text = arg + std::strlen(aid);
        while (*text == ' ') ++text;
        call.aid = aid;
        call.text = text;
        call.timeout_ms = 120000;
        status = anet::Invoke(call, &r);
    } else if (strcasecmp(sub, "filetest") == 0) {
        // Exercises the raw-part path: a capability call that carries a file.
        anet::File file{"pattern.bin", "application/octet-stream", static_cast<size_t>(std::max(1, std::atoi(arg))),
                        PatternRead, nullptr};
        call.skill = "intent.classify";
        call.args = "{\"text\":\"file test\"}";
        call.files = &file;
        call.file_count = 1;
        call.retry_elsewhere = false;
        status = anet::Invoke(call, &r);
    } else {
        std::printf("HC anet unknown subcommand %s\n", sub);
        std::free(out);
        return;
    }
    PrintAnetResult(status, r);
    std::free(out);
}

bool HandleConsole(const char* line) {
    char word[16] = "";
    std::sscanf(line, "%15s", word);
    const char* rest = line + std::strlen(word);
    while (*rest == ' ') ++rest;
    if (strcasecmp(word, "talk") == 0) {
        // Simulated hold of A for `rest` seconds (default 3).
        const int seconds = rest[0] ? std::max(1, std::atoi(rest)) : 3;
        power::RequestWake(power::Reason::kTalk);
        voice::Prepare();                      // as A pressed
        vTaskDelay(pdMS_TO_TICKS(350));        // the hold that makes it a talk
        voice::TalkBegin();
        vTaskDelay(pdMS_TO_TICKS(seconds * 1000));
        voice::TalkEnd();
        std::printf("console: talk %d s\n", seconds);
    } else if (strcasecmp(word, "portal") == 0) {
        // portal [setup|files|stop]: no argument prints the state.
        if (strcasecmp(rest, "lan on") == 0 || strcasecmp(rest, "lan off") == 0) {
            portal::SetLanAccess(strcasecmp(rest, "lan on") == 0);
            std::printf("HC portal lan=%s\n", rest + 4);
        } else if (!rest[0] || strcasecmp(rest, "status") == 0) {
            // The session password is the one on the screen (console access is physical access).
            const portal::Status st = portal::Get();
            std::printf("HC portal active=%d mode=%s ssid=%s password=%s stations=%d join=%d join_ssid=\"%s\" reason=%s "
                        "requests=%lu\n",
                        st.active, st.mode == portal::Mode::kSetup ? "setup" : "files", st.ssid, st.password, st.stations,
                        static_cast<int>(st.join), st.join_ssid, st.reason[0] ? st.reason : "-",
                        static_cast<unsigned long>(st.requests));
        } else if (std::strncmp(rest, "probe ", 6) == 0) {
            // portal probe <ssid> <password>: this card tests another card's access point.
            char ssid[33] = "", password[65] = "";
            std::sscanf(rest + 6, "%32s %64s", ssid, password);
            portal::Probe(ssid, password);
        } else {
            char cmd[40];
            std::snprintf(cmd, sizeof(cmd), "portal %s", rest);
            ui::PostCommand(cmd);
        }
    } else if (strcasecmp(word, "celebrate") == 0 || strcasecmp(word, "avatar") == 0) {
        // celebrate [aid|demo]: the new-friend page; avatar: the avatar editor;
        // avatar set <code>: sets the card's avatar.
        if (strcasecmp(word, "avatar") == 0 && std::strncmp(rest, "set ", 4) == 0) {
            avatar::Code code{};
            if (avatar::Decode(rest + 4, &code)) avatar_page::SetMine(code);
            std::printf("HC avatar code=%s\n", avatar_page::MineText());
        } else {
            char cmd[96];
            std::snprintf(cmd, sizeof(cmd), "%s %s", word, rest);
            ui::PostCommand(cmd);
        }
    } else if (strcasecmp(word, "diag") == 0) {
        // diag [log N|mark|flush|files|cat NAME]: the operation journal (diag.h).
        if (std::strncmp(rest, "log", 3) == 0) {
            const int n = std::atoi(rest + 3);
            diag::PrintJournal(n > 0 ? n : 40);
        } else if (strcasecmp(rest, "mark") == 0) {
            diag::Record(diag::Event::kMark);
            diag::Capture(diag::Incident::kMark, true);
        } else if (strcasecmp(rest, "flush") == 0) {
            diag::Flush();
        } else if (strcasecmp(rest, "files") == 0) {
            diag::ListFiles();
        } else if (std::strncmp(rest, "cat ", 4) == 0) {
            diag::PrintFile(rest + 4);
        }
        diag::PrintStatus();
    } else if (strcasecmp(word, "heap") == 0 && std::strcmp(rest, "tasks") == 0) {
        // heap tasks: current and peak heap per task (diagnostic builds with
        // CONFIG_HEAP_TASK_TRACKING; ended tasks too with HEAP_TRACK_DELETED_TASKS).
#ifdef CONFIG_HEAP_TASK_TRACKING
        heap_caps_print_all_task_stat_overview(stdout);
#else
        std::printf("HC heap tasks: not tracked in this build\n");
#endif
    } else if (strcasecmp(word, "heap") == 0 && std::strcmp(rest, "low") == 0) {
        // heap low: the lowest free memory since the last "heap low". A network cycle measures its own and ends this one.
        std::printf("HC heap low=%u free=%u largest=%u\n", static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)), static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                    static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
        heap_caps_monitor_local_minimum_free_size_stop();
        heap_caps_monitor_local_minimum_free_size_start();
    } else if (strcasecmp(word, "heap") == 0) {
        // heap: free memory by capability (DMA-capable is what Wi-Fi buffers need).
        std::printf("HC heap all=%u dma=%u dma_largest=%u rtc=%u rtc_largest=%u internal_min=%u\n",
                    heap_caps_get_free_size(MALLOC_CAP_8BIT), heap_caps_get_free_size(MALLOC_CAP_DMA),
                    heap_caps_get_largest_free_block(MALLOC_CAP_DMA), heap_caps_get_free_size(MALLOC_CAP_RTCRAM),
                    heap_caps_get_largest_free_block(MALLOC_CAP_RTCRAM), heap_caps_get_minimum_free_size(MALLOC_CAP_DMA));
        heap_caps_print_heap_info(MALLOC_CAP_8BIT);
    } else if (strcasecmp(word, "uidemo") == 0) {
        // uidemo answer <text>: shows <text> as an answer (layout tests, no network).
        // uidemo signals on|off: sample icons on the lock screen.
        if (std::strncmp(rest, "signals", 7) == 0) {
            demo_signals = std::strstr(rest, "off") == nullptr;
            ui::Wake();
        } else if (std::strncmp(rest, "answer ", 7) == 0) {
            voice::DemoReply(rest + 7);
            ui::PostCommand("voicepage");
        }
    } else if (strcasecmp(word, "listen") == 0) {
        voice::Listen();
    } else if (strcasecmp(word, "capture") == 0) {
        voice::ToggleCapture(!power::ScreenOn());
    } else if (strcasecmp(word, "mark") == 0) {
        voice::Mark();
    } else if (strcasecmp(word, "vstop") == 0) {
        voice::Stop();
    } else if (strcasecmp(word, "vstatus") == 0) {
        voice::PrintStatus();
    } else if (strcasecmp(word, "nearby") == 0) {
        nearby::Console(rest);
    } else if (strcasecmp(word, "ctx") == 0) {
        ctx::Console(rest);
    } else if (strcasecmp(word, "mind") == 0) {
        mind::Console(rest);
    } else if (strcasecmp(word, "passing") == 0) {
        passing::Console(rest);
    } else if (strcasecmp(word, "link") == 0) {
        blelink::Console(rest);
    } else if (strcasecmp(word, "ultra") == 0) {
        ultra::Console(rest);
    } else if (strcasecmp(word, "standby") == 0) {
        // standby: status; standby now: deep sleep at once; standby level <0|1|2>.
        if (std::strncmp(rest, "level ", 6) == 0) standby::Set(static_cast<standby::Level>(std::clamp(std::atoi(rest + 6), 0, 2)));
        else if (std::strcmp(rest, "now") == 0) ui::PostCommand("standbynow");
        else if (std::strncmp(rest, "test ", 5) == 0) standby::TestPeriod(static_cast<uint32_t>(std::atoi(rest + 5)));
        standby::PrintStatus();
    } else if (strcasecmp(word, "alarm") == 0) {
        alarms::Console(rest);
    } else if (strcasecmp(word, "storage") == 0) {
        hw::StorageProbe();
    } else if (strcasecmp(word, "vlevels") == 0) {
        voice::LogLevels(std::strcmp(rest, "off") != 0);
    } else if (strcasecmp(word, "always") == 0) {
        voice::SetAlwaysCapture(std::strcmp(rest, "on") == 0);
        std::printf("console: always capture %s\n", voice::AlwaysCapture() ? "on" : "off");
    } else if (strcasecmp(word, "mmkey") == 0) {
        // The key is stored, never echoed.
        char key[192] = "";
        std::sscanf(rest, "%191s", key);
        const esp_err_t result = mm::SetKey(key);
        std::printf("console: minimax key %s (length %u)\n", esp_err_to_name(result), static_cast<unsigned>(std::strlen(key)));
        std::memset(key, 0, sizeof(key));
        voice_dirty = true;
    } else if (strcasecmp(word, "mmvoice") == 0) {
        std::printf("console: minimax voice %s (%s)\n", esp_err_to_name(mm::SetVoice(rest)), mm::Voice());
    } else if (strcasecmp(word, "nfc") == 0) {
        // nfc poll | emulate [text] | exchange: runs in its own task (the calls block).
        static char arg[96];
        std::snprintf(arg, sizeof(arg), "%s", rest);
        xTaskCreate(NfcConsoleTask, "nfc_console", 6144, arg, 3, nullptr);
    } else if (strcasecmp(word, "ota") == 0) {
        // ota: status; ota check [web|mac]; ota install; ota restart (after an installation).
        if (strncasecmp(rest, "check", 5) == 0) {
            std::printf("HC ota check started=%d\n", ota::Check(std::strstr(rest, "web") != nullptr));
        } else if (strcasecmp(rest, "install") == 0) {
            std::printf("HC ota install started=%d\n", ota::Install());
        } else if (strcasecmp(rest, "reject") == 0) {
            // Rollback test: a pending image is marked invalid and the previous one boots.
            std::printf("HC ota reject accepted=%d\n", ota::Reject());
        } else if (strcasecmp(rest, "restart") == 0 && ota::Get().phase == ota::Phase::kReady) {
            std::printf("HC ota restarting\n");
            vTaskDelay(pdMS_TO_TICKS(200));
            esp_restart();
        } else {
            ota::PrintStatus();
        }
    } else if (strcasecmp(word, "sync") == 0) {
        // sync: state-document sync with ANet Local; "sync now" runs it soon.
        if (strcasecmp(rest, "now") == 0) cardsync::MarkDirty();
        cardsync::PrintStatus();
    } else if (strcasecmp(word, "anode") == 0) {
        // anode: status of the card's ANet identity; anode kick | reset
        if (strcasecmp(rest, "kick") == 0) anode::Kick();
        if (strcasecmp(rest, "reset") == 0) anode::Reset();
        anode::PrintStatus();
        anode::PrintWait();
    } else if (strcasecmp(word, "social") == 0) {
        // social demo: a sample contact with a few messages, to check the pages.
        // social add <aid> <name>: adds a contact; social agent <aid> <name>: adds
        // an ANet Inbox (an agent's node, which may ask for decisions);
        // social remove <aid>: removes a contact and its conversation;
        // social send <aid> <text>: queues a text. social: lists the stored contacts.
        char sub[8] = "", aid[72] = "";
        int consumed = 0;
        std::sscanf(rest, "%7s %71s %n", sub, aid, &consumed);
        const bool agent = strcasecmp(sub, "agent") == 0;
        if ((strcasecmp(sub, "add") == 0 || agent) && aid[0]) {
            store::Contact c{};
            std::snprintf(c.aid, sizeof(c.aid), "%s", aid);
            std::snprintf(c.name, sizeof(c.name), "%s", consumed ? rest + consumed : agent ? "Agent" : "测试");
            std::snprintf(c.card, sizeof(c.card), "%s", agent ? "AGENT" : "TEST");
            if (agent) c.flags |= store::kContactAgent;
            c.added = static_cast<uint32_t>(time(nullptr));
            store::SaveContact(c);
            ContactChanged(c, true);
        } else if (strcasecmp(sub, "remove") == 0 && aid[0]) {
            // social remove <aid>: removes a contact and its conversation (tests).
            store::Contact c{};
            const int i = store::FindContact(aid);
            if (i >= 0 && store::ContactAt(i, &c) && store::RemoveContact(aid) == ESP_OK) ContactChanged(c, false);
            else std::printf("HC social remove unknown aid=%.16s\n", aid);
        } else if (strcasecmp(sub, "send") == 0 && aid[0] && consumed) {
            std::printf("HC social send queued=%d\n", social::SendText(aid, rest + consumed));
        }
        if (strcasecmp(sub, "tone") == 0 && aid[0]) {
            // social tone <aid> <seconds>: a voice message of a 500 Hz tone (transfer tests).
            const int seconds = consumed ? std::max(1, std::min(60, std::atoi(rest + consumed))) : 3;
            char id[24], path[48];
            social::NewId(id, sizeof(id));
            store::VoicePath(id, path, sizeof(path));
            store::Pin(true);
            FILE* f = std::fopen(path, "wb");
            if (f) {
                // 500 Hz: one period is 32 samples at 16 kHz.
                uint8_t period[32];
                for (int k = 0; k < 32; ++k) {
                    int pcm = static_cast<int>(8000.0f * std::sin(2.0f * 3.14159265f * k / 32.0f));
                    const int sign = pcm < 0 ? 0x80 : 0;
                    pcm = std::min(std::abs(pcm), 32635) + 0x84;
                    int e = 7;
                    for (int mask = 0x4000; e > 0 && !(pcm & mask); mask >>= 1) --e;
                    period[k] = static_cast<uint8_t>(~(sign | (e << 4) | ((pcm >> (e + 3)) & 0x0F)));
                }
                uint8_t block[1024];
                for (size_t k = 0; k < sizeof(block); ++k) block[k] = period[k % 32];
                for (int i = 0; i < seconds * 16000; i += sizeof(block)) {
                    std::fwrite(block, 1, sizeof(block), f);
                    vTaskDelay(1);   // flash writes hold the CPU: let the idle task run
                }
                std::fclose(f);
            }
            store::Pin(false);
            social::VoiceRecorded(aid, id, static_cast<uint32_t>(seconds) * 1000, "Test tone");
        }
        if (strcasecmp(sub, "ring") == 0) store::PrintRing();
        // social speak <text>: answers the question on screen with <text> as
        // if it were spoken (question.voice tests without a microphone).
        if (strcasecmp(sub, "speak") == 0 && aid[0]) {
            char command[120];
            std::snprintf(command, sizeof(command), "speak %s", rest + 6);
            ui::PostCommand(command);
            ui::Wake();
        }
        // social choose <n>: option n on the open approval page.
        if (strcasecmp(sub, "choose") == 0 && aid[0]) {
            char command[16];
            std::snprintf(command, sizeof(command), "choose %d", std::atoi(aid));
            ui::PostCommand(command);
            ui::Wake();
        }
        if (strcasecmp(sub, "stt") == 0 && aid[0]) {
            // social stt <voice id>: speech-to-text of a stored voice message (tests).
            char path[40];
            store::VoicePath(aid, path, sizeof(path));
            std::printf("HC social stt heap_free=%u largest=%u\n", static_cast<unsigned>(esp_get_free_heap_size()),
                        static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
            const bool queued = voice::MessageText(path, [](const char* text, bool ok) {
                std::printf("HC social stt ok=%d text=\"%s\" heap_min=%u\n", ok, text,
                            static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)));
            });
            std::printf("HC social stt queued=%d\n", queued);
        }
        if (strcasecmp(sub, "open") == 0 && aid[0]) {
            char cmd[96];
            std::snprintf(cmd, sizeof(cmd), "converse %s", aid);
            ui::PostCommand(cmd);
        }
        // social decide <id> <aid>: opens a stored request of the agent <aid>
        // as its arrival would, without the cue (tests; a quiet request later).
        if (strcasecmp(sub, "decide") == 0 && aid[0] && consumed && rest[consumed]) {
            char cmd[104];
            std::snprintf(cmd, sizeof(cmd), "decide %s %.71s", aid, rest + consumed);
            ui::PostCommand(cmd);
        }
        if (strcasecmp(rest, "demo") == 0) {
            store::Contact c{};
            std::snprintf(c.aid, sizeof(c.aid), "%s", "bafyreidemo0000000000000000000000000000000000000000000demo1");
            std::snprintf(c.name, sizeof(c.name), "%s", "陈");
            std::snprintf(c.card, sizeof(c.card), "%s", "AA74");
            c.added = static_cast<uint32_t>(time(nullptr));
            store::SaveContact(c);
            const char* lines[] = {"晚上一起吃饭吗？", "七点，老地方。",
                                   "资料发你邮箱了。合同第三条的付款节点改成验收后三十日内，第五条违约金比例按上次讨论的百分之五写入，"
                                   "其余条款不变。明天上午十点前请回复是否同意，我好安排盖章。"};
            for (int i = 0; i < 3; ++i) {
                store::Message m{};
                social::NewId(m.id, sizeof(m.id));
                std::snprintf(m.peer, sizeof(m.peer), "%s", c.aid);
                m.at = static_cast<uint32_t>(time(nullptr)) - 300 + i * 60;
                m.dir = i == 1 ? store::Dir::kOut : store::Dir::kIn;
                m.kind = store::Kind::kText;
                m.state = i == 1 ? store::State::kRead : store::State::kReceived;
                std::snprintf(m.text, sizeof(m.text), "%s", lines[i]);
                store::Append(m);
            }
        }
        for (int i = 0; i < store::ContactCount(); ++i) {
            store::Contact c{};
            store::ContactAt(i, &c);
            std::printf("HC social contact name=%s card=%s aid=%.24s unread=%u messages=%d last=\"%s\"\n", c.name, c.card,
                        c.aid, c.unread, store::MessageCount(c.aid), c.last);
        }
        uint32_t used = 0, total = 0;
        store::Usage(&used, &total);
        std::printf("HC social store=%d contacts=%d used_kb=%lu total_kb=%lu\n", store::Ready(), store::ContactCount(),
                    static_cast<unsigned long>(used), static_cast<unsigned long>(total));
    } else if (strcasecmp(word, "battlog") == 0) {
        // battlog [clear]: the hourly battery samples kept in NVS.
        if (strcasecmp(rest, "clear") == 0) battlog::Clear();
        else battlog::Print();
    } else if (strcasecmp(word, "prefs") == 0) {
        // prefs [screen <0..5>] [lock <0..4>] [readout <0..2>]: the Settings values, by index.
        char key[12] = "";
        int value = -1;
        const char* p = rest;
        int used = 0;
        while (std::sscanf(p, "%11s %d%n", key, &value, &used) == 2) {
            if (strcasecmp(key, "screen") == 0 && value >= 0 && value < kScreenChoices) {
                screen_choice = value;
                SavePref("screen", value);
            } else if (strcasecmp(key, "lock") == 0 && value >= 0 && value < kLockChoices) {
                lock_choice = value;
                SavePref("lock", value);
            } else if (strcasecmp(key, "readout") == 0 && value >= 0 && value <= 2) {
                voice::SetReadout(static_cast<voice::Readout>(value));
            }
            p += used;
        }
        std::printf("HC prefs screen_ms=%lu lock_s=%lu readout=%d\n", static_cast<unsigned long>(ScreenTimeoutMs()),
                    static_cast<unsigned long>(LockDelayS()), static_cast<int>(voice::GetReadout()));
    } else if (strcasecmp(word, "ask") == 0) {
        power::RequestWake(power::Reason::kConsole);
        voice::Ask(rest);
        std::printf("console: ask queued\n");
    } else if (strcasecmp(word, "memmode") == 0) {
        // memmode [auto|responsive|lean]: no argument prints the mode in effect.
        if (strcasecmp(rest, "auto") == 0) memmode::Set(memmode::Setting::kAuto);
        else if (strcasecmp(rest, "responsive") == 0) memmode::Set(memmode::Setting::kResponsive);
        else if (strcasecmp(rest, "lean") == 0) memmode::Set(memmode::Setting::kLean);
        memmode::Print();
    } else if (strcasecmp(word, "say") == 0) {
        voice::Say(rest);
        std::printf("console: say queued\n");
    } else if (strcasecmp(word, "sleep") == 0) {
        power::RequestSleep();
    } else if (strcasecmp(word, "wake") == 0) {
        power::RequestWake(power::Reason::kConsole);
    } else if (strcasecmp(word, "power") == 0) {
        power::PrintStats();
        const int64_t low = rx_probe.low_us + (rx_probe.level ? 0 : esp_timer_get_time() - rx_probe.since);
        std::printf("HC power uart_rx=%d changes=%lu low_s=%lld\n", hw::UartRxHigh(),
                    static_cast<unsigned long>(rx_probe.changes), static_cast<long long>(low / 1000000));
    } else if (strcasecmp(word, "time") == 0) {
        char clock[8], date[32];
        FormatClock(clock, sizeof(clock));
        FormatDate(date, sizeof(date));
        std::printf("HC time valid=%d clock=%s date=%s epoch=%lld\n", hw::TimeValid(), clock, date,
                    static_cast<long long>(time(nullptr)));
    } else if (strcasecmp(word, "task") == 0) {
        // task list | task clear | task notify <id> <status> <title> [detail]
        char sub[12] = "";
        std::sscanf(rest, "%11s", sub);
        if (strcasecmp(sub, "list") == 0) {
            tasks::Print();
        } else if (strcasecmp(sub, "clear") == 0) {
            tasks::Clear();
        } else if (strcasecmp(sub, "notify") == 0 || strcasecmp(sub, "quiet") == 0) {
            const bool loud = strcasecmp(sub, "notify") == 0;
            char buffer[256];
            std::snprintf(buffer, sizeof(buffer), "%s", rest + std::strlen(sub));
            // Fields separated by '|': id|status|title|detail
            char* fields[4] = {};
            int n = 0;
            for (char* p = buffer; n < 4 && p;) {
                while (*p == ' ') ++p;
                fields[n++] = p;
                p = std::strchr(p, '|');
                if (p) *p++ = '\0';
            }
            if (n >= 3) {
                char line2[300];
                std::snprintf(line2, sizeof(line2), "%s\t%s\t1\t%d\t%lld\t%s\t%s", fields[0], fields[1], loud,
                              static_cast<long long>(time(nullptr)), fields[2], n > 3 ? fields[3] : "");
                tasks::Task task{};
                // Reuse the gateway parser through the same line format.
                char* f[7] = {};
                int k = 0;
                for (char* p = line2; k < 7;) {
                    f[k++] = p;
                    char* tab = std::strchr(p, '\t');
                    if (!tab) break;
                    *tab = '\0';
                    p = tab + 1;
                }
                std::snprintf(task.id, sizeof(task.id), "%s", f[0]);
                task.status = std::strcmp(f[1], "working") == 0 ? tasks::Status::kWorking
                              : std::strcmp(f[1], "ask") == 0   ? tasks::Status::kAsk
                              : std::strcmp(f[1], "error") == 0 ? tasks::Status::kError
                              : std::strcmp(f[1], "todo") == 0 ? tasks::Status::kTodo
                                                                   : tasks::Status::kDone;
                task.unread = true;
                std::snprintf(task.title, sizeof(task.title), "%s", f[5]);
                std::snprintf(task.detail, sizeof(task.detail), "%s", k > 6 ? f[6] : "");
                tasks::Upsert(task);
                OnNotify(task, loud);
                std::printf("console: task %s %s\n", task.id, tasks::StatusName(task.status));
            } else {
                std::printf("console: task notify <id>|<status>|<title>|<detail>\n");
            }
        } else {
            std::printf("console: task list | clear | notify id|status|title|detail | quiet ...\n");
        }
    } else if (strcasecmp(word, "anet") == 0) {
        AnetConsole(rest);
    } else if (strcasecmp(word, "pair") == 0) {
        // pair start | confirm | cancel | list | ping [index] | status
        char sub[12] = "";
        int index = -1;
        std::sscanf(rest, "%11s %d", sub, &index);
        if (strcasecmp(sub, "channels") == 0) {
            // pair channels all | sound: the NFC and vibration steps for tests
            char which[8] = "";
            std::sscanf(rest, "%*s %7s", which);
            if (which[0]) pairlab::SetFullTest(strcasecmp(which, "all") == 0);
            std::printf("HC pair channels=%s\n", pairlab::FullTest() ? "all" : "sound");
        } else if (strcasecmp(sub, "start") == 0) {
            ui::PostCommand("pairmode");
        } else if (strcasecmp(sub, "confirm") == 0) {
            pair::Confirm();
        } else if (strcasecmp(sub, "cancel") == 0) {
            pair::Cancel();
        } else if (strcasecmp(sub, "ping") == 0) {
            pair::Ping(index >= 0 ? index : pair::PeerCount() - 1);
        } else if (strcasecmp(sub, "forget") == 0) {
            pair::Forget(index >= 0 ? index : 0);
        }
        const pair::Status st = pair::Get();
        std::printf("HC pair phase=%d peer=%s code=%d peers=%d", static_cast<int>(st.phase), st.peer, st.code,
                    pair::PeerCount());
        for (int i = 0; i < pair::PeerCount(); ++i) std::printf(" %s", pair::Peer(i));
        const macpair::Status mp = macpair::Get();
        std::printf(" mac_state=%d mac_code=%06d gateway=\"%s\"", static_cast<int>(mp.state), mp.code,
                    macpair::GatewayName());
        std::printf("\n");
    } else if (strcasecmp(word, "hlink") == 0) {
        // hlink send <hex> | recv <bytes> [seconds] | probe | scope [seconds]
        char sub[16] = "", arg[32] = "";
        int seconds = 20;
        std::sscanf(rest, "%15s %31s %d", sub, arg, &seconds);
        if (strcasecmp(sub, "send") == 0) {
            uint8_t data[hlink::kMaxBytes];
            int n = 0;
            for (const char* p = arg; p[0] && p[1] && n < hlink::kMaxBytes; p += 2) {
                unsigned v = 0;
                std::sscanf(p, "%2x", &v);
                data[n++] = static_cast<uint8_t>(v);
            }
            std::printf("console: hlink send %s\n", esp_err_to_name(hlink::Send(data, n)));
        } else if (strcasecmp(sub, "recv") == 0) {
            uint8_t data[hlink::kMaxBytes] = {};
            const int n = std::clamp(std::atoi(arg), 1, hlink::kMaxBytes);
            const esp_err_t r = hlink::Receive(data, n, seconds * 1000);
            std::printf("HC hlink data=");
            for (int i = 0; i < n; ++i) std::printf("%02X", data[i]);
            std::printf(" result=%s\n", esp_err_to_name(r));
        } else if (strcasecmp(sub, "loop") == 0 || strcasecmp(sub, "selfprobe") == 0) {
            // Loopback through the card's own body: a helper task sends while
            // this task receives (checks the codec without a second card).
            static uint8_t loop_data[hlink::kMaxBytes];
            static int loop_n = 0;
            const bool probe = strcasecmp(sub, "selfprobe") == 0;
            loop_n = 0;
            for (const char* p = arg; !probe && p[0] && p[1] && loop_n < hlink::kMaxBytes; p += 2) {
                unsigned v = 0;
                std::sscanf(p, "%2x", &v);
                loop_data[loop_n++] = static_cast<uint8_t>(v);
            }
            if (!probe && loop_n == 0) loop_n = 1;
            xTaskCreate(
                [](void* arg) {
                    vTaskDelay(pdMS_TO_TICKS(400));
                    if (arg) hlink::Probe();
                    else hlink::Send(loop_data, loop_n);
                    vTaskDelete(nullptr);
                },
                "hlink_tx", 3072, probe ? reinterpret_cast<void*>(1) : nullptr, 8, nullptr);
            if (probe) {
                hlink::Scope(7000);
            } else {
                uint8_t data[hlink::kMaxBytes] = {};
                hlink::SetTrace(true);
                const esp_err_t r = hlink::Receive(data, loop_n, 6000);
                hlink::SetTrace(false);
                std::printf("HC hlink loop data=");
                for (int i = 0; i < loop_n; ++i) std::printf("%02X", data[i]);
                std::printf(" result=%s\n", esp_err_to_name(r));
            }
        } else if (strcasecmp(sub, "probe") == 0) {
            hlink::Probe();
        } else if (strcasecmp(sub, "scope") == 0) {
            hlink::Scope((arg[0] ? std::atoi(arg) : 8) * 1000);
        }
    } else if (strcasecmp(word, "volume") == 0) {
        if (rest[0]) voice::SetVolume(std::atoi(rest));
        std::printf("HC volume level=%d db=%.0f\n", voice::Volume(), hw::AudioVolume());
    } else if (strcasecmp(word, "fx") == 0) {
        // fx | fx light|haptic|breath on|off | fx cue <name> [arg]
        char sub[16] = "", value[16] = "";
        int arg = 0;
        std::sscanf(rest, "%15s %15s %d", sub, value, &arg);
        const bool on = strcasecmp(value, "on") == 0;
        if (strcasecmp(sub, "light") == 0) fx::SetLights(on);
        else if (strcasecmp(sub, "haptic") == 0) fx::SetHaptics(on);
        else if (strcasecmp(sub, "breath") == 0) fx::SetBreathing(on);
        else if (strcasecmp(sub, "cue") == 0) fx::Play(CueNamed(value), arg);
        std::printf("HC fx lights=%d haptics=%d breathing=%d swapped=%d\n", fx::Lights(), fx::Haptics(),
                    fx::Breathing(), hw::InputSwapped());
    } else if (strcasecmp(word, "games") == 0) {
        char command[64];
        std::snprintf(command, sizeof(command), "games %s", rest);
        power::RequestWake(power::Reason::kConsole);
        ui::PostCommand(command);
    } else if (strcasecmp(word, "emu") == 0) {
        char command[160];
        std::snprintf(command, sizeof(command), "emu %s", rest);
        power::RequestWake(power::Reason::kConsole);
        ui::PostCommand(command);
    } else if (strcasecmp(word, "shot") == 0 || strcasecmp(word, "unlock") == 0) {
        power::RequestWake(power::Reason::kConsole);
        ui::PostCommand(word);
    } else {
        return false;
    }
    return true;
}

// Free heap after a start-up step, for the memory budget ("HC heap_mark").
void HeapMark(const char* step) {
    std::printf("HC heap_mark step=%s free=%lu largest=%u\n", step, static_cast<unsigned long>(esp_get_free_heap_size()),
                static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
}

void Run(bool boot_animation_shown) {
    app::Prepare();
    HeapMark("app");
    LoadPrefs();
    battlog::Start();
    HeapMark("battlog");
    {
        const uint32_t before = esp_get_free_heap_size();
        const esp_err_t r = store::Init();
        std::printf("HC init step=store result=%s heap_cost=%ld\n", esp_err_to_name(r),
                    static_cast<long>(before) - static_cast<long>(esp_get_free_heap_size()));
    }
    {
        social::Env env{};
        env.screen_timeout_ms = ScreenTimeoutMs;
        env.draw_status = DrawStatus;
        env.device_id = app::DeviceId;
        env.display_name = DisplayName;
        env.identity = OwnIdentity;
        env.net_status = NetStatus;
        env.send = SendMessage;
        env.contact_changed = ContactChanged;
        env.play_clip = PlayClip;
        env.start_pairing = PairAction;
        env.avatar_code = AvatarCode;
        env.celebrate = Celebrate;
        social::Init(env);
        HeapMark("social");
        celebrate::SetOpenConversation(social::OpenConversation);
        ota::Init();
        HeapMark("ota");
        anode::Init();
        HeapMark("anode");
        nearby::Init();
        HeapMark("nearby");
        passing::Init();
        mind::Init();
        ctx::Start();
        wake::Init();
        HeapMark("wake");
        anode::PrintStatus();
        LoadSyncedPrefs();
        cardsync::Hooks hooks{};
        hooks.read = ReadState;
        hooks.apply = ApplyState;
        hooks.counts = UseCounts;
        cardsync::Init(hooks);
        HeapMark("cardsync");
    }
    pending_lock = xSemaphoreCreateMutex();
    std::printf("HC init step=uianim result=%s\n", esp_err_to_name(uianim::Init()));
    readfont::Init();
    HeapMark("readfont");
    face = new uianim::Player("lg");
    island::Init();
    HeapMark("island");
    tasks::Load();
    alarms::Load();
    standby::Load();
    voice::SetNotify(OnNotify);
    voice::SetChanged(OnVoiceChanged);
    voice::Init();
    HeapMark("voice");
    fx::Init(FeedbackState);
    HeapMark("fx");
    pair::Init();
    HeapMark("pair");
    anet::Init();
    HeapMark("anet");
    pair::SetPingHandler(OnPing);
    pair::SetIdentity(PairIdentity);
    pair::SetPairedHandler(OnPaired);
    // Audio buffers and codec state are allocated now, low in the heap, so
    // the large free block stays whole for TLS once Wi-Fi is up.
    std::printf("HC init step=audio result=%s\n", esp_err_to_name(hw::AudioInit()));
    HeapMark("audio");
    hw::AudioPower(false);
    std::printf("HC init step=wifi_auto result=%s\n", esp_err_to_name(hw::NetAutoConnect(true)));
    HeapMark("wifi_auto");
    // The PN532 stays powered down until a contact exchange or a tag read.
    {
        const uint32_t before = esp_get_free_heap_size();
        const esp_err_t r = nfc::Init();
        std::printf("HC init step=nfc result=%s firmware=%08lx heap_cost=%ld\n", esp_err_to_name(r),
                    static_cast<unsigned long>(nfc::FirmwareVersion()),
                    static_cast<long>(before) - static_cast<long>(esp_get_free_heap_size()));
    }
    power::Callbacks callbacks{};
    callbacks.on_sleep = OnSleep;
    callbacks.on_wake = OnWake;
    callbacks.on_tick = OnTick;
    callbacks.on_key = OnKey;
    power::Init(callbacks);
    HeapMark("power");
    ui::SetOverlay(&overlay);
    ui::SetCommandHandler(UiCommand);
    portal::SetInfo({app::DeviceId, PortalName, PortalBattery, [] { return anode::Busy() || cardsync::Busy(); }});
    // The journal waits for the TF card while a recording or an answer uses it.
    diag::SetWriteAllowed([] {
        return voice::Current() == voice::Mode::kIdle && !voice::Get().busy && !ota::Active() && !portal::Active();
    });
    rec::Init();
    HeapMark("rec");
    memmode::Init();
    HeapMark("memmode");
    avatar_page::Load();
    avatar_page::SetOnChanged([] { cardsync::MarkDirty(); });
    // A timed wake from standby starts dark: the screen stays off until an
    // alarm rings or the user wakes the card.
    if (standby::Dark()) power::RequestSleep();
    else if (!boot_animation_shown) hw::DisplayBacklight(true);
    lock_page.Woken(power::Reason::kBoot);
    std::printf("HC card ready card=%s firmware=%s heap_free=%u heap_largest=%u\n", app::DeviceId(),
                esp_app_get_description()->version, heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    ui::Run(&home_page, &lock_page);
}

}  // namespace card
