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
#include "hlink.h"
#include "gfx.h"
#include "hw.h"
#include "island.h"
#include "json.h"
#include "mm.h"
#include "macpair.h"
#include "nfc.h"
#include "anode.h"
#include "ota.h"
#include "cardsync.h"
#include "social.h"
#include "store.h"
#include "pair.h"
#include "power.h"
#include "readfont.h"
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
constexpr const char* kScreenNames[] = {"15 秒", "30 秒", "1 分钟", "2 分钟", "5 分钟", "10 分钟", "常亮"};
constexpr uint32_t kLockChoicesS[] = {0, 60, 300, 900, 3600};
constexpr const char* kLockNames[] = {"熄屏时", "熄屏 1 分钟后", "熄屏 5 分钟后", "熄屏 15 分钟后", "熄屏 1 小时后"};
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

// "15:00", "明天 15:00" or "12月8日 15:00".
void FormatDue(uint32_t due, char* out, size_t n) {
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
    else if (days == 1) std::snprintf(out, n, "明天 %02d:%02d", t.tm_hour, t.tm_min);
    else std::snprintf(out, n, "%d月%d日 %02d:%02d", t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min);
}

// The label an inbox row shows on the right.
void TaskBadge(const tasks::Task& t, char* out, size_t n) {
    if (t.status == tasks::Status::kTodo && t.due && !t.fired) FormatDue(t.due, out, n);
    else if (t.status == tasks::Status::kTodo && t.fired) std::snprintf(out, n, "%s", "已提醒");
    else std::snprintf(out, n, "%s", tasks::StatusLabel(t.status));
}

// Battery and Wi-Fi at the top right, right-aligned to `right`.
void DrawStatus(int right, int y) {
    Battery();
    char text[8];
    if (battery_percent >= 0) std::snprintf(text, sizeof(text), "%d%%", battery_percent);
    else std::snprintf(text, sizeof(text), "--");
    gfx::TextRight(kFontSmall, right - 22, y, text, gfx::kGray400);
    // Battery outline with its fill.
    const int bx = right - 18, by = y + 2;
    gfx::RoundOutline(bx, by, 16, 9, 2, gfx::kGray400);
    gfx::Fill(bx + 16, by + 3, 2, 3, gfx::kGray400);
    const int fill = battery_percent > 0 ? std::max(1, battery_percent * 12 / 100) : 0;
    gfx::Fill(bx + 2, by + 2, fill, 5, battery_percent >= 0 && battery_percent < 15 ? gfx::kRed500 : gfx::kGray300);
    // Wi-Fi: three bars by signal, grey when disconnected.
    char ssid[33];
    int rssi = -100;
    const bool link = hw::NetLink(ssid, sizeof(ssid), &rssi);
    const int bars = !link ? 0 : rssi > -60 ? 3 : rssi > -72 ? 2 : 1;
    const int wx = right - 22 - gfx::TextWidth(kFontSmall, text) - 16;
    for (int i = 0; i < 3; ++i) {
        const int h = 3 + i * 3;
        gfx::Fill(wx + i * 4, y + 11 - h, 3, h, i < bars ? gfx::kGray300 : gfx::kGray700);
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
            if (v.busy && !v.speech) return "think";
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
            std::snprintf(out, n, "%s%s%s", t.fired ? "提醒 · " : due, t.fired || !due[0] ? "" : " · ", t.title);
            return;
        }
        std::snprintf(out, n, "%s · %s", tasks::StatusLabel(t.status), t.title);
        return;
    }
    std::snprintf(out, n, "%s", "没有待处理的事");
}

void SummaryLine(char* out, size_t n) {
    const tasks::Summary s = tasks::Summarize();
    if (!s.working && !s.ask && !s.done_unread && !s.todo) {
        std::snprintf(out, n, "%s", voice::Configured() ? "随时可以说话" : "未配置 AI 服务");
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
    add("待回复", s.ask);
    add("新结果", s.done_unread);
    add("处理中", s.working);
    add("待办", s.todo);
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

// ---------------------------------------------------------------- lock ----

class LockPage : public ui::Page {
public:
    const char* Name() const override { return "lock"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return unlocking_ ? 0 : ScreenTimeoutMs(); }

    void Enter() override {
        exit_.Snap(0.0f);
        unlocking_ = false;
        up_down_ = 0;
        minute_ = Minute();
    }

    void Woken(power::Reason reason) {
        exit_.Snap(0.0f);
        unlocking_ = false;
        up_down_ = 0;
        minute_ = Minute();
        if (reason == power::Reason::kMotion || reason == power::Reason::kKey || reason == power::Reason::kBoot) {
            FacePlay("wake");
        }
    }

    bool Update(float dt) override {
        bool changed = false;
        only_face_ = true;
        const int minute = Minute();
        if (minute != minute_) {
            minute_ = minute;
            changed = true;
            only_face_ = false;
        }
        const int64_t now = esp_timer_get_time();
        if (up_down_ && !unlocking_) {
            if (hw::InputKeysDown() & hw::kKeyUp) {
                const float p = std::min(1.0f, static_cast<float>(now - up_down_) / kUnlockUs);
                face_state = "unlock";
                face->Progress("unlock", p);
                fx::UnlockProgress(p);
                changed = true;
                if (p >= 1.0f) Unlock();
            } else {
                up_down_ = 0;
                face_state = "";
                fx::UnlockProgress(-1.0f);
                changed = true;
                only_face_ = false;
            }
        } else {
            changed |= FaceUpdate(dt);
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
        if (tasks::TakeChanged() || voice_dirty.exchange(false)) {
            changed = true;
            only_face_ = false;
        }
        return changed;
    }

    bool PartialDirty(Rect* r) const override {
        if (!only_face_) return false;
        *r = {kFaceX, kFaceY + Offset(), kSmiley, kSmiley};
        return true;
    }

    void Draw() override {
        const int dy = Offset();
        char text[96];
        DrawStatus(gfx::kWidth - 22, 10 + dy);
        face->Draw(kFaceX, kFaceY + dy);
        FormatClock(text, sizeof(text));
        gfx::Text(kFontClock, 112, 28 + dy, text, gfx::kWhite);
        FormatDate(text, sizeof(text));
        gfx::Text(kFontUi, 116, 86 + dy, text, gfx::kGray400);
        Headline(text, sizeof(text));
        gfx::TextFit(kFontUi, 116, 108 + dy, text, gfx::kWidth - 116 - 22, gfx::kGray300);
        const voice::Status v = voice::Get();
        if (v.mode == voice::Mode::kCapture) {
            char d[16];
            FormatDuration(v.elapsed_ms, d, sizeof(d));
            std::snprintf(text, sizeof(text), "记录中 %s · %s", d, v.archive ? "已存到 TF 卡" : "未存卡");
            gfx::Disc(119, 135 + dy, 3, gfx::kRed500);
            gfx::TextFit(kFontSmall, 127, 129 + dy, text, gfx::kWidth - 127 - 22, gfx::kGray400);
        } else {
            SummaryLine(text, sizeof(text));
            gfx::TextFit(kFontSmall, 116, 129 + dy, text, gfx::kWidth - 116 - 22, gfx::kGray500);
        }
        const char* hint = up_down_ ? "继续按住" : "按住 \x01 解锁    按住 A 说话";
        gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 150 + dy, hint, up_down_ ? gfx::kWhite : gfx::kGray500);
    }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (unlocking_) return true;
        if (event.key == hw::kKeyUp) {
            if (event.pressed) up_down_ = esp_timer_get_time();
            return true;
        }
        if (!event.pressed) {
            if (event.key == hw::kKeyActA) voice::Listen();
            else if (event.key == hw::kKeyActB || event.key == hw::kKeyPwrB) power::RequestSleep();
            return true;
        }
        if (event.key != hw::kKeyActA && event.key != hw::kKeyActB && event.key != hw::kKeyPwrB) ui::Bump(0, -3);
        return true;
    }

private:
    static constexpr int kFaceX = 22;
    static constexpr int kFaceY = 36;

    int Offset() const { return -static_cast<int>(std::lround(exit_.value * gfx::kHeight)); }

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
};

LockPage lock_page;

// --------------------------------------------------------------- voice ----

class VoicePage : public ui::Page {
public:
    const char* Name() const override { return "voice"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return ScreenTimeoutMs(); }

    void Enter() override {
        idle_since_ = 0;
        reply_id_ = ~0u;
        line_count_ = 0;
        page_ = 0;
        manual_ = false;
        slide_.Snap(1.0f);
        volume_until_ = 0;
        level_at_ = 0;
        for (float& l : levels_) l = 0.0f;
        face_ = island::SharedFace();
        face_state_ = "";
    }

    bool Update(float dt) override {
        const voice::Status v = voice::Get();
        const int64_t now = esp_timer_get_time();
        bool face_changed = false;
        if (face_) {
            const char* want = SmileyState();
            if (std::strcmp(want, face_state_) != 0) {
                face_state_ = want;
                face_->Play(want, true);
                face_changed = true;
            }
            face_changed |= face_->Update(dt);
        }
        bool full = voice_dirty.exchange(false);
        bool text = false;
        // A new answer: lay it out in pages.
        if (v.reply_id != reply_id_ && v.reply[0]) {
            reply_id_ = v.reply_id;
            std::snprintf(reply_, sizeof(reply_), "%s", v.reply);
            Paginate();
            page_ = 0;
            manual_ = false;
            slide_.Snap(1.0f);
            full = true;
        }
        // Pages follow the voice: a page turns as the answer reaches it.
        if (ShowsReply(v) && !manual_ && Pages() > 1 && v.replying) {
            const int target = PageForSpeech(v);
            if (target > page_) Turn(target, 1);
        }
        if (slide_.Step(dt, ui::kPage.response, ui::kPage.damping)) text = true;
        // Level history for the waveform (one bar per 60 ms).
        if (!ShowsReply(v) && !v.transcript[0] && now - level_at_ > 60000) {
            level_at_ = now;
            std::memmove(levels_, levels_ + 1, sizeof(levels_) - sizeof(levels_[0]));
            levels_[kBars - 1] = std::clamp((v.level_db + 58.0f) / 46.0f, 0.0f, 1.0f);
            text = true;
        }
        if (volume_until_ && now > volume_until_) {
            volume_until_ = 0;
            full = true;
        }
        // Leave the answer readable, longer when it has several pages.
        if (v.mode == voice::Mode::kIdle && !v.busy && !v.replying) {
            if (!idle_since_) idle_since_ = now;
            const int64_t linger = Pages() > 1 ? 12000000 : 5000000;
            if (now - idle_since_ > linger) ui::Pop();
        } else {
            idle_since_ = 0;
        }
        if (v.mode == voice::Mode::kCapture && ui::TopPage() == this) ui::Pop();
        partial_ = full ? Partial::kNone : text && face_changed ? Partial::kNone : text ? Partial::kText
                                                                  : face_changed    ? Partial::kFace
                                                                                    : Partial::kNone;
        return full || text || face_changed;
    }

    bool PartialDirty(Rect* r) const override {
        if (partial_ == Partial::kFace) {
            *r = {kFaceX, kFaceY, 48, 48};
            return true;
        }
        if (partial_ == Partial::kText) {
            *r = {0, kTextY - 4, gfx::kWidth, gfx::kHeight - kTextY + 4};
            return true;
        }
        return false;
    }

    void Draw() override {
        const voice::Status v = voice::Get();
        DrawStatus(gfx::kWidth - 22, 10);
        if (face_) face_->Draw(kFaceX, kFaceY);
        const char* title = "正在听";
        const char* hint = "松开 A 发送";
        if (v.mode == voice::Mode::kListen) {
            title = "请说话";
            hint = "停顿后自动发送";
        }
        if (v.mode == voice::Mode::kConversation) {
            title = "请继续说";
            hint = "B 结束对话";
        }
        if (v.busy && !v.speech && !v.replying) {
            title = v.note[0] ? v.note : "思考中";
            hint = "B 取消";
        }
        if (v.replying) {
            title = "正在回答";
            hint = Pages() > 1 ? "\x03 \x04 翻页    \x01 \x02 音量" : "\x01 \x02 音量    B 停止";
        }
        if (v.mode == voice::Mode::kIdle && !v.busy && !v.replying) {
            title = reply_[0] && ShowsReply(v) ? "回答" : v.note[0] ? v.note : "没有听到";
            hint = Pages() > 1 ? "\x03 \x04 翻页    按住 A 再说一句" : "按住 A 再说一句";
        }
        gfx::TextFit(kFontTitle, kHeadX, 13, title, gfx::kWidth - kHeadX - 70, gfx::kWhite);
        gfx::TextFit(kFontSmall, kHeadX, 38, hint, gfx::kWidth - kHeadX - 16, gfx::kGray500);

        const anet_font_t& font = readfont::Get();
        gfx::ClipLocal({kTextX - 2, kTextY - 4, kTextW + 8, kLines * kLineH + 6});
        if (ShowsReply(v) && line_count_) {
            const float s = slide_.value;
            const int h = kLines * kLineH;
            if (s < 0.999f) {
                DrawPage(font, prev_page_, kTextY - static_cast<int>(std::lround(dir_ * s * h)), gfx::kGray400);
                DrawPage(font, page_, kTextY + static_cast<int>(std::lround(dir_ * (1.0f - s) * h)), gfx::kWhite);
            } else {
                DrawPage(font, page_, kTextY, gfx::kWhite);
            }
        } else if (v.transcript[0]) {
            // What was heard, last lines first.
            gfx::Span lines[8];
            const int n = gfx::Wrap(font, kTextW, v.transcript, lines, 8);
            const int first = std::max(0, n - kLines);
            for (int i = first; i < n; ++i) {
                gfx::TextSpan(font, kTextX, kTextY + (i - first) * kLineH, v.transcript, lines[i], gfx::kGray400);
            }
        } else {
            // Live waveform while listening.
            const int mid = kTextY + kLines * kLineH / 2 - 2;
            const int step = kTextW / kBars;
            for (int i = 0; i < kBars; ++i) {
                const int hh = 4 + static_cast<int>(levels_[i] * 56.0f);
                gfx::RoundFill(kTextX + i * step + 1, mid - hh / 2, step - 4, hh, 2,
                               i == kBars - 1 ? gfx::kWhite : levels_[i] > 0.15f ? gfx::kGray300 : gfx::kGray700);
            }
        }
        gfx::UnclipLocal();
        // Footer: page dots, or the volume while it changes.
        const int64_t now = esp_timer_get_time();
        if (volume_until_ && now < volume_until_) {
            const int level = voice::Volume();
            gfx::Text(kFontSmall, kTextX, 154, "音量", gfx::kGray400);
            const int x0 = kTextX + 36;
            const int w = kTextW - 36 - 30;
            gfx::RoundFill(x0, 159, w, 5, 2, gfx::kGray800);
            gfx::RoundFill(x0, 159, std::max(5, w * level / voice::kVolumeMax), 5, 2, gfx::kWhite);
            char text[8];
            std::snprintf(text, sizeof(text), "%d", level);
            gfx::TextRight(kFontSmall, kTextX + kTextW, 154, text, gfx::kWhite);
        } else if (ShowsReply(v) && Pages() > 1) {
            const int n = Pages();
            const int x0 = gfx::kWidth / 2 - (n * 14 - 8) / 2;
            for (int i = 0; i < n; ++i) {
                if (i == page_) gfx::RoundFill(x0 + i * 14 - 2, 158, 10, 6, 3, gfx::kWhite);
                else gfx::Disc(x0 + i * 14 + 3, 161, 3, gfx::kGray700);
            }
        }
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
        } else if (event.key == hw::kKeyRight && page_ + 1 < Pages()) {
            manual_ = true;
            Turn(page_ + 1, 1);
        } else if (event.key == hw::kKeyLeft && page_ > 0) {
            manual_ = true;
            Turn(page_ - 1, -1);
        } else if (event.key == hw::kKeyLeft || event.key == hw::kKeyRight) {
            ui::Bump(event.key == hw::kKeyLeft ? 4 : -4, 0);
        }
        return true;
    }

private:
    enum class Partial { kNone, kFace, kText };
    static constexpr int kFaceX = 16;
    static constexpr int kFaceY = 8;
    static constexpr int kHeadX = 74;
    static constexpr int kTextX = 18;
    static constexpr int kTextY = 66;
    static constexpr int kTextW = gfx::kWidth - 36;
    static constexpr int kLineH = 28;
    static constexpr int kLines = 3;
    static constexpr int kBars = 24;
    static constexpr int kMaxLines = 24;

    static bool ShowsReply(const voice::Status& v) {
        return v.reply[0] && (v.replying || v.mode == voice::Mode::kIdle || v.mode == voice::Mode::kConversation) &&
               !(v.busy && !v.replying);
    }

    int Pages() const { return (line_count_ + kLines - 1) / kLines; }

    void Paginate() {
        line_count_ = gfx::Wrap(readfont::Get(), kTextW, reply_, lines_, kMaxLines);
        // Characters before each line, for following the voice.
        int total = 0;
        for (int i = 0; i < line_count_; ++i) {
            chars_before_[i] = total;
            for (int b = lines_[i].begin; b < lines_[i].end; ++b) {
                if ((static_cast<uint8_t>(reply_[b]) & 0xC0) != 0x80) ++total;
            }
        }
        chars_total_ = std::max(1, total);
    }

    // The page the voice has reached: a page turns about half a second
    // before its first word, so the reader is never behind the voice.
    int PageForSpeech(const voice::Status& v) const {
        const float total_ms = v.total_ms ? static_cast<float>(v.total_ms) : chars_total_ * 240.0f;
        const float spoken = std::min(1.0f, (v.played_ms + 500.0f) / std::max(1.0f, total_ms)) * chars_total_;
        int page = 0;
        for (int p = 1; p < Pages(); ++p) {
            if (chars_before_[p * kLines] <= spoken) page = p;
        }
        return page;
    }

    void Turn(int page, int dir) {
        std::printf("HC voice page=%d/%d\n", page + 1, Pages());
        prev_page_ = page_;
        page_ = page;
        dir_ = dir;
        slide_.Snap(0.0f);
        slide_.target = 1.0f;
    }

    void DrawPage(const anet_font_t& font, int page, int y, gfx::Color color) const {
        for (int i = 0; i < kLines; ++i) {
            const int line = page * kLines + i;
            if (line >= line_count_) break;
            gfx::TextSpan(font, kTextX, y + i * kLineH, reply_, lines_[line], color);
        }
    }

    uianim::Player* face_ = nullptr;
    const char* face_state_ = "";
    char reply_[480] = "";
    uint32_t reply_id_ = ~0u;
    gfx::Span lines_[kMaxLines];
    int chars_before_[kMaxLines] = {};
    int chars_total_ = 1;
    int line_count_ = 0;
    int page_ = 0;
    int prev_page_ = 0;
    int dir_ = 1;
    bool manual_ = false;
    ui::Spring slide_;
    float levels_[kBars] = {};
    int64_t level_at_ = 0;
    int64_t idle_since_ = 0;
    int64_t volume_until_ = 0;
    Partial partial_ = Partial::kNone;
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
        gfx::Text(kFontTitle, 24, 12, "记录", gfx::kWhite);
        gfx::TextRight(kFontSmall, gfx::kWidth - 24, 16, v.archive || !rec_ ? "保存到 TF 卡" : "TF 卡不可用",
                       v.archive || !rec_ ? gfx::kGray500 : gfx::kRed400);
        char d[16];
        FormatDuration(rec_ ? v.elapsed_ms : 0, d, sizeof(d));
        const int w = gfx::TextWidth(kFontClock, d);
        gfx::Text(kFontClock, (gfx::kWidth - w) / 2 + 10, 34, d, rec_ ? gfx::kWhite : gfx::kGray600);
        if (rec_ && (v.elapsed_ms / 600) % 2 == 0) gfx::Disc((gfx::kWidth - w) / 2 - 8, 60, 6, gfx::kRed500);
        char line[64];
        if (rec_) {
            std::snprintf(line, sizeof(line), "片段 %d · 标记 %d · 说话 %lu 秒", v.segments, v.marks,
                          static_cast<unsigned long>(v.speech_ms / 1000));
        } else {
            std::snprintf(line, sizeof(line), "%s", "静默记录，不打断；安静十分钟后自动结束");
        }
        gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 92, line, gfx::kGray400);
        if (rec_) {
            const int bars = std::clamp(static_cast<int>((level_ + 60.0f) * 160.0f / 60.0f), 0, 160);
            gfx::RoundFill(80, 112, 160, 4, 2, gfx::kGray800);
            if (bars) gfx::RoundFill(80, 112, bars, 4, 2, v.speech ? gfx::kWhite : gfx::kGray500);
        }
        if (rec_) {
            ui::DrawButton(Button(0), "标记", nullptr, 0, this);
            ui::DrawButton(Button(1), "结束", nullptr, 1, this);
        } else {
            ui::DrawButton(Button(0), "开始记录", nullptr, 0, this);
        }
    }

    int FocusCount() const override { return rec_ ? 2 : 1; }
    Rect FocusRect(int index) const override { return Button(index); }
    int FocusRadius(int) const override { return 12; }

    void Activate(int index) override {
        if (!rec_) {
            voice::ToggleCapture(false);
        } else if (index == 0) {
            voice::Mark();
        } else {
            voice::ToggleCapture(false);
        }
    }

private:
    Rect Button(int index) const {
        if (!rec_) return {90, 126, 140, 36};
        return {index == 0 ? 52 : 164, 126, 104, 36};
    }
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
            gfx::TextCentered(kFontUi, gfx::kWidth / 2, 76, "此项已删除", gfx::kGray500);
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
            std::snprintf(when, sizeof(when), "%s %s", t.fired ? "已于" : "提醒", due);
        } else if (t.updated && hw::TimeValid()) {
            const time_t at = t.updated;
            struct tm tm;
            localtime_r(&at, &tm);
            std::snprintf(when, sizeof(when), "%d月%d日 %02d:%02d", tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
        }
        if (when[0]) gfx::Text(kFontSmall, 24 + cw + 10, 16, when, gfx::kGray400);
        gfx::TextWrap(kFontUi, 24, 40, gfx::kWidth - 48, t.title, gfx::kWhite, 2, 21);
        gfx::TextWrap(kFontUi, 24, 84, gfx::kWidth - 48, t.detail, gfx::kGray300, 3, 19);
        gfx::Text(kFontSmall, 24, 150, t.status == tasks::Status::kTodo ? "▼ 完成并删除 · B 返回" : "▼ 删除 · B 返回",
                  gfx::kGray500);
    }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (event.key == hw::kKeyDown && !event.pressed) {
            const int i = tasks::Find(id_);
            const bool todo = i >= 0 && tasks::At(i).status == tasks::Status::kTodo;
            tasks::Remove(id_);
            ui::Toast(todo ? "已完成" : "已删除");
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
        gfx::Text(kFontTitle, 24, 12, "待办", gfx::kWhite);
        if (tasks::Count() > 4) {
            char page[16];
            std::snprintf(page, sizeof(page), "%d / %d", focus + 1, tasks::Count());
            gfx::TextRight(kFontSmall, gfx::kWidth - 24, 16, page, gfx::kGray500);
        }
        const int n = tasks::Count();
        if (n == 0) {
            gfx::TextCentered(kFontUi, gfx::kWidth / 2, 70, "暂无内容", gfx::kGray500);
            gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 94, "待办、提醒与记录摘要会出现在这里", gfx::kGray600);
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
        gfx::Text(kFontTitle, 24, 12, "设置", gfx::kWhite);
        char text[16];
        std::snprintf(text, sizeof(text), "%d / %d", focus + 1, kRows);
        gfx::TextRight(kFontSmall, gfx::kWidth - 24, 16, text, gfx::kGray600);
        char value[64];
        for (int i = first_; i < std::min<int>(kRows, first_ + kVisible); ++i) {
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, kLabels[i], gfx::kWhite);
            Value(i, value, sizeof(value));
            if (i == kVolume) {
                // A small level meter.
                const int level = voice::Volume();
                const int x0 = r.Right() - 12 - 10 * 7;
                for (int k = 0; k < 10; ++k) {
                    gfx::RoundFill(x0 + k * 7, r.y + r.h / 2 - 3, 5, 7, 2, k < level ? gfx::kWhite : gfx::kGray700);
                }
                gfx::TextRight(kFontSmall, x0 - 8, r.y + (r.h - kFontSmall.height) / 2, value, gfx::kGray400);
            } else {
                gfx::TextRight(kFontSmall, r.Right() - 12, r.y + (r.h - kFontSmall.height) / 2, value, gfx::kGray400);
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
            default:
                return false;
        }
        refreshed_ = 0;
        return true;
    }

    void Activate(int index) override {
        switch (index) {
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
            case kNetwork: {
                const anet::Stats st = anet::GetStats();
                char text[96];
                if (!st.configured) {
                    std::snprintf(text, sizeof(text), "%s", "尚未连接 ANet 网关：在 Mac 的 ANet Local 中配对");
                } else {
                    std::snprintf(text, sizeof(text), "%s · 本次开机调用 %d 次%s", NetworkName(), st.calls,
                                  st.failures ? "，有失败" : "");
                }
                ui::Toast(text, st.configured && st.failures > 0);
                break;
            }
            case kLights:
                fx::SetLights(!fx::Lights());
                ui::Toast(fx::Lights() ? "灯光反馈已开启" : "灯光反馈已关闭");
                break;
            case kHaptics:
                fx::SetHaptics(!fx::Haptics());
                if (fx::Haptics()) fx::Play(fx::Cue::kHold);
                ui::Toast(fx::Haptics() ? "振动反馈已开启" : "振动反馈已关闭");
                break;
            case kBreath:
                fx::SetBreathing(!fx::Breathing());
                ui::Toast(fx::Breathing() ? "待机呼吸灯已开启" : "待机呼吸灯已关闭");
                break;
            case kCapture:
                voice::SetAlwaysCapture(!voice::AlwaysCapture());
                ui::Toast(voice::AlwaysCapture() ? "随身记录已开启" : "随身记录已关闭");
                break;
            case kCall:
                if (!pair::PeerCount()) {
                    PairAction();
                } else {
                    const int last = pair::PeerCount() - 1;
                    char text[48];
                    std::snprintf(text, sizeof(text), pair::Ping(last) ? "已呼叫 %s" : "未连接网络，无法呼叫 %s",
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
            case kCheck:
                ui::Push(app::HardwareCheck());
                break;
            case kUpdate: {
                const ota::Status st = ota::Get();
                if (st.phase == ota::Phase::kAvailable) {
                    ui::Toast(ota::Install() ? "正在下载并验证新版本" : "暂时无法开始安装", false);
                } else if (st.phase == ota::Phase::kReady) {
                    ui::Toast("正在重新启动");
                    restart_at_ = esp_timer_get_time() + 1500000;
                } else if (st.phase == ota::Phase::kChecking || st.phase == ota::Phase::kInstalling) {
                    ui::Toast("更新正在进行");
                } else if (!ota::Check(false)) {
                    ui::Toast(ota::Get().error[0] ? ota::Get().error : "暂时无法检查更新", true);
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
        kVolume, kReadout, kScreen, kLock, kLights, kHaptics, kBreath, kCapture,
        kNetwork, kCall, kPairNew, kBoot, kWifi, kAi, kCheck, kUpdate, kAbout, kRows
    };
    static constexpr int kVisible = 5;
    static constexpr int kTop = 40;
    static constexpr int kRowH = 26;
    static constexpr const char* kLabels[kRows] = {
        "音量",     "朗读回答", "熄屏时间",       "自动锁定",   "灯光反馈", "振动反馈", "待机呼吸灯", "随身记录",
        "ANet 网关", "呼叫已配对卡片", "配对新卡片", "开机动画", "Wi-Fi",    "AI 服务",  "硬件检测",   "系统更新", "关于"};

    // The gateway this card is connected to, by name (never a model provider).
    static const char* NetworkName() {
        const char* name = macpair::GatewayName();
        return name && name[0] ? name : "已设置的网关";
    }

    Rect Row(int i) const { return {16, kTop + (i - first_) * kRowH, gfx::kWidth - 32, kRowH - 3}; }

    void Value(int i, char* out, size_t n) const {
        switch (i) {
            case kVolume:
                std::snprintf(out, n, "\x03 %d \x04", voice::Volume());
                break;
            case kLights:
                std::snprintf(out, n, "%s", fx::Lights() ? "开" : "关");
                break;
            case kHaptics:
                std::snprintf(out, n, "%s", fx::Haptics() ? "开" : "关（提醒仍振动）");
                break;
            case kBreath:
                std::snprintf(out, n, "%s", fx::Breathing() ? "熄屏时呼吸" : "关");
                break;
            case kCapture:
                std::snprintf(out, n, "%s", voice::AlwaysCapture() ? "已开启" : "已关闭");
                break;
            case kCall:
                if (pair::PeerCount()) std::snprintf(out, n, "%s", pair::Peer(pair::PeerCount() - 1));
                else std::snprintf(out, n, "%s", "尚未配对");
                break;
            case kPairNew:
                std::snprintf(out, n, "%s", "或同时按住 A 与 B");
                break;
            case kBoot: {
                bootanim::Info info{};
                const int s = bootanim::Selected();
                if (s >= 0 && bootanim::Describe(s, &info)) std::snprintf(out, n, "%s", info.name);
                else std::snprintf(out, n, "%s", "静态页");
                break;
            }
            case kWifi: {
                char ssid[33];
                int rssi = 0;
                if (hw::NetLink(ssid, sizeof(ssid), &rssi)) std::snprintf(out, n, "%s  %d dBm", ssid, rssi);
                else std::snprintf(out, n, "%s", "未连接");
                break;
            }
            case kReadout: {
                static constexpr const char* kNames[] = {"始终", "仅熄屏时", "关闭"};
                std::snprintf(out, n, "\x03 %s \x04", kNames[static_cast<int>(voice::GetReadout())]);
                break;
            }
            case kScreen:
                std::snprintf(out, n, "\x03 %s \x04", kScreenNames[screen_choice]);
                break;
            case kLock:
                std::snprintf(out, n, "\x03 %s \x04", kLockNames[lock_choice]);
                break;
            case kNetwork: {
                const anet::Stats st = anet::GetStats();
                if (!st.configured) std::snprintf(out, n, "%s", "未连接");
                else std::snprintf(out, n, "%.30s%s", NetworkName(), st.last_error[0] ? " · 异常" : "");
                break;
            }
            case kAi:
                std::snprintf(out, n, "%s", voice::Configured() ? "已配置" : "未配置");
                break;
            case kCheck:
                std::snprintf(out, n, "%s", "模块与压力测试");
                break;
            case kUpdate: {
                const ota::Status st = ota::Get();
                switch (st.phase) {
                    case ota::Phase::kChecking: std::snprintf(out, n, "%s", "正在检查"); break;
                    case ota::Phase::kUpToDate: std::snprintf(out, n, "%s", "已是最新版本"); break;
                    case ota::Phase::kAvailable: std::snprintf(out, n, "可安装 %s", st.available); break;
                    case ota::Phase::kInstalling:
                        std::snprintf(out, n, "正在安装 %lu%%",
                                      static_cast<unsigned long>(st.size ? 100ull * st.done / st.size : 0));
                        break;
                    case ota::Phase::kReady: std::snprintf(out, n, "%s", "重新启动以完成"); break;
                    case ota::Phase::kFailed: std::snprintf(out, n, "%.40s", st.error); break;
                    default:
                        std::snprintf(out, n, "%s", st.pending_verify ? "正在验证当前版本" : "检查更新");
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
    uint32_t IdleTimeoutMs() const override { return std::max<uint32_t>(ScreenTimeoutMs(), 130000); }   // the pairing window

    void Enter() override { seen_ = pair::Phase::kOff; }

    bool Update(float) override {
        const pair::Status st = pair::Get();
        if (st.phase == pair::Phase::kOff && seen_ != pair::Phase::kOff) {
            ui::Pop();
            return false;
        }
        const uint32_t second = st.remaining_ms / 1000;
        const bool changed = st.phase != seen_ || second != second_ || (esp_timer_get_time() / 100000) != tick_;
        seen_ = st.phase;
        second_ = second;
        tick_ = esp_timer_get_time() / 100000;
        return changed;
    }

    void Draw() override {
        const pair::Status st = pair::Get();
        gfx::Text(kFontTitle, 24, 12, "配对", gfx::kWhite);
        char text[64];
        if (st.phase == pair::Phase::kSearching || st.phase == pair::Phase::kFound || st.phase == pair::Phase::kWaiting ||
            st.phase == pair::Phase::kMac) {
            std::snprintf(text, sizeof(text), "%lu 秒", static_cast<unsigned long>(st.remaining_ms / 1000));
            gfx::TextRight(kFontSmall, gfx::kWidth - 24, 16, text, gfx::kGray500);
        }
        switch (st.phase) {
            case pair::Phase::kSearching: {
                // Ripples from the card.
                const float t = (esp_timer_get_time() % 1500000) / 1500000.0f;
                for (int k = 0; k < 3; ++k) {
                    const float f = std::fmod(t + k / 3.0f, 1.0f);
                    const int r = 8 + static_cast<int>(f * 34);
                    gfx::RoundOutline(60 - r, 92 - r, 2 * r, 2 * r, r, f < 0.5f ? gfx::kGray500 : gfx::kGray700);
                }
                gfx::Disc(60, 92, 7, gfx::kGreen500);
                gfx::Text(kFontUi, 118, 62, "正在寻找附近的卡片", gfx::kWhite);
                gfx::TextWrap(kFontSmall, 118, 88, gfx::kWidth - 118 - 20,
                              "在另一张卡片上同时按住 A 与 B，或在 Mac 的 ANet Local 中开始配对。需连接同一网络。",
                              gfx::kGray400, 3, 16);
                gfx::Text(kFontSmall, 24, 150, "B 取消", gfx::kGray600);
                break;
            }
            case pair::Phase::kFound:
            case pair::Phase::kWaiting: {
                std::snprintf(text, sizeof(text), "%04d", st.code);
                gfx::Text(kFontClock, 24, 46, text, gfx::kWhite);
                std::snprintf(text, sizeof(text), "对方 %s", st.peer);
                gfx::Text(kFontUi, 196, 56, text, gfx::kWhite);
                gfx::TextWrap(kFontSmall, 196, 80, gfx::kWidth - 196 - 16,
                              st.phase == pair::Phase::kFound ? "两张卡片的数字一致时确认" : "已确认，等待对方确认",
                              gfx::kGray400, 3, 16);
                gfx::Text(kFontSmall, 24, 150,
                          st.phase == pair::Phase::kFound ? "A 确认    B 取消" : "B 取消", gfx::kGray600);
                break;
            }
            case pair::Phase::kPaired:
                gfx::Disc(60, 92, 26, gfx::kGreen500);
                gfx::Text(kFontBig, 49, 76, "\x05", gfx::kBlack);
                std::snprintf(text, sizeof(text), "已与 %s 配对", st.peer);
                gfx::Text(kFontUi, 118, 70, text, gfx::kWhite);
                gfx::Text(kFontSmall, 118, 96, "可在“设置 → 呼叫已配对卡片”中呼叫对方", gfx::kGray400);
                break;
            case pair::Phase::kMac: {
                const macpair::Status m = macpair::Get();
                if (m.state != macpair::State::kCode) {
                    gfx::Text(kFontUi, 24, 62, "正在连接 Mac", gfx::kWhite);
                    gfx::TextWrap(kFontSmall, 24, 88, gfx::kWidth - 48, m.name, gfx::kGray400, 2, 16);
                    gfx::Text(kFontSmall, 24, 150, "B 取消", gfx::kGray600);
                    break;
                }
                std::snprintf(text, sizeof(text), "%06d", m.code);
                const int w = gfx::TextWidth(kFontClock, text);
                gfx::Text(kFontClock, (gfx::kWidth - w) / 2, 40, text, gfx::kWhite);
                std::snprintf(text, sizeof(text), "在 %s 上核对此代码并确认", m.name);
                gfx::TextWrap(kFontSmall, 24, 112, gfx::kWidth - 48, text, gfx::kGray400, 2, 16);
                gfx::Text(kFontSmall, 24, 150, "B 取消", gfx::kGray600);
                break;
            }
            case pair::Phase::kMacDone: {
                const macpair::Status m = macpair::Get();
                gfx::Disc(60, 92, 26, gfx::kGreen500);
                gfx::Text(kFontBig, 49, 76, "\x05", gfx::kBlack);
                gfx::Text(kFontUi, 118, 62, "已连接 Mac", gfx::kWhite);
                gfx::TextWrap(kFontSmall, 118, 88, gfx::kWidth - 118 - 16, m.name, gfx::kGray400, 2, 16);
                gfx::Text(kFontSmall, 118, 124, "通过这台 Mac 使用 ANet 服务", gfx::kGray400);
                break;
            }
            case pair::Phase::kFailed: {
                const macpair::Status m = macpair::Get();
                if (m.state == macpair::State::kFailed) {
                    const char* why = "请在 Mac 上重新开始配对";
                    if (std::strstr(m.error, "closed")) why = "Mac 上的配对窗口已关闭";
                    else if (std::strstr(m.error, "declined")) why = "已在 Mac 上拒绝此卡片";
                    else if (std::strstr(m.error, "in time")) why = "Mac 上未在规定时间内确认";
                    else if (std::strstr(m.error, "no answer")) why = "无法连接这台 Mac";
                    gfx::Text(kFontUi, 24, 70, "没有连接到 Mac", gfx::kWhite);
                    gfx::Text(kFontSmall, 24, 96, why, gfx::kGray400);
                    break;
                }
                gfx::Text(kFontUi, 24, 70, "没有完成配对", gfx::kWhite);
                gfx::Text(kFontSmall, 24, 96, "请两张卡片同时进入配对，并连接同一网络", gfx::kGray400);
                break;
            }
            case pair::Phase::kOff:
                break;
        }
    }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (event.pressed) return true;
        if (event.key == hw::kKeyActA || event.key == hw::kKeyPwrA) {
            pair::Confirm();
        } else if (event.key == hw::kKeyActB || event.key == hw::kKeyPwrB) {
            pair::Cancel();
            ui::Pop();
        }
        return true;
    }

private:
    pair::Phase seen_ = pair::Phase::kOff;
    uint32_t second_ = 0;
    int64_t tick_ = 0;
};

PairPage pair_page;

void OnPing(const char* from) {
    fx::Play(fx::Cue::kPing);
    char title[48];
    std::snprintf(title, sizeof(title), "%s 在呼叫你", from);
    island::Show(island::Kind::kHappy, title, "已配对的卡片", 6000);
    if (!power::ScreenOn()) power::RequestWake(power::Reason::kNotify);
}

// ---------------------------------------------------------------- home ----

// The home screens: the first holds the four most used functions (chosen for
// the user; editable in ANet Local), the second the rest.
enum Action : uint8_t { kMessages, kRecord, kContacts, kTodo, kAsk, kToday, kNetwork, kSettings, kActions };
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

class HomePage : public ui::Page {
public:
    const char* Name() const override { return "home"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return ScreenTimeoutMs(); }

    void Enter() override { minute_ = Minute(); }

    bool Update(float dt) override {
        only_face_ = true;
        bool changed = FaceUpdate(dt);
        if (slide_.Step(dt, ui::kSnappy.response, ui::kSnappy.damping) || store::TakeChanged()) {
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
        *r = {kFaceX, kFaceY, kSmiley, kSmiley};
        return true;
    }

    void Draw() override {
        char text[64];
        FormatClock(text, sizeof(text));
        gfx::Text(kFontUi, 24, 10, text, gfx::kWhite);
        DrawStatus(gfx::kWidth - 22, 10);
        // Left: the smiley and what it is doing.
        const Rect left{8, 38, 116, 126};
        gfx::RoundFill(left.x, left.y, left.w, left.h, ui::TileRadius(left), gfx::kBlack);
        gfx::RoundOutline(left.x, left.y, left.w, left.h, ui::TileRadius(left), gfx::kGray800);
        face->Draw(kFaceX, kFaceY);
        const voice::Status v = voice::Get();
        const tasks::Summary s = tasks::Summarize();
        const char* line = "就绪";
        if (v.mode == voice::Mode::kCapture) line = "记录中";
        else if (s.ask) line = "等你回复";
        else if (s.working) line = "处理中";
        gfx::TextCentered(kFontUi, left.x + left.w / 2, 120, line, gfx::kWhite);
        gfx::TextCentered(kFontSmall, left.x + left.w / 2, 141, "按住 A 说话", gfx::kGray500);
        // Screen dots under the tiles (the header centre belongs to the status island).
        {
            const int cx = Tile(0).x + (Tile(1).Right() - Tile(0).x) / 2;
            for (int i = 0; i < kScreens; ++i) {
                const int x = cx - 9 + i * 14;
                if (i == screen_) gfx::RoundFill(x - 3, 166, 10, 4, 2, gfx::kWhite);
                else gfx::Disc(x + 2, 168, 2, gfx::kGray600);
            }
        }
        // Right: four tiles of the current screen, sliding in when it changes.
        const int dx = static_cast<int>(std::lround(slide_.value));
        gfx::ClipLocal({128, 34, gfx::kWidth - 128, 134});
        for (int i = 0; i < 4; ++i) {
            Rect r = Tile(i);
            r.x += dx;
            const Action a = home_screens[screen_][i];
            ui::DrawTile(r, gfx::kGray900, ui::TileRadius(Tile(i)));
            gfx::Mask(r.x + 10, r.y + 9, ANET_ICON_SIZE, ANET_ICON_SIZE, kIcons[a], gfx::kWhite);
            gfx::Text(kFontUi, r.x + 10, r.y + 36, kTitles[a], gfx::kWhite);
            // Badges and live values.
            int badge = 0;
            if (a == kMessages) badge = store::UnreadTotal();
            if (a == kTodo) badge = s.ask + s.done_unread;
            if (badge) {
                std::snprintf(text, sizeof(text), "%d", std::min(badge, 99));
                gfx::Disc(r.Right() - 16, r.y + 18, 9, a == kMessages ? gfx::kGreen500 : gfx::kRed500);
                gfx::TextCentered(kFontSmall, r.Right() - 16, r.y + 12, text, gfx::kWhite);
            }
            if (a == kRecord && v.mode == voice::Mode::kCapture) {
                FormatDuration(v.elapsed_ms, text, sizeof(text));
                gfx::Disc(r.Right() - 14, r.y + 18, 4, gfx::kRed500);
                gfx::TextRight(kFontSmall, r.Right() - 22, r.y + 12, text, gfx::kGray300);
            }
        }
        gfx::UnclipLocal();
    }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (!event.pressed) return false;
        // At the edge, left and right turn the screen; the row is kept.
        if (event.key == hw::kKeyRight && focus % 2 == 1 && screen_ + 1 < kScreens) {
            Turn(screen_ + 1, focus - 1);
            return true;
        }
        if (event.key == hw::kKeyLeft && focus % 2 == 0 && screen_ > 0) {
            Turn(screen_ - 1, focus + 1);
            return true;
        }
        if (event.key == hw::kKeyActB && screen_ != 0) {
            Turn(0, focus);
            return true;
        }
        return false;
    }

    int FocusCount() const override { return 4; }
    Rect FocusRect(int index) const override { return Tile(index); }
    int FocusRadius(int index) const override { return ui::TileRadius(Tile(index)); }

    void Activate(int index) override {
        CountUse(home_screens[screen_][index]);
        switch (home_screens[screen_][index]) {
            case kMessages: ui::Push(social::MessagesPage()); break;
            case kRecord: ui::Push(&capture_page); break;
            case kContacts: ui::Push(social::ContactsPage()); break;
            case kTodo: ui::Push(&inbox_page); break;
            case kAsk: voice::Listen(); break;
            case kToday: ui::Push(social::TodayPage()); break;
            case kNetwork: ui::Push(social::NetworkPage()); break;
            case kSettings: ui::Push(&settings_page); break;
            case kActions: break;
        }
    }

private:
    static constexpr int kFaceX = 28;
    static constexpr int kFaceY = 40;
    static constexpr int kScreens = 2;
    static constexpr const char* kTitles[kActions] = {"消息", "记录", "联系人", "待办", "随口问", "今日", "ANet 网络", "设置"};
    static constexpr const uint8_t* kIcons[kActions] = {kIconSummary, kIconMicrophone, kIconNfc,   kIconList,
                                                        kIconSpeaker, kIconGauge,      kIconWifi,  kIconSystem};

    void Turn(int screen, int new_focus) {
        slide_.value = screen > screen_ ? 190.0f : -190.0f;
        slide_.velocity = 0.0f;
        slide_.target = 0.0f;
        screen_ = screen;
        ui::SetFocus(this, new_focus);
        fx::Play(fx::Cue::kKey);
    }

    int screen_ = 0;
    ui::Spring slide_;

    Rect Tile(int i) const {
        const int x = 130 + (i % 2) * 93;
        const int y = 38 + (i / 2) * 66;
        return {x, y, 87, 60};
    }

    int minute_ = -1;
    uint32_t second_ = 0;
    bool only_face_ = false;
};

HomePage home_page;

// -------------------------------------------------------------- glue ----

bool IsProductPage(const ui::Page* page) {
    return page == &home_page || page == &lock_page || page == &voice_page || page == &capture_page ||
           page == &inbox_page || page == &task_page || page == &settings_page || page == &pair_page ||
           social::IsSocialPage(page);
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
    out->path = !hw::NetConnected() ? "离线" : st.configured ? "局域网直连" : node.registered ? "ANet 中继" : "未连接";
    const char* home = macpair::GatewayName();
    std::snprintf(out->home, sizeof(out->home), "%s", home && home[0] ? home : "");
    out->calls_today = st.calls;
}

void SendMessage(const store::Message& m) {
    std::printf("HC social send id=%s kind=%u peer=%.12s… (queued)\n", m.id, static_cast<unsigned>(m.kind), m.peer);
    anode::Kick();
}

void ContactChanged(const store::Contact& c, bool added) {
    std::printf("HC social contact %s card=%s aid=%.16s…\n", added ? "added" : "removed", c.card, c.aid);
    anode::Kick();
    if (added) cardsync::MarkDirty();
    else cardsync::ContactRemoved(c.aid);
}

bool PlayClip(const char* path) { return voice::PlayFile(path); }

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
        social::SendText(c.aid, "已添加为联系人");
        std::printf("HC pair contact added card=%s aid=%.20s\n", card, aid);
    }
}

// --------------------------------------------------------- state sync ----

constexpr const char* kActionKeys[kActions] = {"messages", "records", "contacts", "todos",
                                                "ask",      "today",   "anet",     "settings"};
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
    s->phrase_count = std::min(social::QuickCount(), cardsync::kMaxPhrases);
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
        std::snprintf(title, sizeof(title), "记录 %s", d);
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
    fx::Suspend(!product);
    island::SetHidden(!product || top == &voice_page || top == &capture_page);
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
            if (p.loud) {
                char title[80];
                std::snprintf(title, sizeof(title), "%s%s", p.task.status == tasks::Status::kTodo ? "提醒：" : "",
                              p.task.title);
                island::Show(KindFor(p.task.status), title, p.task.detail, 6000);
                if (!power::ScreenOn()) power::RequestWake(power::Reason::kNotify);
            } else if (power::ScreenOn()) {
                island::Show(KindFor(p.task.status), p.task.title, p.task.detail, 3500);
            }
        }
        pending_count = 0;
        xSemaphoreGive(pending_lock);
    }
    if (notice_id[0] && voice::Current() != voice::Mode::kCapture) {
        const int i = tasks::Find(notice_id);
        if (i < 0 || !tasks::At(i).unread) {
            notice_id[0] = '\0';
            const island::Kind k = island::Current();
            if (k == island::Kind::kDone || k == island::Kind::kAsk || k == island::Kind::kError) island::Clear();
        }
    }
}

bool OverlayUpdate(float dt, Rect* dirty) {
    Tick(dt);
    return island::Update(dt, dirty);
}

void OverlayDraw() { island::Draw(); }

const ui::Overlay overlay = {OverlayUpdate, OverlayDraw};

void OnSleep() {
    // Low-power Wi-Fi with the screen off (wakes every third beacon); a voice
    // session keeps the fast setting until it ends. (The screen still counts
    // as on during this callback.)
    if (voice::Current() == voice::Mode::kIdle && !voice::Get().busy) esp_wifi_set_ps(WIFI_PS_MAX_MODEM);
    if (voice::Current() == voice::Mode::kIdle) fx::Play(fx::Cue::kLock);
    // The lock page is the product: its key layout and lights apply in the dark.
    power::SetDiagnostics(false);
    hw::InputSetSwap(true);
    fx::Suspend(false);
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
    // Interactive: round trips without the beacon wait (a TLS handshake drops
    // from about three seconds to well under one).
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
} memo{};

bool MemoStart() {
    char aid[72];
    if (!power::ScreenOn() || !social::VoiceTarget(ui::TopPage(), aid, sizeof(aid))) return false;
    social::NewId(memo.id, sizeof(memo.id));
    store::VoicePath(memo.id, memo.path, sizeof(memo.path));
    if (!voice::MessageBegin(memo.path)) {
        ui::Toast("暂时无法录音", true);
        return true;
    }
    std::snprintf(memo.aid, sizeof(memo.aid), "%s", aid);
    memo.active = true;
    fx::Play(fx::Cue::kHold);
    std::printf("HC card gesture=memo\n");
    return true;
}

void MemoStop() {
    memo.active = false;
    const uint32_t ms = voice::MessageEnd();
    if (ms < 800) {
        unlink(memo.path);
        ui::Toast(ms ? "录音过短，未发送" : "录音未能保存", ms == 0);
        return;
    }
    fx::Play(fx::Cue::kRelease);
    social::VoiceRecorded(memo.aid, memo.id, ms, "");
    std::printf("HC card gesture=memo_end ms=%lu\n", static_cast<unsigned long>(ms));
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
            FormatDue(s.next_due, due, sizeof(due));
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
    pair::Start();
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

void OnTick(int64_t now) {
    GestureTick(now);
    pair::Poll(now);
    battlog::Poll();   // runs screen on and off, at least every 500 ms
    ProbeRx(now);
    ota::Tick(now);
    if (!ota::Active()) {   // an update check or installation has the network to itself
        anode::Tick(now);
        cardsync::Tick(now);
    }
}

bool OnKey(const hw::KeyEvent& event, bool screen_on) {
    if (event.injected) return false;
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
    fx::Play(loud ? fx::Cue::kReminder : task.status == tasks::Status::kDone ? fx::Cue::kDone : fx::Cue::kNotice);
    // The UI tick that shows it only runs with the screen on.
    if (loud && !power::ScreenOn()) power::RequestWake(power::Reason::kNotify);
    ui::Wake();
}

// Console lines posted to the UI task.
void UiCommand(const char* line) {
    // "converse <aid>": opens the conversation with a contact (tests).
    if (std::strncmp(line, "converse ", 9) == 0) {
        social::OpenConversation(line + 9);
        return;
    }
    char page[24] = "";
    char action[24] = "";
    std::sscanf(line, "%23s %23s", page, action);
    if (strcasecmp(page, "shot") == 0) {
        ui::DumpFrame();   // about 13 s at 115200 baud
        power::Touch();
        return;
    }
    if (strcasecmp(page, "pairmode") == 0) {
        PairAction();
        return;
    }
    if (strcasecmp(page, "unlock") == 0) {
        while (ui::TopPage() == &lock_page) ui::Pop(false);
        return;
    }
    if (strcasecmp(page, "lock") == 0) {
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
    } else if (strcasecmp(word, "social") == 0) {
        // social demo: a sample contact with a few messages, to check the pages.
        // social add <aid> <name>: adds a contact; social send <aid> <text>: queues a text.
        // social: lists the stored contacts.
        char sub[8] = "", aid[72] = "";
        int consumed = 0;
        std::sscanf(rest, "%7s %71s %n", sub, aid, &consumed);
        if (strcasecmp(sub, "add") == 0 && aid[0]) {
            store::Contact c{};
            std::snprintf(c.aid, sizeof(c.aid), "%s", aid);
            std::snprintf(c.name, sizeof(c.name), "%s", consumed ? rest + consumed : "测试");
            std::snprintf(c.card, sizeof(c.card), "%s", "TEST");
            c.added = static_cast<uint32_t>(time(nullptr));
            store::SaveContact(c);
            ContactChanged(c, true);
        } else if (strcasecmp(sub, "send") == 0 && aid[0] && consumed) {
            std::printf("HC social send queued=%d\n", social::SendText(aid, rest + consumed));
        }
        if (strcasecmp(sub, "ring") == 0) store::PrintRing();
        if (strcasecmp(sub, "open") == 0 && aid[0]) {
            char cmd[96];
            std::snprintf(cmd, sizeof(cmd), "converse %s", aid);
            ui::PostCommand(cmd);
        }
        if (strcasecmp(rest, "demo") == 0) {
            store::Contact c{};
            std::snprintf(c.aid, sizeof(c.aid), "%s", "bafyreidemo0000000000000000000000000000000000000000000demo1");
            std::snprintf(c.name, sizeof(c.name), "%s", "陈");
            std::snprintf(c.card, sizeof(c.card), "%s", "AA74");
            c.added = static_cast<uint32_t>(time(nullptr));
            store::SaveContact(c);
            const char* lines[] = {"晚上一起吃饭吗？", "七点，老地方。", "资料发你邮箱了"};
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
            std::printf("HC social contact name=%s card=%s unread=%u messages=%d last=\"%s\"\n", c.name, c.card,
                        c.unread, store::MessageCount(c.aid), c.last);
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
        if (strcasecmp(sub, "start") == 0) {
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
    } else if (strcasecmp(word, "shot") == 0 || strcasecmp(word, "unlock") == 0) {
        power::RequestWake(power::Reason::kConsole);
        ui::PostCommand(word);
    } else {
        return false;
    }
    return true;
}

void Run(bool boot_animation_shown) {
    app::Prepare();
    LoadPrefs();
    battlog::Start();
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
        social::Init(env);
        ota::Init();
        anode::Init();
        anode::PrintStatus();
        LoadSyncedPrefs();
        cardsync::Hooks hooks{};
        hooks.read = ReadState;
        hooks.apply = ApplyState;
        hooks.counts = UseCounts;
        cardsync::Init(hooks);
    }
    pending_lock = xSemaphoreCreateMutex();
    std::printf("HC init step=uianim result=%s\n", esp_err_to_name(uianim::Init()));
    readfont::Init();
    face = new uianim::Player("lg");
    island::Init();
    tasks::Load();
    voice::SetNotify(OnNotify);
    voice::SetChanged(OnVoiceChanged);
    voice::Init();
    fx::Init(FeedbackState);
    pair::Init();
    anet::Init();
    pair::SetPingHandler(OnPing);
    pair::SetIdentity(PairIdentity);
    pair::SetPairedHandler(OnPaired);
    // Audio buffers and codec state are allocated now, low in the heap, so
    // the large free block stays whole for TLS once Wi-Fi is up.
    std::printf("HC init step=audio result=%s\n", esp_err_to_name(hw::AudioInit()));
    hw::AudioPower(false);
    std::printf("HC init step=wifi_auto result=%s\n", esp_err_to_name(hw::NetAutoConnect(true)));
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
    ui::SetOverlay(&overlay);
    ui::SetCommandHandler(UiCommand);
    if (!boot_animation_shown) hw::DisplayBacklight(true);
    lock_page.Woken(power::Reason::kBoot);
    std::printf("HC card ready card=%s firmware=%s heap_free=%u heap_largest=%u\n", app::DeviceId(),
                esp_app_get_description()->version, heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    ui::Run(&home_page, &lock_page);
}

}  // namespace card
