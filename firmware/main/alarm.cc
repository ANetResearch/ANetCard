// Alarms; see alarm.h.
#include "alarm.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <esp_attr.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>

#include "assets/icons.h"
#include "fx.h"
#include "gfx.h"
#include "hero.h"
#include "hw.h"
#include "i18n.h"
#include "look.h"
#include "power.h"
#include "readfont.h"
#include "standby.h"
#include "voice.h"

namespace alarms {
namespace {

using ui::Rect;

constexpr int64_t kRingUs = 120 * 1000000LL;
constexpr uint32_t kSnoozeS = 5 * 60;
constexpr uint32_t kLateS = 120;   // an alarm clock rings up to this late (a slow start)
constexpr char kNamespace[] = "alarm";

std::atomic<bool> ringing{false};
TaskHandle_t ringer = nullptr;

// ------------------------------------------------------- alarm clocks ----

Clock clocks[kMaxClocks] = {};
int clock_count = 0;
// Kept through deep sleep: when each clock last rang, and its snooze.
RTC_DATA_ATTR uint32_t last_rung[kMaxClocks];
RTC_DATA_ATTR uint32_t snooze_at[kMaxClocks];

void Save() {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "clocks", clocks, sizeof(Clock) * clock_count);
    nvs_commit(h);
    nvs_close(h);
}

bool OnDay(const Clock& c, const struct tm& day) { return c.days & (1u << ((day.tm_wday + 6) % 7)); }

// The clock's time on the day `offset` days from the day of `now`.
time_t At(const Clock& c, time_t now, int offset) {
    struct tm tm;
    localtime_r(&now, &tm);
    tm.tm_mday += offset;
    tm.tm_hour = c.hour;
    tm.tm_min = c.minute;
    tm.tm_sec = 0;
    tm.tm_isdst = -1;
    return mktime(&tm);
}

// The latest time the clock was scheduled at or before now (0: none in a week).
time_t Last(const Clock& c, time_t now) {
    for (int d = 0; d >= -7; --d) {
        const time_t t = At(c, now, d);
        if (t > now) continue;
        struct tm tm;
        localtime_r(&t, &tm);
        if (c.days == 0 || OnDay(c, tm)) return t;
    }
    return 0;
}

// The next time after `after` (0: none in a week).
time_t Next(const Clock& c, time_t after) {
    for (int d = 0; d <= 7; ++d) {
        const time_t t = At(c, after, d);
        if (t <= after) continue;
        struct tm tm;
        localtime_r(&t, &tm);
        if (c.days == 0 || OnDay(c, tm)) return t;
    }
    return 0;
}

// A clock set now must not ring for a time already past.
void Arm(int i) {
    last_rung[i] = hw::TimeValid() ? static_cast<uint32_t>(Last(clocks[i], time(nullptr))) : 0;
    snooze_at[i] = 0;
}

int AddClock(const Clock& c) {
    if (clock_count >= kMaxClocks) return -1;
    clocks[clock_count] = c;
    Arm(clock_count);
    ++clock_count;
    Save();
    return clock_count - 1;
}

void SetClock(int i, const Clock& c) {
    if (i < 0 || i >= clock_count) return;
    clocks[i] = c;
    Arm(i);
    Save();
}

void RemoveClock(int i) {
    if (i < 0 || i >= clock_count) return;
    for (int k = i; k + 1 < clock_count; ++k) {
        clocks[k] = clocks[k + 1];
        last_rung[k] = last_rung[k + 1];
        snooze_at[k] = snooze_at[k + 1];
    }
    --clock_count;
    Save();
}

const char* RepeatText(uint8_t days, char* out, size_t size) {
    if (days == 0) return T("Once", "仅一次");
    if (days == 0x7F) return T("Every day", "每天");
    if (days == 0x1F) return T("Weekdays", "工作日");
    if (days == 0x60) return T("Weekends", "周末");
    static constexpr hero::Word kShort[7] = {{"Mon", "周一"}, {"Tue", "周二"}, {"Wed", "周三"}, {"Thu", "周四"},
                                             {"Fri", "周五"}, {"Sat", "周六"}, {"Sun", "周日"}};
    size_t used = 0;
    out[0] = '\0';
    for (int d = 0; d < 7 && used + 1 < size; ++d) {
        if (!(days & (1u << d))) continue;
        const int n = std::snprintf(out + used, size - used, "%s%s", used ? " " : "", hero::Pick(kShort[d]));
        if (n < 0) break;
        used += static_cast<size_t>(n);
    }
    return out;
}

void ClockTitle(int i, char* out, size_t size) {
    char repeat[40];
    std::snprintf(out, size, "%s · %s", T("Alarm", "闹钟"), RepeatText(clocks[i].days, repeat, sizeof(repeat)));
}

// -------------------------------------------------------------- ringer ----

// Light, vibration and a two-note chime while ringing; the chime waits while
// the voice is busy (a call or an answer has the speaker).
void RingerTask(void*) {
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        const int64_t start = esp_timer_get_time();
        bool sounded = false;
        while (ringing.load() && esp_timer_get_time() - start < kRingUs) {
            fx::Play(fx::Cue::kAlarm);
            const voice::Status v = voice::Get();
            if (v.mode == voice::Mode::kIdle && !v.replying && !v.busy) {
                for (int k = 0; k < 2 && ringing.load(); ++k) {
                    hw::AudioPlayTone(1318.5f, 110, 0.30f);
                    hw::AudioPlayTone(1046.5f, 110, 0.30f);
                    vTaskDelay(pdMS_TO_TICKS(90));
                }
                sounded = true;
            }
            for (int i = 0; i < 16 && ringing.load(); ++i) vTaskDelay(pdMS_TO_TICKS(100));
        }
        if (sounded) {
            const voice::Status v = voice::Get();
            if (v.mode == voice::Mode::kIdle && !v.replying) hw::AudioPower(false);
        }
        ringing = false;
    }
}

// The clock index of a ringing alarm clock ("AC<n>"), or -1.
int ClockOf(const tasks::Task& task) {
    if (task.id[0] != 'A' || task.id[1] != 'C') return -1;
    const int i = std::atoi(task.id + 2);
    return i >= 0 && i < clock_count ? i : -1;
}

// ---------------------------------------------------------- ringing page ----
// The time in large figures beside a ringing bell, what rings below, Stop
// and Snooze. Opens through black (like the voice page).
class AlarmPage : public ui::Page {
public:
    const char* Name() const override { return "alarm"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return ringing.load() ? 0 : 30000; }
    bool FadeTransition() const override { return true; }

    void Open(const tasks::Task& task) {
        task_ = task;
        focus = 0;
        handled_ = false;
        ringing = true;
        if (!ringer) xTaskCreate(RingerTask, "ringer", 3072, nullptr, 4, &ringer);
        if (ringer) xTaskNotifyGive(ringer);
        if (ui::TopPage() != this) ui::Push(this);
        std::printf("HC alarm ring id=%s title=\"%s\"\n", task.id, task.title);
    }

    bool Update(float dt) override {
        clock_ += dt;
        if (!ringing.load() && !handled_) {
            // Two minutes without an answer: missed; the inbox keeps it unread.
            handled_ = true;
            const int c = ClockOf(task_);
            if (c >= 0 && clocks[c].days == 0) {
                clocks[c].on = false;   // a one-time alarm has had its turn
                Save();
            }
            std::printf("HC alarm missed id=%s\n", task_.id);
            ui::Pop();
        }
        return true;   // the bell moves
    }

    void Draw() override {
        char now[8] = "--:--";
        if (hw::TimeValid()) {
            const time_t t = time(nullptr);
            struct tm tm;
            localtime_r(&t, &tm);
            std::snprintf(now, sizeof(now), "%02d:%02d", tm.tm_hour, tm.tm_min);
        }
        // The bell rings in bursts: a short shake, then a pause.
        const float phase = std::fmod(clock_, 1.6f);
        const int shake = phase < 0.6f ? static_cast<int>(std::lround(std::sin(phase * 50.0f) * 2.5f)) : 0;
        constexpr int kRowY = 30;
        gfx::Mask(look::kInset + 12 + shake, kRowY, ANET_BIG_ICON_SIZE, ANET_BIG_ICON_SIZE, kIconAlarmBig, look::kFg);
        const int x = look::kInset + 12 + ANET_BIG_ICON_SIZE + 18;
        gfx::Text(kFontClock, x, kRowY + (ANET_BIG_ICON_SIZE - kFontClock.height) / 2 - 10, now, look::kFg);
        char title[96];
        const int c = ClockOf(task_);
        if (c >= 0) ClockTitle(c, title, sizeof(title));
        else std::snprintf(title, sizeof(title), "%s", task_.title);
        gfx::TextFit(kFontUi, look::kInset + 12, 88, title, gfx::kWidth - 2 * look::kInset - 24, look::kMuted);
        ui::DrawButton(FocusRect(0), T("Stop", "停止"), nullptr, 0, this);
        ui::DrawButton(FocusRect(1), T("Snooze 5 min", "稍后 5 分钟"), nullptr, 1, this);
    }

    int FocusCount() const override { return 2; }
    Rect FocusRect(int index) const override {
        const int w = (gfx::kWidth - 2 * look::kInset - 8) / 2;
        return {look::kInset + index * (w + 8), 124, w, 36};
    }
    int FocusRadius(int) const override { return look::kRadius; }

    void Activate(int index) override {
        if (index == 0) Stop();
        else Snooze();
        ui::Pop();
    }

    // Back counts as snooze: the alarm must not be lost by a stray key.
    void Removed() override {
        if (!handled_) Snooze();
    }

private:
    void Stop() {
        handled_ = true;
        ringing = false;
        const int c = ClockOf(task_);
        if (c >= 0) {
            if (clocks[c].days == 0) {
                clocks[c].on = false;
                Save();
            }
        } else {
            tasks::MarkRead(task_.id);
        }
        std::printf("HC alarm stop id=%s\n", task_.id);
    }
    void Snooze() {
        handled_ = true;
        ringing = false;
        const uint32_t due = static_cast<uint32_t>(time(nullptr)) + kSnoozeS;
        const int c = ClockOf(task_);
        if (c >= 0) {
            snooze_at[c] = due;
        } else {
            tasks::Task t = task_;
            t.fired = false;
            t.unread = true;
            t.due = due;
            tasks::Upsert(t);
        }
        std::printf("HC alarm snooze id=%s due=%lu\n", task_.id, static_cast<unsigned long>(due));
    }

    tasks::Task task_{};
    float clock_ = 0.0f;
    bool handled_ = true;
};

AlarmPage alarm_page;

void RingClock(int i) {
    tasks::Task t{};
    std::snprintf(t.id, sizeof(t.id), "AC%d", i);
    ClockTitle(i, t.title, sizeof(t.title));
    t.status = tasks::Status::kTodo;
    if (!power::ScreenOn()) power::RequestWake(power::Reason::kNotify);
    alarm_page.Open(t);
}

// ----------------------------------------------------------- the editor ----
// The time in large figures (▲▼ change the focused field, held: faster),
// the seven days as round toggles, Save and, for an existing alarm, Delete.
class EditPage : public ui::Page {
public:
    const char* Name() const override { return "alarm_edit"; }
    gfx::Color Background() const override { return gfx::kBlack; }

    void Open(int index) {
        index_ = index;
        clock_ = index >= 0 ? clocks[index] : Clock{7, 0, 0, true};
        focus = 0;
        held_key_ = 0;
        ui::Push(this);
    }

    bool Update(float) override {
        // Auto-repeat on a held ▲▼ (the input driver reports changes only).
        if (!held_key_) return false;
        const int64_t now = esp_timer_get_time();
        if (now < repeat_at_) return false;
        repeat_at_ = now + (now - held_since_ > 1500000 ? 40000 : 90000);
        Step(held_key_ == hw::kKeyUp ? 1 : -1);
        return true;
    }

    void Draw() override {
        char repeat[40];
        look::Header(index_ >= 0 ? T("Edit alarm", "编辑闹钟") : T("New alarm", "新建闹钟"),
                     RepeatText(clock_.days, repeat, sizeof(repeat)));
        // The time.
        char text[4];
        for (int f = 0; f < 2; ++f) {
            const Rect r = FocusRect(f);
            std::snprintf(text, sizeof(text), "%02d", f == 0 ? clock_.hour : clock_.minute);
            gfx::TextCentered(kFontClock, r.x + r.w / 2, r.y + (r.h - kFontClock.height) / 2 - 1, text, look::kFg);
        }
        const Rect h = FocusRect(0);
        gfx::TextCentered(kFontClock, h.Right() + kGap / 2, h.y + (h.h - kFontClock.height) / 2 - 3, ":", look::kMuted);
        // The days.
        static constexpr hero::Word kDay[7] = {{"M", "一"}, {"T", "二"}, {"W", "三"}, {"T", "四"},
                                               {"F", "五"}, {"S", "六"}, {"S", "日"}};
        for (int d = 0; d < 7; ++d) {
            const Rect r = FocusRect(2 + d);
            const bool on = clock_.days & (1u << d);
            const int cx = r.x + r.w / 2, cy = r.y + r.h / 2;
            if (on) {
                gfx::Disc(cx, cy, 12, look::kFg);
            } else {
                gfx::Disc(cx, cy, 12, look::kBorder);
                gfx::Disc(cx, cy, 11, look::kBg);
            }
            gfx::TextCentered(kFontSmall, cx, cy - kFontSmall.height / 2, hero::Pick(kDay[d]), on ? look::kBg : look::kMuted);
        }
        ui::DrawButton(FocusRect(9), T("Save", "保存"), nullptr, 9, this);
        if (index_ >= 0) ui::DrawButton(FocusRect(10), T("Delete", "删除"), nullptr, 10, this);
    }

    int FocusCount() const override { return index_ >= 0 ? 11 : 10; }
    Rect FocusRect(int i) const override {
        if (i < 2) return {kTimeX + i * (kFieldW + kGap), 36, kFieldW, 52};
        if (i < 9) return {kDaysX + (i - 2) * kDayPitch, 96, 28, 28};
        const int w = index_ >= 0 ? (gfx::kWidth - 2 * look::kInset - 8) / 2 : gfx::kWidth - 2 * look::kInset;
        return {look::kInset + (i - 9) * (w + 8), 134, w, 32};
    }
    int FocusRadius(int i) const override { return i < 2 ? 8 : i < 9 ? 14 : look::kRadius; }

    bool HandleKey(const hw::KeyEvent& event) override {
        const bool field = focus < 2;
        const bool vertical = event.key == hw::kKeyUp || event.key == hw::kKeyDown;
        if (field && vertical) {
            if (event.pressed) {
                Step(event.key == hw::kKeyUp ? 1 : -1);
                held_key_ = event.key;
                held_since_ = esp_timer_get_time();
                repeat_at_ = held_since_ + 450000;
            } else {
                held_key_ = 0;
            }
            return true;
        }
        if (!event.pressed) held_key_ = 0;
        return false;
    }

    void Activate(int i) override {
        if (i == 0 || i == 1) {
            focus = i + 1;   // on to the next field
        } else if (i < 9) {
            clock_.days ^= static_cast<uint8_t>(1u << (i - 2));
        } else if (i == 9) {
            clock_.on = true;
            if (index_ >= 0) SetClock(index_, clock_);
            else AddClock(clock_);
            char text[48];
            std::snprintf(text, sizeof(text), T("Alarm set for %02d:%02d", "闹钟已设为 %02d:%02d"), clock_.hour, clock_.minute);
            ui::Toast(text);
            ui::Pop();
        } else {
            RemoveClock(index_);
            ui::Toast(T("Alarm deleted", "闹钟已删除"));
            ui::Pop();
        }
    }

private:
    static constexpr int kFieldW = 80;
    static constexpr int kGap = 16;
    static constexpr int kTimeX = (gfx::kWidth - 2 * kFieldW - kGap) / 2;
    static constexpr int kDayPitch = 38;
    static constexpr int kDaysX = (gfx::kWidth - 6 * kDayPitch - 28) / 2;

    void Step(int d) {
        if (focus == 0) clock_.hour = static_cast<uint8_t>((clock_.hour + 24 + d) % 24);
        else clock_.minute = static_cast<uint8_t>((clock_.minute + 60 + d) % 60);
    }

    int index_ = -1;
    Clock clock_{7, 0, 0, true};
    uint32_t held_key_ = 0;
    int64_t held_since_ = 0;
    int64_t repeat_at_ = 0;
};

EditPage edit_page;

// ------------------------------------------------------------- the list ----
// New alarm first, then one row per alarm clock (the time, its days, a
// switch: ◀▶ or the switch turn it on and off, A edits), and the standby
// level last, which decides how long the card lasts until then.
class ListPage : public ui::Page {
public:
    const char* Name() const override { return "alarms"; }
    gfx::Color Background() const override { return gfx::kBlack; }

    void Enter() override { focus = std::min(focus, Rows() - 1); }

    bool Update(float) override {
        if (focus < first_) first_ = focus;
        if (focus >= first_ + kVisible) first_ = focus - kVisible + 1;
        const bool changed = first_ != drawn_first_;
        const int64_t now = esp_timer_get_time();
        if (changed || now - refreshed_ > 5000000) {
            refreshed_ = now;
            return true;
        }
        return false;
    }

    void Draw() override {
        drawn_first_ = first_;
        char next[16], right[40] = "";
        NextClockText(next, sizeof(next));
        if (next[0]) std::snprintf(right, sizeof(right), T("Next %s", "下一个 %s"), next);
        look::Header(T("Alarms", "闹钟"), right);
        char repeat[40], value[48];
        for (int i = first_; i < std::min(Rows(), first_ + kVisible); ++i) {
            const Rect r = FocusRect(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            const int mid = r.y + r.h / 2;
            if (i == 0) {
                gfx::Mask(r.x + 12, mid - ANET_ICON_SIZE / 2, ANET_ICON_SIZE, ANET_ICON_SIZE, kIconPlus, look::kFg);
                gfx::Text(kFontUi, r.x + 44, mid - kFontUi.height / 2, T("New alarm", "新建闹钟"), look::kFg);
            } else if (i <= clock_count) {
                const Clock& c = clocks[i - 1];
                char time_text[8];
                std::snprintf(time_text, sizeof(time_text), "%02d:%02d", c.hour, c.minute);
                const gfx::Color ink = c.on ? look::kFg : look::kFaint;
                gfx::Text(kFontTitle, r.x + 12, mid - kFontTitle.height / 2, time_text, ink);
                gfx::Text(kFontSmall, r.x + 92, mid - kFontSmall.height / 2, RepeatText(c.days, repeat, sizeof(repeat)),
                          c.on ? look::kMuted : look::kFaint);
                look::Switch(r.Right() - 12 - look::kSwitchW, mid - look::kSwitchH / 2, c.on);
            } else {
                gfx::Text(kFontSmall, r.x + 12, mid - kFontSmall.height / 2, T("Standby", "待机"), look::kFg);
                std::snprintf(value, sizeof(value), "\x03 %s \x04", standby::Name(standby::Get()));
                gfx::TextRight(kFontSmall, r.Right() - 12, mid - kFontSmall.height / 2, value, look::kMuted);
            }
        }
        if (Rows() > kVisible) {
            const int track = kVisible * kRowH;
            const int h = track * kVisible / Rows();
            const int y = kTop + (track - h) * first_ / (Rows() - kVisible);
            gfx::RoundFill(gfx::kWidth - 7, y, 3, h, 1, gfx::kGray700);
        }
    }

    int FocusCount() const override { return Rows(); }
    Rect FocusRect(int i) const override { return {16, kTop + (i - first_) * kRowH, gfx::kWidth - 32, kRowH - 4}; }
    int FocusRadius(int) const override { return 9; }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (!event.pressed || (event.key != hw::kKeyLeft && event.key != hw::kKeyRight)) return false;
        const int step = event.key == hw::kKeyRight ? 1 : -1;
        if (focus >= 1 && focus <= clock_count) {
            Toggle(focus - 1);
        } else if (focus == Rows() - 1) {
            const int level = (static_cast<int>(standby::Get()) + 3 + step) % 3;
            standby::Set(static_cast<standby::Level>(level));
        } else {
            return false;
        }
        refreshed_ = 0;
        return true;
    }

    void Activate(int i) override {
        if (i == 0) {
            if (clock_count >= kMaxClocks) ui::Toast(T("Eight alarms at most", "最多八个闹钟"), true);
            else edit_page.Open(-1);
        } else if (i <= clock_count) {
            edit_page.Open(i - 1);
        } else {
            standby::Set(static_cast<standby::Level>((static_cast<int>(standby::Get()) + 1) % 3));
        }
        refreshed_ = 0;
    }

private:
    static constexpr int kVisible = 3;
    static constexpr int kTop = 40;
    static constexpr int kRowH = 44;

    static int Rows() { return clock_count + 2; }

    static void Toggle(int i) {
        Clock c = clocks[i];
        c.on = !c.on;
        SetClock(i, c);
        if (c.on) {
            char text[48];
            std::snprintf(text, sizeof(text), T("Alarm on: %02d:%02d", "闹钟已开启：%02d:%02d"), c.hour, c.minute);
            ui::Toast(text);
        }
    }

    int first_ = 0;
    int drawn_first_ = -1;
    int64_t refreshed_ = 0;
};

ListPage list_page;

}  // namespace

bool IsAlarm(const tasks::Task& task) { return task.id[0] == 'A'; }
void Ring(const tasks::Task& task) { alarm_page.Open(task); }
bool Ringing() { return ringing.load(); }
bool IsAlarmPage(const ui::Page* page) { return page == &alarm_page; }
ui::Page* ListPage() { return &list_page; }

void Load() {
    nvs_handle_t h;
    clock_count = 0;
    if (nvs_open(kNamespace, NVS_READONLY, &h) != ESP_OK) return;
    size_t size = sizeof(clocks);
    if (nvs_get_blob(h, "clocks", clocks, &size) == ESP_OK) clock_count = static_cast<int>(size / sizeof(Clock));
    nvs_close(h);
    clock_count = std::min(clock_count, kMaxClocks);
    std::printf("HC alarm clocks=%d\n", clock_count);
}

int ClockCount() { return clock_count; }
Clock ClockAt(int index) { return index >= 0 && index < clock_count ? clocks[index] : Clock{}; }

void Tick() {
    if (!hw::TimeValid() || ringing.load() || ui::TopPage() == &alarm_page) return;
    const time_t now = time(nullptr);
    for (int i = 0; i < clock_count; ++i) {
        if (!clocks[i].on) continue;
        if (snooze_at[i] && static_cast<uint32_t>(now) >= snooze_at[i]) {
            snooze_at[i] = 0;
            RingClock(i);
            return;
        }
        const time_t at = Last(clocks[i], now);
        if (at && static_cast<uint32_t>(at) > last_rung[i] && now - at < static_cast<time_t>(kLateS)) {
            last_rung[i] = static_cast<uint32_t>(at);
            RingClock(i);
            return;
        }
    }
}

uint32_t NextDue(uint32_t now) {
    uint32_t best = 0;
    auto take = [&](uint32_t t) {
        if (t && (!best || t < best)) best = t;
    };
    for (int i = 0; i < clock_count; ++i) {
        if (!clocks[i].on) continue;
        if (snooze_at[i]) take(std::max(snooze_at[i], now));
        // Due and not yet rung (a slow start) counts as now.
        const time_t last = Last(clocks[i], now);
        if (last && static_cast<uint32_t>(last) > last_rung[i] && now - last < kLateS) take(now);
        take(static_cast<uint32_t>(Next(clocks[i], now)));
    }
    for (int i = 0; i < tasks::Count(); ++i) {
        const tasks::Task& t = tasks::At(i);
        if (t.status == tasks::Status::kTodo && t.due && !t.fired) take(std::max(t.due, now));
    }
    return best;
}

void NextClockText(char* out, size_t size) {
    out[0] = '\0';
    if (!hw::TimeValid()) return;
    const time_t now = time(nullptr);
    time_t best = 0;
    int which = -1;
    for (int i = 0; i < clock_count; ++i) {
        if (!clocks[i].on) continue;
        const time_t t = snooze_at[i] ? static_cast<time_t>(snooze_at[i]) : Next(clocks[i], now);
        if (t && (!best || t < best)) best = t, which = i;
    }
    if (which < 0) return;
    struct tm tm;
    localtime_r(&best, &tm);
    std::snprintf(out, size, "%02d:%02d", tm.tm_hour, tm.tm_min);
}

void Console(const char* args) {
    char word[8] = "";
    std::sscanf(args, "%7s", word);
    if (std::strcmp(word, "add") == 0) {
        int h = 0, m = 0;
        unsigned days = 0;
        if (std::sscanf(args, "%*s %d:%d %x", &h, &m, &days) >= 2 && h >= 0 && h < 24 && m >= 0 && m < 60) {
            std::printf("HC alarm add index=%d\n", AddClock({static_cast<uint8_t>(h), static_cast<uint8_t>(m),
                                                             static_cast<uint8_t>(days & 0x7F), true}));
        }
    } else if (std::strcmp(word, "del") == 0) {
        RemoveClock(std::atoi(args + 3));
    }
    const uint32_t now = hw::TimeValid() ? static_cast<uint32_t>(time(nullptr)) : 0;
    for (int i = 0; i < clock_count; ++i) {
        std::printf("HC alarm clock index=%d time=%02d:%02d days=%02x on=%d last=%lu snooze=%lu\n", i, clocks[i].hour,
                    clocks[i].minute, clocks[i].days, clocks[i].on, static_cast<unsigned long>(last_rung[i]),
                    static_cast<unsigned long>(snooze_at[i]));
    }
    const uint32_t due = now ? NextDue(now) : 0;
    std::printf("HC alarm next_due_in_s=%ld\n", due ? static_cast<long>(due - now) : -1L);
}

}  // namespace alarms
