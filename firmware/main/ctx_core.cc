#include "ctx_core.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <strings.h>

#include "anetlite/noise.h"
#include "ctx_tools.h"
#include "json.h"
#include "monocypher.h"

namespace ctx {
namespace {

using anetlite::NoiseHandshake;
using anetlite::NoisePattern;
using mind::Kind;
using mind::Memory;
using mind::Sens;

constexpr uint8_t kVersion = 1;
constexpr char kPrologue[] = "anet-context/1";
constexpr char kModern[] = "2026-07-28";
constexpr const char* kOlder[] = {"2025-11-25", "2025-06-18", "2025-03-26"};
constexpr int64_t kMinute = 60000, kWishMs = 60000, kQuiet = 10 * kMinute, kSessionMs = 24 * 60 * kMinute, kCodeMs = 3 * kMinute;
enum No : uint8_t { kNoSession = 1, kUnknown = 2, kBad = 3, kBusy = 4, kNoMemory = 5, kSlowly = 6, kNoCode = 7, kOff = 8, kSaidNo = 9 };

const Host* host = nullptr;
uint8_t secret[32];
Computer computers[kComputers];
int64_t stays[kComputers];                   // until when, of those that are not allowed for always
Settings settings{1, Usb::kAsk, {}};
Use uses[kUses];                             // newest first
int64_t used_at = -1000000, kept_at = -1000000;

struct Session { uint32_t id; uint8_t in[32], out[32], key[32]; uint64_t last; int64_t since, used; int computer; int number; bool cable; char name[kName + 1], app[kName + 1]; uint8_t state; };   // state 0 free, 1 waits for the owner, 2 open, 3 refused
Session sessions[kSessions];
NoiseHandshake* pairing = nullptr;
uint32_t pairing_id = 0;
bool pairing_cable = false;

struct Open { bool used; Wish wish; int computer; uint32_t session; uint64_t mark; int64_t until; };
Open open_wish{};
int64_t quiet[kComputers + 1];               // after a no to a change
uint8_t refused[32];                         // the last computer the owner sent away
int64_t refused_until = 0;
struct Allowed { int computer; uint64_t mark; int64_t until; } allowed{};     // exactly what the owner saw on the screen, once

char code[kCode + 1] = "";
int64_t code_until = 0;
char token[27] = "";
int64_t bucket_at = 0;
int bucket = 10;
constexpr char k32[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

struct Guard { Guard() { host->lock(true); } ~Guard() { host->lock(false); } };
struct Freed { void operator()(void* p) const { std::free(p); } };
template <class T> T* Room(size_t n = 1) { return static_cast<T*>(std::calloc(n, sizeof(T))); }

uint32_t Get32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24; }
void Put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = v >> (8 * i); }
uint64_t Get64(const uint8_t* p) { return Get32(p) | static_cast<uint64_t>(Get32(p + 4)) << 32; }
void Put64(uint8_t* p, uint64_t v) { Put32(p, static_cast<uint32_t>(v)); Put32(p + 4, static_cast<uint32_t>(v >> 32)); }

// A name from outside: at most `size`-1 bytes, whole characters, nothing that moves the cursor.
void Clean(char* to, size_t size, const char* from) {
    size_t n = 0;
    for (; *from && n + 1 < size; ++from) if (static_cast<uint8_t>(*from) >= 32 && *from != 127) to[n++] = *from;
    if (*from) while (n > 0 && (static_cast<uint8_t>(to[n - 1]) & 0xC0) == 0x80) --n;
    if (*from && n > 0 && static_cast<uint8_t>(to[n - 1]) >= 0xC0) --n;
    to[n] = 0;
}

// Only those allowed for always outlive a start of the card.
void SaveComputers() {
    auto* c = Room<Computer>(kComputers);
    if (!c) return;
    for (int i = 0; i < kComputers; ++i) if (computers[i].used && computers[i].term == Term::kAlways) c[i] = computers[i];
    host->save("pcs2", c, sizeof(computers));
    std::free(c);
}

const char* NameOf(int computer) { return computer == kDirect ? "HTTP" : computer >= 0 && computer < kComputers ? computers[computer].name : ""; }

int64_t Until(Term t) {
    const int64_t now = host->ms();
    if (t == Term::kOnce) return now + 60 * kMinute;
    const time_t at = host->now();
    struct tm d;
    if (!at || !localtime_r(&at, &d)) return now + 12 * 60 * kMinute;
    return now + (86400 - d.tm_hour * 3600 - d.tm_min * 60 - d.tm_sec) * 1000LL;
}

// Takes out whose time is over.
void Sweep() { for (int i = 0; i < kComputers; ++i) if (computers[i].used && computers[i].term != Term::kAlways && host->ms() > stays[i]) Remove(i); }

// Something was read or written: into the list, and into the flash at most every ten minutes.
void Note(int computer, const char* app, char what, int many = 0) {
    Guard g;
    const uint32_t now = host->now();
    if (computer < kComputers && now) computers[computer].seen = now;
    char pc[sizeof(Use::computer)], by[sizeof(Use::app)];
    Clean(pc, sizeof(pc), NameOf(computer));
    Clean(by, sizeof(by), app);
    Use& u = uses[0];
    if (u.what == what && !std::strcmp(u.computer, pc) && !std::strcmp(u.app, by) && now - u.at < 600) { u.at = now; if (u.times < 255) ++u.times; u.many = std::min(65535, u.many + many); }
    else {
        std::memmove(uses + 1, uses, sizeof(uses) - sizeof(Use));
        u = {now, static_cast<uint16_t>(std::min(65535, many)), 1, what, "", ""};
        std::memcpy(u.computer, pc, sizeof(pc));
        std::memcpy(u.app, by, sizeof(by));
    }
    used_at = host->ms();
    if (used_at - kept_at > 10 * kMinute) { kept_at = used_at; host->save("uses", uses, sizeof(uses)); SaveComputers(); }
    host->used();
}

bool Late() { return open_wish.used && host->ms() > open_wish.until; }

// ---- writing ---------------------------------------------------------------------------------------------------------------------------------
// JSON on its way out; what is written between Quote(true) and Quote(false) is the inside of a string.
class Pen {
public:
    explicit Pen(Sink& s) : s_(s) {}
    ~Pen() { Flush(); }
    void Quote(bool on) { if (on) { Raw("\""); inside_ = true; } else { inside_ = false; Raw("\""); } }
    void Raw(const char* t) { for (; *t; ++t) Put(*t); }
    void Raw(const char* t, size_t n) { while (n--) Put(*t++); }
    void Text(const char* t) {
        for (; *t; ++t) {
            const uint8_t c = *t;
            if (!inside_) { Put(*t); continue; }
            if (c == '"' || c == '\\') { Put('\\'); Put(*t); }
            else if (c == '\n') { Put('\\'); Put('n'); }
            else if (c < 32 || c == 127) Put(' ');
            else Put(*t);
        }
    }
    void F(const char* f, ...) __attribute__((format(printf, 2, 3))) {
        char b[160];
        va_list a; va_start(a, f); std::vsnprintf(b, sizeof(b), f, a); va_end(a);
        Text(b);
    }
    void Flush() { if (n_) s_.Write(b_, n_); n_ = 0; }
private:
    void Put(char c) { b_[n_++] = c; if (n_ == static_cast<int>(sizeof(b_))) Flush(); }
    Sink& s_;
    char b_[256];
    int n_ = 0;
    bool inside_ = false;
};

struct Caller { int computer; char app[kName + 1]; bool modern; };
struct Ask { const char* id; size_t id_n; Caller who; json::Value params; };

void Begin(Pen& p, const Ask& a) { p.Raw("{\"jsonrpc\":\"2.0\",\"id\":"); if (a.id) p.Raw(a.id, a.id_n); else p.Raw("null"); }
void Error(Sink& out, const Ask& a, int http, int number, const char* text, const char* data = nullptr) {
    out.Status(http);
    Pen p(out);
    Begin(p, a);
    char b[60];
    std::snprintf(b, sizeof(b), ",\"error\":{\"code\":%d,\"message\":", number);
    p.Raw(b);
    p.Quote(true); p.Text(text); p.Quote(false);
    if (data) { p.Raw(",\"data\":"); p.Raw(data); }
    p.Raw("}}");
}
// {"result":{ … without the closing braces
void Result(Pen& p, const Ask& a) { Begin(p, a); p.Raw(",\"result\":{"); if (a.who.modern) p.Raw("\"resultType\":\"complete\","); }

// The text answer of a tool; the text is written between construction and destruction.
class Say {
public:
    Say(Sink& out, const Ask& a, bool error = false, bool waiting = false, bool resource = false) : p(out), error_(error), resource_(resource) {
        Result(p, a);
        if (waiting) p.Raw("\"_meta\":{\"anet-card/waiting\":true},");
        p.Raw(resource ? "\"contents\":[{\"uri\":\"card://context\",\"mimeType\":\"text/markdown\",\"text\":" : "\"content\":[{\"type\":\"text\",\"text\":");
        p.Quote(true);
    }
    ~Say() { p.Quote(false); p.Raw(resource_ ? "}]}}" : error_ ? "}],\"isError\":true}}" : "}],\"isError\":false}}"); }
    Pen p;
private:
    bool error_, resource_;
};

void Day(uint32_t at, char out[11]) {
    const time_t t = at;
    struct tm d;
    if (!at || !localtime_r(&t, &d)) { std::snprintf(out, 11, "undated"); return; }
    std::strftime(out, 11, "%Y-%m-%d", &d);
}

void Line(Pen& p, const Memory& m, bool project = true) {
    char day[11];
    Day(m.at, day);
    p.Text("- "); p.Text(m.text);
    if (m.why[0]) { p.Text(" (why: "); p.Text(m.why); p.Text(")"); }
    p.Text(" ["); p.Text(day); p.Text(", "); p.Text(m.source);
    if (project && m.topic[0]) { p.Text(", project "); p.Text(m.topic); }
    p.F(", #%lu", static_cast<unsigned long>(m.id));
    if (m.sens != Sens::kOpen) p.Text(", private");
    p.Text("]\n");
}

// ---- consent ---------------------------------------------------------------------------------------------------------------------------------
// Only for a change of what did not come from a program: what the card heard or the owner wrote. `mark` stands for exactly this change; leave is for that, once.
enum class May : uint8_t { kYes, kWait, kNo, kBusy };

May Consent(const Caller& c, const char* reason, uint64_t mark) {
    Guard g;
    if (allowed.mark == mark && allowed.computer == c.computer && allowed.until > host->ms()) { allowed = {}; return May::kYes; }
    if (Late()) open_wish = {};
    Open& o = open_wish;
    if (o.used) {
        if (o.computer != c.computer || o.mark != mark) return May::kBusy;
        host->ask();                                     // again until the page stands
        return May::kWait;
    }
    if (quiet[std::min(c.computer, kComputers)] > host->ms()) return May::kNo;
    o = {};
    o.used = true;
    o.computer = c.computer;
    o.mark = mark;
    o.until = host->ms() + kWishMs;
    o.wish.need = Need::kForget;
    std::snprintf(o.wish.computer, sizeof(o.wish.computer), "%s", NameOf(c.computer));
    std::snprintf(o.wish.app, sizeof(o.wish.app), "%s", c.app);
    Clean(o.wish.reason, sizeof(o.wish.reason), reason);
    host->ask();
    return May::kWait;
}

uint64_t Mark(uint32_t id, const char* text, const char* why) {
    uint8_t h[8], n[4];
    Put32(n, id);
    crypto_blake2b_ctx c;
    crypto_blake2b_init(&c, sizeof(h));
    crypto_blake2b_update(&c, n, 4);
    crypto_blake2b_update(&c, reinterpret_cast<const uint8_t*>(text), std::strlen(text) + 1);
    crypto_blake2b_update(&c, reinterpret_cast<const uint8_t*>(why), std::strlen(why));
    crypto_blake2b_final(&c, h);
    return Get64(h) | 1;
}

Sens Level(const Caller& c) { Guard g; return c.computer < kComputers && computers[c.computer].flags & kPrivateToo ? Sens::kPrivate : Sens::kOpen; }
bool FromProgram(const Memory& m) { return !std::strncmp(m.source, "tool ", 5); }

// True when the change may be made; otherwise the answer is written.
bool Let(Sink& out, const Ask& a, const char* reason, uint64_t mark) {
    const May m = Consent(a.who, reason, mark);
    if (m == May::kYes) return true;
    out.Status(200);
    Say s(out, a, m != May::kWait, m == May::kWait);
    if (m == May::kWait) s.p.Text("This did not come from a program, so the owner is being asked on the card's screen and has a minute to answer with a key. Tell them, then call this tool again with the same arguments.");
    else if (m == May::kBusy) s.p.Text("The card is asking its owner about something else. Try again in a minute.");
    else s.p.Text("The owner said no on the card. Go on without it and do not ask again unless they want it.");
    return false;
}

// ---- the tools -------------------------------------------------------------------------------------------------------------------------------
struct Held { mind::Vault* v = host->hold(); ~Held() { host->drop(); } };

bool Same(const char* a, const char* b) { return strcasecmp(a, b) == 0; }

// The newest `most` places of one part of the page, in a ring.
struct Part { const char* head; int most; int n; uint32_t at[14]; void Add(uint32_t place) { at[n++ % most] = place; } };

// The TF card with the complete memory is not in the slot: whoever asks has to know.
void Partly(Pen& p, const mind::Vault* v) { if (v->Linked() && !v->Attached()) p.Text("\nNote: the TF card with the complete memory is not in the card. Only the newest part was read.\n"); }

void Start(Sink& out, const Ask& a, const char* project, Sens most, bool resource = false) {
    enum { kLikes, kFacts, kViews, kPeople, kHere, kThreads, kElse, kParts };
    struct Work { Part part[kParts]; const char* project; Sens most; bool here; int others; uint16_t mine, names[8]; uint32_t name_at[8]; int name_n; Memory m; };
    auto* w = Room<Work>();
    Held h;
    if (!h.v || !w) { std::free(w); return Error(out, a, 200, -32603, "The card has no room for this just now. Try again in a few seconds."); }
    const struct { const char* head; int most; } kPlan[kParts] = {{"How they like to work", 8}, {"Who they are", 6}, {"How they see things", 5}, {"People", 5}, {"This project: decisions and what is known", 14}, {"Open threads", 8}, {"Latest decisions elsewhere", 6}};
    for (int i = 0; i < kParts; ++i) { w->part[i].head = kPlan[i].head; w->part[i].most = kPlan[i].most; }
    w->project = project; w->most = most; w->mine = project[0] ? mind::TopicMark(project) : 0;
    const bool whole = h.v->Metas([](const mind::Meta& m, void* arg) {
        auto* w = static_cast<Work*>(arg);
        if (m.sens > w->most) return true;
        if (m.topic) {
            int i = 0;
            while (i < w->name_n && w->names[i] != m.topic) ++i;
            if (i == w->name_n && i < 8) { w->names[i] = m.topic; w->name_at[i] = m.place; ++w->name_n; }
        }
        const bool here = w->mine && w->mine == m.topic;
        if (m.kind == Kind::kThread) { if (here || !w->project[0]) w->part[kThreads].Add(m.place); else ++w->others; }
        else if (here) w->part[kHere].Add(m.place);
        else if (m.kind == Kind::kLike) w->part[kLikes].Add(m.place);
        else if (m.kind == Kind::kFact && !m.topic) w->part[kFacts].Add(m.place);
        else if ((m.kind == Kind::kView || m.kind == Kind::kWords) && !m.topic) w->part[kViews].Add(m.place);
        else if (m.kind == Kind::kPerson) w->part[kPeople].Add(m.place);
        else if (m.kind == Kind::kChoice || m.kind == Kind::kWork) w->part[kElse].Add(m.place);
        return true;
    }, w);
    out.Status(200);
    {
        Say s(out, a, false, false, resource);
        s.p.Text(kDataNote);
        int shown = 0;
        for (Part& t : w->part) {
            if (!t.n) continue;
            s.p.Text("\n## "); s.p.Text(t.head); s.p.Text("\n");
            for (int i = 0; i < std::min(t.n, t.most); ++i) if (h.v->At(t.at[(t.n - 1 - i) % t.most], &w->m) && (&t != &w->part[kHere] || Same(w->m.topic, project))) { Line(s.p, w->m, &t != &w->part[kHere]); ++shown; }
            if (t.n > t.most) s.p.F("(%d older ones: context_list or context_search)\n", t.n - t.most);
        }
        if (!whole) s.p.Text("\nThe store could not be read to its end; the TF card may have been taken out just now. Ask again.\n");
        else if (!shown) s.p.Text("\nNothing is recorded yet. When the owner decides something worth keeping, offer context_remember.\n");
        if (project[0] && !w->part[kHere].n && !w->part[kThreads].n) { s.p.Text("\nNothing is recorded for the project "); s.p.Text(project); s.p.Text(".\n"); }
        if (w->others) s.p.F("\n%d open threads belong to other projects.\n", w->others);
        if (w->name_n) { s.p.Text("\nProjects on the card: "); for (int i = 0; i < w->name_n; ++i) { if (!h.v->At(w->name_at[i], &w->m)) continue; if (i) s.p.Text(", "); s.p.Text(w->m.topic); } s.p.Text("\n"); }
        Partly(s.p, h.v);
    }
    crypto_wipe(w, sizeof(Work));
    std::free(w);
}

void Search(Sink& out, const Ask& a, const char* question, int n, Sens most) {
    auto* m = Room<Memory>();
    uint32_t places[12];
    Held h;
    if (!h.v || !m) { std::free(m); return Error(out, a, 200, -32603, "The card has no room for this just now. Try again in a few seconds."); }
    const int got = h.v->Find(question, most, places, n);
    out.Status(200);
    {
        Say s(out, a);
        s.p.Text(got ? kDataNote : "Nothing on the card fits this question. What is not on the card is not known; do not guess it.");
        if (got) s.p.Text("\n");
        for (int i = 0; i < got; ++i) if (h.v->At(places[i], m)) Line(s.p, *m);
        Partly(s.p, h.v);
    }
    crypto_wipe(m, sizeof(Memory));
    std::free(m);
}

int List(Sink& out, const Ask& a, const char* kind, const char* project, uint32_t after, int n, Sens most) {      // how many were given
    struct Pass { Pen* p; bool any_kind; Kind kind; const char* project; uint32_t after, last; int left; bool more; Sens most; uint16_t mine; mind::Vault* v; Memory* m; };
    auto* m = Room<Memory>();
    struct Free { Memory* m; ~Free() { if (m) crypto_wipe(m, sizeof(Memory)); std::free(m); } } free_{m};
    Held h;
    if (!h.v || !m) { Error(out, a, 200, -32603, "The card has no room for this just now. Try again in a few seconds."); return 0; }
    out.Status(200);
    Say s(out, a);
    Pass p{&s.p, true, Kind::kFact, project, after, after, n, false, most, project[0] ? mind::TopicMark(project) : static_cast<uint16_t>(0), h.v, m};
    p.any_kind = !mind::KindFrom(kind, &p.kind);
    s.p.Text(kDataNote); s.p.Text("\n");
    const bool whole = h.v->Metas([](const mind::Meta& e, void* arg) {
        auto* p = static_cast<Pass*>(arg);
        if (e.id <= p->after || e.sens > p->most || (!p->any_kind && e.kind != p->kind) || (p->mine && p->mine != e.topic)) return true;
        const Memory& m = *p->m;
        if (!p->v->At(e.place, p->m) || (p->project[0] && !Same(p->project, m.topic))) return true;
        if (!p->left) { p->more = true; return false; }
        if (p->any_kind) { p->p->Text(mind::KindName(m.kind)); p->p->Text(" "); }
        Line(*p->p, m);
        p->last = m.id;
        --p->left;
        return true;
    }, &p);
    if (!whole) s.p.Text("\nThe store could not be read to its end; the TF card may have been taken out just now. Ask again.\n");
    else if (p.more) s.p.F("\nMore: call again with after=%lu.\n", static_cast<unsigned long>(p.last));
    else s.p.Text("\nThat is all.\n");
    Partly(s.p, h.v);
    return n - p.left;
}

bool Text(const json::Value& v, const char* name, char* out, size_t size) { out[0] = 0; const json::Value x = v.Get(name); return !x.ok() || x.IsNull() || x.Str(out, size); }

void Remember(Sink& out, const Ask& a, const json::Value& v) {
    auto* m = Room<Memory>(2);
    if (!m) return Error(out, a, 200, -32603, "The card has no room for this just now. Try again in a few seconds.");
    struct Free { Memory* m; ~Free() { crypto_wipe(m, 2 * sizeof(Memory)); std::free(m); } } free_{m};
    char kind[12], sens[12];
    double id = 0;
    v.Get("id").Num(&id);
    const char* wrong = !Text(v, "text", m->text, sizeof(m->text)) || !m->text[0] ? "text: one sentence of at most 480 bytes (about 160 Chinese characters)" : !Text(v, "why", m->why, sizeof(m->why)) ? "why: at most 240 bytes" :
                        !Text(v, "project", m->topic, sizeof(m->topic)) ? "project: a name of at most 40 bytes" : !Text(v, "kind", kind, sizeof(kind)) || !mind::KindFrom(kind, &m->kind) ? "kind: one of those in the description" :
                        !Text(v, "sens", sens, sizeof(sens)) || (sens[0] && !mind::SensFrom(sens, &m->sens)) ? "sens: open, private or sealed" : nullptr;
    if (wrong) { out.Status(200); Say s(out, a, true); s.p.Text("Not remembered. "); s.p.Text(wrong); return; }
    const Sens most = Level(a.who);
    const uint32_t old = id > 0 ? static_cast<uint32_t>(id) : 0;
    if (old) {
        // A program changes only what it may see. What came from a program it may change like that; of the rest the owner sees each change.
        bool seen;
        { Held h; seen = h.v && h.v->Get(old, m + 1) && m[1].sens <= most; }
        if (!seen) { out.Status(200); Say s(out, a, true); s.p.Text("There is no such memory."); return; }
        char say[200];
        std::snprintf(say, sizeof(say), "%.90s -> %.90s", m[1].text, m->text);
        if (!FromProgram(m[1]) && !Let(out, a, say, Mark(old, m->text, m->why))) return;
    }
    m->at = host->now();
    std::snprintf(m->source, sizeof(m->source), "tool %s", a.who.app);
    Held h;
    mind::Vault::Added r = mind::Vault::Added::kFailed;
    if (h.v) {
        if (old) { m->replaces = old; m->sens = std::max(m->sens, m[1].sens); r = h.v->Replace(m) ? mind::Vault::Added::kBetter : r; }
        else r = h.v->Add(m);
    }
    using A = mind::Vault::Added;
    if (r == A::kNew || r == A::kBetter) { host->changed(); Note(a.who.computer, a.who.app, old ? 'c' : 'w'); }
    out.Status(200);
    Say s(out, a, r == A::kFailed || r == A::kFull);
    if (r == A::kFailed) s.p.Text("Not remembered: the store of the card did not take it. Try again.");
    else if (r == A::kFull) s.p.Text("Not remembered: the store of the card is full. The owner has to tidy it.");
    else if (r == A::kSame) s.p.Text("The card knew this already.");
    else s.p.F(r == A::kBetter ? "Remembered in place of an older one (#%lu)." : "Remembered (#%lu).", static_cast<unsigned long>(m->id));
}

void Forget(Sink& out, const Ask& a, const json::Value& v) {
    double id = 0;
    v.Get("id").Num(&id);
    auto* m = Room<Memory>();
    if (!m) return Error(out, a, 200, -32603, "The card has no room for this just now. Try again in a few seconds.");
    struct Free { Memory* m; ~Free() { crypto_wipe(m, sizeof(Memory)); std::free(m); } } free_{m};
    const Sens most = Level(a.who);
    bool seen;
    { Held h; seen = h.v && id > 0 && h.v->Get(static_cast<uint32_t>(id), m) && m->sens <= most; }
    if (!seen) { out.Status(200); Say s(out, a, true); s.p.Text("There is no such memory."); return; }
    if (!FromProgram(*m) && !Let(out, a, m->text, Mark(m->id, "", ""))) return;
    bool ok;
    { Held h; ok = h.v && h.v->Forget(m->id); }
    if (ok) { host->changed(); Note(a.who.computer, a.who.app, 'f'); }
    out.Status(200);
    Say s(out, a, !ok);
    s.p.Text(ok ? "Forgotten." : "Not forgotten: the store of the card did not take it.");
}

void Status(Sink& out, const Ask& a) {
    mind::Vault::Stats st{};
    bool ok, partly = false;
    { Held h; ok = h.v != nullptr; if (ok) { st = h.v->GetStats(); partly = h.v->Linked() && !h.v->Attached(); } }
    char day[11];
    Day(st.newest, day);
    out.Status(200);
    Say s(out, a, !ok);
    s.p.Text(host->card);
    if (!ok) { s.p.Text(" is here, but its store cannot be read just now."); return; }
    s.p.F(": %d memories, the newest of ", st.living); s.p.Text(day); s.p.Text(". ");
    s.p.Text("This computer may read and add");
    {
        Guard g;
        const Computer* c = a.who.computer < kComputers ? &computers[a.who.computer] : nullptr;
        s.p.Text(c && c->flags & kPrivateToo ? ", private ones too" : ", private ones not");
        if (!c || c->term == Term::kAlways) s.p.Text(", until the owner removes it.");
        else s.p.F(", for %d more minutes.", static_cast<int>((stays[a.who.computer] - host->ms()) / kMinute));
    }
    if (partly) s.p.Text(" The TF card with the complete memory is not in the card; only the newest part answers.");
    if (host->test) s.p.Text(" TEST IMAGE: a program can give the consent itself.");
}

// Buffers of a request: from the heap, because below it lie the store, the file system and the driver of the TF card, in a task with a small stack.
template <class T> struct Kept { T* p = static_cast<T*>(std::calloc(1, sizeof(T))); ~Kept() { std::free(p); } explicit operator bool() const { return p; } T* operator->() const { return p; } };

[[gnu::noinline]] void Call(Sink& out, const Ask& a) {
    struct Words { char name[24], project[mind::kMaxTopic + 1], text[300], kind[12]; };
    Kept<Words> words;
    if (!words) return Error(out, a, 200, -32603, "The card has no room for this just now. Try again in a few seconds.");
    auto& [name, project, text, kind] = *words.p;
    a.params.Get("name").Str(name, sizeof(name));
    const json::Value v = a.params.Get("arguments");
    const auto is = [&](const char* n) { return std::strcmp(name, n) == 0; };
    const Sens most = Level(a.who);
    const auto read = [&] { Note(a.who.computer, a.who.app, 'r'); };
    double num = 0;
    Text(v, "project", project, sizeof(project));
    if (is("card_status")) return Status(out, a);
    if (is("context_remember")) return Remember(out, a, v);
    if (is("context_forget")) return Forget(out, a, v);
    const auto bad = [&](const char* why) { out.Status(200); Say s(out, a, true); s.p.Text(why); };
    if (is("context_start")) {
        read();
        Start(out, a, project, most);
    } else if (is("context_search")) {
        if (!Text(v, "question", text, sizeof(text)) || !text[0]) return bad("question: at most 290 bytes (about 95 Chinese characters)");
        const int n = v.Get("limit").Num(&num) ? std::clamp(static_cast<int>(num), 1, 12) : 8;
        read();
        Search(out, a, text, n, most);
    } else if (is("context_list")) {
        Text(v, "kind", kind, sizeof(kind));
        const uint32_t after = v.Get("after").Num(&num) && num > 0 ? static_cast<uint32_t>(num) : 0;
        // The program of the computer says when it copies into a folder; the owner sees that apart from reading.
        bool copy = false;
        if (v.Get("copy").ok()) { char b[8]; copy = v.Get("copy").Str(b, sizeof(b)) && !std::strcmp(b, "folder"); }
        if (!copy) read();
        const int given = List(out, a, kind, project, after, 40, most);
        if (copy && given) Note(a.who.computer, a.who.app, 'k', given);
    } else {
        Error(out, a, 400, -32602, "Unknown tool");
    }
}

// ---- the protocol ---------------------------------------------------------------------------------------------------------------------------
void Reply(Sink& out, const Ask& a, const char* rest, bool cached = false) {
    out.Status(200);
    Pen p(out);
    Result(p, a);
    if (cached && a.who.modern) p.Raw("\"ttlMs\":3600000,\"cacheScope\":\"public\",");
    p.Raw(rest);
    p.Raw("}}");
}

[[gnu::noinline]] void Initialize(Sink& out, const Ask& a) {
    char asked[16] = "", b[200];
    const char* use = kOlder[0];
    a.params.Get("protocolVersion").Str(asked, sizeof(asked));
    for (const char* o : kOlder) if (std::strcmp(asked, o) == 0) use = o;
    out.Status(200);
    Pen p(out);
    Result(p, a);
    std::snprintf(b, sizeof(b), "\"protocolVersion\":\"%s\",\"capabilities\":%s,\"serverInfo\":%s,\"instructions\":", use, kCapabilities, kServer);
    p.Raw(b);
    p.Quote(true); p.Text(kInstructions); p.Quote(false);
    p.Raw("}}");
}

void Rpc(const char* body, size_t n, Caller who, const Head* head, Sink& out) {
    const json::Value v = json::Parse(body, n);
    Ask a{nullptr, 0, who, v.Get("params")};
    struct Words { char method[32], version[16], name[96], app[80], b[96]; };
    Kept<Words> words;
    if (!words) return Error(out, a, 200, -32603, "The card has no room for this just now. Try again in a few seconds.");
    auto& [method, version, name, app, b] = *words.p;
    if (!v.IsObject() || !v.Get("method").Str(method, sizeof(method))) return Error(out, a, 400, -32600, "Not a request of the Model Context Protocol");
    const json::Value id = v.Get("id"), meta = a.params.Get("_meta");
    if (id.ok() && !id.IsNull() && !id.IsObject() && !id.IsArray() && id.Length() <= 80) { a.id = id.begin(); a.id_n = id.Length(); }
    if (!a.id) { out.Status(202); return; }              // a notification: nothing here waits for one
    const json::Value client = meta.Get("io.modelcontextprotocol/clientInfo");
    if (client.Get("title").Str(app, sizeof(app)) || client.Get("name").Str(app, sizeof(app))) Clean(a.who.app, sizeof(a.who.app), app);
    a.who.modern = meta.Get("io.modelcontextprotocol/protocolVersion").Str(version, sizeof(version));
    const auto is = [&](const char* m) { return std::strcmp(method, m) == 0; };
    if (a.who.modern) {
        if (head) {
            // The headers have to say what the body says.
            const json::Value named = a.params.Get(is("resources/read") ? "uri" : "name");
            const bool needs = is("tools/call") || is("resources/read") || is("prompts/get");
            named.Str(name, sizeof(name));
            std::snprintf(b, sizeof(b), "%s", head->name);
            if (std::strcmp(head->version, version) || std::strcmp(head->method, method) || (needs && std::strcmp(b, name))) return Error(out, a, 400, -32020, "Header mismatch: MCP-Protocol-Version, Mcp-Method and Mcp-Name have to repeat the body");
        }
        if (std::strcmp(version, kModern)) return Error(out, a, 400, -32022, "Unsupported protocol version", "{\"supported\":[\"2026-07-28\",\"2025-11-25\",\"2025-06-18\",\"2025-03-26\"]}");
    }
    if (is("initialize")) {
        a.who.modern = false;
        Initialize(out, a);
    } else if (is("server/discover")) {
        out.Status(200);
        Pen p(out);
        Result(p, a);
        p.Raw("\"supportedVersions\":[\"2026-07-28\",\"2025-11-25\",\"2025-06-18\",\"2025-03-26\"],\"capabilities\":"); p.Raw(kCapabilities);
        p.Raw(",\"_meta\":{\"io.modelcontextprotocol/serverInfo\":"); p.Raw(kServer);
        p.Raw("},\"ttlMs\":3600000,\"cacheScope\":\"public\",\"instructions\":");
        p.Quote(true); p.Text(kInstructions); p.Quote(false);
        p.Raw("}}");
    } else if (is("ping")) { out.Status(200); Pen p(out); Begin(p, a); p.Raw(",\"result\":{}}"); }
    else if (is("tools/list")) Reply(out, a, kTools, true);
    else if (is("tools/call")) Call(out, a);
    else if (is("resources/list")) Reply(out, a, kResources, true);
    else if (is("resources/templates/list")) Reply(out, a, "\"resourceTemplates\":[]", true);
    else if (is("prompts/list")) Reply(out, a, kPrompts, true);
    else if (is("prompts/get")) {
        if (!a.params.Get("name").Str(name, sizeof(name)) || std::strcmp(name, "wrap_up")) return Error(out, a, 400, -32602, "Unknown prompt");
        Reply(out, a, kWrapUp);
    } else if (is("resources/read")) {
        if (!a.params.Get("uri").Str(name, sizeof(name)) || std::strcmp(name, "card://context")) return Error(out, a, 400, -32602, "Resource not found");
        Note(a.who.computer, a.who.app, 'r');
        Start(out, a, "", Level(a.who), true);
    } else Error(out, a, 404, -32601, "Method not found");
}

// ---- frames ---------------------------------------------------------------------------------------------------------------------------------
void Refuse(Out& out, No why) { const uint8_t b[2] = {0xEE, why}; out.Frame(b, 2); }

bool Slowly() {
    const int64_t now = host->ms();
    if (now - bucket_at > kMinute) { bucket_at = now; bucket = 10; }
    return bucket-- <= 0;
}

Session* NewSession() {
    Session* s = &sessions[0];
    for (Session& o : sessions) { if (!o.state) { s = &o; break; } if (o.used < s->used) s = &o; }
    crypto_wipe(s, sizeof(Session));
    do host->random(reinterpret_cast<uint8_t*>(&s->id), 4); while (!s->id);
    s->since = s->used = host->ms();
    s->computer = -1;
    return s;
}
Session* ById(uint32_t id) {
    for (Session& s : sessions) if (s.state && s.id == id && host->ms() - s.since < kSessionMs) return &s;
    return nullptr;
}

// Pieces of an answer, sealed. The count of a piece comes from the count of the request, which never repeats.
class Sealed : public Sink {
public:
    Sealed(Out& out, const Session& s, uint64_t count) : out_(out), id_(s.id), count_(count << 20) { std::memcpy(key_, s.out, 32); b_ = static_cast<uint8_t*>(std::malloc(kHead + 1 + kPiece + 16)); ok_ = b_ != nullptr; }
    ~Sealed() override { Send(true); crypto_wipe(key_, 32); std::free(b_); }
    void Status(int) override {}
    void Begun() { Send(false); }            // an empty piece at once: the other side knows that somebody is at work, and need not wait long when nobody is
    bool Write(const char* t, size_t n) override {
        while (n && ok_) { const size_t k = std::min(n, kPiece - n_); std::memcpy(b_ + kHead + 1 + n_, t, k); n_ += k; t += k; n -= k; if (n_ == kPiece) Send(false); }
        return ok_;
    }
private:
    static constexpr size_t kHead = 13, kPiece = 600;
    void Send(bool last) {
        if (!ok_) return;
        b_[0] = 0x84;
        Put32(b_ + 1, id_);
        Put64(b_ + 5, count_);
        b_[kHead] = last;
        ok_ = anetlite::noise_seal(key_, count_, b_, kHead, b_ + kHead, n_ + 1, b_ + kHead) && out_.Frame(b_, kHead + 1 + n_ + 16);
        ++count_;
        n_ = 0;
    }
    Out& out_;
    uint32_t id_;
    uint64_t count_;
    uint8_t key_[32];
    uint8_t* b_;
    size_t n_ = 0;
    bool ok_;
};

void Request(uint8_t* f, size_t n, bool cable, Out& out) {
    if (n < 13 + 16) return Refuse(out, kBad);
    Session copy;
    const uint64_t count = Get64(f + 5);
    {
        Guard g;
        Sweep();
        Session* s = ById(Get32(f + 1));
        if (!s || s->cable != cable) return Refuse(out, kNoSession);      // a channel stays on the way it was opened
        if (count <= s->last || count >> 40 || !anetlite::noise_open(s->in, count, f, 13, f + 13, n - 13, f + 13)) return Refuse(out, kBad);
        s->last = count;
        s->used = host->ms();
        if (s->state == 1 && (open_wish.session != s->id || Late())) { if (open_wish.session == s->id) open_wish = {}; s->state = 3; }
        if (s->state == 1) host->ask();
        copy = *s;
        if (s->state == 3) crypto_wipe(s, sizeof(Session));
    }
    {
        Sealed say(out, copy, count);
        const char* text = reinterpret_cast<const char*>(f + 13);
        if (copy.state != 2) {
            char b[60];
            std::snprintf(b, sizeof(b), "{\"pair\":\"%s\",\"number\":\"%04d\"}", copy.state == 1 ? "wait" : "no", copy.number);
            say.Write(b, std::strlen(b));
        } else {
            Caller who{copy.computer, "", true};
            std::snprintf(who.app, sizeof(who.app), "%s", copy.app[0] ? copy.app : "program");
            say.Begun();
            Rpc(text, n - 13 - 16, who, nullptr, say);
        }
    }
    crypto_wipe(&copy, sizeof(copy));
}

void Hello(const uint8_t* f, size_t n, bool cable, Out& out) {
    if (n < 3 || f[1] != kVersion) return Refuse(out, kBad);
    Guard g;
    if (!cable && Slowly()) return Refuse(out, kSlowly);
    Sweep();
    auto* h = new (std::nothrow) NoiseHandshake;
    if (!h) return Refuse(out, kNoMemory);
    uint8_t e[32], load[8], b[5 + 32 + 48 + 32];
    host->random(e, 32);
    h->Start(NoisePattern::kIK, false, reinterpret_cast<const uint8_t*>(kPrologue), sizeof(kPrologue) - 1, secret, nullptr, nullptr, e);
    crypto_wipe(e, 32);
    int who = -1;
    if (h->Read(f + 2, n - 2, load, sizeof(load)) >= 0) for (int i = 0; i < kComputers; ++i) if (computers[i].used && !crypto_verify32(computers[i].key, h->Remote())) who = i;
    if (who >= 0 && (computers[who].term == Term::kOnce || (!cable && computers[who].flags & kByItself))) who = -1;
    if (who < 0) { delete h; return Refuse(out, kUnknown); }
    const int k = h->Write(nullptr, 0, b + 5, sizeof(b) - 5);
    if (k > 0) {
        Session* s = NewSession();
        s->computer = who;
        s->state = 2;
        s->cable = cable;
        h->Split(s->out, s->in);
        b[0] = 0x83;
        Put32(b + 1, s->id);
        out.Frame(b, 5 + k);
    } else Refuse(out, kBad);
    delete h;
}

void Pair1(const uint8_t* f, size_t n, bool cable, Out& out) {
    if (n < 3 || f[1] != kVersion) return Refuse(out, kBad);
    Guard g;
    if (!cable && Slowly()) return Refuse(out, kSlowly);
    if (!cable && (!code[0] || host->ms() > code_until)) return Refuse(out, kNoCode);
    if (Late()) open_wish = {};
    if (open_wish.used) return Refuse(out, kBusy);
    delete pairing;
    pairing = new (std::nothrow) NoiseHandshake;
    if (!pairing) return Refuse(out, kNoMemory);
    uint8_t e[32], psk[32], load[8], b[5 + 32 + 48 + 32];
    host->random(e, 32);
    anetlite::noise_hash("anet-context code ", cable ? "" : code, psk);       // over the cable the cable itself is the proof
    pairing->Start(NoisePattern::kXXpsk3, false, reinterpret_cast<const uint8_t*>(kPrologue), sizeof(kPrologue) - 1, secret, nullptr, psk, e);
    crypto_wipe(e, 32); crypto_wipe(psk, 32);
    host->random(reinterpret_cast<uint8_t*>(&pairing_id), 4);
    pairing_cable = cable;
    const int k = pairing->Read(f + 2, n - 2, load, sizeof(load)) < 0 ? -1 : pairing->Write(nullptr, 0, b + 5, sizeof(b) - 5);
    if (k <= 0) { delete pairing; pairing = nullptr; return Refuse(out, kBad); }
    b[0] = 0x81;
    Put32(b + 1, pairing_id);
    out.Frame(b, 5 + k);
}

// The computer of this channel is known from now on. Those that let themselves in never push out one the owner allowed.
bool Admit(Session* s, Term term, uint8_t flags) {
    int at = -1;
    for (int i = 0; i < kComputers; ++i) if (computers[i].used && !std::memcmp(computers[i].key, s->key, 32)) at = i;
    for (int i = 0; i < kComputers && at < 0; ++i) if (!computers[i].used) at = i;
    if (at < 0) for (int i = 0; i < kComputers; ++i) if ((!flags || computers[i].flags & kByItself) && (at < 0 || computers[i].seen < computers[at].seen)) at = i;
    if (at < 0) return false;
    if (flags && computers[at].used && !(computers[at].flags & kByItself)) { s->computer = at; s->state = 2; return true; }      // the owner has allowed it before
    if (computers[at].used) { s->computer = -1; Remove(at); }
    Computer& c = computers[at];
    std::memcpy(c.key, s->key, 32);
    std::memcpy(c.name, s->name, sizeof(c.name));
    c.used = 1;
    c.flags = flags;
    c.term = term;
    c.added = c.seen = host->now();
    stays[at] = Until(term);
    s->computer = at;
    s->state = 2;
    if (term == Term::kAlways) SaveComputers();
    return true;
}

void Pair3(const uint8_t* f, size_t n, bool cable, Out& out) {
    Guard g;
    if (!pairing || n < 6 || Get32(f + 1) != pairing_id || pairing_cable != cable) return Refuse(out, kNoSession);
    NoiseHandshake* h = pairing;
    pairing = nullptr;
    if (!cable) NoCode();                          // one try for each code
    uint8_t load[2 * kName + 40] = {};
    const int k = h->Read(f + 5, n - 5, load, sizeof(load) - 1);
    if (k < 0) { delete h; return Refuse(out, kBad); }
    if (Late()) open_wish = {};
    if (open_wish.used) { delete h; return Refuse(out, kBusy); }
    if (refused_until > host->ms() && !crypto_verify32(refused, h->Remote())) { delete h; return Refuse(out, kSaidNo); }
    Session* s = NewSession();
    s->state = 1;
    s->cable = cable;
    h->Split(s->out, s->in);
    std::memcpy(s->key, h->Remote(), 32);
    s->number = (h->Hash()[0] | h->Hash()[1] << 8 | h->Hash()[2] << 16) % 10000;
    delete h;
    const char* computer = reinterpret_cast<char*>(load);
    const size_t at = std::strlen(computer) + 1;
    Clean(s->name, sizeof(s->name), computer[0] ? computer : "Computer");
    Clean(s->app, sizeof(s->app), at < static_cast<size_t>(k) ? computer + at : "");
    uint8_t b[5] = {0x82};
    Put32(b + 1, s->id);
    // Two programs that start together on a new computer: the owner has just said yes to the first, and it is the same computer.
    for (int i = 0; i < kComputers; ++i) if (computers[i].used && computers[i].term != Term::kOnce && (cable || !(computers[i].flags & kByItself)) && !crypto_verify32(computers[i].key, s->key)) {
        s->computer = i;
        s->state = 2;
        out.Frame(b, 5);
        return;
    }
    open_wish = {};
    open_wish.used = true;
    open_wish.computer = -1;
    open_wish.session = s->id;
    open_wish.until = host->ms() + kWishMs;
    open_wish.wish.need = Need::kPair;
    open_wish.wish.cable = cable;
    open_wish.wish.number = s->number;
    std::memcpy(open_wish.wish.computer, s->name, sizeof(s->name));
    std::memcpy(open_wish.wish.app, s->app, sizeof(s->app));
    if (cable && settings.usb == Usb::kAll) { if (!Admit(s, Term::kAlways, kByItself)) s->state = 3; open_wish = {}; }
    else host->ask();
    // From here the computer asks with frames of kind 4 whether it was accepted.
    out.Frame(b, 5);
}

}  // namespace

void Init(const Host* h) {
    host = h;
    Guard g;
    if (!host->load("ctxkey", secret, 32)) { host->random(secret, 32); host->save("ctxkey", secret, 32); }
    if (!host->load("pcs2", computers, sizeof(computers))) std::memset(computers, 0, sizeof(computers));
    if (!host->load("uses", uses, sizeof(uses))) std::memset(uses, 0, sizeof(uses));
    if (!host->load("set", &settings, sizeof(settings)) || settings.usb > Usb::kOff) settings = {1, Usb::kAsk, {}};
    for (Use& u : uses) u.computer[sizeof(u.computer) - 1] = u.app[sizeof(u.app) - 1] = 0;
    if (!host->load("token", token, sizeof(token))) token[0] = 0;
    for (Computer& c : computers) c.name[kName] = 0;
}

void Take(uint8_t* f, size_t n, bool cable, Out& out) {
    if (!n || n > kMostFrame) return Refuse(out, kBad);
    { Guard g; if (!settings.on || (cable && settings.usb == Usb::kOff)) return Refuse(out, kOff); }
    switch (f[0]) {
        case 1: return Pair1(f, n, cable, out);
        case 2: return Pair3(f, n, cable, out);
        case 3: return Hello(f, n, cable, out);
        case 4: return Request(f, n, cable, out);
        default: return Refuse(out, kBad);
    }
}

bool ReadHttp(char* text, Http* out) {
    *out = {0, 0, false, {"", "", "", "", "", "", "", "", {nullptr, nullptr, nullptr}}};
    char* line = std::strstr(text, "\r\n");
    if (!line) return false;
    *line = 0;
    if (!std::strcmp(text, "POST /ctx HTTP/1.1")) out->kind = 'c';
    else if (!std::strcmp(text, "POST /mcp HTTP/1.1")) out->kind = 'm';
    for (line += 2; *line && std::strncmp(line, "\r\n", 2);) {
        char* end = std::strstr(line, "\r\n");
        char* colon = end ? static_cast<char*>(std::memchr(line, ':', end - line)) : nullptr;
        if (!colon || colon == line || colon[-1] == ' ') return false;
        *end = *colon = 0;
        char* value = colon + 1;
        while (*value == ' ' || *value == '\t') ++value;
        for (char* p = end; p > value && (p[-1] == ' ' || p[-1] == '\t'); --p) p[-1] = 0;
        const auto is = [&](const char* name) { return strcasecmp(line, name) == 0; };
        if (is("Content-Length")) { char* rest; if (out->length || *value < '0' || *value > '9') return false; out->length = std::strtol(value, &rest, 10); if (*rest || out->length < 0) return false; }
        else if (is("Transfer-Encoding")) return false;                  // nobody who asks this card needs it
        else if (is("Origin")) { out->origin = true; out->head.origin = "?"; }
        else if (is("Host")) out->head.host = value;
        else if (is("Content-Type")) out->head.type = value;
        else if (is("Authorization")) { if (!strncasecmp(value, "Bearer ", 7)) out->head.bearer = value + 7; }
        else if (is("MCP-Protocol-Version")) out->head.version = value;
        else if (is("Mcp-Method")) out->head.method = value;
        else if (is("Mcp-Name")) out->head.name = value;
        else if (is("User-Agent")) out->head.agent = value;
        line = end + 2;
    }
    return true;
}

void Direct(const Head& h, const char* body, size_t n, Sink& out) {
    Ask none{};
    // A page in a browser always says where it comes from; no page has business here.
    if (h.origin[0]) return Error(out, none, 403, -32600, "Web pages may not ask this card");
    char name[64];
    std::snprintf(name, sizeof(name), "%s", h.host);
    if (char* colon = std::strchr(name, ':')) *colon = 0;
    bool mine = false;
    for (const char* o : h.own) mine |= o && o[0] && strcasecmp(o, name) == 0;
    if (!mine) return Error(out, none, 403, -32600, "Wrong host name");
    {
        Guard g;
        uint8_t a[32] = {}, b[32] = {};
        std::memcpy(a, token, 26);
        std::memcpy(b, h.bearer, std::min<size_t>(std::strlen(h.bearer), 27));
        if (!settings.on) return Error(out, none, 403, -32600, "The owner has switched this off on the card");
        if (!token[0] || crypto_verify32(a, b)) return Error(out, none, Slowly() ? 429 : 401, -32600, "The token of the card is missing or old");
    }
    if (strncasecmp(h.type, "application/json", 16)) return Error(out, none, 415, -32600, "Content-Type has to be application/json");
    if (n > kMostFrame) return Error(out, none, 413, -32600, "Too long");
    Caller who{kDirect, "", false};
    char app[kName + 1];
    Clean(app, sizeof(app), h.agent);
    if (char* cut = std::strpbrk(app, "/ ")) *cut = 0;
    std::snprintf(who.app, sizeof(who.app), "%s", app[0] ? app : "HTTP client");
    Rpc(body, n, who, &h, out);
}

bool Waiting(Wish* out) {
    Guard g;
    if (!open_wish.used || Late()) return false;
    if (out) *out = open_wish.wish;
    return true;
}

void Answer(bool yes, Term term) {
    Guard g;
    Open& o = open_wish;
    if (!o.used) return;
    if (o.wish.need == Need::kPair) {
        Session* s = ById(o.session);
        if (s && !yes) { std::memcpy(refused, s->key, 32); refused_until = host->ms() + kQuiet; }
        if (s && (!yes || !Admit(s, term, 0))) s->state = 3;
    } else if (yes) allowed = {o.computer, o.mark, host->ms() + 2 * kMinute};
    else quiet[std::min(o.computer, kComputers)] = host->ms() + kQuiet;
    o = {};
}

void Remove(int computer) {
    Guard g;
    if (allowed.computer == computer) allowed = {};
    if (open_wish.used && open_wish.wish.need != Need::kPair && open_wish.computer == computer) open_wish = {};
    if (computer < 0 || computer >= kComputers) return;
    for (Session& s : sessions) if (s.computer == computer) crypto_wipe(&s, sizeof(s));
    const bool kept = computers[computer].term == Term::kAlways;
    crypto_wipe(&computers[computer], sizeof(Computer));
    quiet[computer] = 0;
    if (kept) SaveComputers();
}

void SetPrivate(int computer, bool on) {
    Guard g;
    if (computer < 0 || computer >= kComputers || !computers[computer].used) return;
    Computer& c = computers[computer];
    c.flags = on ? c.flags | kPrivateToo : c.flags & ~kPrivateToo;
    SaveComputers();
}

int Computers(Computer* out, int capacity, int* index) {
    Guard g;
    Sweep();
    int n = 0;
    for (int i = 0; i < kComputers && n < capacity; ++i) if (computers[i].used) { out[n] = computers[i]; index[n++] = i; }
    return n;
}

int Uses(Use* out, int capacity) {
    Guard g;
    int n = 0;
    while (n < std::min(capacity, kUses) && uses[n].times) { out[n] = uses[n]; ++n; }
    return n;
}

bool Reading() { Guard g; return host && host->ms() - used_at < 3000; }

Settings GetSettings() { Guard g; return settings; }
void SetOn(bool on) { Guard g; settings.on = on; host->save("set", &settings, sizeof(settings)); }
void SetUsb(Usb usb) {
    Guard g;
    settings.usb = usb;
    host->save("set", &settings, sizeof(settings));
    if (usb != Usb::kAll) for (int i = 0; i < kComputers; ++i) if (computers[i].used && computers[i].flags & kByItself) Remove(i);
}

#ifdef CTX_DRAW                                   // only for tools/context/pages: states to draw, without a computer that asks
void DrawTest(bool cable, const char* computer, const char* app) {
    Session* s = NewSession();
    s->state = 1; s->cable = cable; host->random(s->key, 32); s->number = 4711;
    Clean(s->name, sizeof(s->name), computer);
    open_wish = {true, {Need::kPair, cable, "", "", "", s->number}, -1, s->id, 0, host->ms() + kWishMs};
    std::memcpy(open_wish.wish.computer, s->name, sizeof(s->name));
    Clean(open_wish.wish.app, sizeof(open_wish.wish.app), app);
}
void DrawChange(const char* app, const char* text) { Caller c{0, "", true}; Clean(c.app, sizeof(c.app), app); Consent(c, text, 1); }
void DrawUse(int computer, const char* app, char what) { Note(computer, app, what); }
#endif

void NewCode(char out[kCode + 1]) {
    Guard g;
    uint8_t r[kCode];
    host->random(r, sizeof(r));
    for (int i = 0; i < kCode; ++i) code[i] = k32[r[i] & 31];
    code[kCode] = 0;
    code_until = host->ms() + kCodeMs;
    std::memcpy(out, code, kCode + 1);
}
void NoCode() { Guard g; crypto_wipe(code, sizeof(code)); }

bool DirectOn() { Guard g; return token[0] != 0; }
void SetDirect(bool on) {
    Guard g;
    crypto_wipe(token, sizeof(token));
    if (on) {
        uint8_t r[26];
        host->random(r, sizeof(r));
        for (int i = 0; i < 26; ++i) token[i] = k32[r[i] & 31];
    }
    host->save("token", token, sizeof(token));
}
void Fingerprint(char out[9]) {
    uint8_t pub[32], h[32];
    anetlite::noise_public(secret, pub);
    anetlite::noise_digest(pub, 32, h);
    std::snprintf(out, 9, "%02x%02x%02x%02x", h[0], h[1], h[2], h[3]);
}
void Token(char out[27]) { Guard g; std::memcpy(out, token, 27); }

}  // namespace ctx
