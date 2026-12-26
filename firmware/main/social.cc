#include "social.h"

#include "anode.h"
#include "ask.h"

#include "avatar.h"
#include "pager.h"
#include "readfont.h"

#include <algorithm>
#include <atomic>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <unistd.h>

#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "assets/fonts.h"
#include "assets/icons.h"
#include "hero.h"
#include "look.h"
#include "nearby.h"
#include "passing.h"
#include "fx.h"
#include "gfx.h"
#include "nfc.h"
#include "power.h"
#include "readfont.h"
#include "tasks.h"
#include "voice.h"

namespace social {
namespace {

using gfx::Rect;

Env env{};

// ------------------------------------------------------------- helpers ----

uint32_t Now() { return static_cast<uint32_t>(time(nullptr)); }
bool ClockValid() { return Now() > 1700000000u; }

// "14:05" today, "Yesterday" ("昨天"), or "12-04".
void When(uint32_t at, char* out, size_t size) {
    if (!at || !ClockValid()) {
        std::snprintf(out, size, "%s", "");
        return;
    }
    const time_t t = at, now = Now();
    struct tm a, b;
    localtime_r(&t, &a);
    localtime_r(&now, &b);
    if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) std::strftime(out, size, "%H:%M", &a);
    else if (a.tm_year == b.tm_year && a.tm_yday + 1 == b.tm_yday) std::snprintf(out, size, "%s", T("Yesterday", "昨天"));
    else std::strftime(out, size, "%m-%d", &a);
}

// The last characters of an AID, for display.
void AidTail(const char* aid, char* out, size_t size) {
    const size_t n = std::strlen(aid);
    std::snprintf(out, size, "…%s", n > 6 ? aid + n - 6 : aid);
}

ui::Page* AddFriend();   // the choice between touching cards and a pairing code

void Title(const char* text, const char* right = nullptr) { look::Header(text, right); }

// A shadcn button: outline at rest, filled in the text colour when focused.
void Button(const Rect& r, const uint8_t* icon, const char* text, bool on) {
    const gfx::Color ink = on ? look::kBg : look::kFg;
    if (on) {
        gfx::RoundFill(r.x, r.y, r.w, r.h, look::kRadiusSm + 2, look::kFg);
    } else {
        gfx::RoundFill(r.x, r.y, r.w, r.h, look::kRadiusSm + 2, look::kBg);
        gfx::RoundOutline(r.x, r.y, r.w, r.h, look::kRadiusSm + 2, look::kBorder);
    }
    const int tw = gfx::TextWidth(kFontUi, text) + (icon ? ANET_ICON_SIZE + 8 : 0);
    int x = r.x + (r.w - tw) / 2;
    if (icon) {
        gfx::Mask(x, r.y + (r.h - ANET_ICON_SIZE) / 2, ANET_ICON_SIZE, ANET_ICON_SIZE, icon, ink);
        x += ANET_ICON_SIZE + 8;
    }
    gfx::Text(kFontUi, x, r.y + (r.h - kFontUi.height) / 2, text, ink);
}

// A person's name as a page title: the UI face covers the common characters
// (the title face only those the firmware itself uses).
void NameTitle(const char* name) { gfx::TextFit(kFontUi, 24, 13, name, 120, gfx::kWhite); }

void Empty(const char* line, const char* hint) {
    gfx::TextCentered(kFontUi, gfx::kWidth / 2, 70, line, gfx::kGray500);
    gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 94, hint, gfx::kGray600);
}

void Hint(const char* left, const char* right = nullptr) {
    gfx::Text(kFontSmall, 24, 152, left, gfx::kGray500);
    if (right) gfx::TextRight(kFontSmall, gfx::kWidth - 24, 152, right, gfx::kGray500);
}

// While a voice message records: a bar across the bottom with the time.
bool Recording() { return voice::Current() == voice::Mode::kMessage; }

void RecordingBar() {
    const voice::Status v = voice::Get();
    gfx::RoundFill(12, 140, gfx::kWidth - 24, 26, 9, gfx::kGray900);
    gfx::Disc(28, 153, 4, gfx::kRed500);
    char text[48];
    std::snprintf(text, sizeof(text), T("Recording %lu:%02lu", "正在录音 %lu:%02lu"),
                  static_cast<unsigned long>(v.elapsed_ms / 60000), static_cast<unsigned long>((v.elapsed_ms / 1000) % 60));
    gfx::Text(kFontSmall, 40, 146, text, gfx::kWhite);
    gfx::TextRight(kFontSmall, gfx::kWidth - 24, 146, T("Release to send", "松开发送"), gfx::kGray400);
}

// An agent's mark in place of an avatar: the Lucide bot on a quiet disc.
void AgentMark(int x, int y, int size, gfx::Color disc = look::kSecondary) {
    gfx::Disc(x + size / 2, y + size / 2, size / 2, disc);
    const int icon = size * 2 / 3;
    gfx::MaskScaled(x + (size - icon) / 2, y + (size - icon) / 2, icon, icon, kIconBot, ANET_ICON_SIZE, ANET_ICON_SIZE,
                    look::kFg);
}

bool IsAgent(const store::Contact& c) { return (c.flags & store::kContactAgent) != 0; }

const char* RiskName(int risk) {
    return risk >= 2 ? T("High risk", "高风险") : risk == 1 ? T("Medium risk", "中风险") : T("Low risk", "低风险");
}

// The state of an agent's request in one short line.
void AskLine(const store::Message& m, char* out, size_t size) {
    ask::Ask a{};
    if (!ask::Unpack(m, &a)) {
        std::snprintf(out, size, "%s", "");
        return;
    }
    const uint32_t now = Now();
    const char* option = a.chosen >= 0 && a.chosen < a.count ? a.options[a.chosen] : "";
    if (m.state == store::State::kSent && now < a.expires + 60 && !option[0]) {
        std::snprintf(out, size, "%s", T("Sending the spoken answer", "正在提交语音回答"));
    } else if (m.state == store::State::kSent && now < a.expires + 60) {
        std::snprintf(out, size, T("Sending: %s", "正在提交：%s"), option);
    } else if (a.outcome == ask::Outcome::kAnswered && a.here && !option[0]) {
        std::snprintf(out, size, "%s", T("Answered here by voice", "已在本卡语音回答"));
    } else if (a.outcome == ask::Outcome::kAnswered && a.here) {
        std::snprintf(out, size, T("Chosen here: %s", "已在本卡选择：%s"), option);
    } else if (a.outcome == ask::Outcome::kAnswered && option[0]) {
        std::snprintf(out, size, T("Chosen on another device: %s", "已在其他设备选择：%s"), option);
    } else if (a.outcome == ask::Outcome::kAnswered) {
        std::snprintf(out, size, "%s", T("Answered on another device", "已在其他设备处理"));
    } else if (a.outcome == ask::Outcome::kWithdrawn) {
        std::snprintf(out, size, "%s", T("Withdrawn by the agent", "智能体已撤回"));
    } else if (a.outcome == ask::Outcome::kExpired || now >= a.expires) {
        std::snprintf(out, size, "%s", T("Expired, treated as denied", "已过期，按拒绝处理"));
    } else {
        const uint32_t left = a.expires - now;
        std::snprintf(out, size, T("Waiting · %lu:%02lu left", "等待处理 · 剩余 %lu:%02lu"), static_cast<unsigned long>(left / 60),
                      static_cast<unsigned long>(left % 60));
    }
}

// A page with a title and a scrolling list of rows.
class ListPage : public ui::Page {
public:
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return env.screen_timeout_ms ? env.screen_timeout_ms() : 60000; }
    int FocusCount() const override { return Rows(); }
    Rect FocusRect(int index) const override { return Row(index); }
    int FocusRadius(int) const override { return 9; }

protected:
    virtual int Rows() const = 0;
    virtual int RowHeight() const { return 26; }
    int Visible() const { return std::max(1, (kBottom - kTop + kGap) / (RowHeight() + kGap)); }
    Rect Row(int i) const {
        const int y = kTop + (i - first_) * (RowHeight() + kGap);
        return {12, y, gfx::kWidth - 24, RowHeight()};
    }
    bool Scroll() {
        if (focus < first_) first_ = focus;
        if (focus >= first_ + Visible()) first_ = focus - Visible() + 1;
        first_ = std::max(0, std::min(first_, std::max(0, Rows() - Visible())));
        const bool moved = first_ != drawn_first_;
        drawn_first_ = first_;
        return moved;
    }
    bool InView(int i) const { return i >= first_ && i < first_ + Visible(); }
    void ScrollBar() const {
        if (Rows() <= Visible()) return;
        const int track = kBottom - kTop;
        const int h = std::max(8, track * Visible() / Rows());
        const int y = kTop + (track - h) * first_ / std::max(1, Rows() - Visible());
        gfx::RoundFill(gfx::kWidth - 7, y, 3, h, 1, gfx::kGray700);
    }
    static constexpr int kTop = 40;
    static constexpr int kBottom = 164;
    static constexpr int kGap = 5;
    int first_ = 0;
    int drawn_first_ = -1;
};

// ------------------------------------------------------- quick phrases ----

// The built-in phrases follow the interface language until phrases come from
// the Mac (SetQuick); those are the user's own and are kept as written.
constexpr hero::Word kQuickDefaults[] = {{"Will reply after the meeting", "会后回你"}, {"Received, thanks", "收到，谢谢"},
                                         {"One moment", "稍等"}, {"Agreed", "我同意"}};
char quick[6][40] = {};
bool quick_set = false;
int quick_count = static_cast<int>(sizeof(kQuickDefaults) / sizeof(kQuickDefaults[0]));

const char* Quick(int i) { return quick_set ? quick[i] : hero::Pick(kQuickDefaults[i]); }

// Sent as written, in the language of the moment.
constexpr hero::Word kRequests[] = {{"Free for a call now?", "现在方便通话吗？"}, {"Please take a look.", "能帮我看一下吗？"},
                                    {"What time works today?", "今天什么时候有空？"}, {"Message me on arrival.", "到了告诉我。"}};
constexpr hero::Word kAnswers[] = {{"Yes", "可以"}, {"Later", "稍后"}, {"No", "不行"}};

store::Message Outgoing(const char* peer, store::Kind kind, const char* text) {
    store::Message m{};
    NewId(m.id, sizeof(m.id));
    std::snprintf(m.peer, sizeof(m.peer), "%s", peer);
    m.at = Now();
    m.dir = store::Dir::kOut;
    m.kind = kind;
    m.state = store::State::kQueued;
    std::snprintf(m.text, sizeof(m.text), "%s", text);
    return m;
}

void Send(store::Message m) {
    if (store::Append(m) != ESP_OK) {
        ui::Toast(T("Message not saved", "消息未能保存"), true);
        return;
    }
    if (env.send) env.send(m);
    fx::Play(fx::Cue::kKey);
}

// ------------------------------------------------------- conversation -----

class QuickPage;
class RequestPage;
class AnswerPage;

// A voice message being turned into text before it goes out (card.cc): it
// shows in its conversation until VoiceRecorded.
struct PendingVoice {
    bool on;
    char aid[72];
    uint32_t ms;
    char reply[24];   // the question a spoken answer is for ("" for a voice message)
} pending_voice{};

// A chat: bubbles, newest at the bottom, theirs on the left and mine on the
// right. ▲ ▼ move the highlight the way the key points (the list follows);
// A plays a voice message or answers a request; holding A records a voice
// message (card.cc MemoStart); ◀ the friend's details, ▶ quick replies.
class ConversationPage : public ui::Page {
public:
    const char* Name() const override { return "conversation"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return env.screen_timeout_ms ? env.screen_timeout_ms() : 60000; }
    bool CursorVisible() const override { return false; }

    // The store is read between network cycles: during one, the memory a
    // mount takes is the TLS handshake's (the conversation fills in after).
    void Open(const char* aid) {
        const bool same = std::strcmp(aid_, aid) == 0;
        std::snprintf(aid_, sizeof(aid_), "%s", aid);
        if (!same) {
            count_ = 0;
            loaded_ = false;
        }
        fresh_ = -1;
        if (anode::Busy()) {
            reload_pending_ = true;
            return;
        }
        Reload();
        selected_ = count_ - 1;
        Layout();
        scroll_.Snap(static_cast<float>(ScrollFor(selected_, BottomScroll())));
        SnapHighlight();
    }
    const char* Peer() const { return aid_; }

    void Enter() override {
        playing_ = -1;
        if (anode::Busy()) {
            reload_pending_ = true;
            return;
        }
        Reload();
        store::MarkRead(aid_);
        selected_ = std::clamp(selected_, -1, count_ - 1);
        if (selected_ < 0) selected_ = count_ - 1;
        Layout();
        scroll_.Snap(static_cast<float>(ScrollFor(selected_, static_cast<int>(scroll_.target))));
        SnapHighlight();
        playing_ = -1;
    }
    void Removed() override {
        heap_caps_free(messages_);
        messages_ = nullptr;
        count_ = 0;
        avatar::Release();
    }

    bool Update(float dt) override {
        clock_ += dt;
        bool changed = false;
        const int64_t now = esp_timer_get_time();
        // Things that move on their own: the recording view, a transcript on
        // its way, a voice message playing. Redrawn ten times a second.
        const bool rec = Recording();
        const bool ticking = rec || pending_voice.on || playing_ >= 0;
        if (ticking || rec != drawn_rec_ || pending_voice.on != drawn_pending_) {
            if (rec != drawn_rec_ || pending_voice.on != drawn_pending_ || now - ticked_at_ > 100000) {
                ticked_at_ = now;
                changed = true;
            }
            if (pending_voice.on != drawn_pending_) {
                drawn_pending_ = pending_voice.on;
                Layout();
                Retarget();
                if (pending_voice.on) scroll_.target = static_cast<float>(BottomScroll());   // show it
            }
            drawn_rec_ = rec;
        }
        if (playing_ >= 0 && !voice::Get().replying && now - play_started_ > 600000) playing_ = -1;
        if (store::TakeChanged()) reload_pending_ = true;
        if (reload_pending_ && !anode::Busy()) {
            reload_pending_ = false;
            const bool first = !loaded_;
            const bool at_newest = selected_ >= count_ - 1;
            const int before = count_;
            Reload();
            store::MarkRead(aid_);
            if (first) {
                selected_ = count_ - 1;
            } else if (count_ > before) {
                fresh_ = count_ - 1;   // the new one rises into place
                fresh_t_ = 0.0f;
                if (at_newest) selected_ = count_ - 1;
            }
            selected_ = std::clamp(selected_, 0, std::max(0, count_ - 1));
            Layout();
            if (first) {
                scroll_.Snap(static_cast<float>(BottomScroll()));
                SnapHighlight();
            } else {
                scroll_.target = static_cast<float>(ScrollFor(selected_, static_cast<int>(scroll_.target)));
                Retarget();
            }
            changed = true;
        }
        if (open_asks_ && Now() != ask_second_) {
            // An open request counts down in its bubble.
            ask_second_ = Now();
            open_asks_ = AnyOpenAsk();
            changed = true;
        }
        if (fresh_ >= 0) {
            fresh_t_ += dt;
            if (fresh_t_ >= look::kFast) fresh_ = -1;
            changed = true;
        }
        changed |= scroll_.Step(dt, ui::kSmooth.response, ui::kSmooth.damping);
        changed |= hl_y_.Step(dt, ui::kSnappy.response, ui::kSnappy.damping);
        changed |= hl_h_.Step(dt, ui::kSnappy.response, ui::kSnappy.damping);
        return changed;
    }

    void Draw() override {
        DrawHeader();
        if (!loaded_) return;   // read after the network cycle
        if (Recording()) {
            DrawRecording();
            return;
        }
        if (count_ == 0 && !pending_voice.on) {
            DrawEmpty();
            return;
        }
        gfx::ClipLocal({0, kTop, gfx::kWidth, kBottom - kTop});
        const int base = Base();
        // The highlight glides between bubbles.
        if (selected_ >= 0 && selected_ < count_) {
            const int y = base + static_cast<int>(hl_y_.value) - static_cast<int>(scroll_.value);
            const Box& b = box_[selected_];
            if (!b.notice) {
                gfx::RoundOutline(b.x - 2, y - 2, b.w + 4, static_cast<int>(hl_h_.value) + 4, kRadius + 2, look::kMuted);
            }
        }
        for (int i = 0; i < count_; ++i) {
            const int y = base + box_[i].y - static_cast<int>(scroll_.value);
            if (y > kBottom || y + box_[i].h + kMetaH < kTop) continue;
            DrawMessage(i, y);
        }
        if (pending_voice.on && std::strcmp(pending_voice.aid, aid_) == 0) {
            DrawPending(base + pending_y_ - static_cast<int>(scroll_.value));
        }
        gfx::UnclipLocal();
        DrawHint();
    }

    int FocusCount() const override { return count_ ? 1 : 0; }
    Rect FocusRect(int) const override { return {0, kTop, gfx::kWidth, kBottom - kTop}; }
    void Activate(int index) override;
    bool HandleKey(const hw::KeyEvent& event) override;

    // Moves the highlight; false at either end.
    bool Select(int delta) {
        if (count_ == 0) return false;
        const int next = std::clamp(selected_ + delta, 0, std::max(0, count_ - 1));
        if (next == selected_) return false;
        selected_ = next;
        scroll_.target = static_cast<float>(ScrollFor(selected_, static_cast<int>(scroll_.target)));
        Retarget();
        fx::Play(fx::Cue::kAccent, 0x303030);
        return true;
    }
    const store::Message* Current() const { return count_ && selected_ >= 0 ? &messages_[selected_] : nullptr; }
    void Playing() {
        playing_ = selected_;
        play_started_ = esp_timer_get_time();
    }

private:
    static constexpr int kMax = 12;
    static constexpr int kTop = 30;          // under the name
    static constexpr int kBottom = 148;      // above the hint line
    static constexpr int kPadX = 10, kPadY = 6;
    static constexpr int kMaxTextW = 206;    // a bubble's text column
    static constexpr int kRadius = 10;
    static constexpr int kGap = 7;
    static constexpr int kMetaH = 15;        // "Delivered" under my newest message
    static constexpr int kVoiceRowH = 24;
    static constexpr int kBars = 14;
    static constexpr int kMaxLines = 6;

    struct Box {
        int x, y, w, h;   // y in content coordinates
        int lines;        // text lines
        bool notice;      // a line of its own, centred, no bubble
        bool meta;        // a delivery state under it
        bool status;      // an agent's request: its state in a line under the text
    };

    static const anet_font_t& Font() { return readfont::Get(); }
    static int LineH() { return Font().height - 3; }

    const store::Message& M(int i) const { return messages_[i]; }
    static bool Out(const store::Message& m) { return m.dir == store::Dir::kOut; }

    static void BodyText(const store::Message& m, char* out, size_t size) {
        if (m.kind == store::Kind::kTaskRequest) {
            std::snprintf(out, size, T("Request: %s", "请求：%s"), m.text);
        } else if (m.kind == store::Kind::kTaskAnswer) {
            std::snprintf(out, size, T("Answer: %s", "回答：%s"), m.text);
        } else if (m.kind == store::Kind::kAsk) {
            const char* end = std::strchr(m.text, ask::kSep);   // the summary; the options follow
            std::snprintf(out, size, "%.*s", end ? static_cast<int>(end - m.text) : static_cast<int>(std::strlen(m.text)), m.text);
        } else {
            std::snprintf(out, size, "%s", m.text);
        }
    }

    bool AnyOpenAsk() const {
        const uint32_t now = Now();
        for (int i = 0; i < count_; ++i) {
            ask::Ask a{};
            if (M(i).kind == store::Kind::kAsk && ask::Unpack(M(i), &a) && ask::Open(M(i), a, now)) return true;
        }
        return false;
    }

    // Sizes and places every bubble, oldest at the top.
    void Layout() {
        int y = 0;
        int newest_out = -1;
        for (int i = 0; i < count_; ++i) if (Out(M(i))) newest_out = i;
        for (int i = 0; i < count_; ++i) {
            const store::Message& m = M(i);
            Box& b = box_[i];
            b = Box{};
            // A notice from another card is a line of its own; an agent's
            // notices are its messages.
            b.notice = m.kind == store::Kind::kNotice && !agent_;
            b.status = m.kind == store::Kind::kAsk;
            if (b.notice) {
                b.w = std::min(gfx::kWidth - 24, gfx::TextWidth(kFontSmall, m.text));
                b.h = kFontSmall.height + 4;
                b.x = (gfx::kWidth - b.w) / 2;
            } else {
                char text[sizeof(store::Message::text) + 16];
                BodyText(m, text, sizeof(text));
                gfx::Span spans[kMaxLines];
                b.lines = text[0] ? gfx::Wrap(Font(), kMaxTextW, text, spans, kMaxLines) : 0;
                int tw = 0;
                for (int k = 0; k < b.lines; ++k) {
                    char line[sizeof(text)];
                    const int n = std::min<int>(spans[k].end - spans[k].begin, sizeof(line) - 1);
                    std::memcpy(line, text + spans[k].begin, n);
                    line[n] = '\0';
                    tw = std::max(tw, gfx::TextWidth(Font(), line));
                }
                const bool voice_msg = m.kind == store::Kind::kVoice;
                int inner_w = voice_msg ? VoiceRowW() : 0;
                int inner_h = voice_msg ? kVoiceRowH : 0;
                if (b.lines) {
                    inner_w = std::max(inner_w, tw);
                    inner_h += (voice_msg ? 4 : 0) + b.lines * LineH();
                }
                if (b.status) {
                    inner_w = kMaxTextW;   // the countdown changes width: the bubble does not
                    inner_h += 4 + kFontSmall.height;
                }
                b.w = inner_w + 2 * kPadX;
                b.h = std::max(inner_h, LineH()) + 2 * kPadY;
                b.x = Out(m) ? gfx::kWidth - 12 - b.w : 12;
            }
            b.y = y;
            b.meta = i == newest_out && i == count_ - 1;
            y += b.h + (b.meta ? kMetaH : 0) + kGap;
        }
        open_asks_ = AnyOpenAsk();
        pending_y_ = y;
        if (pending_voice.on && std::strcmp(pending_voice.aid, aid_) == 0) y += kVoiceRowH + 2 * kPadY + LineH() + 4 + kGap;
        content_h_ = y - kGap;
    }

    static int VoiceRowW() { return 16 + 8 + kBars * 5 + 8 + 30; }

    // Content shorter than the view sits at the bottom, by the hint.
    int Base() const { return content_h_ < kBottom - kTop ? kBottom - content_h_ : kTop; }
    int BottomScroll() const { return std::max(0, content_h_ - (kBottom - kTop)); }
    // The scroll that shows bubble i whole, moving as little as possible from `from`.
    int ScrollFor(int i, int from) const {
        if (i < 0 || i >= count_) return BottomScroll();
        const int view = kBottom - kTop;
        int s = std::clamp(from, 0, BottomScroll());
        const int top = box_[i].y, bottom = box_[i].y + box_[i].h + (box_[i].meta ? kMetaH : 0);
        if (i == count_ - 1) return BottomScroll();
        if (top < s) s = top;
        if (bottom > s + view) s = bottom - view;
        return std::clamp(s, 0, BottomScroll());
    }
    // The highlight glides to the selected bubble (after a move or a layout change).
    void Retarget() {
        if (selected_ < 0 || selected_ >= count_) return;
        hl_y_.target = static_cast<float>(box_[selected_].y);
        hl_h_.target = static_cast<float>(box_[selected_].h);
    }
    void SnapHighlight() {
        if (selected_ < 0 || selected_ >= count_) return;
        hl_y_.Snap(static_cast<float>(box_[selected_].y));
        hl_h_.Snap(static_cast<float>(box_[selected_].h));
    }

    // From Reload(): a lookup mounts the store (8 KB), which must stay
    // unmounted while a voice message's transcript connection opens.
    void DrawHeader() const {
        if (agent_) AgentMark(look::kInset, 4, 22);
        else avatar::Draw(avatar_, look::kInset, 4, 22, gfx::kBlack, static_cast<uint32_t>(clock_ * 1000));
        gfx::TextFit(kFontUi, look::kInset + 30, 6, name_[0] ? name_ : T("Friend", "好友"), gfx::kWidth - 80, look::kFg);
    }

    // The bars of a voice message: a fixed pattern from its id, lit up to
    // `played` (0..1).
    static void Bars(const store::Message& m, int x, int cy, float played, gfx::Color on, gfx::Color off) {
        uint32_t h = 2166136261u;
        for (const char* p = m.id; *p; ++p) h = (h ^ static_cast<uint8_t>(*p)) * 16777619u;
        for (int k = 0; k < kBars; ++k) {
            h = h * 1103515245u + 12345u;
            const int bh = 4 + static_cast<int>((h >> 16) % 13);
            const bool lit = (k + 0.5f) / kBars <= played;
            gfx::RoundFill(x + k * 5, cy - bh / 2, 3, bh, 1, lit ? on : off);
        }
    }

    void VoiceRow(const store::Message& m, int x, int y, float played, bool live) const {
        const int cy = y + kVoiceRowH / 2;
        gfx::MaskScaled(x, cy - 8, 16, 16, kIconPlay, ANET_ICON_SIZE, ANET_ICON_SIZE, live ? look::kFg : look::kMuted);
        Bars(m, x + 24, cy, played, look::kFg, live ? look::kFaint : look::kMuted);
        char d[12];
        std::snprintf(d, sizeof(d), "%u:%02u", m.voice_ms / 60000, (m.voice_ms / 1000) % 60);
        gfx::Text(kFontSmall, x + 24 + kBars * 5 + 8, cy - kFontSmall.height / 2, d, look::kMuted);
    }

    void DrawMessage(int i, int y) const {
        const store::Message& m = M(i);
        const Box& b = box_[i];
        float e = 1.0f;
        if (i == fresh_) {
            e = look::EaseOut(std::min(1.0f, fresh_t_ / look::kFast));
            y += static_cast<int>((1.0f - e) * look::kTravel);
        }
        if (b.notice) {
            gfx::TextCentered(kFontSmall, gfx::kWidth / 2, y + 2, m.text, Fade(look::kFaint, e));
            return;
        }
        const bool out = Out(m);
        gfx::RoundFill(b.x, y, b.w, b.h, kRadius, Fade(out ? look::kSecondary : look::kCard, e));
        if (!out) gfx::RoundOutline(b.x, y, b.w, b.h, kRadius, Fade(look::kBorder, e));
        int ty = y + kPadY;
        if (m.kind == store::Kind::kVoice) {
            float played = 0.0f;
            if (i == playing_ && m.voice_ms) {
                played = std::min(1.0f, (esp_timer_get_time() - play_started_) / 1000.0f / m.voice_ms);
            }
            VoiceRow(m, b.x + kPadX, ty, played, i == playing_);
            ty += kVoiceRowH + 4;
        }
        if (b.lines) {
            char text[sizeof(store::Message::text) + 16];
            BodyText(m, text, sizeof(text));
            const gfx::Color ink = m.kind == store::Kind::kVoice ? look::kMuted : look::kFg;
            gfx::TextWrap(Font(), b.x + kPadX, ty - 1, kMaxTextW, text, Fade(ink, e), kMaxLines, LineH());
            ty += b.lines * LineH();
        }
        if (b.status) {
            char line[96];
            AskLine(m, line, sizeof(line));
            ask::Ask a{};
            const bool open = ask::Unpack(m, &a) && ask::Open(m, a, Now());
            gfx::TextFit(Font(), b.x + kPadX, ty + 3, line, kMaxTextW, Fade(open ? look::kFg : look::kMuted, e));
        }
        if (b.meta) {
            const char* state = m.state == store::State::kQueued    ? T("Sending", "发送中")
                                : m.state == store::State::kSent      ? T("Sent", "已发送")
                                : m.state == store::State::kDelivered ? T("Delivered", "已送达")
                                : m.state == store::State::kRead      ? T("Read", "已读")
                                : m.state == store::State::kFailed    ? T("Not delivered", "未送达")
                                                                      : "";
            gfx::TextRight(kFontSmall, b.x + b.w - 2, y + b.h + 1, state, look::kFaint);
        }
    }

    void DrawPending(int y) const {
        const int h = kVoiceRowH + 2 * kPadY + LineH() + 4;
        const int w = VoiceRowW() + 2 * kPadX;
        const int x = gfx::kWidth - 12 - w;
        gfx::RoundFill(x, y, w, h, kRadius, look::kSecondary);
        store::Message m{};
        std::snprintf(m.id, sizeof(m.id), "pending");
        m.voice_ms = static_cast<uint16_t>(std::min<uint32_t>(pending_voice.ms, 65535));
        VoiceRow(m, x + kPadX, y + kPadY, 0.0f, false);
        char line[32];
        const int dots = static_cast<int>(clock_ * 3) % 4;
        std::snprintf(line, sizeof(line), "%s%.*s", T("To text", "转文字"), dots, "...");
        gfx::Text(Font(), x + kPadX, y + kPadY + kVoiceRowH + 3, line, look::kFaint);
    }

    void DrawEmpty() const {
        const int cx = gfx::kWidth / 2;
        // A microphone in a soft breathing ring: the one thing to do here.
        const float breathe = 0.5f + 0.5f * std::sin(clock_ * 2.4f);
        gfx::Ring(cx, 78, 26 + static_cast<int>(3 * breathe), Fade(look::kMuted, 0.4f + 0.4f * breathe));
        gfx::Disc(cx, 78, 20, look::kSecondary);
        gfx::Mask(cx - 11, 67, ANET_ICON_SIZE, ANET_ICON_SIZE, kIconMicrophone, look::kFg);
        gfx::TextCentered(kFontUi, cx, 114, T("Hold A to talk", "按住 A 说话"), look::kFg);
        gfx::TextCentered(kFontSmall, cx, 136, T("Release to send", "松开即发送"), look::kFaint);
    }

    void DrawRecording() const {
        const voice::Status v = voice::Get();
        const int cx = gfx::kWidth / 2, cy = 80;
        // The voice moves the rings: louder, wider and brighter.
        const float level = std::clamp((v.level_db + 60.0f) / 45.0f, 0.0f, 1.0f);
        for (int k = 0; k < 3; ++k) {
            const float f = std::fmod(clock_ * 0.9f + k / 3.0f, 1.0f);
            const int r = 24 + static_cast<int>(f * (30 + 18 * level));
            gfx::Ring(cx, cy, r, Fade(look::kFg, (1.0f - f) * (0.25f + 0.6f * level)));
        }
        gfx::Disc(cx, cy, 21, look::kFg);
        gfx::Mask(cx - 11, cy - 11, ANET_ICON_SIZE, ANET_ICON_SIZE, kIconMicrophone, gfx::kBlack);
        char t[12];
        std::snprintf(t, sizeof(t), "%lu:%02lu", static_cast<unsigned long>(v.elapsed_ms / 60000),
                      static_cast<unsigned long>((v.elapsed_ms / 1000) % 60));
        gfx::TextCentered(kFontUi, cx, 120, t, look::kFg);
        gfx::TextCentered(kFontSmall, cx, 150, T("Release to send · B Cancel", "松开发送 · B 取消"), look::kFaint);
    }

    void DrawHint() const {
        const store::Message* m = Current();
        const char* hint = T("Hold A to talk", "按住 A 说话");
        if (m && m->kind == store::Kind::kVoice) hint = T("A Play · Hold A to talk", "A 播放 · 按住 A 说话");
        else if (m && m->kind == store::Kind::kTaskRequest && !Out(*m)) hint = T("A Answer · Hold A to talk", "A 回答 · 按住 A 说话");
        else if (m && m->kind == store::Kind::kAsk) hint = T("A Open · Hold A to talk", "A 查看 · 按住 A 说话");
        gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 153, hint, look::kFaint);
    }

    static gfx::Color Fade(gfx::Color to, float a) {
        a = std::clamp(a, 0.0f, 1.0f);
        const int r = ((to >> 11) & 31) * a, g = ((to >> 5) & 63) * a, bl = (to & 31) * a;
        return static_cast<gfx::Color>((r << 11) | (g << 5) | bl);
    }

    void Reload() {
        if (!messages_) messages_ = static_cast<store::Message*>(heap_caps_calloc(kMax, sizeof(store::Message), MALLOC_CAP_8BIT));
        count_ = messages_ ? store::Recent(aid_, messages_, kMax) : 0;
        loaded_ = messages_ != nullptr;
        // Answers to an agent's requests show as the requests' outcome.
        int kept = 0;
        for (int i = 0; i < count_; ++i) {
            const store::Message& m = messages_[i];
            if (m.kind == store::Kind::kTaskAnswer && m.dir == store::Dir::kOut && m.reserved) continue;
            if (kept != i) messages_[kept] = m;
            ++kept;
        }
        count_ = kept;
        name_[0] = '\0';
        avatar_ = avatar::Default();
        agent_ = false;
        const int c = store::FindContact(aid_);
        store::Contact contact{};
        if (c >= 0 && store::ContactAt(c, &contact)) {
            std::snprintf(name_, sizeof(name_), "%s", contact.name);
            agent_ = IsAgent(contact);
            if (contact.flags & store::kContactAvatar) std::memcpy(avatar_.v, contact.avatar, sizeof(avatar_.v));
        }
    }

    char aid_[72] = "";
    char name_[32] = "";
    avatar::Code avatar_{};
    store::Message* messages_ = nullptr;   // allocated on first use
    Box box_[kMax] = {};
    int count_ = 0;
    int selected_ = -1;
    int content_h_ = 0;
    int pending_y_ = 0;
    int fresh_ = -1;
    float fresh_t_ = 0.0f;
    int playing_ = -1;
    int64_t play_started_ = 0;
    bool drawn_rec_ = false;
    bool drawn_pending_ = false;
    int64_t ticked_at_ = 0;
    float clock_ = 0.0f;
    bool agent_ = false;        // the peer is an ANet Inbox (an agent's node)
    bool loaded_ = false;       // messages_ holds this conversation
    bool reload_pending_ = false;
    bool open_asks_ = false;    // a request in view counts down
    uint32_t ask_second_ = 0;
    ui::Spring scroll_;   // pixels of content above the view
    ui::Spring hl_y_, hl_h_;   // the highlight, in content coordinates
};

ConversationPage conversation_page;

class QuickPage : public ListPage {
public:
    const char* Name() const override { return "quick"; }
    void Open(const char* aid) { std::snprintf(aid_, sizeof(aid_), "%s", aid); focus = 0; first_ = 0; }
    bool Update(float) override { return Scroll(); }
    void Draw() override {
        Title(T("Quick replies", "快捷回复"));
        for (int i = first_; i < std::min(Rows(), first_ + Visible()); ++i) {
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            const char* text = i < quick_count ? Quick(i) : T("Make a request…", "提出请求…");
            gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, text,
                      i < quick_count ? gfx::kWhite : gfx::kGray400);
        }
        ScrollBar();
    }
    void Activate(int index) override;

protected:
    int Rows() const override { return quick_count + 1; }

private:
    char aid_[72] = "";
};

QuickPage quick_page;

class RequestPage : public ListPage {
public:
    const char* Name() const override { return "request"; }
    void Open(const char* aid) { std::snprintf(aid_, sizeof(aid_), "%s", aid); focus = 0; first_ = 0; }
    bool Update(float) override { return Scroll(); }
    void Draw() override {
        Title(T("Make a request", "提出请求"), T("Answers go to the chat", "对方回答后结果进入对话"));
        for (int i = first_; i < std::min(Rows(), first_ + Visible()); ++i) {
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, hero::Pick(kRequests[i]), gfx::kWhite);
        }
    }
    void Activate(int index) override {
        Send(Outgoing(aid_, store::Kind::kTaskRequest, hero::Pick(kRequests[index])));
        ui::Pop();
        ui::Pop();
        ui::Toast(T("Request sent", "请求已发出"));
    }

protected:
    int Rows() const override { return static_cast<int>(sizeof(kRequests) / sizeof(kRequests[0])); }

private:
    char aid_[72] = "";
};

RequestPage request_page;

class AnswerPage : public ListPage {
public:
    const char* Name() const override { return "answer"; }
    void Open(const char* aid, const store::Message& request) {
        std::snprintf(aid_, sizeof(aid_), "%s", aid);
        std::snprintf(question_, sizeof(question_), "%s", request.text);
        std::snprintf(request_, sizeof(request_), "%s", request.id);
        focus = 0;
        first_ = 0;
    }
    bool Update(float) override { return Scroll(); }
    void Draw() override {
        Title(T("Answer request", "回答请求"));
        gfx::TextFit(kFontSmall, 24, 30, question_, gfx::kWidth - 48, gfx::kGray400);
        for (int i = first_; i < std::min(Rows(), first_ + Visible()); ++i) {
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, hero::Pick(kAnswers[i]), gfx::kWhite);
        }
    }
    void Activate(int index) override {
        char text[sizeof(store::Message::text)];
        std::snprintf(text, sizeof(text), T("%s (%s)", "%s（%s）"), hero::Pick(kAnswers[index]), question_);
        store::Message m = Outgoing(aid_, store::Kind::kTaskAnswer, text);
        std::snprintf(m.ref, sizeof(m.ref), "%s", request_);
        Send(m);
        store::SetState(aid_, request_, store::State::kOpened);
        ui::Pop();
        ui::Toast(T("Answered", "已回答"));
    }

protected:
    int Rows() const override { return static_cast<int>(sizeof(kAnswers) / sizeof(kAnswers[0])); }
    int RowHeight() const override { return 24; }

private:
    char aid_[72] = "";
    char question_[96] = "";
    char request_[24] = "";
};

AnswerPage answer_page;

// ------------------------------------------------------------ approvals ----
// A request for a decision from an agent, through an ANet Inbox: what the
// agent wants to do, the risk, the time left, and two or three options. The
// option that denies is focused first. A card approves at most medium risk;
// at high risk it offers only the denial.
class ApprovalPage : public ui::Page {
public:
    const char* Name() const override { return "approval"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    // An open request keeps the screen on for at least a minute.
    uint32_t IdleTimeoutMs() const override {
        const uint32_t base = env.screen_timeout_ms ? env.screen_timeout_ms() : 60000;
        return Decidable() ? std::max<uint32_t>(base, 60000) : base;
    }
    bool CursorVisible() const override { return false; }
    int FocusCount() const override { return Decidable() ? ask_.count : 0; }
    Rect FocusRect(int index) const override { return Option(index); }
    int FocusRadius(int) const override { return look::kRadiusSm + 2; }

    // `known`: the request as it arrived or as a conversation holds it, so
    // that nothing is read from the store during a network cycle.
    bool Open(const char* aid, const char* id, const store::Message* known = nullptr) {
        std::snprintf(aid_, sizeof(aid_), "%s", aid);
        std::snprintf(id_, sizeof(id_), "%s", id);
        ask::Ask a{};
        if (known && std::strcmp(known->id, id) == 0 && ask::Unpack(*known, &a)) {
            message_ = *known;
            ask_ = a;
        } else if (!Reload()) {
            return false;
        }
        focus = ask_.deny;
        name_[0] = '\0';
        name_pending_ = true;
        reload_pending_ = false;
        std::printf("HC social ask open id=%s risk=%d options=%d\n", id_, ask_.risk, ask_.count);
        return true;
    }
    bool Showing(const char* id) const { return std::strcmp(id_, id) == 0; }
    const char* Aid() const { return aid_; }
    const char* Id() const { return id_; }
    // A question that holding A answers by voice: open, and within what
    // this card may answer (a spoken answer is not the denial).
    bool Spoken() const { return ask_.spoken && ask_.risk <= 1 && Decidable(); }
    bool Transcribing() const { return pending_voice.on && std::strcmp(pending_voice.reply, id_) == 0; }

    bool Update(float) override {
        bool changed = false;
        if (store::TakeChanged()) reload_pending_ = true;
        if ((reload_pending_ || name_pending_) && !anode::Busy()) {
            if (reload_pending_) Reload();
            if (name_pending_) {
                store::Contact c{};
                const int i = store::FindContact(aid_);
                if (i >= 0 && store::ContactAt(i, &c)) std::snprintf(name_, sizeof(name_), "%s", c.name);
            }
            reload_pending_ = name_pending_ = false;
            changed = true;
        }
        if (Now() != second_) {
            second_ = Now();
            changed = true;
        }
        const bool rec = Recording(), transcribing = Transcribing();
        if (rec != drawn_rec_ || transcribing != drawn_transcribing_) {
            drawn_rec_ = rec;
            drawn_transcribing_ = transcribing;
            changed = true;
        }
        if (focus >= ask_.count) focus = ask_.deny;
        return changed;
    }

    void Draw() override {
        // Who asks, and the time left.
        AgentMark(look::kInset, 4, 22);
        gfx::TextFit(kFontUi, look::kInset + 30, 6, name_[0] ? name_ : T("Agent", "智能体"), 200, look::kFg);
        const uint32_t now = Now();
        if (Decidable()) {
            const uint32_t left = ask_.expires - now;
            char t[16];
            std::snprintf(t, sizeof(t), "%lu:%02lu", static_cast<unsigned long>(left / 60), static_cast<unsigned long>(left % 60));
            gfx::TextRight(kFontUi, gfx::kWidth - look::kInset, 6, t, look::kMuted);
        }
        // What it wants to do.
        const int label = gfx::Text(kFontSmall, look::kInset, 36,
                                    ask_.spoken ? T("Question", "待回答问题") : T("Approval request", "待确认请求"), look::kMuted);
        look::Pill(look::kInset + label + 8, 33, RiskName(ask_.risk), look::Badge::kOutline);
        const bool deny_only = ask_.risk >= 2;
        if (!Decidable()) {
            Summary(120);
            char line[96];
            AskLine(message_, line, sizeof(line));
            const int w = std::min(gfx::TextWidth(Font(), line), gfx::kWidth - 2 * look::kInset);
            gfx::TextFit(Font(), (gfx::kWidth - w) / 2, 124, line, w, look::kFg);
            gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 153, T("B Back", "B 返回"), look::kFaint);
            return;
        }
        // The buttons start at 118; a high-risk request keeps 100..114 for its note.
        Summary(deny_only ? 98 : 114);
        if (deny_only) {
            gfx::Text(kFontSmall, look::kInset, 100, T("High risk: approve on a phone or computer", "高风险：如需批准，请在手机或电脑上操作"),
                      look::kMuted);
        }
        if (Spoken() && Recording()) {
            RecordingBar();   // over the options while the answer is spoken
            return;
        }
        for (int i = 0; i < ask_.count; ++i) OptionButton(Option(i), ask_.options[i], focus == i, ask::MayChoose(ask_, i));
        const char* hint = T("A Confirm · B Later", "A 确认 · B 稍后");
        if (Spoken()) {
            hint = Transcribing()    ? T("Converting speech to text…", "正在转为文字…")
                   : ask_.count == 1 ? T("A Skip · Hold A to answer by voice", "A 跳过 · 按住 A 语音回答")
                                     : T("A Choose · Hold A to answer by voice", "A 选择 · 按住 A 语音回答");
        }
        gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 153, hint, look::kFaint);
    }

    void Activate(int index) override {
        if (!Decidable() || index < 0 || index >= ask_.count) return;
        if (!ask::MayChoose(ask_, index)) {
            fx::Play(fx::Cue::kError);
            ui::Toast(T("Approve on a phone or computer", "请在手机或电脑上批准"), true);
            return;
        }
        store::Message m = Outgoing(aid_, store::Kind::kTaskAnswer, ask_.options[index]);
        std::snprintf(m.ref, sizeof(m.ref), "%s", id_);
        m.reserved = static_cast<uint16_t>(index + 1);   // sent as answer.choice
        Send(m);
        anode::AnswerQueued();
        store::SetOutcome(aid_, id_, store::State::kSent, ask::Settle(message_.reserved, index, true, ask::Outcome::kOpen));
        std::printf("HC social ask answer id=%s choice=%d\n", id_, index);
        ui::Pop();
        ui::Toast(T("Answer sent", "已提交"));
    }

private:
    static const anet_font_t& Font() { return readfont::Get(); }
    static int LineH() { return Font().height - 3; }

    bool Decidable() const { return ask::Open(message_, ask_, Now()); }
    // The summary from y 58 to `bottom`: in the reading font when it fits,
    // else in the UI font, ending with an ellipsis when even that runs out.
    void Summary(int bottom) const {
        constexpr int kTop = 58;
        const int w = gfx::kWidth - 2 * look::kInset;
        const int h = bottom - kTop;
        const int fit = std::max(1, (h - Font().height) / LineH() + 1);
        gfx::Span spans[4];
        if (gfx::Wrap(Font(), w, ask_.summary, spans, fit + 1) <= fit) {
            gfx::TextWrap(Font(), look::kInset, kTop, w, ask_.summary, look::kFg, fit, LineH());
            return;
        }
        const int lh = kFontUi.height;
        gfx::TextWrap(kFontUi, look::kInset, kTop, w, ask_.summary, look::kFg, std::max(1, (h - lh) / lh + 1), lh);
    }
    bool Reload() {
        store::Message m{};
        ask::Ask a{};
        if (!store::Get(aid_, id_, &m) || !ask::Unpack(m, &a)) return false;
        message_ = m;
        ask_ = a;
        return true;
    }
    Rect Option(int i) const {
        constexpr int kGap = 8;
        const int n = std::max(1, ask_.count);
        const int w = (gfx::kWidth - 2 * look::kInset - (n - 1) * kGap) / n;
        return {look::kInset + i * (w + kGap), 118, w, 28};
    }
    // A shadcn button; an option this card may not choose is drawn faint.
    static void OptionButton(const Rect& r, const char* text, bool on, bool enabled) {
        const int radius = look::kRadiusSm + 2;
        if (on && enabled) {
            gfx::RoundFill(r.x, r.y, r.w, r.h, radius, look::kFg);
        } else {
            gfx::RoundFill(r.x, r.y, r.w, r.h, radius, look::kBg);
            gfx::RoundOutline(r.x, r.y, r.w, r.h, radius, on ? look::kMuted : look::kBorder);
        }
        const gfx::Color ink = !enabled ? look::kFaint : on ? look::kBg : look::kFg;
        const int w = std::min(gfx::TextWidth(Font(), text), r.w - 12);
        gfx::TextFit(Font(), r.x + (r.w - w) / 2, r.y + (r.h - Font().height) / 2 + 1, text, w, ink);
    }

    char aid_[72] = "";
    char id_[24] = "";
    char name_[32] = "";
    store::Message message_{};
    ask::Ask ask_{};
    uint32_t second_ = 0;
    bool reload_pending_ = false;
    bool name_pending_ = false;
    bool drawn_rec_ = false;
    bool drawn_transcribing_ = false;
};

ApprovalPage approval_page;

// The latest request as it arrived (network task), for the approval page.
SemaphoreHandle_t arrived_lock = nullptr;
store::Message arrived{};

// Shows a request; the approval page is in the stack at most once (pages
// opened above it are closed).
void ShowApproval(const char* aid, const char* id, const store::Message* known = nullptr) {
    if (ui::Contains(&approval_page)) {
        while (ui::TopPage() != &approval_page && ui::Depth() > 1) ui::Pop(false);
        if (!approval_page.Open(aid, id, known)) ui::Pop(false);
        return;
    }
    if (approval_page.Open(aid, id, known)) ui::Push(&approval_page);
}

void QuickPage::Activate(int index) {
    if (index >= quick_count) {
        request_page.Open(aid_);
        ui::Push(&request_page);
        return;
    }
    Send(Outgoing(aid_, store::Kind::kQuick, Quick(index)));
    ui::Pop();
}

void ConversationPage::Activate(int) {
    const store::Message* current = Current();
    if (!current) return;
    const store::Message& m = *current;
    if (m.kind == store::Kind::kVoice) {
        char path[40];
        store::VoicePath(m.id, path, sizeof(path));
        if (!env.play_clip || !env.play_clip(path)) {
            ui::Toast(T("Cannot play now", "暂时无法播放"), true);
            return;
        }
        Playing();
        return;
    }
    if (m.kind == store::Kind::kTaskRequest && m.dir == store::Dir::kIn) {
        answer_page.Open(Peer(), m);
        ui::Push(&answer_page);
    }
    if (m.kind == store::Kind::kAsk) ShowApproval(Peer(), m.id, &m);
}

void OpenContact(const char* aid);

bool ConversationPage::HandleKey(const hw::KeyEvent& event) {
    if (!event.pressed) return false;
    if (event.key == hw::kKeyRight) {
        quick_page.Open(Peer());
        ui::Push(&quick_page);
        return true;
    }
    if (event.key == hw::kKeyLeft) {
        OpenContact(Peer());
        return true;
    }
    if (event.key == hw::kKeyUp || event.key == hw::kKeyDown) {
        // The highlight goes where the key points: ▲ to the older message above.
        const int delta = event.key == hw::kKeyUp ? -1 : 1;
        if (!Select(delta)) ui::Bump(0, delta < 0 ? 4 : -4);
        return true;
    }
    return false;
}

// ------------------------------------------------------------ messages ----

class MessagesPageImpl : public ListPage {
public:
    const char* Name() const override { return "messages"; }
    bool Update(float) override { return store::TakeChanged() | Scroll(); }
    void Draw() override {
        char right[16];
        const int unread = store::UnreadTotal();
        std::snprintf(right, sizeof(right), unread ? T("Unread %d", "未读 %d") : "", unread);
        Title(T("Messages", "消息"), right);
        if (Rows() == 0) {
            gfx::TextCentered(kFontTitle, gfx::kWidth / 2, 58, hero::NoFriends(), look::kMuted);
            Button(EmptyAction(), kIconAdd, hero::AddFriend(), true);
            return;
        }
        for (int i = first_; i < std::min(Rows(), first_ + Visible()); ++i) {
            store::Contact c{};
            if (!store::ContactAt(i, &c)) continue;
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 10);
            gfx::Text(kFontSmall, r.x + 12, r.y + 4, c.name[0] ? c.name : c.card, gfx::kWhite);
            char when[12];
            When(c.last_at, when, sizeof(when));
            gfx::TextRight(kFontSmall, r.Right() - 12, r.y + 4, when, gfx::kGray500);
            gfx::TextFit(kFontSmall, r.x + 12, r.y + 19, c.last[0] ? c.last : hero::NoMessages(), r.w - 50,
                         c.unread ? gfx::kGray300 : gfx::kGray400);
            if (c.unread) gfx::Disc(r.Right() - 16, r.y + 26, 4, gfx::kGreen500);
        }
        ScrollBar();
    }
    void Activate(int index) override {
        if (Rows() == 0) {
            ui::Push(AddFriend());
            return;
        }
        store::Contact c{};
        if (!store::ContactAt(index, &c)) return;
        conversation_page.Open(c.aid);
        ui::Push(&conversation_page);
    }
    int FocusCount() const override { return std::max(1, Rows()); }
    Rect FocusRect(int index) const override { return Rows() ? Row(index) : EmptyAction(); }
    bool CursorVisible() const override { return Rows() > 0; }

protected:
    int Rows() const override { return store::ContactCount(); }
    int RowHeight() const override { return 36; }
    static Rect EmptyAction() { return {(gfx::kWidth - 160) / 2, 96, 160, 36}; }
};

MessagesPageImpl messages_page;

// ------------------------------------------------------------ contacts ----

class AddContactPage : public ui::Page {
public:
    const char* Name() const override { return "add_contact"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return 0; }   // stays on while the cards meet
    bool CanGoBack() const override { return true; }

    void Enter() override {
        state_ = State::kSearching;
        by_sound_ = false;
        cancel_ = false;
        peer_[0] = '\0';
        started_ = esp_timer_get_time();
        xTaskCreate(Run, "add_contact", 6144, this, 4, &task_);
    }
    void Leave() override { cancel_ = true; }

    bool Update(float) override {
        const int64_t now = esp_timer_get_time();
        if ((state_ == State::kSearching || state_ == State::kChecking) && now - drawn_ > 250000) {
            drawn_ = now;
            return true;   // the waiting dots
        }
        return state_ != drawn_state_;
    }

    void Draw() override {
        drawn_state_ = state_;
        Title(T("Tap to add", "碰一碰添加"));
        const int cx = gfx::kWidth / 2;
        switch (state_.load()) {
            case State::kSearching:
                gfx::Mask(cx - 11, 46, 22, 22, kIconTap, gfx::kWhite);
                gfx::TextCentered(kFontUi, cx, 80, T("Tap the two cards together", "两张卡片轻碰一下"), gfx::kWhite);
                gfx::TextCentered(kFontSmall, cx, 104, T("On the other card: Friends → Add → Tap. No Wi-Fi needed.",
                                                         "对方也选择“好友 → 添加 → 碰一碰”，无需 Wi-Fi"),
                                  gfx::kGray500);
                ui::DrawLoadingDots(cx, 132, gfx::kGray400);
                Hint(T("B Cancel", "B 取消"));
                break;
            case State::kChecking:
                gfx::Mask(cx - 11, 46, 22, 22, kIconSpeaker, gfx::kWhite);
                gfx::TextCentered(kFontUi, cx, 80, T("Confirming by sound", "正在以声波确认"), gfx::kWhite);
                gfx::TextCentered(kFontSmall, cx, 104, T("Keep the cards together for a moment", "请保持两张卡片靠近片刻"), gfx::kGray500);
                ui::DrawLoadingDots(cx, 132, gfx::kGray400);
                break;
            case State::kFound: {
                gfx::TextCentered(kFontUi, cx, 50, T("Add as friend?", "添加为好友？"), gfx::kWhite);
                char line[64];
                if (peer_name_[0]) {
                    std::snprintf(line, sizeof(line), T("%s · Card %s", "%s · 卡片 %s"), peer_name_, peer_card_);
                } else {
                    std::snprintf(line, sizeof(line), T("Card %s", "卡片 %s"), peer_card_);
                }
                gfx::TextCentered(kFontUi, cx, 74, line, gfx::kWhite);
                // The code both cards derived from their shared key: the same
                // number on both screens means no third card is in between.
                char code[8];
                std::snprintf(code, sizeof(code), "%04d", code_);
                gfx::TextCentered(kFontBig, cx, 98, code, look::kFg);
                if (by_sound_) {
                    gfx::TextCentered(kFontSmall, cx, 132, T("Confirmed by sound: the cards are together", "已以声波确认两张卡片在一起"),
                                      gfx::kGray500);
                } else {
                    gfx::TextCentered(kFontSmall, cx, 132, T("Check that both cards show this code", "请核对两张卡片显示相同的号码"),
                                      gfx::kGray500);
                }
                Hint(T("A Add", "A 添加"), T("B Cancel", "B 取消"));
                break;
            }
            case State::kFailed:
                gfx::TextCentered(kFontUi, cx, 70, T("No card found", "没有找到另一张卡"), gfx::kWhite);
                gfx::TextCentered(kFontSmall, cx, 94, T("Start on both cards, then tap them together", "请在两张卡片上同时开始，再轻碰一下"),
                                  gfx::kGray500);
                Hint(T("A Retry", "A 重试"), T("B Back", "B 返回"));
                break;
            case State::kBusy:
                gfx::TextCentered(kFontUi, cx, 70, T("Radio unavailable", "近场无线暂时不可用"), gfx::kWhite);
                Hint("", T("B Back", "B 返回"));
                break;
        }
    }

    int FocusCount() const override { return 0; }

    // Pairing (pairlab.h) found the card: the same save as here.
    bool AddFromLine(const char* line) {
        std::snprintf(peer_, sizeof(peer_), "%s", line);
        if (!Parse()) return false;
        Confirm();
        return true;
    }

    bool AddPassing(const char* line, const uint8_t mac[6], const uint8_t key[32], uint8_t channel) {
        std::snprintf(peer_, sizeof(peer_), "%s", line);
        if (!Parse()) return false;
        nearby::StoreLink(peer_card_, mac, key, channel, peer_aid_[0] ? peer_aid_ : peer_card_);
        return Confirm(false);
    }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (!event.pressed || event.key != hw::kKeyActA) return false;
        if (state_ == State::kFound) {
            Confirm();
            return true;
        }
        if (state_ == State::kFailed) {
            Enter();
            return true;
        }
        return false;
    }

private:
    enum class State : uint8_t { kSearching, kChecking, kFound, kFailed, kBusy };

    static void Run(void* arg) {
        auto* self = static_cast<AddContactPage*>(arg);
        char mine[nfc_line];
        const char* aid = env.identity ? env.identity() : "";
        std::snprintf(mine, sizeof(mine), "anet-card:1;aid=%s;card=%s;name=%s;av=%s", aid, env.device_id(),
                      env.display_name ? env.display_name() : "", env.avatar_code ? env.avatar_code() : "");
        // Over the radio (nearby.h): the NFC coils of this board do not couple.
        nearby::Exchange result{};
        const esp_err_t r = nearby::TapExchange(mine, &result, 60000, self->cancel_);
        if (r == ESP_OK) {
            std::snprintf(self->peer_, sizeof(self->peer_), "%s", result.line);
            self->code_ = result.code;
        }
        if (r == ESP_OK && self->Parse()) {
            // Then by sound: proof that the other card is in this room.
            self->state_ = State::kChecking;
            ui::Wake();
            fx::Mute(true);
            self->by_sound_ = nearby::SoundCheck(self->cancel_);
            fx::Mute(false);
            self->state_ = State::kFound;
            fx::Play(fx::Cue::kPaired);
        } else if (!self->cancel_.load()) {
            self->state_ = r == ESP_ERR_INVALID_STATE ? State::kBusy : State::kFailed;
            if (self->state_ == State::kFailed) fx::Play(fx::Cue::kError);
        }
        ui::Wake();
        vTaskDelete(nullptr);
    }

    // "anet-card:1;aid=…;card=…;name=…"
    bool Parse() {
        peer_aid_[0] = peer_card_[0] = peer_name_[0] = '\0';
        if (std::strncmp(peer_, "anet-card:1", 11) != 0) return false;
        Field("aid=", peer_aid_, sizeof(peer_aid_));
        Field("card=", peer_card_, sizeof(peer_card_));
        Field("name=", peer_name_, sizeof(peer_name_));
        Field("av=", peer_avatar_, sizeof(peer_avatar_));
        return peer_card_[0] != '\0';
    }
    void Field(const char* key, char* out, size_t size) const {
        const char* p = std::strstr(peer_, key);
        if (!p) return;
        p += std::strlen(key);
        size_t n = 0;
        while (p[n] && p[n] != ';' && n + 1 < size) ++n;
        std::memcpy(out, p, n);
        out[n] = '\0';
    }

    bool Confirm(bool pop = true) {
        store::Contact c{};
        // Without an identity the contact is kept by card number until the other card registers.
        std::snprintf(c.aid, sizeof(c.aid), "%s", peer_aid_[0] ? peer_aid_ : peer_card_);
        std::snprintf(c.name, sizeof(c.name), "%s", peer_name_[0] ? peer_name_ : peer_card_);
        std::snprintf(c.card, sizeof(c.card), "%s", peer_card_);
        c.added = Now();
        avatar::Code code{};
        if (peer_avatar_[0] && avatar::Decode(peer_avatar_, &code)) {
            static_assert(sizeof(code.v) == sizeof(c.avatar), "avatar code size");
            std::memcpy(c.avatar, code.v, sizeof(c.avatar));
            c.flags |= store::kContactAvatar;
        }
        if (store::SaveContact(c) != ESP_OK) {
            ui::Toast(T("Contact not saved", "联系人未能保存"), true);
            return false;
        }
        nearby::KeepLink(peer_card_, c.aid);   // messages go directly while the cards are in range
        if (env.contact_changed) env.contact_changed(c, true);
        // A first notice so the conversation exists on both sides.
        store::Message hello = Outgoing(c.aid, store::Kind::kNotice, T("Added as a contact", "已添加为联系人"));
        Send(hello);
        if (pop) ui::Pop(false);
        if (env.celebrate) {
            env.celebrate(c);
        } else {
            char toast[48];
            std::snprintf(toast, sizeof(toast), T("Added %s", "已添加 %s"), c.name);
            ui::Toast(toast);
        }
        return true;
    }

    static constexpr size_t nfc_line = 176;
    std::atomic<State> state_{State::kSearching};
    State drawn_state_ = State::kFailed;
    std::atomic_bool cancel_{false};
    TaskHandle_t task_ = nullptr;
    int64_t started_ = 0, drawn_ = 0;
    char peer_[nfc_line] = "";
    char peer_aid_[72] = "", peer_card_[8] = "", peer_name_[32] = "", peer_avatar_[avatar::kCodeChars] = "";
    int code_ = 0;
    bool by_sound_ = false;
};

AddContactPage add_contact_page;

// ----------------------------------------------------------- add a friend ----
// Two ways, side by side, each with its picture and one line on when to use
// it: touching the cards (NFC) or a four-digit code on the same network.

class AddFriendPage : public ui::Page {
public:
    const char* Name() const override { return "add_friend"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return env.screen_timeout_ms ? env.screen_timeout_ms() : 60000; }
    bool CursorVisible() const override { return false; }
    int FocusCount() const override { return 2; }
    Rect FocusRect(int i) const override { return {kX[i], kY, kW, kH}; }

    void Enter() override {
        drawn_ = -1;
        in_ = 0.0f;
    }

    bool Update(float dt) override {
        bool changed = in_ < look::kFast;
        in_ += dt;
        if (focus != drawn_) {
            if (drawn_ >= 0) fx::Play(fx::Cue::kAccent, 0x303030);
            changed = true;
        }
        return changed;
    }

    void Draw() override {
        drawn_ = focus;
        Title(hero::AddFriend());
        const char* const words[2] = {hero::Tap(), hero::Code()};
        const char* const lines[2] = {T("Tap together, no Wi-Fi", "轻碰即可，无需 Wi-Fi"), T("Same Wi-Fi", "两张卡在同一 Wi-Fi")};
        const uint8_t* const icons[2] = {kIconTapBig, kIconCodeBig};
        // Two cards (shadcn); the focused one is ringed and raised.
        const float e = look::EaseOut(in_ / look::kFast);
        for (int i = 0; i < 2; ++i) {
            const bool on = i == focus;
            const int y = kY + static_cast<int>((1.0f - e) * look::kTravel);
            look::Card(kX[i], y, kW, kH, on);
            gfx::Mask(kX[i] + 14, y + 12, ANET_BIG_ICON_SIZE, ANET_BIG_ICON_SIZE, icons[i], on ? look::kFg : look::kMuted);
            gfx::Text(kFontBig, kX[i] + 14, y + 62, words[i], on ? look::kFg : look::kMuted);
            gfx::TextFit(kFontSmall, kX[i] + 14, y + 92, lines[i], kW - 24, on ? look::kMuted : look::kFaint);
        }
    }

    void Activate(int index) override {
        if (index == 0) {
            ui::Push(&add_contact_page);   // the cards tap together (radio, nearby.h)
        } else if (env.start_pairing) {
            ui::Pop(false);
            env.start_pairing();           // a shared four-digit code
        }
    }

private:
    static constexpr int kX[2] = {look::kInset, gfx::kWidth / 2 + 4};
    static constexpr int kY = 40;
    static constexpr int kW = gfx::kWidth / 2 - look::kInset - 4;
    static constexpr int kH = 118;
    int drawn_ = -1;
    float in_ = 0.0f;
};

AddFriendPage add_friend_page;

ui::Page* AddFriend() { return &add_friend_page; }

class ContactPage : public ListPage {
public:
    const char* Name() const override { return "contact"; }
    void Open(const store::Contact& c) { contact_ = c; focus = 0; first_ = 0; confirm_ = false; }
    const char* Peer() const { return contact_.aid; }
    bool Update(float) override {
        const int64_t now = esp_timer_get_time();
        const bool rec = Recording();
        bool changed = false;
        if (rec != drawn_rec_ || (rec && now - drawn_rec_at_ > 250000)) {
            drawn_rec_ = rec;
            drawn_rec_at_ = now;
            changed = true;
        }
        return changed | Scroll();
    }
    void Draw() override {
        NameTitle(contact_.name[0] ? contact_.name : contact_.card);
        char line[64], tail[16];
        AidTail(contact_.aid, tail, sizeof(tail));
        std::snprintf(line, sizeof(line), T("Card %s · %s", "卡片 %s · %s"), contact_.card,
                      std::strlen(contact_.aid) > 20 ? tail : T("ID pending", "身份待确认"));
        gfx::Text(kFontSmall, 24, 30, line, gfx::kGray500);
        static constexpr hero::Word kActions[] = {{"Make a request", "提出请求"}, {"Delete friend", "删除好友"}};
        for (int i = 0; i < Rows(); ++i) {
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            const char* label = i == 1 && confirm_ ? T("Press A again to delete", "再次按 A 确认删除") : hero::Pick(kActions[i]);
            gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, label, i == 1 ? look::kMuted : look::kFg);
        }
        if (Recording()) RecordingBar();
    }
    void Activate(int index) override {
        if (index != 1) confirm_ = false;
        if (index == 0) {
            request_page.Open(contact_.aid);
            ui::Push(&request_page);
        } else if (!confirm_) {
            confirm_ = true;
        } else {
            store::RemoveContact(contact_.aid);
            if (env.contact_changed) env.contact_changed(contact_, false);
            // The chat went with the friend: both close, in one slide.
            ui::Pop(false);
            if (ui::TopPage() == &conversation_page) ui::Pop();
            ui::Toast(T("Friend deleted", "已删除好友"));
        }
    }

protected:
    int Rows() const override { return 2; }
    int RowHeight() const override { return 30; }

private:
    store::Contact contact_{};
    bool confirm_ = false;
    bool drawn_rec_ = false;
    int64_t drawn_rec_at_ = 0;
};

ContactPage contact_page;

void OpenContact(const char* aid) {
    const int at = store::FindContact(aid);
    store::Contact c{};
    if (at < 0 || !store::ContactAt(at, &c)) return;
    contact_page.Open(c);
    ui::Push(&contact_page);
}

class ContactsPageImpl : public ListPage {
public:
    const char* Name() const override { return "contacts"; }
    void Removed() override { avatar::Release(); }
    bool Update(float) override { return store::TakeChanged() | Scroll(); }
    void Draw() override {
        char right[16];
        std::snprintf(right, sizeof(right), "%d / %d", store::ContactCount(), store::kMaxContacts);
        Title(T("Friends", "好友"), right);
        for (int i = first_; i < std::min(Rows(), first_ + Visible()); ++i) {
            const Rect r = Row(i);
            if (i < kActions) {
                // Adding a friend comes first, in the friends' colour; it
                // shows its own focus (the cursor only inverts greys).
                if (i == 0) { Button(r, kIconAdd, hero::AddFriend(), focus == i); continue; }
                char text[48];
                if (passing::Waiting()) std::snprintf(text, sizeof(text), T("Passing by · %d waving", "路过 · %d 人在挥手"), passing::Waiting());
                else std::snprintf(text, sizeof(text), "%s", T("Passing by", "路过"));
                Button(r, nullptr, text, focus == i);
                continue;
            }
            ui::DrawTile(r, gfx::kGray900, 9);
            store::Contact c{};
            if (!store::ContactAt(i - kActions, &c)) continue;
            if (IsAgent(c)) {
                AgentMark(r.x + 4, r.y + 2, r.h - 4);
            } else {
                avatar::Code code = avatar::Default();
                if (c.flags & store::kContactAvatar) std::memcpy(code.v, c.avatar, sizeof(code.v));
                avatar::Draw(code, r.x + 4, r.y + 2, r.h - 4, gfx::kGray900);
            }
            gfx::TextFit(kFontUi, r.x + r.h + 8, r.y + 2, c.name[0] ? c.name : c.card, r.w - r.h - 70, gfx::kWhite);
            gfx::TextFit(kFontSmall, r.x + r.h + 8, r.y + r.h - kFontSmall.height - 1, c.last[0] ? c.last : T("No messages", "尚无消息"),
                         r.w - r.h - 70, gfx::kGray500);
            gfx::TextRight(kFontSmall, r.Right() - 12, r.y + 4, IsAgent(c) ? T("Agent", "智能体") : c.card, gfx::kGray500);
            if (c.unread) gfx::Disc(r.Right() - 16, r.y + r.h - 10, 4, gfx::kGreen500);
        }
        ScrollBar();
    }
    void Activate(int index) override {
        if (index == 1) { ui::Push(passing::Page()); return; }
        if (index < kActions) {
            if (store::ContactCount() >= store::kMaxContacts) {
                ui::Toast(T("Friend list full", "好友已满"), true);
                return;
            }
            ui::Push(AddFriend());
            return;
        }
        store::Contact c{};
        if (!store::ContactAt(index - kActions, &c)) return;
        conversation_page.Open(c.aid);   // a friend opens straight into the chat
        ui::Push(&conversation_page);
    }

    bool CursorVisible() const override { return focus >= kActions; }

protected:
    static constexpr int kActions = 2;
    int Rows() const override { return store::ContactCount() + kActions; }
    int RowHeight() const override { return 38; }
};

ContactsPageImpl contacts_page;

// --------------------------------------------------------------- today ----

class TodayPageImpl : public ListPage {
public:
    const char* Name() const override { return "today"; }
    bool Update(float) override {
        const int64_t now = esp_timer_get_time();
        const bool refresh = tasks::TakeChanged() || now - drawn_ > 30000000;
        if (refresh) drawn_ = now;
        return refresh | Scroll();
    }
    void Draw() override {
        char date[32];
        std::snprintf(date, sizeof(date), "%s", T("Today", "今日"));
        if (ClockValid()) {
            const time_t t = Now();
            struct tm tm;
            localtime_r(&t, &tm);
            static constexpr const char* kWeek[] = {"日", "一", "二", "三", "四", "五", "六"};
            if (i18n::Zh()) {
                std::snprintf(date, sizeof(date), "%d 月 %d 日 周%s", tm.tm_mon + 1, tm.tm_mday, kWeek[tm.tm_wday]);
            } else {
                std::snprintf(date, sizeof(date), "%s, %s %d", hero::kWeekdays[tm.tm_wday].en, hero::kMonths[tm.tm_mon], tm.tm_mday);
            }
        }
        Title(date);
        const tasks::Summary s = tasks::Summarize();
        char rows[4][64];
        std::snprintf(rows[0], sizeof(rows[0]), T("To-do: %d%s", "待办 %d 项%s"), s.todo,
                      s.ask ? T(" · Questions awaiting reply", "，有问题等你回答") : "");
        if (s.next_due && ClockValid()) {
            const time_t t = s.next_due;
            struct tm tm;
            localtime_r(&t, &tm);
            char when[16];
            std::strftime(when, sizeof(when), "%H:%M", &tm);
            const int h = tasks::Headline();
            std::snprintf(rows[1], sizeof(rows[1]), T("Next reminder %s %s", "下一个提醒 %s %s"), when, h >= 0 ? tasks::At(h).title : "");
        } else {
            std::snprintf(rows[1], sizeof(rows[1]), "%s", T("No reminders today", "今天没有待提醒的事项"));
        }
        std::snprintf(rows[2], sizeof(rows[2]), T("Unread messages: %d", "未读消息 %d 条"), store::UnreadTotal());
        std::snprintf(rows[3], sizeof(rows[3]), T("New results: %d%s", "新结果 %d 条%s"), s.done_unread,
                      s.working ? T(" · Tasks in progress", "，有任务进行中") : "");
        for (int i = 0; i < 4; ++i) {
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            gfx::TextFit(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, rows[i], r.w - 24, gfx::kWhite);
        }
    }
    int FocusCount() const override { return 0; }

protected:
    int Rows() const override { return 4; }

private:
    int64_t drawn_ = 0;
};

TodayPageImpl today_page;

// ------------------------------------------------------------- network ----

class NetworkPageImpl : public ListPage {
public:
    const char* Name() const override { return "anet_network"; }
    bool Update(float) override {
        const int64_t now = esp_timer_get_time();
        const bool refresh = now - drawn_ > 2000000;
        if (refresh) drawn_ = now;
        return refresh | Scroll();
    }
    void Draw() override {
        Title(T("ANet network", "ANet 网络"));
        NetStatus st{};
        if (env.net_status) env.net_status(&st);
        char values[kRowsN][48];
        std::snprintf(values[0], sizeof(values[0]), "%s",
                      st.identity[0] ? (st.registered ? st.identity : T("Registering", "注册中")) : T("Generating", "生成中"));
        std::snprintf(values[1], sizeof(values[1]), "%s", st.path ? st.path : hero::Offline());
        std::snprintf(values[2], sizeof(values[2]), "%s", st.home[0] ? st.home : T("Not paired", "未配对"));
        std::snprintf(values[3], sizeof(values[3]), T("%d · network %d", "%d 次 · 网络 %d"), st.calls_today, st.calls_network);
        std::snprintf(values[4], sizeof(values[4]), T("%d", "%d 位"), store::ContactCount());
        uint32_t used = 0, total = 0;
        store::Usage(&used, &total);
        std::snprintf(values[5], sizeof(values[5]), "%lu / %lu KB", static_cast<unsigned long>(used),
                      static_cast<unsigned long>(total));
        static constexpr hero::Word kLabels[kRowsN] = {{"Card ID", "本卡身份"},   {"Connection", "连接方式"}, {"Local node", "本地节点"},
                                                       {"Calls today", "今日调用"}, {"Contacts", "联系人"},     {"Storage", "存储"}};
        for (int i = first_; i < std::min(Rows(), first_ + Visible()); ++i) {
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, hero::Pick(kLabels[i]), gfx::kWhite);
            gfx::TextRight(kFontSmall, r.Right() - 12, r.y + (r.h - kFontSmall.height) / 2, values[i], gfx::kGray400);
        }
        ScrollBar();
    }

protected:
    static constexpr int kRowsN = 6;
    int Rows() const override { return kRowsN; }

private:
    int64_t drawn_ = 0;
};

NetworkPageImpl network_page;

uint32_t id_counter = 0;

}  // namespace

void Init(const Env& e) {
    env = e;
    if (!arrived_lock) arrived_lock = xSemaphoreCreateMutex();
}

ui::Page* MessagesPage() { return &messages_page; }
ui::Page* ContactsPage() { return &contacts_page; }
ui::Page* TodayPage() { return &today_page; }
ui::Page* NetworkPage() { return &network_page; }

bool IsSocialPage(const ui::Page* p) {
    return p == &messages_page || p == &conversation_page || p == &quick_page || p == &request_page ||
           p == &answer_page || p == &contacts_page || p == &contact_page || p == &add_contact_page ||
           p == &add_friend_page || p == &approval_page ||
           p == &today_page || p == &network_page;
}

bool VoiceTarget(const ui::Page* top, char* aid, size_t size, char* reply, size_t reply_size) {
    if (reply && reply_size) reply[0] = '\0';
    if (top == &approval_page) {
        if (!approval_page.Spoken()) return false;
        std::snprintf(aid, size, "%s", approval_page.Aid());
        if (reply && reply_size) std::snprintf(reply, reply_size, "%s", approval_page.Id());
        return true;
    }
    const char* peer = top == &conversation_page ? conversation_page.Peer()
                       : top == &contact_page    ? contact_page.Peer()
                                                 : nullptr;
    if (!peer || !peer[0]) return false;
    std::snprintf(aid, size, "%s", peer);
    return true;
}

void VoicePending(const char* aid, uint32_t ms, const char* reply) {
    std::snprintf(pending_voice.aid, sizeof(pending_voice.aid), "%s", aid);
    std::snprintf(pending_voice.reply, sizeof(pending_voice.reply), "%s", reply ? reply : "");
    pending_voice.ms = ms;
    pending_voice.on = true;
}

namespace {

// A spoken answer to question `reply` of agent `aid`: its transcript goes as
// the answer's text (ANet Inbox feature question.voice). Without words the
// question stays open.
void SpokenAnswer(const char* aid, const char* reply, const char* transcript) {
    store::Message q{};
    ask::Ask a{};
    if (!store::Get(aid, reply, &q) || !ask::Unpack(q, &a) || !a.spoken || !ask::Open(q, a, Now())) {
        ui::Toast(T("The question is no longer open", "该问题已不再等待回答"), true);
        std::printf("HC social ask spoken id=%s closed\n", reply);
        return;
    }
    if (!transcript || !transcript[0]) {
        fx::Play(fx::Cue::kError);
        ui::Toast(T("No words recognised; answer not sent", "未能识别语音，未提交回答"), true);
        std::printf("HC social ask spoken id=%s no_text\n", reply);
        return;
    }
    store::Message m = Outgoing(aid, store::Kind::kTaskAnswer, transcript);
    std::snprintf(m.ref, sizeof(m.ref), "%s", reply);
    m.reserved = ask::kSpokenAnswer;   // sent as answer.text
    Send(m);
    anode::AnswerQueued();
    store::SetOutcome(aid, reply, store::State::kSent, ask::Settle(q.reserved, -1, true, ask::Outcome::kOpen));
    std::printf("HC social ask spoken id=%s text=%u\n", reply, static_cast<unsigned>(std::strlen(transcript)));
    if (ui::TopPage() == &approval_page && approval_page.Showing(reply)) ui::Pop();
    ui::Toast(T("Answer sent", "已提交"));
}

}  // namespace

void VoiceRecorded(const char* aid, const char* id, uint32_t ms, const char* transcript, const char* reply) {
    pending_voice.on = false;
    if (reply && reply[0]) {
        char path[48];
        store::VoicePath(id, path, sizeof(path));
        unlink(path);   // the answer is its text
        SpokenAnswer(aid, reply, transcript);
        return;
    }
    store::Message m = Outgoing(aid, store::Kind::kVoice, transcript ? transcript : "");
    std::snprintf(m.id, sizeof(m.id), "%s", id);
    m.voice_ms = static_cast<uint16_t>(std::min<uint32_t>(ms, 65535));
    Send(m);
}

bool AnswerSpoken(const char* text) {
    if (ui::TopPage() != &approval_page || !approval_page.Spoken()) return false;
    char aid[72], reply[24];
    std::snprintf(aid, sizeof(aid), "%s", approval_page.Aid());
    std::snprintf(reply, sizeof(reply), "%s", approval_page.Id());
    SpokenAnswer(aid, reply, text);
    return true;
}

namespace {

// An Inbox says a request was settled (answered elsewhere, expired or
// withdrawn): the request's record takes the outcome.
void Closed(const store::Message& close) {
    store::Message q{};
    if (!close.ref[0] || !store::Get(close.peer, close.ref, &q) || q.kind != store::Kind::kAsk) return;
    const int reason = close.reserved & 3;   // anode.cc: 0 answered, 1 expired, 2 withdrawn
    const int choice = static_cast<int>((close.reserved >> 8) & 7) - 1;
    const ask::Outcome outcome = reason == 0 ? ask::Outcome::kAnswered : reason == 1 ? ask::Outcome::kExpired : ask::Outcome::kWithdrawn;
    store::SetOutcome(close.peer, close.ref, store::State::kOpened, ask::Settle(q.reserved, choice, false, outcome));
    std::printf("HC social ask closed id=%s outcome=%d choice=%d by=\"%s\"\n", close.ref, static_cast<int>(outcome), choice, close.text);
}

}  // namespace

bool Received(const store::Message& message) {
    const int known = store::KnownContact(message.peer);
    if (known == store::kUnavailable || !store::Available()) return false;
    if (known == 0) return true;   // only contacts reach the card
    if (message.kind == store::Kind::kClose) {
        Closed(message);
        return true;
    }
    const esp_err_t stored = store::Append(message);
    if (stored == ESP_ERR_INVALID_STATE) return false;   // unmounted since Available (idle timer)
    if (message.kind == store::Kind::kAsk && (message.reserved & ask::kQuiet)) {
        // Quiet hours (feature quiet): no sound and no screen; the request
        // waits in the agent's conversation, counted as unread.
        std::printf("HC social ask quiet id=%s\n", message.id);
        return true;
    }
    if (message.kind == store::Kind::kAsk) {
        // A decision is wanted: the card calls attention and shows it.
        if (arrived_lock && xSemaphoreTake(arrived_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
            arrived = message;
            xSemaphoreGive(arrived_lock);
        }
        fx::Play(fx::Cue::kReminder);
        char command[96];
        std::snprintf(command, sizeof(command), "decide %s %s", message.id, message.peer);
        ui::PostCommand(command);
        return true;
    }
    // A notice's priority (contract 1.0): 0 quiet, 1 normal, 2 urgent.
    const int pri = message.kind == store::Kind::kNotice && message.reserved ? message.reserved - 1 : 1;
    if (pri <= 0) return true;
    if (pri >= 2) {
        fx::Play(fx::Cue::kReminder);
        if (!power::ScreenOn()) power::RequestWake(power::Reason::kNotify);
        return true;
    }
    fx::Play(fx::Cue::kNotice);
    return true;
}

void Verdict(const char* peer, const char* id, bool accepted, int choice, const char* reason) {
    store::Message answer{};
    const bool known = store::Get(peer, id, &answer);
    store::SetState(peer, id, store::State::kDelivered);
    store::Message q{};
    if (!known || !answer.ref[0] || !store::Get(peer, answer.ref, &q) || q.kind != store::Kind::kAsk) return;
    store::State state = store::State::kOpened;
    uint16_t packed;
    if (accepted) {
        packed = ask::Settle(q.reserved, ask::AnswerChoice(answer.reserved), true, ask::Outcome::kAnswered);
    } else if (std::strcmp(reason, "closed") == 0) {
        packed = ask::Settle(q.reserved, choice, false, ask::Outcome::kAnswered);
    } else if (std::strcmp(reason, "expired") == 0) {
        packed = ask::Settle(q.reserved, -1, false, ask::Outcome::kExpired);
    } else if (std::strcmp(reason, "needs_hold") == 0 || std::strcmp(reason, "scope_not_allowed") == 0) {
        // Beyond what this card may approve: open again, with only the denial.
        packed = static_cast<uint16_t>(ask::Pack(2, (q.reserved >> 2) & 3, (q.reserved >> 4) & 3, -1) | (q.reserved & ask::kFlags));
        state = store::State::kReceived;
    } else {
        packed = ask::Settle(q.reserved, -1, false, ask::Outcome::kWithdrawn);
    }
    store::SetOutcome(peer, answer.ref, state, packed);
    std::printf("HC social ask verdict id=%s accepted=%d reason=%s\n", answer.ref, accepted, reason);
}

void AnswerFailed(const char* peer, const char* ask_id) {
    store::Message q{};
    if (!store::Get(peer, ask_id, &q) || q.kind != store::Kind::kAsk) return;
    store::SetOutcome(peer, ask_id, store::State::kReceived, ask::Settle(q.reserved, -1, false, ask::Outcome::kOpen));
    std::printf("HC social ask reopened id=%s (answer not sent)\n", ask_id);
}

void Decide(const char* args) {
    char id[24] = "", aid[72] = "";
    std::sscanf(args, "%23s %71s", id, aid);
    if (!id[0] || !aid[0]) return;
    const bool screen = power::ScreenOn();
    if (screen) power::Touch();   // the time to decide starts now
    else power::RequestWake(power::Reason::kNotify);
    // Not over a recording or a conversation with the assistant, and one at
    // a time: the conversation keeps the request.
    const voice::Mode mode = voice::Current();
    const bool showing = ui::Contains(&approval_page);
    std::printf("HC social decide id=%s screen=%d voice=%d showing=%d\n", id, screen, static_cast<int>(mode), showing);
    if (mode != voice::Mode::kIdle || showing) return;
    store::Message known{};
    if (arrived_lock && xSemaphoreTake(arrived_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        known = arrived;
        xSemaphoreGive(arrived_lock);
    }
    if (approval_page.Open(aid, id, &known)) ui::Push(&approval_page);
}

void Receipt(const char* peer, const char* id, store::State state) { store::SetState(peer, id, state); }

int QuickCount() { return quick_count; }
bool QuickCustom() { return quick_set; }
const char* QuickAt(int index) { return index >= 0 && index < quick_count ? Quick(index) : ""; }

void SetQuick(const char* const* phrases, int count) {
    quick_count = std::min(count, static_cast<int>(sizeof(quick) / sizeof(quick[0])));
    for (int i = 0; i < quick_count; ++i) std::snprintf(quick[i], sizeof(quick[i]), "%s", phrases[i]);
    // The built-in phrases coming back unchanged (from NVS or the Mac) keep
    // following the interface language; anything else is kept as written.
    bool builtin = quick_count == static_cast<int>(sizeof(kQuickDefaults) / sizeof(kQuickDefaults[0]));
    for (int i = 0; builtin && i < quick_count; ++i) {
        builtin = std::strcmp(quick[i], kQuickDefaults[i].en) == 0 || std::strcmp(quick[i], kQuickDefaults[i].zh) == 0;
    }
    quick_set = !builtin;
}

ui::Page* TapToAdd() { return &add_contact_page; }

bool AddFromLine(const char* line) { return add_contact_page.AddFromLine(line); }

bool AddPassing(const char* line, const uint8_t mac[6], const uint8_t key[32], uint8_t channel) {
    return add_contact_page.AddPassing(line, mac, key, channel);
}

void Me(char* name, size_t size, avatar::Code* code) {
    const char* n = env.display_name ? env.display_name() : "";
    size_t len = std::strlen(n);
    if (len >= size) for (len = size - 1; len && (n[len] & 0xC0) == 0x80;) --len;      // a whole character
    std::memcpy(name, n, len);
    name[len] = '\0';
    if (!env.avatar_code || !avatar::Decode(env.avatar_code(), code)) *code = avatar::Default();
}

void MyLine(char* out, size_t size) {
    std::snprintf(out, size, "anet-card:1;aid=%s;card=%s;name=%s;av=%s", env.identity ? env.identity() : "", env.device_id(),
                  env.display_name ? env.display_name() : "", env.avatar_code ? env.avatar_code() : "");
}

bool SendText(const char* aid, const char* text) {
    if (store::FindContact(aid) < 0) return false;
    Send(Outgoing(aid, store::Kind::kText, text));
    return true;
}

void OpenConversation(const char* aid) {
    conversation_page.Open(aid);
    if (ui::TopPage() != &conversation_page) ui::Push(&conversation_page);
}

void NewId(char* out, size_t size) {
    // Card id, seconds, counter and randomness: unique across cards and restarts.
    std::snprintf(out, size, "%s%08lx%04lx", env.device_id ? env.device_id() : "card",
                  static_cast<unsigned long>(Now()), static_cast<unsigned long>((++id_counter ^ esp_random()) & 0xFFFF));
}

}  // namespace social
