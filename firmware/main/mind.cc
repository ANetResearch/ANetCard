#include "mind.h"

#include <algorithm>
#include <cstdarg>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <unistd.h>

#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs.h>

#include "assets/fonts.h"
#include "fx.h"
#include "gfx.h"
#include "hw.h"
#include "i18n.h"
#include "island.h"
#include "json.h"
#include "look.h"
#include "monocypher.h"
#include "pager.h"
#include "power.h"
#include "readfont.h"
#include "store.h"

namespace mind {
namespace {

constexpr char kFile[] = "/store/mind.log";
constexpr char kBackup[] = "/sdcard/ANET/MIND.BAK";
constexpr char kSpace[] = "mind";

SemaphoreHandle_t lock = nullptr;
Vault* vault = nullptr;
std::atomic<bool> learning{true};
std::atomic<bool> changed{true};         // the page reads again
std::atomic<bool> unsaved{false};        // the backup is behind

struct Freed { void operator()(void* p) const { std::free(p); } };
template <class T> std::unique_ptr<T, Freed> Room(size_t n = 1) { return std::unique_ptr<T, Freed>(static_cast<T*>(std::calloc(n, sizeof(T)))); }

// The vault with the store mounted, for one piece of work.
void Chance(uint8_t* out, size_t n) { esp_fill_random(out, n); }

class Hold {
public:
    Hold() {
        if (!lock) return;
        xSemaphoreTakeRecursive(lock, portMAX_DELAY);
        store::Pin(true);
        if (!store::Available()) return;
        if (!vault) vault = new (std::nothrow) Vault;
        if (!vault) return;
        if (!vault->Ready()) {
            uint8_t key[32];
            if (Key(key)) vault->Open(kFile, key, Chance);
            crypto_wipe(key, sizeof(key));
        }
        ok = vault->Ready();
    }
    ~Hold() {
        if (!lock) return;
        store::Pin(false);
        xSemaphoreGiveRecursive(lock);
    }
    bool ok = false;

    static bool Key(uint8_t key[32]) {
        nvs_handle_t h;
        if (nvs_open(kSpace, NVS_READWRITE, &h) != ESP_OK) return false;
        size_t n = 32;
        esp_err_t r = nvs_get_blob(h, "key", key, &n);
        if (r == ESP_ERR_NVS_NOT_FOUND) {
            Chance(key, 32);
            r = nvs_set_blob(h, "key", key, 32);
            if (r == ESP_OK) r = nvs_commit(h);
            n = 32;
        }
        nvs_close(h);
        return r == ESP_OK && n == 32;
    }
};

uint32_t Now() { return hw::TimeValid() ? static_cast<uint32_t>(time(nullptr)) : 0; }

const char* KindLabel(Kind k) {
    switch (k) {
        case Kind::kFact: return T("Fact", "事实");
        case Kind::kLike: return T("Likes", "喜好");
        case Kind::kChoice: return T("Decision", "决定");
        case Kind::kPerson: return T("People", "人");
        case Kind::kWork: return T("Work", "项目");
        case Kind::kView: return T("View", "想法");
        case Kind::kEvent: return T("Event", "经历");
        case Kind::kThread: return T("Open", "未了");
        default: return T("Words", "原话");
    }
}
const char* SensLabel(Sens s) { return s == Sens::kOpen ? T("Open", "公开") : s == Sens::kPrivate ? T("Private", "私密") : T("Sealed", "封存"); }

Vault::Added Put(Memory* m) {
    Hold h;
    if (!h.ok) return Vault::Added::kFailed;
    if (vault->GetStats().bytes > kMaxFile * 3 / 4 && vault->GetStats().gone > 40) vault->Tidy();
    const auto r = vault->Add(m);
    if (r == Vault::Added::kNew || r == Vault::Added::kBetter) { changed = true; unsaved = true; }
    return r;
}

// ---- who may read ------------------------------------------------------------------------------------------------------------------------
struct Grant { char app[25]; char token[9]; int64_t until; Sens most; bool write; int reads; };
constexpr int kGrants = 3;
Grant grants[kGrants] = {};
constexpr int kMinutes = 60;

enum class Answer : int { kNone, kOpenOnly, kWithPrivate, kNo };
struct Wish { char app[25]; char reason[97]; bool write; };
Wish wish{};
std::atomic<bool> wish_waits{false};
std::atomic<int> wish_answer{0};
std::atomic<bool> wish_shown{false};
std::atomic<uint32_t> cable_key{0};       // when the console last pressed a key, ms
#ifdef ANET_TEST_BUILD
constexpr bool kTest = true;              // for the bench only: console keys count, the console shows and changes memories; `hello` says so
#else
constexpr bool kTest = false;
#endif
uint32_t NowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000) | 1; }
bool ByHand() { const uint32_t t = cable_key.load(); return kTest || !t || NowMs() - t > 2000; }

Grant* ByToken(const char* token) {
    const int64_t now = esp_timer_get_time();
    for (Grant& g : grants) if (g.token[0] && g.until > now && std::strcmp(g.token, token) == 0) return &g;
    return nullptr;
}

// ---- the cable ---------------------------------------------------------------------------------------------------------------------------
struct Out {
    char* text; size_t size; int n = 0;
    void Add(const char* f, ...) __attribute__((format(printf, 2, 3))) {
        if (n < 0 || n >= static_cast<int>(size)) return;
        va_list a; va_start(a, f);
        const int k = std::vsnprintf(text + n, size - n, f, a);
        va_end(a);
        n = k < 0 || n + k >= static_cast<int>(size) ? static_cast<int>(size) : n + k;
    }
    void String(const char* name, const char* value) {
        Add(",\"%s\":\"", name);
        const int k = n < static_cast<int>(size) ? json::Escape(value, text + n, size - n) : -1;
        n = k < 0 ? static_cast<int>(size) : n + k;
        Add("\"");
    }
};

void SendMemory(long i, const Memory& m) {
    auto line = Room<char>(1900);
    if (!line) return;
    Out o{line.get(), 1900};
    o.Add("@M {\"i\":%ld,\"m\":{\"id\":%lu,\"at\":%lu,\"kind\":\"%s\",\"sens\":\"%s\"", i, static_cast<unsigned long>(m.id), static_cast<unsigned long>(m.at), KindName(m.kind), SensName(m.sens));
    o.String("text", m.text);
    if (m.why[0]) o.String("why", m.why);
    o.String("from", m.source);
    o.Add("}}\n");
    if (o.n < 1900) std::fputs(line.get(), stdout);
}

void Fail(long i, const char* why) { std::printf("@M {\"i\":%ld,\"ok\":0,\"why\":\"%s\"}\n", i, why); }

void Serve(const char* text) {
    const json::Value v = json::Parse(text, std::strlen(text));
    double num = 0;
    const long i = v.Get("i").Num(&num) ? static_cast<long>(num) : 0;
    char op[12] = "", token[12] = "";
    v.Get("op").Str(op, sizeof(op));
    v.Get("t").Str(token, sizeof(token));
    if (std::strcmp(op, "hello") == 0) {
        Vault::Stats s = GetStats();
        const Grant* g = ByToken(token);
        std::printf("@M {\"i\":%ld,\"ok\":1,\"v\":1,\"living\":%d,\"newest\":%lu,\"left\":%d,\"screen\":%d,\"test\":%d}\n", i, s.living, static_cast<unsigned long>(s.newest),
                    g ? static_cast<int>((g->until - esp_timer_get_time()) / 1000000) : 0, power::ScreenOn(), kTest);
        return;
    }
    if (std::strcmp(op, "ask") == 0) {
        if (wish_waits.exchange(true)) return Fail(i, "busy");
        v.Get("app").Str(wish.app, sizeof(wish.app));
        v.Get("for").Str(wish.reason, sizeof(wish.reason));
        if (!wish.app[0]) std::snprintf(wish.app, sizeof(wish.app), "%s", T("A computer", "一台电脑"));
        wish.write = v.Get("write").Num(&num) && num > 0;
        wish_answer = 0;
        wish_shown = false;
        const int64_t end = esp_timer_get_time() + 60 * 1000000LL;
        for (int n = 0; !wish_answer.load() && esp_timer_get_time() < end; ++n) {
            // Asked again until the page stands: the page of the question before may still be sliding out.
            if (n % 10 == 0 && !wish_shown.load()) { ui::PostCommand("mindask"); ui::Wake(); }
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        const auto a = static_cast<Answer>(wish_answer.exchange(static_cast<int>(Answer::kNo)));
        if (a != Answer::kOpenOnly && a != Answer::kWithPrivate) { wish_waits = false; ui::Wake(); return Fail(i, a == Answer::kNo ? "refused" : "no answer"); }
        Grant* g = &grants[0];
        for (Grant& o : grants) if (std::strcmp(o.app, wish.app) == 0) { g = &o; break; } else if (o.until < g->until) g = &o;
        *g = {};
        std::snprintf(g->app, sizeof(g->app), "%s", wish.app);
        std::snprintf(g->token, sizeof(g->token), "%08lx", static_cast<unsigned long>(esp_random()));
        g->until = esp_timer_get_time() + kMinutes * 60 * 1000000LL;
        g->most = a == Answer::kWithPrivate ? Sens::kPrivate : Sens::kOpen;
        g->write = wish.write;
        wish_waits = false;
        std::printf("@M {\"i\":%ld,\"ok\":1,\"t\":\"%s\",\"minutes\":%d,\"sens\":\"%s\",\"write\":%d}\n", i, g->token, kMinutes, SensName(g->most), g->write);
        return;
    }
    Grant* g = ByToken(token);
    if (!g) return Fail(i, "ask first");
    if (std::strcmp(op, "bye") == 0) {
        *g = {};
        std::printf("@M {\"i\":%ld,\"ok\":1}\n", i);
        return;
    }
    Hold h;
    if (!h.ok) return Fail(i, "store");
    ++g->reads;
    if (std::strcmp(op, "list") == 0) {
        struct Pass { long i; uint32_t after; Sens most; int left, sent; uint32_t last; bool more; } p{i, 0, g->most, 25, 0, 0, false};
        if (v.Get("after").Num(&num)) p.after = static_cast<uint32_t>(num);
        if (v.Get("n").Num(&num)) p.left = std::clamp(static_cast<int>(num), 1, 100);
        const bool whole = vault->Each([](const Memory& m, void* a) {
            auto* p = static_cast<Pass*>(a);
            if (m.id <= p->after || m.sens > p->most) return true;
            if (!p->left) { p->more = true; return false; }
            SendMemory(p->i, m);
            --p->left; ++p->sent; p->last = m.id;
            return true;
        }, &p);
        std::printf("@M {\"i\":%ld,\"ok\":%d,\"n\":%d,\"last\":%lu,\"more\":%d}\n", i, whole, p.sent, static_cast<unsigned long>(p.last), p.more);
    } else if (std::strcmp(op, "find") == 0) {
        char q[300];
        if (!v.Get("q").Str(q, sizeof(q))) return Fail(i, "q");
        int n = v.Get("n").Num(&num) ? std::clamp(static_cast<int>(num), 1, 12) : 8;
        auto out = Room<Memory>(n);
        if (!out) return Fail(i, "memory");
        n = vault->Find(q, g->most, out.get(), n);
        for (int k = 0; k < n; ++k) SendMemory(i, out.get()[k]);
        std::printf("@M {\"i\":%ld,\"ok\":1,\"n\":%d}\n", i, n);
    } else if (std::strcmp(op, "add") == 0 || std::strcmp(op, "forget") == 0) {
        if (!g->write) return Fail(i, "read only");
        double id = 0;
        v.Get("id").Num(&id);
        auto m = Room<Memory>(2);
        if (!m) return Fail(i, "memory");
        // A tool changes only what it is allowed to see.
        if (id > 0 && (!vault->Get(static_cast<uint32_t>(id), m.get() + 1) || (m.get() + 1)->sens > g->most)) return Fail(i, "no such memory");
        if (op[0] == 'f') {
            if (id <= 0 || !vault->Forget(static_cast<uint32_t>(id))) return Fail(i, "no such memory");
            changed = unsaved = true;
            std::printf("@M {\"i\":%ld,\"ok\":1}\n", i);
            return;
        }
        char word[16] = "";
        Memory* n = m.get();
        if (!v.Get("text").Str(n->text, sizeof(n->text)) || !n->text[0]) return Fail(i, "text of at most 480 bytes");
        if (v.Get("why").ok() && !v.Get("why").Str(n->why, sizeof(n->why))) return Fail(i, "why of at most 240 bytes");
        v.Get("kind").Str(word, sizeof(word));
        if (!KindFrom(word, &n->kind)) n->kind = Kind::kFact;
        word[0] = 0;
        v.Get("sens").Str(word, sizeof(word));
        if (!SensFrom(word, &n->sens)) n->sens = Sens::kOpen;
        n->at = Now();
        std::snprintf(n->source, sizeof(n->source), "tool %s", g->app);
        Vault::Added r;
        if (id > 0) {
            n->replaces = static_cast<uint32_t>(id);
            n->sens = std::max(n->sens, (m.get() + 1)->sens);
            r = vault->Replace(n) ? Vault::Added::kBetter : Vault::Added::kFailed;
        } else {
            r = vault->Add(n);
        }
        if (r == Vault::Added::kFailed || r == Vault::Added::kFull) return Fail(i, r == Vault::Added::kFull ? "full" : "store");
        if (r != Vault::Added::kSame) changed = unsaved = true;
        std::printf("@M {\"i\":%ld,\"ok\":1,\"id\":%lu,\"was\":\"%s\"}\n", i, static_cast<unsigned long>(r == Vault::Added::kSame ? 0 : n->id),
                    r == Vault::Added::kSame ? "known" : r == Vault::Added::kBetter ? "renewed" : "new");
    } else {
        Fail(i, "op");
    }
}

// ---- pages -------------------------------------------------------------------------------------------------------------------------------
using ui::Rect;

void When(uint32_t at, char* out, size_t size) {
    if (!at) { std::snprintf(out, size, "%s", T("Time unknown", "时间未知")); return; }
    const time_t t0 = at;
    struct tm t;
    localtime_r(&t0, &t);
    std::snprintf(out, size, "%04d-%02d-%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
}

// A tool asks to be let in.
class AskPage : public ui::Page {
public:
    const char* Name() const override { return "mind-ask"; }
    gfx::Color Background() const override { return look::kBg; }
    uint32_t IdleTimeoutMs() const override { return 65000; }
    // `open_`: the page may be taken off the stack late, when the next question already waits; leaving answers only the question it was opened for.
    void Enter() override { focus = 0; open_ = wish_shown = true; since_ = esp_timer_get_time(); }
    void Leave() override { if (open_) Say(Answer::kNo); }
    bool Update(float) override {
        if (open_ && !wish_waits.load()) { open_ = false; ui::Pop(); }      // the other side gave up
        return false;
    }
    void Draw() override {
        char title[80];
        std::snprintf(title, sizeof(title), wish.write ? T("%s asks to read and add memories", "%s 想读取并写入你的记忆") : T("%s asks to read your memories", "%s 想读取你的记忆"), wish.app);
        gfx::TextWrap(readfont::Get(), look::kInset, 6, gfx::kWidth - 2 * look::kInset, title, look::kFg, 2, 24);
        if (wish.reason[0]) gfx::TextFit(kFontSmall, look::kInset, 56, wish.reason, gfx::kWidth - 2 * look::kInset, look::kMuted);
        const char* const rows[3] = {T("Open ones, for an hour", "只给公开的，一小时"), T("Private ones too, for an hour", "连同私密的，一小时"), T("No", "不给")};
        for (int i = 0; i < 3; ++i) {
            const Rect r = FocusRect(i);
            look::Card(r.x, r.y, r.w, r.h, focus == i);
            gfx::Text(kFontSmall, r.x + 12, r.y + (r.h - kFontSmall.height) / 2, rows[i], i == 2 ? look::kMuted : look::kFg);
        }
    }
    int FocusCount() const override { return 3; }
    Rect FocusRect(int i) const override { return {look::kInset, 78 + i * 31, gfx::kWidth - 2 * look::kInset, 27}; }
    void Activate(int i) override {
        if (esp_timer_get_time() - since_ < 700000) return;      // a press meant for the page before gives nothing away
        if (i < 2 && !ByHand()) { std::printf("HC mind ask: a key of the console does not count\n"); return; }
        Say(i == 0 ? Answer::kOpenOnly : i == 1 ? Answer::kWithPrivate : Answer::kNo);
        ui::Pop();
    }
private:
    void Say(Answer a) { open_ = false; wish_answer = static_cast<int>(a); }
    bool open_ = false;
    int64_t since_ = 0;
};
AskPage ask_page;

class OnePage : public ui::Page {
public:
    const char* Name() const override { return "memory"; }
    gfx::Color Background() const override { return look::kBg; }
    void Open(uint32_t id) {
        auto m = Room<Memory>();
        {
            Hold h;
            if (!m || !h.ok || !vault->Get(id, m.get())) return;
        }
        Show(*m);
        ui::Push(this);
    }
    bool Update(float dt) override { return body_.Update(dt); }
    void Draw() override {
        char right[40];
        When(at_, right, sizeof(right));
        look::Header(KindLabel(kind_), right);
        body_.Draw(look::kFg, 34, 3);
        gfx::Text(kFontSmall, look::kInset, 150, from_, look::kFaint);
        for (int i = 0; i < 2; ++i) {
            const Rect r = FocusRect(i);
            look::Card(r.x, r.y, r.w, r.h, focus == i);
            gfx::TextCentered(kFontSmall, r.x + r.w / 2, r.y + (r.h - kFontSmall.height) / 2, i == 0 ? SensLabel(sens_) : sure_ ? T("Press again", "再按一次") : T("Forget", "忘掉"), i && sure_ ? look::kPrimary : look::kFg);
        }
    }
    bool HandleKey(const hw::KeyEvent& e) override {
        if (!e.pressed) return false;
        if (e.key == hw::kKeyUp || e.key == hw::kKeyDown) { body_.Scroll(e.key == hw::kKeyUp ? -1 : 1); return true; }
        return false;
    }
    int FocusCount() const override { return 2; }
    Rect FocusRect(int i) const override { return {gfx::kWidth - look::kInset - (2 - i) * 78 + (i ? 4 : 0), 143, 74, 25}; }
    void Activate(int i) override {
        Hold h;
        if (!h.ok) return;
        if (i == 0) {
            auto m = Room<Memory>();
            if (!m || !vault->Get(id_, m.get())) return;
            m->sens = static_cast<Sens>((static_cast<int>(m->sens) + 1) % 3);
            m->replaces = id_;
            if (!vault->Replace(m.get())) { ui::Toast(T("Not saved", "没有保存"), true); return; }
            id_ = m->id;
            sens_ = m->sens;
        } else {
            if (!sure_) { sure_ = true; return; }
            if (vault->Forget(id_)) vault->Tidy();          // gone from the file too, not only from the list
            ui::Pop();
        }
        changed = unsaved = true;
    }
private:
    void Show(const Memory& m) {
        id_ = m.id; at_ = m.at; kind_ = m.kind; sens_ = m.sens; sure_ = false; focus = 0;
        auto text = Room<char>(kMaxText + kMaxWhy + 24);
        if (text) {
            std::snprintf(text.get(), kMaxText + kMaxWhy + 24, "%s%s%s", m.text, m.why[0] ? T("\nWhy: ", "\n因为：") : "", m.why);
            body_.SetText(text.get());
        }
        body_.SetAuto(true, false);
        std::snprintf(from_, sizeof(from_), "%.20s", m.source);
    }
    pager::Body body_;
    uint32_t id_ = 0, at_ = 0;
    Kind kind_{};
    Sens sens_{};
    bool sure_ = false;
    char from_[24] = "";
};
OnePage one_page;

// The key of the memory, to be written down once and kept in a safe place.
class CodePage : public ui::Page {
public:
    const char* Name() const override { return "mind-code"; }
    gfx::Color Background() const override { return look::kBg; }
    bool CursorVisible() const override { return false; }
    void Enter() override {
        uint8_t key[32];
        if (Hold::Key(key)) KeyToCode(key, code_);
        crypto_wipe(key, sizeof(key));
    }
    void Removed() override { crypto_wipe(code_, sizeof(code_)); }
    void Draw() override {
        look::Header(T("Recovery code", "恢复码"));
        for (int i = 0; i < 13 && code_[0]; ++i) {
            char four[5];
            std::snprintf(four, sizeof(four), "%.4s", code_ + i * 5);
            gfx::Text(readfont::Get(), look::kInset + (i % 4) * 76, 38 + (i / 4) * 25, four, look::kFg);
        }
        gfx::Text(kFontSmall, look::kInset, 150, T("Write it down. It opens the backup.", "抄下来收好，凭它才能打开备份"), look::kMuted);
    }
private:
    char code_[kCodeChars] = "";
};
CodePage code_page;

class ListPage : public ui::Page {
public:
    const char* Name() const override { return "memories"; }
    gfx::Color Background() const override { return look::kBg; }
    void Enter() override { Load(); }
    void Removed() override { std::free(rows_); rows_ = nullptr; count_ = 0; }
    bool Update(float) override {
        bool again = false;
        if (changed.exchange(false)) { Load(); again = true; }
        if (focus < first_) first_ = focus;
        if (focus >= first_ + kVisible) first_ = focus - kVisible + 1;
        first_ = std::clamp(first_, 0, std::max(0, Rows() - kVisible));
        if (first_ != drawn_) { drawn_ = first_; again = true; }
        return again;
    }
    void Draw() override {
        char right[24];
        std::snprintf(right, sizeof(right), T("%d kept", "%d 条"), living_);
        look::Header(T("Memory", "记忆"), right);
        for (int i = first_; i < std::min(Rows(), first_ + kVisible); ++i) Row(i, FocusRect(i));
        if (!count_) gfx::TextWrap(kFontSmall, look::kInset, 126, gfx::kWidth - 2 * look::kInset, T("Recordings and notes leave here what is worth keeping.", "录音与备忘里值得长期记住的，会留在这里"), look::kFaint, 2, 18);
    }
    int FocusCount() const override { return Rows(); }
    Rect FocusRect(int i) const override { return {8, 32 + (i - first_) * 46, gfx::kWidth - 16, 43}; }
    void Activate(int i) override {
        if (i < count_) { one_page.Open(rows_[i].id); return; }
        if (i == count_) { SetLearning(!Learning()); return; }
        ui::Push(&code_page);
    }
private:
    static constexpr int kVisible = 3;
#if CONFIG_IDF_TARGET_ESP32C6
    static constexpr int kMost = 40;
#else
    static constexpr int kMost = 300;
#endif
    struct Item { uint32_t id, at; Kind kind; Sens sens; char text[70]; };
    int Rows() const { return count_ + 2; }
    void Row(int i, const Rect& r) const {
        look::Card(r.x, r.y, r.w, r.h, focus == i);
        const int mid = r.y + (r.h - 20) / 2;
        if (i == count_) {
            gfx::Text(readfont::Get(), r.x + 12, mid, T("Keep by itself", "自动记住"), look::kFg);
            look::Switch(r.Right() - 12 - look::kSwitchW, r.y + (r.h - look::kSwitchH) / 2, Learning());
            return;
        }
        if (i == count_ + 1) {
            gfx::Text(readfont::Get(), r.x + 12, mid, T("Recovery code", "恢复码"), look::kFg);
            return;
        }
        const Item& m = rows_[i];
        gfx::TextFit(readfont::Get(), r.x + 12, r.y + 1, m.text, r.w - 24, look::kFg);
        char line[64], when[20];
        When(m.at, when, sizeof(when));
        std::snprintf(line, sizeof(line), "%s · %s", KindLabel(m.kind), when);
        gfx::Text(kFontSmall, r.x + 12, r.y + 26, line, look::kFaint);
        if (m.sens != Sens::kOpen) gfx::TextRight(kFontSmall, r.Right() - 12, r.y + 26, SensLabel(m.sens), look::kMuted);
    }
    void Load() {
        if (!rows_) rows_ = static_cast<Item*>(heap_caps_calloc(kMost, sizeof(Item), MALLOC_CAP_8BIT));
        count_ = 0;
        Hold h;
        if (!rows_ || !h.ok) return;
        living_ = vault->GetStats().living;
        struct Pass { ListPage* p; int skip; } p{this, std::max(0, living_ - kMost)};
        vault->Each([](const Memory& m, void* a) {
            auto* p = static_cast<Pass*>(a);
            if (p->skip-- > 0) return true;
            if (p->p->count_ >= kMost) return false;
            Item& i = p->p->rows_[p->p->count_++];
            i.id = m.id; i.at = m.at; i.kind = m.kind; i.sens = m.sens;
            int n = std::min<int>(std::strlen(m.text), sizeof(i.text) - 1);
            while (n > 0 && (static_cast<uint8_t>(m.text[n]) & 0xC0) == 0x80) --n;
            std::memcpy(i.text, m.text, n);
            i.text[n] = 0;
            return true;
        }, &p);
        std::reverse(rows_, rows_ + count_);     // the newest first
        focus = std::min(focus, std::max(0, Rows() - 1));
    }
    Item* rows_ = nullptr;
    int count_ = 0, living_ = 0, first_ = 0, drawn_ = -1;
};
ListPage list_page;

void SaveFlag(const char* name, uint8_t v) {
    nvs_handle_t h;
    if (nvs_open(kSpace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, name, v);
    nvs_commit(h);
    nvs_close(h);
}

}  // namespace

void Init() {
    lock = xSemaphoreCreateRecursiveMutex();
    nvs_handle_t h;
    uint8_t v = 1;
    if (nvs_open(kSpace, NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "learn", &v); nvs_close(h); }
    learning = v != 0;
}

bool Learning() { return learning.load(); }
void SetLearning(bool on) { learning = on; SaveFlag("learn", on); ui::RequestFullRedraw(); }

Vault::Stats GetStats() {
    Hold h;
    return h.ok ? vault->GetStats() : Vault::Stats{};
}

const char* KeepRules() {
    return "\nKEEP: 多年以后仍有用的、关于卡片主人的事，每条一行，最多六条，格式为 类别 | 公开或私密 | 内容 | 理由。"
           "类别只用：事实、喜好、决定、人、项目、想法、经历、原话。内容写成脱离上下文也能看懂的一句话，写明是谁；"
           "决定与想法要在理由里写出当时为什么这样想，录音里没有说理由就留空，不要编造。家人、健康、钱、感情一律标私密。"
           "寒暄、天气、一次性的安排、听不清的话、别人的秘密、密码与证件号码都不要写。没有值得记的就不写 KEEP 行。";
}

int Keep(const char* answer, const char* source) {
    if (!Learning()) return 0;
    auto m = Room<Memory>();
    if (!m) return 0;
    int kept = 0;
    for (const char* line = answer; line && *line; line = std::strchr(line, '\n')) {
        while (*line == '\n' || *line == ' ' || *line == '-') ++line;
        if (strncasecmp(line, "KEEP", 4)) continue;
        const char* p = line + 4;
        if (*p == ':') ++p; else if (std::strncmp(p, "：", 3) == 0) p += 3;
        const char* end = std::strchr(p, '\n');
        if (!end) end = p + std::strlen(p);
        *m = {};
        char word[2][16] = {};
        for (int k = 0; k < 4 && p < end; ++k) {
            const char* bar = static_cast<const char*>(std::memchr(p, '|', end - p));
            const char* stop = bar && k < 3 ? bar : end;
            while (p < stop && *p == ' ') ++p;
            int n = static_cast<int>(stop - p);
            while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\r')) --n;
            char* to = k < 2 ? word[k] : k == 2 ? m->text : m->why;
            const int room = k < 2 ? 15 : k == 2 ? kMaxText : kMaxWhy;
            if (n > room) { n = room; while (n > 0 && (static_cast<uint8_t>(p[n]) & 0xC0) == 0x80) --n; }
            std::memcpy(to, p, n);
            to[n] = 0;
            p = stop < end ? stop + 1 : end;
        }
        if (!m->text[0] || !KindFrom(word[0], &m->kind)) continue;
        if (!SensFrom(word[1], &m->sens)) m->sens = Sens::kPrivate;        // when in doubt
        m->at = Now();
        std::snprintf(m->source, sizeof(m->source), "%s", source);
        const auto r = Put(m.get());
        if (r == Vault::Added::kNew || r == Vault::Added::kBetter) ++kept;
        if (kept >= 6) break;
    }
    if (kept) std::printf("HC mind kept=%d from=\"%s\" living=%d\n", kept, source, GetStats().living);
    return kept;
}

bool Note(Kind kind, const char* text, const char* why, const char* source) {
    auto m = Room<Memory>();
    if (!m || !text[0]) return false;
    m->kind = kind;
    m->sens = Sens::kPrivate;
    m->at = Now();
    std::snprintf(m->text, sizeof(m->text), "%s", text);
    std::snprintf(m->why, sizeof(m->why), "%s", why);
    std::snprintf(m->source, sizeof(m->source), "%s", source);
    const auto r = Put(m.get());
    return r != Vault::Added::kFailed && r != Vault::Added::kFull;
}

void Recall(const char* question, char* out, size_t size) {
    out[0] = 0;
    auto m = Room<Memory>(5);
    if (!m) return;
    int n;
    {
        Hold h;
        if (!h.ok || !vault->GetStats().living) return;
        n = vault->Find(question, Sens::kPrivate, m.get(), 5);
    }
    size_t used = 0;
    for (int i = 0; i < n; ++i) {
        char when[20];
        const Memory& one = m.get()[i];
        When(one.at, when, sizeof(when));
        const int k = std::snprintf(out + used, size - used, "\n- （%s）%s%s%s", one.at ? when : "", one.text, one.why[0] ? "，因为" : "", one.why);
        if (k < 0 || used + k >= size) { out[used] = 0; break; }
        used += k;
    }
}

void Backup() {
    if (!unsaved.load()) return;
    Hold h;
    if (!h.ok) return;
    FILE* in = std::fopen(kFile, "rb");
    FILE* to = in ? std::fopen("/sdcard/ANET/MIND.NEW", "wb") : nullptr;
    auto piece = Room<char>(2048);
    bool ok = in && to && piece;
    size_t n;
    while (ok && (n = std::fread(piece.get(), 1, 2048, in)) > 0) ok = std::fwrite(piece.get(), 1, n, to) == n;
    if (in) std::fclose(in);
    if (to) ok = std::fclose(to) == 0 && ok;
    if (ok) { unlink(kBackup); ok = std::rename("/sdcard/ANET/MIND.NEW", kBackup) == 0; }
    if (ok) unsaved = false;
    std::printf("HC mind backup ok=%d\n", ok);
}

// Each request gets a task of its own for as long as it takes: the console's stack is small, and a question waits for the owner.
void Line(const char* text) {
    char* copy = strdup(text);
    if (!copy) return;
    if (xTaskCreate([](void* p) { Serve(static_cast<char*>(p)); std::free(p); vTaskDelete(nullptr); }, "mind", 6144, copy, 4, nullptr) != pdPASS) {
        std::free(copy);
        Fail(0, "memory");
    }
}

void Console(const char* args) {
    while (*args == ' ') ++args;
    auto starts = [&](const char* w) { const size_t n = std::strlen(w); if (std::strncmp(args, w, n)) return false; args += n; while (*args == ' ') ++args; return true; };
    auto print = [](const Memory& m, void*) { std::printf("HC mind %lu %s %s \"%s\"%s%s from=%s\n", static_cast<unsigned long>(m.id), KindName(m.kind), SensName(m.sens), m.sens == Sens::kSealed ? "…" : m.text, m.why[0] ? " why=" : "", m.sens == Sens::kSealed ? "" : m.why, m.source); return true; };
    if (starts("page")) { ui::PostCommand("mindpage"); return; }
    // Whoever holds the cable is not the owner: texts, changes and the recovery need the pages of the card or its consent.
    if (!kTest) for (const char* w : {"list", "find", "add", "keep", "forget", "restore", "learn"}) if (std::strncmp(args, w, std::strlen(w)) == 0) { std::printf("HC mind %s: only in a test build\n", w); return; }
    if (starts("learn ")) SetLearning(std::strcmp(args, "off") != 0);
    else if (starts("list")) { Hold h; if (h.ok) vault->Each(print, nullptr); }
    else if (starts("find ")) { auto m = Room<Memory>(5); Hold h; if (h.ok && m) { const int n = vault->Find(args, Sens::kPrivate, m.get(), 5); for (int i = 0; i < n; ++i) print(m.get()[i], nullptr); } }
    else if (starts("add ")) std::printf("HC mind add ok=%d\n", Note(Kind::kFact, args, "", "hand"));
    else if (starts("keep ")) std::printf("HC mind keep=%d\n", Keep(args, "hand"));      // a line as the model writes it
    else if (starts("forget ")) { Hold h; const bool ok = h.ok && vault->Forget(std::strtoul(args, nullptr, 10)); changed = unsaved = true; std::printf("HC mind forget ok=%d\n", ok); }
    else if (starts("tidy")) { Hold h; const int64_t t = esp_timer_get_time(); const bool ok = h.ok && vault->Tidy(); std::printf("HC mind tidy ok=%d ms=%lld\n", ok, (esp_timer_get_time() - t) / 1000); }
    else if (starts("backup")) { if (hw::StorageMount() == ESP_OK) { unsaved = true; Backup(); hw::StorageUnmount(); } else std::printf("HC mind backup: no TF card\n"); }
    else if (starts("restore ")) {
        // A new card: the code of the old one and its backup on the TF card. The memories of this card go into a side file.
        uint8_t key[32];
        if (!CodeToKey(args, key)) { std::printf("HC mind restore: the code is not right\n"); return; }
        bool ok = hw::StorageMount() == ESP_OK;
        {
            Hold h;
            Vault old;
            ok = ok && old.Open(kBackup, key, Chance);
            int n = 0;
            if (ok && h.ok) old.Each([](const Memory& m, void* a) { auto copy = Room<Memory>(); if (copy) { *copy = m; copy->replaces = 0; const auto r = vault->Add(copy.get()); *static_cast<int*>(a) += r == Vault::Added::kNew || r == Vault::Added::kBetter; } return true; }, &n);
            std::printf("HC mind restore ok=%d taken=%d\n", ok && h.ok, n);
        }
        hw::StorageUnmount();
        crypto_wipe(key, sizeof(key));
        changed = true;
    }
    const Vault::Stats s = GetStats();
    std::printf("HC mind living=%d gone=%d bytes=%lu learning=%d\n", s.living, s.gone, static_cast<unsigned long>(s.bytes), Learning());
}

ui::Page* Page() { return &list_page; }
bool IsMindPage(const ui::Page* p) { return p == &list_page || p == &one_page || p == &code_page || p == &ask_page; }

bool MayShow(const ui::Page* p) { return kTest || !(IsMindPage(p) || ui::Contains(&list_page) || ui::Contains(&one_page) || ui::Contains(&code_page)); }
void NotByHand() { cable_key = NowMs(); }

void Ask() {
    if (!wish_waits.load() || ui::Contains(&ask_page)) return;
    if (!power::ScreenOn()) power::RequestWake(power::Reason::kNotify);
    fx::Play(fx::Cue::kNotice);
    ui::Push(&ask_page);
}

}  // namespace mind
