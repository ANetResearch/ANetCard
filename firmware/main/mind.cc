#include "mind.h"
#include "mind_home.h"
#include "mind_keep.h"
#include "mind_move.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <unistd.h>

#include <esp_heap_caps.h>
#include <dirent.h>
#include <esp_random.h>
#include <esp_vfs_fat.h>
#include <strings.h>
#include <sys/stat.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs.h>

#include "anode.h"
#include "assets/fonts.h"
#include "ctx.h"
#include "ctx_core.h"
#include "fx.h"
#include "gfx.h"
#include "hw.h"
#include "i18n.h"
#include "island.h"
#include "look.h"
#include "monocypher.h"
#include "pager.h"
#include "power.h"
#include "readfont.h"
#include "store.h"

namespace mind {
namespace {

#ifdef ANET_TEST_STORE                     // a bench image keeps its hands off the owner's memories
constexpr char kFile[] = "/store/mindtest.log";
constexpr char kSide[] = "/store/mindtest.old";
constexpr char kBackup[] = "/sdcard/MINDTEST/MINDTEST.BAK";
constexpr char kSpace[] = "mindtest";
#else
constexpr char kFile[] = "/store/mind.log";
constexpr char kSide[] = "/store/mind.old";
constexpr char kBackup[] = "/sdcard/ANET/MIND.BAK";
constexpr char kSpace[] = "mind";
#endif

SemaphoreHandle_t lock = nullptr;
Vault* vault = nullptr;
std::atomic<bool> learning{true};
std::atomic<bool> changed{true};         // the page reads again

struct Freed { void operator()(void* p) const { std::free(p); } };
template <class T> std::unique_ptr<T, Freed> Room(size_t n = 1) { return std::unique_ptr<T, Freed>(static_cast<T*>(std::calloc(n, sizeof(T)))); }

// The vault with the store mounted, for one piece of work.
void Chance(uint8_t* out, size_t n) { esp_fill_random(out, n); }

class Hold {
public:
    Hold() {
        if (!lock) return;
        // A fetch over the network runs, for one to seven seconds: a question waits for it here, without the lock. The screen does not wait; it shows the newest part.
        if (xSemaphoreGetMutexHolder(lock) != xTaskGetCurrentTaskHandle() && !ui::OnTask() && !home::Claimed())
            for (int i = 0; i < 160 && anode::Busy() && !home::Yielded(); ++i) vTaskDelay(pdMS_TO_TICKS(50));
        xSemaphoreTakeRecursive(lock, portMAX_DELAY);
        ++deep;
        store::Pin(true);
        if (!store::Available()) return;
        if (!vault) vault = new (std::nothrow) Vault;
        if (!vault) return;
        if (!vault->Ready()) {
            uint8_t key[32];
            Halfway();
            if (Key(key)) vault->Open(kFile, key, Chance);
            crypto_wipe(key, sizeof(key));
        }
        ok = vault->Ready();
        if (ok) home::Come(vault, Key, Chance);
        if (ok && aside) TakeAside();
    }
    ~Hold() {
        if (!lock) return;
        store::Pin(false);
        if (--deep == 0 && home::Yielded()) { if (vault) vault->Close(); store::Release(); }      // a game is open: nothing stays behind
        xSemaphoreGiveRecursive(lock);
    }
    bool ok = false;
    static inline int deep = 0;        // under the lock

    // Taking over the memory of another card: "old" gets this card's key, its file goes aside, "key" gets the other one, what is aside is added, "old" goes.
    // A restart finds one of those states and goes on, or back when the new key is not there yet.
    static bool Blob(const char* name, uint8_t key[32]) { nvs_handle_t h; if (nvs_open(kSpace, NVS_READONLY, &h) != ESP_OK) return false; size_t n = 32; const bool ok = nvs_get_blob(h, name, key, &n) == ESP_OK && n == 32; nvs_close(h); return ok; }
    static bool Blob(const char* name, const uint8_t* key) { nvs_handle_t h; if (nvs_open(kSpace, NVS_READWRITE, &h) != ESP_OK) return false; bool ok = (key ? nvs_set_blob(h, name, key, 32) : nvs_erase_key(h, name)) == ESP_OK && nvs_commit(h) == ESP_OK; nvs_close(h); return ok; }
    static void Halfway() {
        uint8_t old[32], key[32];
        aside = false;
        if (Blob("old", old)) {
            struct stat s;
            const bool there = stat(kSide, &s) == 0;
            if (there && Blob("key", key) && crypto_verify32(old, key) == 0) { if (std::rename(kSide, kFile) == 0) Blob("old", static_cast<const uint8_t*>(nullptr)); }
            else if (there) aside = true;
            else Blob("old", static_cast<const uint8_t*>(nullptr));
        }
        crypto_wipe(old, sizeof(old));
        crypto_wipe(key, sizeof(key));
    }
    static void TakeAside() {
        uint8_t old[32];
        auto* v = new (std::nothrow) Vault;
        int n = -1;
        if (v && Blob("old", old) && v->Open(kSide, old, Chance)) n = vault->TakeOver(v);
        delete v;
        crypto_wipe(old, sizeof(old));
        aside = false;                              // not again in this run; after a restart, if it did not work
        if (n < 0) { std::printf("HC mind aside: not all taken, kept\n"); return; }
        unlink(kSide);
        Blob("old", static_cast<const uint8_t*>(nullptr));
        std::printf("HC mind aside: taken=%d\n", n);
    }
    static inline bool aside = false;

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

Hold* lent = nullptr;        // to the context server, under the lock

Vault::Added Put(Memory* m) {
    Hold h;
    if (!h.ok) return Vault::Added::kFailed;
    if (!vault->Attached() && vault->GetStats().bytes > kMaxFile * 3 / 4 && vault->GetStats().gone > 40) vault->Tidy();      // with a TF card the file is cut back in home::Come
    const auto r = vault->Add(m);
    if (r == Vault::Added::kNew || r == Vault::Added::kBetter) changed = true;
    return r;
}

#ifdef ANET_TEST_BUILD
constexpr bool kTest = true;              // for the bench only: console keys count, the console shows and changes memories; card_status says so
#else
constexpr bool kTest = false;
#endif
std::atomic<uint32_t> cable_key{0};       // when the console last pressed a key, ms
uint32_t NowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000) | 1; }

// ---- pages -------------------------------------------------------------------------------------------------------------------------------
using ui::Rect;

void When(uint32_t at, char* out, size_t size) {
    if (!at) { std::snprintf(out, size, "%s", T("Time unknown", "时间未知")); return; }
    const time_t t0 = at;
    struct tm t;
    localtime_r(&t0, &t);
    std::snprintf(out, size, "%04d-%02d-%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
}

// A fetch over the network has the memory for one to nine seconds. The volume and a list beside it left 13 KB on the C6: the page waits for the end of it.
bool Fetching() { return anode::Busy(); }

class OnePage : public ui::Page {
public:
    const char* Name() const override { return "memory"; }
    gfx::Color Background() const override { return look::kBg; }
    void Open(uint32_t id) {
        if (Fetching()) { ui::Toast(T("Messages are being fetched. One moment.", "正在收取消息，请稍候"), true); return; }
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
        changed = true;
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
        gfx::Text(kFontSmall, look::kInset, 150, T("Write it down. It opens the memory on the TF card.", "抄下来收好，凭它才能打开 TF 卡上的记忆"), look::kMuted);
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
        if ((waits_ && !Fetching()) || (!waits_ && changed.exchange(false))) { Load(); again = true; }
        if (focus < first_) first_ = focus;
        if (focus >= first_ + kVisible) first_ = focus - kVisible + 1;
        first_ = std::clamp(first_, 0, std::max(0, Rows() - kVisible));
        if (first_ != drawn_) { drawn_ = first_; again = true; }
        return again;
    }
    void Draw() override {
        char right[48];
        const char* form = tf_ == home::Tf::kHere ? T("%d on TF card", "TF 卡上 %d 条") : tf_ == home::Tf::kOther ? T("%d · other TF card", "%d 条 · TF 卡属于另一张卡") : tf_ == home::Tf::kOld ? T("%d · TF copy too old", "%d 条 · TF 卡是旧副本") : tf_ == home::Tf::kFull ? T("%d · TF card not writable", "%d 条 · TF 卡写不进") : linked_ ? T("newest %d · no TF card", "近期 %d 条 · 未插 TF 卡") : T("%d kept", "%d 条");
        std::snprintf(right, sizeof(right), form, living_);
        if (waits_ && !rows_) right[0] = 0;
        look::Header(T("Memory", "记忆"), right);
        for (int i = first_; i < std::min(Rows(), first_ + kVisible); ++i) Row(i, FocusRect(i));
        if (!count_) gfx::TextWrap(kFontSmall, look::kInset, 126, gfx::kWidth - 2 * look::kInset, waits_ ? T("Messages are being fetched. The memories follow in a moment.", "正在收取消息，记忆稍后显示。") : T("Recordings and notes leave here what is worth keeping.", "录音与备忘里值得长期记住的，会留在这里"), look::kFaint, 2, 18);
    }
    int FocusCount() const override { return Rows(); }
    Rect FocusRect(int i) const override { return {8, 32 + (i - first_) * 46, gfx::kWidth - 16, 43}; }
    void Activate(int i) override {
        if (i < count_) { one_page.Open(rows_[i].id); return; }
        if (i == count_) { ui::Push(ctx::Page()); return; }
        if (i == count_ + 1) { SetLearning(!Learning()); return; }
        ui::Push(i == count_ + 2 ? &code_page : MovePage());
    }
private:
    static constexpr int kVisible = 3;
#if CONFIG_IDF_TARGET_ESP32C6
    static constexpr int kMost = 40;
#else
    static constexpr int kMost = 300;
#endif
    struct Item { uint32_t id, at; Kind kind; Sens sens; char text[70]; };
    int Rows() const { return count_ + 3 + (tf_ == home::Tf::kOther); }
    void Row(int i, const Rect& r) const {
        look::Card(r.x, r.y, r.w, r.h, focus == i);
        const int mid = r.y + (r.h - 20) / 2;
        if (i == count_) {
            gfx::Text(readfont::Get(), r.x + 12, mid, T("Second brain: computers", "第二大脑：允许的电脑"), look::kFg);
            return;
        }
        if (i == count_ + 1) {
            gfx::Text(readfont::Get(), r.x + 12, mid, T("Keep by itself", "自动记住"), look::kFg);
            look::Switch(r.Right() - 12 - look::kSwitchW, r.y + (r.h - look::kSwitchH) / 2, Learning());
            return;
        }
        if (i == count_ + 2) {
            gfx::Text(readfont::Get(), r.x + 12, mid, T("Recovery code", "恢复码"), look::kFg);
            return;
        }
        if (i == count_ + 3) {
            gfx::Text(readfont::Get(), r.x + 12, mid, T("Take over the memory on the TF card", "接收 TF 卡上的记忆"), look::kFg);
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
        waits_ = Fetching();                      // a list that is shown already stays as it is until then
        if (waits_) return;
        if (!rows_) rows_ = static_cast<Item*>(heap_caps_calloc(kMost, sizeof(Item), MALLOC_CAP_8BIT));
        count_ = 0;
        Hold h;
        if (!rows_ || !h.ok) return;
        living_ = vault->GetStats().living;
        tf_ = home::State();
        linked_ = vault->Linked();
        struct Pass { ListPage* p; int skip; Memory* m; } p{this, std::max(0, living_ - kMost), nullptr};
        auto one = Room<Memory>();
        if (!one) return;
        p.m = one.get();
        vault->Metas([](const Meta& e, void* a) {
            auto* p = static_cast<Pass*>(a);
            if (p->skip-- > 0) return true;
            if (p->p->count_ >= kMost) return false;
            const Memory& m = *p->m;
            if (!vault->At(e.place, p->m)) return true;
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
    home::Tf tf_ = home::Tf::kUnknown;
    bool linked_ = false, waits_ = false;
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

int Keep(const char* answer, const char* source) {
    if (!Learning()) return 0;
    auto m = Room<Memory>(6);
    if (!m) return 0;
    int kept = 0;
    const int n = ReadKeep(answer, m.get(), 6);
    for (int i = 0; i < n; ++i) {
        Memory* one = m.get() + i;
        one->at = Now();
        std::snprintf(one->source, sizeof(one->source), "%s", source);
        const auto r = Put(one);
        kept += r == Vault::Added::kNew || r == Vault::Added::kBetter;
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

// After new memories, in the task that brought them: the index on the TF card. In steps, so that a question is not kept waiting.
void Settle() {
    for (int i = 0; i < 200; ++i) { Hold h; if (!h.ok || !home::Tend(vault)) break; }
}
void Yield(bool to) {
    if (!lock) return;
    home::Want(to);
    xSemaphoreTakeRecursive(lock, portMAX_DELAY);
    home::Yield(vault, to);
    if (to) { if (vault) vault->Close(); store::Release(); }      // the volume holds 8 KB while it is mounted
    xSemaphoreGiveRecursive(lock);
}
bool OnTf() { return home::Claimed(); }
void Rest(bool now) {
    if (!lock || xSemaphoreTakeRecursive(lock, 0) != pdTRUE) return;      // somebody is at it; its use sets the clock again
    if (vault) home::Idle(vault, now);
    xSemaphoreGiveRecursive(lock);
}

bool OwnTf() { Hold h; return h.ok && vault->Linked(); }

Moved Adopt(const char* code) {
    struct Keys { uint8_t now[32], other[32]; ~Keys() { crypto_wipe(this, sizeof(*this)); } } k;
    if (!CodeToKey(code, k.other)) return Moved::kCode;
    {
        Hold h;
        if (!h.ok || !Hold::Key(k.now)) return Moved::kFailed;
        struct stat s;
        if (stat(kSide, &s) == 0) return Moved::kFailed;                  // the last time is not finished: a restart does that
        switch (home::Try(vault, k.other, Chance)) {
            case home::Opens::kYes: break;
            case home::Opens::kNoCard: return Moved::kNoCard;
            case home::Opens::kNoFolder: return Moved::kNoFolder;
            case home::Opens::kOther: return Moved::kOther;
            default: return Moved::kFailed;
        }
        if (crypto_verify32(k.now, k.other) == 0) return Moved::kDone;
        vault->Close();
        if (!Hold::Blob("old", static_cast<const uint8_t*>(k.now)) || std::rename(kFile, kSide) != 0 || !Hold::Blob("key", static_cast<const uint8_t*>(k.other))) { Hold::Halfway(); return Moved::kFailed; }
    }
    { Hold h; if (!h.ok || !vault->Attached()) return Moved::kFailed; }
    Settle();
    changed = true;
    return Moved::kDone;
}

bool ByHand() { const uint32_t t = cable_key.load(); return kTest || !t || NowMs() - t > 2000; }
bool TestImage() { return kTest; }

Vault* Borrow() { auto* h = new (std::nothrow) Hold; if (!h) return nullptr; if (!h->ok) { delete h; return nullptr; } lent = h; return vault; }
void Return() { Hold* h = lent; lent = nullptr; delete h; }
void Changed() { changed = true; }

#ifdef ANET_TEST_STORE
static void Run(const char* args);
// What the bench does here needs more stack than the console has.
void Console(const char* args) {
    struct Job { const char* args; SemaphoreHandle_t done; } job{args, xSemaphoreCreateBinary()};
    if (job.done && xTaskCreate([](void* p) { auto* j = static_cast<Job*>(p); Run(j->args); std::printf("HC mind stack_left=%u\n", static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr))); xSemaphoreGive(j->done); vTaskDelete(nullptr); }, "mind_bench", 6656, &job, 3, nullptr) == pdPASS) xSemaphoreTake(job.done, portMAX_DELAY);
    else std::printf("HC mind: no room for the bench\n");
    if (job.done) vSemaphoreDelete(job.done);
}
static void Run(const char* args) {
#else
void Console(const char* args) {
#endif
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
    else if (starts("forget ")) { Hold h; const bool ok = h.ok && vault->Forget(std::strtoul(args, nullptr, 10)); changed = true; std::printf("HC mind forget ok=%d\n", ok); }
    else if (starts("tidy")) { Hold h; const int64_t t = esp_timer_get_time(); const bool ok = h.ok && vault->Tidy(); std::printf("HC mind tidy ok=%d ms=%lld\n", ok, (esp_timer_get_time() - t) / 1000); }
#ifdef ANET_TEST_BUILD
    else if (starts("fill ")) {   // invented memories, each with a check sum of its own; "+" searches for a like one first, as in earnest
        const bool look = *args == '+';
        const int n = std::atoi(args + look);
        static const char* const kWords[] = {"housing", "screen", "supplier", "contract", "paint", "garden", "violin", "invoice", "lamp", "dimmer", "外壳", "屏幕", "供应商", "合同", "木头", "油漆", "会议", "图纸", "旅行", "咖啡"};
        const int64_t t = esp_timer_get_time(); int64_t worst = 0; int done = 0; uint32_t last = 0;
        for (int i = 0; i < n; ++i) {
            auto m = Room<Memory>();
            if (!m) break;
            int k = 0;
            for (int w = 0; w < 7; ++w) k += std::snprintf(m->text + k, sizeof(m->text) - k, "%s %lu ", kWords[esp_random() % 20], static_cast<unsigned long>(esp_random() % 100000));
            std::snprintf(m->text + k, sizeof(m->text) - k, "sum %u", TopicMark(m->text));
            m->kind = static_cast<Kind>(i % 9); m->at = Now(); std::snprintf(m->source, sizeof(m->source), "tool bench");
            const int64_t t1 = esp_timer_get_time();
            { Hold h; if (!h.ok || (look ? vault->Add(m.get()) == Vault::Added::kFailed : !vault->Replace(m.get()))) break; }
            Settle();
            worst = std::max(worst, esp_timer_get_time() - t1);
            last = m->id; ++done;
            if (i % 10 == 0) { std::printf("HC mind id=%lu\n", static_cast<unsigned long>(last)); vTaskDelay(1); }
        }
        const auto f = home::Take();
        std::printf("HC mind fill done=%d last=%lu ms_each=%lld worst_ms=%lld writes=%lu write_ms=%lu flushes=%lu flush_ms=%lu reads=%lu read_ms=%lu\n", done, static_cast<unsigned long>(last), (esp_timer_get_time() - t) / 1000 / std::max(done, 1), worst / 1000, static_cast<unsigned long>(f.writes), static_cast<unsigned long>(f.write_us / 1000), static_cast<unsigned long>(f.flushes), static_cast<unsigned long>(f.flush_us / 1000), static_cast<unsigned long>(f.reads), static_cast<unsigned long>(f.read_us / 1000));
    }
    else if (starts("verify")) {
        struct Count { int n, wrong; uint32_t last; } c{};
        Hold h;
        const int64_t t = esp_timer_get_time();
        const bool ok = h.ok && vault->Each([](const Memory& m, void* a) { auto* c = static_cast<Count*>(a); char s[mind::kMaxText + 1]; std::snprintf(s, sizeof(s), "%s", m.text); char* p = std::strstr(s, "sum "); if (p) { const unsigned sum = std::strtoul(p + 4, nullptr, 10); *p = 0; c->wrong += sum != TopicMark(s); } ++c->n; c->last = m.id; return true; }, &c);
        std::printf("HC mind verify ok=%d n=%d wrong=%d last=%lu living=%d tf=%d ms=%lld\n", ok, c.n, c.wrong, static_cast<unsigned long>(c.last), h.ok ? vault->GetStats().living : -1, static_cast<int>(home::State()), (esp_timer_get_time() - t) / 1000);
    }
    else if (starts("time")) {
        uint32_t ms[20], most = 0; home::Take();
        uint32_t low = UINT32_MAX;
        for (auto& x : ms) { char q[64]; std::snprintf(q, sizeof(q), "supplier contract %lu 油漆 garden", static_cast<unsigned long>(esp_random() % 100000)); uint32_t places[8]; const int64_t t = esp_timer_get_time(); { Hold h; if (h.ok) vault->Find(q, Sens::kPrivate, places, 8); } x = (esp_timer_get_time() - t) / 1000; most = std::max(most, x); low = std::min<uint32_t>(low, heap_caps_get_free_size(MALLOC_CAP_8BIT)); vTaskDelay(1); }
        std::sort(ms, ms + 20);
        const auto f = home::Take();
        int64_t t = esp_timer_get_time(); { Hold h; if (h.ok) vault->Metas([](const Meta&, void*) { return true; }, nullptr); } t = esp_timer_get_time() - t;
        std::printf("HC mind time median_ms=%lu most_ms=%lu reads_each=%lu read_ms_each=%lu overview_ms=%lld free=%lu lowest=%lu\n", static_cast<unsigned long>(ms[10]), static_cast<unsigned long>(most), static_cast<unsigned long>(f.reads / 20), static_cast<unsigned long>(f.read_us / 20000), t / 1000, static_cast<unsigned long>(low), static_cast<unsigned long>(heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT)));
    }
    else if (starts("slot ")) { Hold h; if (vault) home::Block(vault, !std::strcmp(args, "out")); }
    else if (starts("let go")) { const int64_t t = esp_timer_get_time(); { Hold h; if (vault) home::Idle(vault, true); } const int64_t t1 = esp_timer_get_time(); { Hold h; } std::printf("HC mind again: let_go_ms=%lld come_ms=%lld\n", (t1 - t) / 1000, (esp_timer_get_time() - t1) / 1000); }
#endif
#ifdef ANET_TEST_STORE
    else if (starts("wipe")) {     // the bench's own store and folder
        Hold h;
        if (vault) { home::Wipe(vault); home::Block(vault, true); vault->Close(); std::printf("HC mind wipe file=%d\n", unlink(kFile)); }
        return;      // nothing opens it again: the state below would
    }
    else if (starts("lamp")) {     // the showing: the invented memories of somebody who builds lamps, and no computer allowed
        struct Say { const char* day; Kind kind; Sens sens; const char *topic, *text, *why; };
        static constexpr Say kSays[] = {
            {"2026-03-14", Kind::kChoice, Sens::kOpen, "台灯", "台灯的外壳用白蜡木，不用塑料", "要让人在三十年后用手工工具还能修"},
            {"2026-03-29", Kind::kChoice, Sens::kOpen, "台灯", "台灯不依赖任何应用或帐户", "上一盏灯在厂家关门之后就不能用了"},
            {"2026-06-21", Kind::kLike, Sens::kOpen, "", "方案要写得短，先说得失，不要夸奖", ""},
            {"2026-09-05", Kind::kFact, Sens::kOpen, "", "只在晚上一个人做东西，每周大约六小时", ""},
            {"2026-10-18", Kind::kChoice, Sens::kOpen, "台灯", "第一批只做二十盏", "先看木头过一个冬天会不会开裂"},
            {"2026-11-22", Kind::kFact, Sens::kPrivate, "台灯", "第一批的木料钱是姐姐垫付的", ""},
            {"2026-12-06", Kind::kThread, Sens::kOpen, "台灯", "哪一种调光器足够安静，还没有定下来", ""},
        };
        { Hold h; if (vault) { home::Wipe(vault); vault->Close(); unlink(kFile); } }
        int n = 0;
        for (const Say& s : kSays) {
            auto m = Room<Memory>();
            Hold h;
            if (!m || !h.ok) break;
            tm t{};
            std::sscanf(s.day, "%d-%d-%d", &t.tm_year, &t.tm_mon, &t.tm_mday);
            t.tm_year -= 1900; --t.tm_mon; t.tm_hour = 20;
            m->at = mktime(&t); m->kind = s.kind; m->sens = s.sens;
            std::snprintf(m->source, sizeof(m->source), "hand");
            std::snprintf(m->text, sizeof(m->text), "%s", s.text);
            std::snprintf(m->why, sizeof(m->why), "%s", s.why);
            std::snprintf(m->topic, sizeof(m->topic), "%s", s.topic);
            n += vault->Add(m.get()) == Vault::Added::kNew;
        }
        for (int i = 0; i < ctx::kComputers; ++i) ctx::Remove(i);
        changed = true;
        std::printf("HC mind lamp added=%d\n", n);
    }
#endif
    else if (starts("tf")) {      // only numbers: what lies on the owner's card is nobody's business
        const int64_t t0 = esp_timer_get_time();
        const esp_err_t r = hw::StorageMount();
        const int64_t t1 = esp_timer_get_time();
        int folders = 0, files = 0; bool ours = false, memory = false; uint64_t total = 0, free = 0;
        if (r == ESP_OK) {
            if (DIR* d = opendir("/sdcard")) { while (const dirent* e = readdir(d)) { if (e->d_type == DT_DIR) { ++folders; ours |= !strcasecmp(e->d_name, "ANET"); } else ++files; } closedir(d); }
            struct stat s; memory = stat("/sdcard/ANET/MEMORY", &s) == 0;
            esp_vfs_fat_info("/sdcard", &total, &free);
            hw::StorageUnmount();
        }
        std::printf("HC mind tf r=%d mount_ms=%lld folders=%d files=%d anet=%d memory=%d total_mb=%llu free_mb=%llu\n", r, (t1 - t0) / 1000, folders, files, ours, memory, total >> 20, free >> 20);
    }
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
    std::printf("HC mind living=%d gone=%d bytes=%lu learning=%d tf=%d tf_stack_left=%lu\n", s.living, s.gone, static_cast<unsigned long>(s.bytes), Learning(), static_cast<int>(home::State()), static_cast<unsigned long>(home::StackLeft()));
    const auto w = store::Safe();
    std::printf("HC store safe=%d repaired=%d blocks=%lu ms_each=%.1f plain=%lu\n", w.on, w.repaired, static_cast<unsigned long>(w.safe), w.safe ? w.safe_us / 1000.0 / w.safe : 0.0, static_cast<unsigned long>(w.plain));
}

ui::Page* Page() { return &list_page; }
bool IsMindPage(const ui::Page* p) { return p == &list_page || p == &one_page || p == &code_page || p == MovePage() || ctx::IsPage(p); }

bool MayShow(const ui::Page* p) { return kTest || !(IsMindPage(p) || ui::Contains(&list_page) || ui::Contains(&one_page) || ui::Contains(&code_page) || ui::Contains(MovePage()) || ctx::Secret()); }
void NotByHand() { cable_key = NowMs(); }

}  // namespace mind
