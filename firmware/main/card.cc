#include "card.h"

#include <algorithm>
#include <atomic>
#include <cmath>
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

#include "app.h"
#include "assets/fonts.h"
#include "assets/icons.h"
#include "bootanim.h"
#include "gfx.h"
#include "hw.h"
#include "island.h"
#include "mm.h"
#include "power.h"
#include "tasks.h"
#include "ui.h"
#include "uianim.h"
#include "voice.h"

namespace card {
namespace {

using gfx::Rect;

constexpr int64_t kHoldTalkUs = 350000;     // A held this long is talk, not a tap
constexpr int64_t kUnlockUs = 600000;       // ▲ held this long unlocks
constexpr int kSmiley = 76;

// ------------------------------------------------------------- helpers ----

int battery_percent = -1;
int64_t battery_at = 0;
std::atomic<bool> voice_dirty{false};
int64_t a_down = 0;
bool a_talking = false;
bool a_woke = false;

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
        std::snprintf(out, n, "%s", voice::Configured() ? "随时可以说话" : "未配置语音服务");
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
    uint32_t IdleTimeoutMs() const override { return unlocking_ ? 0 : 8000; }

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
                changed = true;
                if (p >= 1.0f) Unlock();
            } else {
                up_down_ = 0;
                face_state = "";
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
            else if (event.key == hw::kKeyActB) power::RequestSleep();
            return true;
        }
        if (event.key != hw::kKeyActA && event.key != hw::kKeyActB) ui::Bump(0, -3);
        return true;
    }

private:
    static constexpr int kFaceX = 22;
    static constexpr int kFaceY = 36;

    int Offset() const { return -static_cast<int>(std::lround(exit_.value * gfx::kHeight)); }

    void Unlock() {
        unlocking_ = true;
        up_down_ = 0;
        hw::MotorPulse(15);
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
    uint32_t IdleTimeoutMs() const override { return 20000; }

    void Enter() override { idle_since_ = 0; }

    bool Update(float dt) override {
        bool changed = FaceUpdate(dt);
        only_face_ = true;
        if (voice_dirty.exchange(false)) {
            changed = true;
            only_face_ = false;
        }
        const voice::Status v = voice::Get();
        const int64_t now = esp_timer_get_time();
        if (v.mode == voice::Mode::kIdle && !v.busy && !v.replying) {
            if (!idle_since_) idle_since_ = now;
            // Leave the answer readable for a moment.
            if (now - idle_since_ > 4000000) ui::Pop();
        } else {
            idle_since_ = 0;
        }
        if (v.mode == voice::Mode::kCapture && ui::TopPage() == this) ui::Pop();
        return changed;
    }

    bool PartialDirty(Rect* r) const override {
        if (!only_face_) return false;
        *r = {18, 44, kSmiley, kSmiley};
        return true;
    }

    void Draw() override {
        const voice::Status v = voice::Get();
        DrawStatus(gfx::kWidth - 22, 10);
        face->Draw(18, 44);
        const char* title = "正在听";
        const char* hint = "松开 A 发送";
        if (v.mode == voice::Mode::kListen) hint = "请说话，停顿后自动发送";
        if (v.mode == voice::Mode::kConversation) {
            title = "请继续说";
            hint = "B 结束对话";
        }
        if (v.busy && !v.speech && !v.replying) title = v.note[0] ? v.note : "思考中";
        if (v.replying) title = "正在回答";
        if (v.mode == voice::Mode::kIdle && !v.busy) {
            title = v.reply[0] ? "回答" : "没有听到";
            hint = "按住 A 再说一句";
        }
        gfx::TextFit(kFontTitle, 108, 40, title, gfx::kWidth - 108 - 22, gfx::kWhite);
        if (v.reply[0] && (v.replying || v.mode == voice::Mode::kIdle || v.mode == voice::Mode::kConversation)) {
            gfx::TextWrap(kFontUi, 108, 66, gfx::kWidth - 108 - 20, v.reply, gfx::kWhite, 4, 19);
        } else if (v.transcript[0]) {
            gfx::TextWrap(kFontUi, 108, 66, gfx::kWidth - 108 - 20, v.transcript, gfx::kGray400, 3, 19);
        } else {
            // Live level while listening.
            const int bars = std::clamp(static_cast<int>((v.level_db + 60.0f) / 6.0f), 0, 10);
            for (int i = 0; i < 10; ++i) {
                gfx::RoundFill(108 + i * 14, 74, 9, 22, 4, i < bars ? gfx::kWhite : gfx::kGray800);
            }
        }
        gfx::Text(kFontSmall, 108, 150, hint, gfx::kGray500);
    }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (event.key == hw::kKeyActB && !event.pressed) {
            voice::Stop();
            ui::Pop();
        }
        return true;
    }

private:
    int64_t idle_since_ = 0;
    bool only_face_ = false;
};

VoicePage voice_page;

// ------------------------------------------------------------- capture ----

class CapturePage : public ui::Page {
public:
    const char* Name() const override { return "capture"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return 30000; }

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
    gfx::Color Background() const override { return gfx::kBlack; }

    bool Update(float) override {
        // Four rows fit; the list pages so the focused row stays visible.
        const int first = std::max(0, std::min(focus - 3, tasks::Count() - 4));
        const bool moved = first != first_;
        first_ = first;
        return tasks::TakeChanged() || moved;
    }

    void Draw() override {
        gfx::Text(kFontTitle, 24, 12, "收件箱", gfx::kWhite);
        if (tasks::Count() > 4) {
            char page[16];
            std::snprintf(page, sizeof(page), "%d / %d", focus + 1, tasks::Count());
            gfx::TextRight(kFontSmall, gfx::kWidth - 24, 16, page, gfx::kGray500);
        }
        const int n = tasks::Count();
        if (n == 0) {
            gfx::TextCentered(kFontUi, gfx::kWidth / 2, 70, "暂无内容", gfx::kGray500);
            gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 94, "记录摘要、待办与提醒会出现在这里", gfx::kGray600);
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

class SettingsPage : public ui::Page {
public:
    const char* Name() const override { return "settings"; }
    gfx::Color Background() const override { return gfx::kBlack; }

    bool Update(float) override {
        const int64_t now = esp_timer_get_time();
        if (now - refreshed_ > 2000000) {
            refreshed_ = now;
            return true;
        }
        return false;
    }

    void Draw() override {
        gfx::Text(kFontTitle, 24, 12, "设置", gfx::kWhite);
        char value[64];
        for (int i = 0; i < kRows; ++i) {
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, kLabels[i], gfx::kWhite);
            Value(i, value, sizeof(value));
            gfx::TextRight(kFontSmall, r.Right() - 12, r.y + (r.h - kFontSmall.height) / 2, value, gfx::kGray400);
        }
    }

    int FocusCount() const override { return kRows; }
    Rect FocusRect(int index) const override { return Row(index); }
    int FocusRadius(int) const override { return 9; }

    void Activate(int index) override {
        switch (index) {
            case 0:
                voice::SetAlwaysCapture(!voice::AlwaysCapture());
                ui::Toast(voice::AlwaysCapture() ? "随身记录已开启" : "随身记录已关闭");
                break;
            case 1:
                ui::Push(app::BootAnimations());
                break;
            case 4:
                ui::Push(app::HardwareCheck());
                break;
            case 5: {
                char text[64];
                std::snprintf(text, sizeof(text), "ANet Card %s · %s", app::DeviceId(), esp_app_get_description()->version);
                ui::Toast(text);
                break;
            }
            default:
                break;
        }
    }

private:
    static constexpr int kRows = 6;
    static constexpr const char* kLabels[kRows] = {"随身记录", "开机动画", "Wi-Fi", "语音服务", "硬件检测", "关于"};

    Rect Row(int i) const { return {16, 37 + i * 22, gfx::kWidth - 32, 21}; }

    void Value(int i, char* out, size_t n) const {
        switch (i) {
            case 0:
                std::snprintf(out, n, "%s", voice::AlwaysCapture() ? "已开启" : "已关闭");
                break;
            case 1: {
                bootanim::Info info{};
                const int s = bootanim::Selected();
                if (s >= 0 && bootanim::Describe(s, &info)) std::snprintf(out, n, "%s", info.name);
                else std::snprintf(out, n, "%s", "静态页");
                break;
            }
            case 2: {
                char ssid[33];
                int rssi = 0;
                if (hw::NetLink(ssid, sizeof(ssid), &rssi)) std::snprintf(out, n, "%s  %d dBm", ssid, rssi);
                else std::snprintf(out, n, "%s", "未连接");
                break;
            }
            case 3:
                std::snprintf(out, n, "%s", voice::Configured() ? "MiniMax 已配置" : "未配置");
                break;
            case 4:
                std::snprintf(out, n, "%s", "模块与压力测试");
                break;
            default:
                std::snprintf(out, n, "%s", esp_app_get_description()->version);
                break;
        }
    }

    int64_t refreshed_ = 0;
};

SettingsPage settings_page;

// ---------------------------------------------------------------- home ----

class HomePage : public ui::Page {
public:
    const char* Name() const override { return "home"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return 30000; }

    void Enter() override { minute_ = Minute(); }

    bool Update(float dt) override {
        only_face_ = true;
        bool changed = FaceUpdate(dt);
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
        // Right: four tiles.
        for (int i = 0; i < 4; ++i) {
            const Rect r = Tile(i);
            ui::DrawTile(r, gfx::kGray900, ui::TileRadius(r));
            gfx::Mask(r.x + 10, r.y + 9, ANET_ICON_SIZE, ANET_ICON_SIZE, kIcons[i], gfx::kWhite);
            gfx::Text(kFontUi, r.x + 10, r.y + 36, kTitles[i], gfx::kWhite);
        }
        // Badges and live values.
        const int badge = s.ask + s.done_unread;
        if (badge) {
            const Rect r = Tile(0);
            std::snprintf(text, sizeof(text), "%d", badge);
            gfx::Disc(r.Right() - 16, r.y + 18, 9, gfx::kRed500);
            gfx::TextCentered(kFontSmall, r.Right() - 16, r.y + 12, text, gfx::kWhite);
        }
        if (v.mode == voice::Mode::kCapture) {
            const Rect r = Tile(1);
            FormatDuration(v.elapsed_ms, text, sizeof(text));
            gfx::Disc(r.Right() - 14, r.y + 18, 4, gfx::kRed500);
            gfx::TextRight(kFontSmall, r.Right() - 22, r.y + 12, text, gfx::kGray300);
        }
    }

    int FocusCount() const override { return 4; }
    Rect FocusRect(int index) const override { return Tile(index); }
    int FocusRadius(int index) const override { return ui::TileRadius(Tile(index)); }

    void Activate(int index) override {
        switch (index) {
            case 0: ui::Push(&inbox_page); break;
            case 1: ui::Push(&capture_page); break;
            case 2: voice::Listen(); break;
            case 3: ui::Push(&settings_page); break;
        }
    }

private:
    static constexpr int kFaceX = 28;
    static constexpr int kFaceY = 40;
    static constexpr const char* kTitles[4] = {"收件箱", "记录", "随口问", "设置"};
    static constexpr const uint8_t* kIcons[4] = {kIconList, kIconMicrophone, kIconSpeaker, kIconSystem};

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
           page == &inbox_page || page == &task_page || page == &settings_page;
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
    const int64_t now = esp_timer_get_time();
    ui::Page* top = ui::TopPage();
    const bool product = IsProductPage(top);
    power::SetDiagnostics(!product);
    island::SetHidden(!product || top == &voice_page || top == &capture_page);
    // Hold A: talk.
    if (a_down && !a_talking && now - a_down > kHoldTalkUs && (hw::InputKeysDown() & hw::kKeyActA)) {
        a_talking = true;
        power::KeepAwake("talk", true);
        voice::TalkBegin();
        std::printf("HC card talk begin\n");
    }
    // Voice pages follow the voice mode.
    const voice::Mode m = voice::Current();
    if ((m == voice::Mode::kTalk || m == voice::Mode::kListen || m == voice::Mode::kConversation) && power::ScreenOn() &&
        top != &voice_page && product) {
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
                hw::MotorPulse(60);
                vTaskDelay(pdMS_TO_TICKS(120));
                hw::MotorPulse(60);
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
    ui::Page* top = ui::TopPage();
    if (top != &lock_page) {
        if (top == &voice_page) ui::Pop(false);
        ui::Push(&lock_page, false);
    }
}

void OnWake(power::Reason reason) {
    // Interactive: round trips without the beacon wait (a TLS handshake drops
    // from about three seconds to well under one).
    voice::UpdateWifiPower();
    if (ui::TopPage() == &lock_page) lock_page.Woken(reason);
}

void OnCaptureKey() { voice::ToggleCapture(!power::ScreenOn()); }

bool OnKey(const hw::KeyEvent& event, bool screen_on) {
    if (event.injected) return false;
    if (event.key != hw::kKeyActA) return false;
    if (event.pressed) {
        voice::Prepare();
        a_down = esp_timer_get_time();
        a_talking = false;
        a_woke = !screen_on;
        if (!screen_on) power::RequestWake(power::Reason::kTalk);
        return true;
    }
    // Release.
    const bool talking = a_talking;
    a_down = 0;
    a_talking = false;
    if (talking) {
        voice::TalkEnd();
        power::KeepAwake("talk", false);
        std::printf("HC card talk end\n");
        return true;
    }
    // A tap: the page sees press and release, unless it only woke the screen.
    if (!a_woke && screen_on) hw::InputInject(hw::kKeyActA);
    a_woke = false;
    return true;
}

void OnVoiceChanged() {
    voice_dirty = true;
    ui::Wake();
}

void OnNotify(const tasks::Task& task, bool loud) {
    if (!pending_lock) return;
    xSemaphoreTake(pending_lock, portMAX_DELAY);
    if (pending_count < 4) pending[pending_count++] = {task, loud};
    xSemaphoreGive(pending_lock);
    // The UI tick that shows it only runs with the screen on.
    if (loud && !power::ScreenOn()) power::RequestWake(power::Reason::kNotify);
    ui::Wake();
}

// Console lines posted to the UI task.
void UiCommand(const char* line) {
    char page[24] = "";
    char action[24] = "";
    std::sscanf(line, "%23s %23s", page, action);
    if (strcasecmp(page, "shot") == 0) {
        ui::DumpFrame();   // about 13 s at 115200 baud
        power::Touch();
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
    pending_lock = xSemaphoreCreateMutex();
    std::printf("HC init step=uianim result=%s\n", esp_err_to_name(uianim::Init()));
    face = new uianim::Player("lg");
    island::Init();
    tasks::Load();
    voice::SetNotify(OnNotify);
    voice::SetChanged(OnVoiceChanged);
    voice::Init();
    // Audio buffers and codec state are allocated now, low in the heap, so
    // the large free block stays whole for TLS once Wi-Fi is up.
    std::printf("HC init step=audio result=%s\n", esp_err_to_name(hw::AudioInit()));
    hw::AudioPower(false);
    std::printf("HC init step=wifi_auto result=%s\n", esp_err_to_name(hw::NetAutoConnect(true)));
    // The PN532 idles at several milliamps; NFC is not used by the product yet.
    uint8_t ic = 0, version = 0, revision = 0;
    if (hw::NfcInit(&ic, &version, &revision) == ESP_OK) {
        std::printf("HC init step=nfc_power_down result=%s\n", esp_err_to_name(hw::NfcPowerDown()));
    }
    power::Callbacks callbacks{};
    callbacks.on_sleep = OnSleep;
    callbacks.on_wake = OnWake;
    callbacks.on_capture_key = OnCaptureKey;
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
