#include "social.h"

#include <algorithm>
#include <atomic>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "assets/fonts.h"
#include "assets/icons.h"
#include "fx.h"
#include "gfx.h"
#include "nfc.h"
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

// "14:05" today, "昨天", or "12-04".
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
    else if (a.tm_year == b.tm_year && a.tm_yday + 1 == b.tm_yday) std::snprintf(out, size, "%s", "昨天");
    else std::strftime(out, size, "%m-%d", &a);
}

// The last characters of an AID, for display.
void AidTail(const char* aid, char* out, size_t size) {
    const size_t n = std::strlen(aid);
    std::snprintf(out, size, "…%s", n > 6 ? aid + n - 6 : aid);
}

void Title(const char* text, const char* right = nullptr) {
    gfx::Text(kFontTitle, 24, 12, text, gfx::kWhite);
    if (right) gfx::TextRight(kFontSmall, gfx::kWidth - 24, 16, right, gfx::kGray500);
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
    std::snprintf(text, sizeof(text), "正在录音 %lu:%02lu", static_cast<unsigned long>(v.elapsed_ms / 60000),
                  static_cast<unsigned long>((v.elapsed_ms / 1000) % 60));
    gfx::Text(kFontSmall, 40, 146, text, gfx::kWhite);
    gfx::TextRight(kFontSmall, gfx::kWidth - 24, 146, "松开发送", gfx::kGray400);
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

char quick[6][40] = {"会后回你", "收到，谢谢", "稍等", "我同意"};
int quick_count = 4;

constexpr const char* kRequests[] = {"现在方便通话吗？", "能帮我看一下吗？", "今天什么时候有空？", "到了告诉我。"};
constexpr const char* kAnswers[] = {"可以", "稍后", "不行"};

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
        ui::Toast("消息未能保存", true);
        return;
    }
    if (env.send) env.send(m);
    fx::Play(fx::Cue::kKey);
}

// ------------------------------------------------------- conversation -----

class QuickPage;
class RequestPage;
class AnswerPage;

class ConversationPage : public ui::Page {
public:
    const char* Name() const override { return "conversation"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return env.screen_timeout_ms ? env.screen_timeout_ms() : 60000; }

    void Open(const char* aid) {
        std::snprintf(aid_, sizeof(aid_), "%s", aid);
        Reload();
        focus = std::max(0, count_ - 1);
    }
    const char* Peer() const { return aid_; }

    void Enter() override {
        Reload();
        store::MarkRead(aid_);
    }
    void Removed() override {
        heap_caps_free(messages_);
        messages_ = nullptr;
        count_ = 0;
    }

    bool Update(float) override {
        bool changed = false;
        const bool rec = Recording();
        if (rec || rec != drawn_rec_) {
            const int64_t now = esp_timer_get_time();
            if (rec != drawn_rec_ || now - drawn_rec_at_ > 250000) {
                drawn_rec_ = rec;
                drawn_rec_at_ = now;
                changed = true;
            }
        }
        if (store::TakeChanged()) {
            const int before = count_;
            Reload();
            if (count_ > before) focus = count_ - 1;   // follow new messages
            store::MarkRead(aid_);
            changed = true;
        }
        const int first = std::max(0, std::min(focus - 1, count_ - kShown));
        if (first != first_) {
            first_ = first;
            changed = true;
        }
        return changed;
    }

    void Draw() override {
        if (name_[0]) NameTitle(name_);
        else Title("对话");
        if (count_ == 0) {
            Empty("还没有消息", "按住 A 发送语音，\x04 选择快捷回复");
            if (Recording()) RecordingBar();
            return;
        }
        for (int i = first_; i < std::min(count_, first_ + kShown); ++i) DrawBubble(i, Bubble(i));
        if (Recording()) RecordingBar();
        else if (count_ < kShown) Hint("按住 A 发送语音", "\x04 快捷回复");
    }

    int FocusCount() const override { return count_; }
    Rect FocusRect(int index) const override { return Bubble(index); }
    int FocusRadius(int) const override { return 9; }

    void Activate(int index) override;
    bool HandleKey(const hw::KeyEvent& event) override;

private:
    static constexpr int kShown = 3;
    static constexpr int kMax = 12;

    void Reload() {
        if (!messages_) messages_ = static_cast<store::Message*>(heap_caps_calloc(kMax, sizeof(store::Message), MALLOC_CAP_8BIT));
        count_ = messages_ ? store::Recent(aid_, messages_, kMax) : 0;
        name_[0] = '\0';
        const int c = store::FindContact(aid_);
        store::Contact contact{};
        if (c >= 0 && store::ContactAt(c, &contact)) std::snprintf(name_, sizeof(name_), "%s", contact.name);
        focus = std::min(focus, std::max(0, count_ - 1));
    }

    Rect Bubble(int i) const {
        const int y = 40 + (i - first_) * 37;
        const store::Message& m = messages_[i];
        const int w = 208;
        return {m.dir == store::Dir::kOut ? gfx::kWidth - 12 - w : 12, y, w, 32};
    }

    void DrawBubble(int i, const Rect& r) const {
        const store::Message& m = messages_[i];
        const bool out = m.dir == store::Dir::kOut;
        ui::DrawTile(r, out ? gfx::kGray800 : gfx::kGray900, 9);
        char text[sizeof(m.text) + 24];
        if (m.kind == store::Kind::kVoice) {
            std::snprintf(text, sizeof(text), "语音 %u:%02u%s%s", m.voice_ms / 60000, (m.voice_ms / 1000) % 60,
                          m.text[0] ? "  " : "", m.text);
        } else if (m.kind == store::Kind::kTaskRequest) {
            std::snprintf(text, sizeof(text), "请求：%s", m.text);
        } else if (m.kind == store::Kind::kTaskAnswer) {
            std::snprintf(text, sizeof(text), "回答：%s", m.text);
        } else {
            std::snprintf(text, sizeof(text), "%s", m.text);
        }
        gfx::TextFit(kFontSmall, r.x + 10, r.y + 3, text, r.w - 20, gfx::kWhite);
        char meta[32], when[12];
        When(m.at, when, sizeof(when));
        const char* state = !out ? (m.kind == store::Kind::kTaskRequest ? "A 回答" : "")
                            : m.state == store::State::kQueued    ? "发送中"
                            : m.state == store::State::kSent      ? "已发送"
                            : m.state == store::State::kDelivered ? "已送达"
                            : m.state == store::State::kRead      ? "已读"
                            : m.state == store::State::kFailed    ? "未送达"
                                                                  : "";
        std::snprintf(meta, sizeof(meta), "%s%s%s", when, when[0] && state[0] ? " · " : "", state);
        gfx::Text(kFontSmall, r.x + 10, r.y + 17, meta,
                  m.state == store::State::kFailed ? gfx::kRed400 : gfx::kGray500);
    }

    char aid_[72] = "";
    char name_[32] = "";
    bool drawn_rec_ = false;
    int64_t drawn_rec_at_ = 0;
    store::Message* messages_ = nullptr;   // allocated on first use
    int count_ = 0;
    int first_ = 0;
};

ConversationPage conversation_page;

class QuickPage : public ListPage {
public:
    const char* Name() const override { return "quick"; }
    void Open(const char* aid) { std::snprintf(aid_, sizeof(aid_), "%s", aid); focus = 0; first_ = 0; }
    bool Update(float) override { return Scroll(); }
    void Draw() override {
        Title("快捷回复");
        for (int i = first_; i < std::min(Rows(), first_ + Visible()); ++i) {
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            const char* text = i < quick_count ? quick[i] : "提出请求…";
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
        Title("提出请求", "对方回答后结果进入对话");
        for (int i = first_; i < std::min(Rows(), first_ + Visible()); ++i) {
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, kRequests[i], gfx::kWhite);
        }
    }
    void Activate(int index) override {
        Send(Outgoing(aid_, store::Kind::kTaskRequest, kRequests[index]));
        ui::Pop();
        ui::Pop();
        ui::Toast("请求已发出");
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
        Title("回答请求");
        gfx::TextFit(kFontSmall, 24, 30, question_, gfx::kWidth - 48, gfx::kGray400);
        for (int i = first_; i < std::min(Rows(), first_ + Visible()); ++i) {
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, kAnswers[i], gfx::kWhite);
        }
    }
    void Activate(int index) override {
        char text[sizeof(store::Message::text)];
        std::snprintf(text, sizeof(text), "%s（%s）", kAnswers[index], question_);
        store::Message m = Outgoing(aid_, store::Kind::kTaskAnswer, text);
        std::snprintf(m.ref, sizeof(m.ref), "%s", request_);
        Send(m);
        store::SetState(aid_, request_, store::State::kOpened);
        ui::Pop();
        ui::Toast("已回答");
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

void QuickPage::Activate(int index) {
    if (index >= quick_count) {
        request_page.Open(aid_);
        ui::Push(&request_page);
        return;
    }
    Send(Outgoing(aid_, store::Kind::kQuick, quick[index]));
    ui::Pop();
}

void ConversationPage::Activate(int index) {
    if (index < 0 || index >= count_) return;
    const store::Message& m = messages_[index];
    if (m.kind == store::Kind::kVoice) {
        char path[40];
        store::VoicePath(m.id, path, sizeof(path));
        if (!env.play_clip || !env.play_clip(path)) ui::Toast("暂时无法播放", true);
        return;
    }
    if (m.kind == store::Kind::kTaskRequest && m.dir == store::Dir::kIn) {
        answer_page.Open(aid_, m);
        ui::Push(&answer_page);
    }
}

bool ConversationPage::HandleKey(const hw::KeyEvent& event) {
    if (event.pressed && event.key == hw::kKeyRight) {
        quick_page.Open(aid_);
        ui::Push(&quick_page);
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
        std::snprintf(right, sizeof(right), unread ? "未读 %d" : "", unread);
        Title("消息", right);
        if (Rows() == 0) {
            Empty("暂无消息", "在联系人中碰一碰加好友后，可以互发语音与文字");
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
            gfx::TextFit(kFontSmall, r.x + 12, r.y + 19, c.last[0] ? c.last : "还没有消息", r.w - 50,
                         c.unread ? gfx::kGray300 : gfx::kGray500);
            if (c.unread) gfx::Disc(r.Right() - 16, r.y + 26, 4, gfx::kGreen500);
        }
        ScrollBar();
    }
    void Activate(int index) override {
        store::Contact c{};
        if (!store::ContactAt(index, &c)) return;
        conversation_page.Open(c.aid);
        ui::Push(&conversation_page);
    }

protected:
    int Rows() const override { return store::ContactCount(); }
    int RowHeight() const override { return 36; }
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
        cancel_ = false;
        peer_[0] = '\0';
        started_ = esp_timer_get_time();
        xTaskCreate(Run, "add_contact", 6144, this, 4, &task_);
    }
    void Leave() override { cancel_ = true; }

    bool Update(float) override {
        const int64_t now = esp_timer_get_time();
        if (state_ == State::kSearching && now - drawn_ > 250000) {
            drawn_ = now;
            return true;   // the waiting dots
        }
        return state_ != drawn_state_;
    }

    void Draw() override {
        drawn_state_ = state_;
        Title("添加联系人");
        const int cx = gfx::kWidth / 2;
        switch (state_.load()) {
            case State::kSearching:
                gfx::Mask(cx - 11, 46, 22, 22, kIconNfc, gfx::kWhite);
                gfx::TextCentered(kFontUi, cx, 80, "把两张卡背靠背贴近", gfx::kWhite);
                gfx::TextCentered(kFontSmall, cx, 104, "对方也在“联系人”中选择“碰一碰添加”", gfx::kGray500);
                ui::DrawLoadingDots(cx, 132, gfx::kGray400);
                Hint("B 取消");
                break;
            case State::kFound: {
                gfx::TextCentered(kFontUi, cx, 56, "添加为联系人？", gfx::kWhite);
                char line[64];
                std::snprintf(line, sizeof(line), "%s · 卡片 %s", peer_name_[0] ? peer_name_ : "未命名", peer_card_);
                gfx::TextCentered(kFontUi, cx, 82, line, gfx::kWhite);
                char tail[16];
                AidTail(peer_aid_, tail, sizeof(tail));
                std::snprintf(line, sizeof(line), peer_aid_[0] ? "ANet 身份 %s" : "对方的 ANet 身份尚未就绪", tail);
                gfx::TextCentered(kFontSmall, cx, 108, line, gfx::kGray500);
                Hint("A 添加", "B 取消");
                break;
            }
            case State::kFailed:
                gfx::TextCentered(kFontUi, cx, 70, "没有找到另一张卡", gfx::kWhite);
                gfx::TextCentered(kFontSmall, cx, 94, "请把两张卡背靠背贴紧，并同时开始", gfx::kGray500);
                Hint("A 重试", "B 返回");
                break;
            case State::kBusy:
                gfx::TextCentered(kFontUi, cx, 70, "NFC 暂时不可用", gfx::kWhite);
                Hint("", "B 返回");
                break;
        }
    }

    int FocusCount() const override { return 0; }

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
    enum class State : uint8_t { kSearching, kFound, kFailed, kBusy };

    static void Run(void* arg) {
        auto* self = static_cast<AddContactPage*>(arg);
        char mine[nfc_line];
        const char* aid = env.identity ? env.identity() : "";
        std::snprintf(mine, sizeof(mine), "anet-card:1;aid=%s;card=%s;name=%s", aid, env.device_id(),
                      env.display_name ? env.display_name() : "");
        nfc::ExchangeResult result{};
        const esp_err_t r = nfc::Exchange(mine, self->peer_, sizeof(self->peer_), 30000, self->cancel_, &result);
        if (r == ESP_OK && self->Parse()) {
            self->state_ = State::kFound;
            fx::Play(fx::Cue::kPaired);
        } else if (!self->cancel_.load()) {
            self->state_ = r == ESP_ERR_INVALID_STATE && !nfc::Ready() ? State::kBusy : State::kFailed;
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

    void Confirm() {
        store::Contact c{};
        // Without an identity the contact is kept by card number until the other card registers.
        std::snprintf(c.aid, sizeof(c.aid), "%s", peer_aid_[0] ? peer_aid_ : peer_card_);
        std::snprintf(c.name, sizeof(c.name), "%s", peer_name_[0] ? peer_name_ : peer_card_);
        std::snprintf(c.card, sizeof(c.card), "%s", peer_card_);
        c.added = Now();
        if (store::SaveContact(c) != ESP_OK) {
            ui::Toast("联系人未能保存", true);
            return;
        }
        if (env.contact_changed) env.contact_changed(c, true);
        // A first notice so the conversation exists on both sides.
        store::Message hello = Outgoing(c.aid, store::Kind::kNotice, "已添加为联系人");
        Send(hello);
        char toast[48];
        std::snprintf(toast, sizeof(toast), "已添加 %s", c.name);
        ui::Pop();
        ui::Toast(toast);
    }

    static constexpr size_t nfc_line = 176;
    std::atomic<State> state_{State::kSearching};
    State drawn_state_ = State::kFailed;
    std::atomic_bool cancel_{false};
    TaskHandle_t task_ = nullptr;
    int64_t started_ = 0, drawn_ = 0;
    char peer_[nfc_line] = "";
    char peer_aid_[72] = "", peer_card_[8] = "", peer_name_[32] = "";
};

AddContactPage add_contact_page;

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
        std::snprintf(line, sizeof(line), "卡片 %s · %s", contact_.card, std::strlen(contact_.aid) > 20 ? tail : "身份待确认");
        gfx::Text(kFontSmall, 24, 30, line, gfx::kGray500);
        static constexpr const char* kActions[] = {"发消息", "提出请求", "删除联系人"};
        for (int i = 0; i < Rows(); ++i) {
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            const char* label = i == 2 && confirm_ ? "再次按 A 确认删除" : kActions[i];
            gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, label,
                      i == 2 ? gfx::kRed400 : gfx::kWhite);
        }
        if (Recording()) RecordingBar();
        else Hint("按住 A 给对方发送语音");
    }
    void Activate(int index) override {
        if (index != 2) confirm_ = false;
        if (index == 0) {
            conversation_page.Open(contact_.aid);
            ui::Push(&conversation_page);
        } else if (index == 1) {
            request_page.Open(contact_.aid);
            ui::Push(&request_page);
        } else if (!confirm_) {
            confirm_ = true;
        } else {
            store::RemoveContact(contact_.aid);
            if (env.contact_changed) env.contact_changed(contact_, false);
            ui::Pop();
            ui::Toast("已删除联系人");
        }
    }

protected:
    int Rows() const override { return 3; }
    int RowHeight() const override { return 30; }

private:
    store::Contact contact_{};
    bool confirm_ = false;
    bool drawn_rec_ = false;
    int64_t drawn_rec_at_ = 0;
};

ContactPage contact_page;

class ContactsPageImpl : public ListPage {
public:
    const char* Name() const override { return "contacts"; }
    bool Update(float) override { return store::TakeChanged() | Scroll(); }
    void Draw() override {
        char right[16];
        std::snprintf(right, sizeof(right), "%d / %d", store::ContactCount(), store::kMaxContacts);
        Title("联系人", right);
        for (int i = first_; i < std::min(Rows(), first_ + Visible()); ++i) {
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            if (i == 0) {
                gfx::Mask(r.x + 8, r.y + 3, 22, 22, kIconWifi, gfx::kWhite);
                gfx::Text(kFontSmall, r.x + 36, r.y + (r.h - kFontSmall.height) / 2, "当面添加", gfx::kWhite);
                continue;
            }
            store::Contact c{};
            if (!store::ContactAt(i - 1, &c)) continue;
            gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, c.name[0] ? c.name : c.card, gfx::kWhite);
            gfx::TextRight(kFontSmall, r.Right() - 12, r.y + (r.h - kFontSmall.height) / 2, c.card, gfx::kGray500);
        }
        ScrollBar();
    }
    void Activate(int index) override {
        if (index == 0) {
            if (store::ContactCount() >= store::kMaxContacts) {
                ui::Toast("联系人已满", true);
                return;
            }
            // In person on the same network: pairing with a shared four-digit
            // code (the NFC exchange waits for a reliable target mode).
            if (nfc::TargetModeAllowed()) ui::Push(&add_contact_page);
            else if (env.start_pairing) env.start_pairing();
            return;
        }
        store::Contact c{};
        if (!store::ContactAt(index - 1, &c)) return;
        contact_page.Open(c);
        ui::Push(&contact_page);
    }

protected:
    int Rows() const override { return store::ContactCount() + 1; }
    int RowHeight() const override { return 28; }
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
        char date[32] = "今日";
        if (ClockValid()) {
            const time_t t = Now();
            struct tm tm;
            localtime_r(&t, &tm);
            static constexpr const char* kWeek[] = {"日", "一", "二", "三", "四", "五", "六"};
            std::snprintf(date, sizeof(date), "%d 月 %d 日 周%s", tm.tm_mon + 1, tm.tm_mday, kWeek[tm.tm_wday]);
        }
        Title(date);
        const tasks::Summary s = tasks::Summarize();
        char rows[4][64];
        std::snprintf(rows[0], sizeof(rows[0]), "待办 %d 项%s", s.todo, s.ask ? "，有问题等你回答" : "");
        if (s.next_due && ClockValid()) {
            const time_t t = s.next_due;
            struct tm tm;
            localtime_r(&t, &tm);
            char when[16];
            std::strftime(when, sizeof(when), "%H:%M", &tm);
            const int h = tasks::Headline();
            std::snprintf(rows[1], sizeof(rows[1]), "下一个提醒 %s %s", when, h >= 0 ? tasks::At(h).title : "");
        } else {
            std::snprintf(rows[1], sizeof(rows[1]), "%s", "今天没有待提醒的事项");
        }
        std::snprintf(rows[2], sizeof(rows[2]), "未读消息 %d 条", store::UnreadTotal());
        std::snprintf(rows[3], sizeof(rows[3]), "新结果 %d 条%s", s.done_unread, s.working ? "，有任务进行中" : "");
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
        Title("ANet 网络");
        NetStatus st{};
        if (env.net_status) env.net_status(&st);
        char values[kRowsN][48];
        std::snprintf(values[0], sizeof(values[0]), "%s", st.identity[0] ? (st.registered ? st.identity : "注册中") : "生成中");
        std::snprintf(values[1], sizeof(values[1]), "%s", st.path ? st.path : "离线");
        std::snprintf(values[2], sizeof(values[2]), "%s", st.home[0] ? st.home : "未配对");
        std::snprintf(values[3], sizeof(values[3]), "%d 次 · 网络 %d", st.calls_today, st.calls_network);
        std::snprintf(values[4], sizeof(values[4]), "%d 位", store::ContactCount());
        uint32_t used = 0, total = 0;
        store::Usage(&used, &total);
        std::snprintf(values[5], sizeof(values[5]), "%lu / %lu KB", static_cast<unsigned long>(used),
                      static_cast<unsigned long>(total));
        static constexpr const char* kLabels[kRowsN] = {"本卡身份", "连接方式", "本地节点", "今日调用", "联系人", "存储"};
        for (int i = first_; i < std::min(Rows(), first_ + Visible()); ++i) {
            const Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, kLabels[i], gfx::kWhite);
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

void Init(const Env& e) { env = e; }

ui::Page* MessagesPage() { return &messages_page; }
ui::Page* ContactsPage() { return &contacts_page; }
ui::Page* TodayPage() { return &today_page; }
ui::Page* NetworkPage() { return &network_page; }

bool IsSocialPage(const ui::Page* p) {
    return p == &messages_page || p == &conversation_page || p == &quick_page || p == &request_page ||
           p == &answer_page || p == &contacts_page || p == &contact_page || p == &add_contact_page ||
           p == &today_page || p == &network_page;
}

bool VoiceTarget(const ui::Page* top, char* aid, size_t size) {
    const char* peer = top == &conversation_page ? conversation_page.Peer()
                       : top == &contact_page    ? contact_page.Peer()
                                                 : nullptr;
    if (!peer || !peer[0]) return false;
    std::snprintf(aid, size, "%s", peer);
    return true;
}

void VoiceRecorded(const char* aid, const char* id, uint32_t ms, const char* transcript) {
    store::Message m = Outgoing(aid, store::Kind::kVoice, transcript ? transcript : "");
    std::snprintf(m.id, sizeof(m.id), "%s", id);
    m.voice_ms = static_cast<uint16_t>(std::min<uint32_t>(ms, 65535));
    Send(m);
}

void Received(const store::Message& message) {
    if (store::FindContact(message.peer) < 0) return;   // only contacts reach the card
    store::Append(message);
    fx::Play(fx::Cue::kNotice);
}

void Receipt(const char* peer, const char* id, store::State state) { store::SetState(peer, id, state); }

int QuickCount() { return quick_count; }
const char* QuickAt(int index) { return index >= 0 && index < quick_count ? quick[index] : ""; }

void SetQuick(const char* const* phrases, int count) {
    quick_count = std::min(count, static_cast<int>(sizeof(quick) / sizeof(quick[0])));
    for (int i = 0; i < quick_count; ++i) std::snprintf(quick[i], sizeof(quick[i]), "%s", phrases[i]);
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
