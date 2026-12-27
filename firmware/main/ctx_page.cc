#include "ctx.h"
#include "ctx_page.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <esp_timer.h>

#include "assets/fonts.h"
#include "fx.h"
#include "gfx.h"
#include "hw.h"
#include "i18n.h"
#include "look.h"
#include "mind.h"
#include "power.h"
#include "readfont.h"

namespace ctx {
namespace {

std::atomic<bool> page_changed{false};

// ---- pages ----------------------------------------------------------------------------------------------------------------------------------
using ui::Rect;

void Button(const Rect& r, const char* text, bool selected, gfx::Color color = look::kFg) {
    look::Card(r.x, r.y, r.w, r.h, selected);
    gfx::TextCentered(kFontSmall, r.x + r.w / 2, r.y + (r.h - kFontSmall.height) / 2, text, color);
}

const char* Permanent() { return T("All programs of this user there read what is not private.", "此用户的所有程序均可读取非私密的记忆。"); }

// A new computer asks: once, and one key is enough. Or a program wants to change what did not come from a program. Nothing is given but by a key of a hand.
class AskPage : public ui::Page {
public:
    const char* Name() const override { return "ctx-ask"; }
    gfx::Color Background() const override { return look::kBg; }
    uint32_t IdleTimeoutMs() const override { return 65000; }
    void Enter() override { Next(); }
    void Leave() override { if (open_) Close(false, Term::kOnce); }
    bool Update(float) override {
        Wish w;
        if (Waiting(&w)) {
            if (open_ && !std::memcmp(&w, &wish_, sizeof(w))) return false;
            wish_ = w; Reset();
            return true;
        }
        if (open_) { open_ = false; ui::Pop(); }       // the time is over
        return false;
    }
    void Draw() override {
        char line[140];
        const int w = gfx::kWidth - 2 * look::kInset;
        if (New()) {
            gfx::Text(readfont::Get(), look::kInset, 5, T("Allow this computer?", "允许这台电脑使用记忆？"), look::kMuted);
            gfx::TextFit(readfont::Get(), look::kInset, 30, wish_.computer, w, look::kFg);
            if (wish_.cable) std::snprintf(line, sizeof(line), "%s", T("AI programs there read what is not private and add to it", "电脑上的 AI 工具可读取非私密内容，并记下新内容"));
            else std::snprintf(line, sizeof(line), T("The computer has to show the number %04d", "电脑上应显示相同的编号 %04d"), wish_.number);
            gfx::TextFit(kFontSmall, look::kInset, 57, line, w, look::kMuted);
            Button(FocusRect(0), T("Always allow", "始终允许"), focus == 0);
            Button(FocusRect(1), T("Today", "仅今天"), focus == 1);
            Button(FocusRect(2), T("This time", "仅这次"), focus == 2);
            Button(FocusRect(3), T("No", "不允许"), focus == 3, look::kMuted);
            return;
        }
        std::snprintf(line, sizeof(line), T("%s on %s wants to change:", "%2$s 上的 %1$s 要更改或去掉："), wish_.app, wish_.computer);
        gfx::TextFit(kFontSmall, look::kInset, 8, line, w, look::kMuted);
        gfx::TextWrap(readfont::Get(), look::kInset, 30, w, wish_.reason, look::kFg, 3, 24);
        Button(FocusRect(0), T("Allow", "允许"), focus == 0);
        Button(FocusRect(1), T("No", "不允许"), focus == 1, look::kMuted);
    }
    int FocusCount() const override { return New() ? 4 : 2; }
    Rect FocusRect(int i) const override {
        const int w = gfx::kWidth - 2 * look::kInset, third = (w - 16) / 3, half = (w - 8) / 2;
        if (!New()) return {look::kInset + i * (half + 8), 126, half, 36};
        return i == 0 ? Rect{look::kInset, 80, w, 40} : Rect{look::kInset + (i - 1) * (third + 8), 128, third, 34};
    }
    void Activate(int i) override {
        if (esp_timer_get_time() - since_ < 700000) return;      // a press meant for the page before gives nothing away
        const bool yes = i < (New() ? 3 : 1);
        if (yes && !mind::ByHand()) { std::printf("HC ctx: a key of the console does not count\n"); return; }
        Close(yes, i == 0 ? Term::kAlways : i == 1 ? Term::kDay : Term::kOnce);
        if (yes) { fx::Play(fx::Cue::kDone); if (New()) ui::Toast(i == 0 ? T("Allowed. See Settings, Second brain", "已允许，可在 设置 → 第二大脑 中移除") : T("Allowed", "已允许")); }
        ui::Pop();
    }
private:
    bool New() const { return wish_.need == Need::kPair; }
    void Next() { if (Waiting(&wish_)) Reset(); else open_ = false; }
    void Reset() { open_ = true; since_ = esp_timer_get_time(); ui::SetFocus(this, New() ? 0 : 1); }
    void Close(bool yes, Term term) { open_ = false; Answer(yes, term); page_changed = true; }
    Wish wish_{};
    bool open_ = false;
    int64_t since_ = 0;
};
AskPage ask_page;

// The code for a computer without a cable.
class CodePage : public ui::Page {
public:
    const char* Name() const override { return "ctx-code"; }
    gfx::Color Background() const override { return look::kBg; }
    bool CursorVisible() const override { return false; }
    uint32_t IdleTimeoutMs() const override { return 185000; }
    void Enter() override { if (Allowed()) NewCode(code_); else code_[0] = 0; }
    void Removed() override { NoCode(); std::memset(code_, 0, sizeof(code_)); }
    void Draw() override {
        look::Header(T("Connect a computer", "连接一台电脑"));
        const int w = gfx::kWidth - 2 * look::kInset;
        if (!code_[0]) { gfx::TextWrap(readfont::Get(), look::kInset, 44, w, T("Allow this network first. Over the cable no code is needed: plug the card in.", "请先打开“经 Wi-Fi”。使用 USB 线时不需要代码，插上即可。"), look::kFg, 4, 26); return; }
        for (int i = 0; i < 4; ++i) { char four[5]; std::snprintf(four, sizeof(four), "%.4s", code_ + 4 * i); gfx::Text(kFontTitle, look::kInset + i * 76, 48, four, look::kFg); }
        gfx::TextWrap(kFontSmall, look::kInset, 96, w, T("On the computer: anet_context.py pair, a space, this code. Good for three minutes and one try.", "在电脑上输入 anet_context.py pair，空格，再输入此码。三分钟内有效，只能试一次。"), look::kMuted, 3, 20);
    }
private:
    char code_[kCode + 1] = "";
};
CodePage code_page;

#ifdef CTX_DIRECT      // plain HTTP, for programs that take an address only. Not in the image of the card: a memory does not go over the air unencrypted
class DirectPage : public ui::Page {
public:
    const char* Name() const override { return "ctx-direct"; }
    gfx::Color Background() const override { return look::kBg; }
    void Enter() override { shown_ = false; }
    void Draw() override {
        look::Header(T("Direct address", "直接访问地址"));
        const int w = gfx::kWidth - 2 * look::kInset;
        if (DirectOn() && shown_) {
            char ip[16] = "-", line[60], t[27];
            hw::NetIp(ip, sizeof(ip));
            std::snprintf(line, sizeof(line), "http://%s:%u/mcp", ip, kPort);
            gfx::Text(kFontSmall, look::kInset, 36, line, look::kFg);
            Token(t);
            std::snprintf(line, sizeof(line), "%.13s", t);
            gfx::Text(readfont::Get(), look::kInset, 60, line, look::kFg);
            gfx::Text(readfont::Get(), look::kInset, 84, t + 13, look::kFg);
            std::memset(t, 0, sizeof(t));
        } else gfx::TextWrap(kFontSmall, look::kInset, 36, w, T("Not encrypted: anybody in the same network can read along what is asked and answered. Use the program anet_context.py where you can.", "内容不加密：同一网络中的其他人可以读到提问与回答。能使用 anet_context.py 时，请使用该程序。"), look::kMuted, 4, 20);
        for (int i = 0; i < FocusCount(); ++i) Button(FocusRect(i), i == 0 ? (DirectOn() ? T("Turn off", "关闭") : T("Turn on all the same", "仍然打开")) : shown_ ? T("Hide", "隐藏") : T("Show address", "显示地址"), focus == i);
    }
    int FocusCount() const override { return DirectOn() ? 2 : 1; }
    Rect FocusRect(int i) const override { const int half = (gfx::kWidth - 2 * look::kInset - 8) / 2; return {look::kInset + i * (half + 8), 126, half, 36}; }
    void Activate(int i) override {
        if (!mind::ByHand()) return;
        if (i == 0) { SetDirect(!DirectOn()); shown_ = false; focus = 0; } else shown_ = !shown_;
        ui::RequestFullRedraw();
    }
private:
    bool shown_ = false;
};
DirectPage direct_page;
#endif

void When(uint32_t at, char* out, size_t n) {
    const time_t t = at;
    struct tm d;
    if (!at || !localtime_r(&t, &d)) std::snprintf(out, n, "-"); else std::strftime(out, n, "%m-%d %H:%M", &d);
}

class ComputerPage : public ui::Page {
public:
    const char* Name() const override { return "ctx-computer"; }
    gfx::Color Background() const override { return look::kBg; }
    void Open(int computer, const Computer& c) { at_ = computer; c_ = c; sure_ = false; focus = 0; ui::Push(this); }
    void Draw() override {
        const int w = gfx::kWidth - 2 * look::kInset;
        char line[90], day[16];
        look::Header(c_.name);
        When(c_.seen, day, sizeof(day));
        std::snprintf(line, sizeof(line), T("%s · last used %s", "%s · 最近使用 %s"), Terms(c_), day);
        gfx::TextFit(kFontSmall, look::kInset, 32, line, w, look::kFg);
        gfx::TextWrap(kFontSmall, look::kInset, 50, w, Permanent(), look::kMuted, 2, 18);
        const Rect r = FocusRect(0);
        look::Card(r.x, r.y, r.w, r.h, focus == 0);
        gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, T("Private ones too", "也可读取私密内容"), look::kFg);
        look::Switch(r.Right() - 12 - look::kSwitchW, r.y + (r.h - look::kSwitchH) / 2, c_.flags & kPrivateToo);
        Button(FocusRect(1), sure_ ? T("Press again to remove", "再按一次即移除") : T("Remove", "移除这台电脑"), focus == 1, sure_ ? look::kPrimary : look::kFg);
    }
    int FocusCount() const override { return 2; }
    Rect FocusRect(int i) const override { return {look::kInset, 90 + i * 39, gfx::kWidth - 2 * look::kInset, 34}; }
    void Activate(int i) override {
        if (i == 0) {
            if (!mind::ByHand()) return;
            c_.flags ^= kPrivateToo;
            SetPrivate(at_, c_.flags & kPrivateToo);
        } else if (!sure_) sure_ = true;
        else { Remove(at_); ui::Pop(); }
        page_changed = true;
        ui::RequestFullRedraw();
    }
    static const char* Terms(const Computer& c) { return c.term == Term::kDay ? T("Today", "仅今天") : c.term == Term::kOnce ? T("This time", "仅这次") : c.flags & kByItself ? T("Let in by itself, cable only", "自动允许，仅经 USB") : T("Always allowed", "始终允许"); }
private:
    int at_ = 0;
    bool sure_ = false;
    Computer c_{};
};
ComputerPage computer_page;

// What happens when an unknown computer is on the cable.
class UsbPage : public ui::Page {
public:
    const char* Name() const override { return "ctx-usb"; }
    gfx::Color Background() const override { return look::kBg; }
    void Enter() override { for (int i = 0; i < 3; ++i) if (kOrder[i] == GetSettings().usb) focus = i; }
    void Draw() override {
        look::Header(T("Over USB", "经 USB 线使用"));
        for (int i = 0; i < 3; ++i) {
            const Rect r = FocusRect(i);
            look::Card(r.x, r.y, r.w, r.h, focus == i);
            gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, Label(kOrder[i]), look::kFg);
            if (GetSettings().usb == kOrder[i]) gfx::TextRight(kFontSmall, r.Right() - 12, r.y + (r.h - kFontSmall.height) / 2, "\x05", look::kFg);
        }
        gfx::TextWrap(kFontSmall, look::kInset, 130, gfx::kWidth - 2 * look::kInset, T("Every computer: whoever plugs the card in reads all that is not private.", "所有电脑：把卡片插到任何电脑上，那里的程序都能读取非私密的记忆。"), look::kMuted, 2, 18);
    }
    int FocusCount() const override { return 3; }
    Rect FocusRect(int i) const override { return {look::kInset, 32 + i * 32, gfx::kWidth - 2 * look::kInset, 29}; }
    void Activate(int i) override {
        if (kOrder[i] != Usb::kOff && !mind::ByHand()) return;
        SetUsb(kOrder[i]);
        page_changed = true;
        ui::Pop();
    }
    static const char* Label(Usb u) { return u == Usb::kAsk ? T("Ask for each new computer", "新电脑先询问一次") : u == Usb::kAll ? T("Every computer, without asking", "所有电脑，不再询问") : T("Off", "关闭"); }
private:
    static constexpr Usb kOrder[3] = {Usb::kAsk, Usb::kOff, Usb::kAll};
};
UsbPage usb_page;

class UsesPage : public ui::Page {
public:
    const char* Name() const override { return "ctx-uses"; }
    gfx::Color Background() const override { return look::kBg; }
    bool CursorVisible() const override { return false; }
    void Enter() override { n_ = Uses(u_, kUses); focus = 0; }
    void Draw() override {
        look::Header(T("Last uses", "最近的使用"));
        if (!n_) gfx::Text(kFontSmall, look::kInset, 42, T("Nothing yet", "还没有"), look::kMuted);
        for (int i = 0; i < kPage && focus * kPage + i < n_; ++i) {
            const Use& u = u_[focus * kPage + i];
            char day[16], line[100];
            When(u.at, day, sizeof(day));
            const char* const what = u.what == 'r' ? T("read", "读取") : u.what == 'w' ? T("added", "记下") : u.what == 'c' ? T("changed", "更改") : u.what == 'k' ? T("copied to a folder", "复制到文件夹") : T("removed", "去掉");
            if (u.what == 'k') std::snprintf(line, sizeof(line), T("%s  %s · %s: %d · %s", "%s  %s · %s %d 条 · %s"), day, u.app, what, u.many, u.computer);
            else
            std::snprintf(line, sizeof(line), T("%s  %s · %s %d x · %s", "%s  %s · %s %d 次 · %s"), day, u.app, what, u.times, u.computer);
            gfx::TextFit(kFontSmall, look::kInset, 34 + i * 22, line, gfx::kWidth - 2 * look::kInset, look::kFg);
        }
    }
    int FocusCount() const override { return std::max(1, (n_ + kPage - 1) / kPage); }
    Rect FocusRect(int i) const override { return {0, 30 + i, gfx::kWidth, 140}; }
private:
    static constexpr int kPage = 6;
    Use u_[kUses];
    int n_ = 0;
};
UsesPage uses_page;

class MainPage : public ui::Page {
public:
    const char* Name() const override { return "ctx"; }
    gfx::Color Background() const override { return look::kBg; }
    void Enter() override { Load(); }
    bool Update(float) override {
        bool again = false;
        if (page_changed.exchange(false)) { Load(); again = true; }
        first_ = std::clamp(first_, std::max(0, focus - kVisible + 1), focus);
        if (first_ != drawn_) { drawn_ = first_; again = true; }
        return again;
    }
    void Draw() override {
        look::Header(T("Second brain", "第二大脑"));
        for (int i = first_; i < std::min(FocusCount(), first_ + kVisible); ++i) {
            const Rect r = FocusRect(i);
            look::Card(r.x, r.y, r.w, r.h, focus == i);
            const char* big = "";
            char small[90] = "";
            int on = -1, pc = -1;
            const auto say = [&](const char* b, const char* t) { big = b; std::snprintf(small, sizeof(small), "%s", t); };
            switch (What(i, &pc)) {
                case kOn: say(T("For AI programs", "供 AI 工具使用"), set_.on ? T("only on computers that were allowed", "仅限已允许的电脑") : T("off: nobody reads anything", "已关闭：任何程序都不能读取")); on = set_.on; break;
                case kUsb: say(T("Over USB", "经 USB 线"), UsbPage::Label(set_.usb)); break;
                case kLan: big = T("Over Wi-Fi", "经 Wi-Fi"); std::snprintf(small, sizeof(small), here_[0] ? T("in the network %s", "当前网络 %s") : "%s", here_[0] ? here_ : T("no network now", "目前没有连接网络")); on = allowed_; break;
                case kUsesRow: say(T("Last uses", "最近的使用"), T("which program, when", "哪个程序，什么时间")); break;
                case kCodeRow: say(T("Connect without a cable", "不用线连接电脑"), T("with a code, in this Wi-Fi", "在当前 Wi-Fi 中，输入一次性代码")); break;
#ifdef CTX_DIRECT
                case kDirectRow: say(T("Direct address", "直接访问地址"), direct_ ? T("on, not encrypted", "已打开，不加密") : T("off", "已关闭")); break;
#endif
                default: { char day[16]; When(pcs_[pc].seen, day, sizeof(day)); big = pcs_[pc].name; std::snprintf(small, sizeof(small), "%s · %s", ComputerPage::Terms(pcs_[pc]), day); }
            }
            gfx::TextFit(readfont::Get(), r.x + 12, r.y + 1, big, r.w - 60, look::kFg);
            gfx::TextFit(kFontSmall, r.x + 12, r.y + 26, small, r.w - 60, look::kFaint);
            if (on >= 0) look::Switch(r.Right() - 12 - look::kSwitchW, r.y + (r.h - look::kSwitchH) / 2, on);
        }
    }
    int FocusCount() const override { return kRows + n_; }
    Rect FocusRect(int i) const override { return {8, 32 + (i - first_) * 46, gfx::kWidth - 16, 43}; }
    void Activate(int i) override {
        int pc = -1;
        switch (What(i, &pc)) {
            case kOn: if (!set_.on && !mind::ByHand()) return; SetOn(!set_.on); Settle(); break;
            case kUsb: ui::Push(&usb_page); return;
            case kLan: if (!mind::ByHand()) return; if (!here_[0]) ui::Toast(T("No network", "网络未连接"), true); else AllowHere(!allowed_); break;
            case kUsesRow: ui::Push(&uses_page); return;
            case kCodeRow: ui::Push(&code_page); return;
#ifdef CTX_DIRECT
            case kDirectRow: ui::Push(&direct_page); return;
#endif
            default: computer_page.Open(at_[pc], pcs_[pc]); return;
        }
        Load();
        ui::RequestFullRedraw();
    }
private:
    static constexpr int kVisible = 3;
    // The computers stand after the three switches.
    enum Row { kOn, kUsb, kLan, kUsesRow, kCodeRow,
#ifdef CTX_DIRECT
               kDirectRow,
#endif
               kRows, kPc };
    Row What(int i, int* pc) const { if (i < 3) return static_cast<Row>(i); if (i < 3 + n_) { *pc = i - 3; return kPc; } return static_cast<Row>(i - n_); }
    void Load() { n_ = Computers(pcs_, kComputers, at_); set_ = GetSettings(); direct_ = DirectOn(); allowed_ = Allowed(); if (!Here(here_)) here_[0] = 0; focus = std::min(focus, FocusCount() - 1); }
    Computer pcs_[kComputers];
    Settings set_{};
    int at_[kComputers], n_ = 0, first_ = 0, drawn_ = -1;
    bool direct_ = false, allowed_ = false;
    char here_[33] = "";
};
MainPage main_page;

}  // namespace

void PagesChanged() { page_changed = true; }

void Ask() {
    if (!Waiting(nullptr) || ui::Contains(&ask_page)) return;
    if (!power::ScreenOn()) power::RequestWake(power::Reason::kNotify);
    fx::Play(fx::Cue::kNotice);
    ui::Push(&ask_page);
}

ui::Page* Page() { return &main_page; }
bool IsPage(const ui::Page* p) { return p == &ask_page || p == &code_page || p == &computer_page || p == &usb_page || p == &uses_page || p == &main_page; }
bool Secret() { return ui::Contains(&ask_page) || ui::Contains(&code_page); }

}  // namespace ctx
