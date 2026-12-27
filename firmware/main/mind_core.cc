#include "mind_core.h"

#include <algorithm>
#include <cstdlib>
#include <new>
#include <strings.h>
#include <cstring>
#include <unistd.h>

#include "monocypher.h"

namespace mind {
namespace {

constexpr char kMagic[] = "ANETMIND";
constexpr uint32_t kHead = 32;
constexpr int kFrame = 4 + 24 + 16;
constexpr int kFixed = 20;
constexpr int kMostPlain = kFixed + kMaxSource + kMaxText + kMaxWhy + kMaxTopic;

void Put16(uint8_t* p, uint32_t v) { p[0] = v; p[1] = v >> 8; }
void Put32(uint8_t* p, uint32_t v) { Put16(p, v); Put16(p + 2, v >> 16); }
uint32_t Get16(const uint8_t* p) { return p[0] | p[1] << 8; }
uint32_t Get32(const uint8_t* p) { return Get16(p) | Get16(p + 2) << 16; }

// Cuts a text at most `size` bytes long at the border of a character.
int Fit(const char* s, int most) {
    int n = static_cast<int>(std::strlen(s));
    if (n <= most) return n;
    n = most;
    while (n > 0 && (static_cast<uint8_t>(s[n]) & 0xC0) == 0x80) --n;
    return n;
}

int Pack(const Memory& m, uint8_t* p) {
    const int source = Fit(m.source, kMaxSource), text = Fit(m.text, kMaxText), why = Fit(m.why, kMaxWhy), topic = Fit(m.topic, kMaxTopic);
    p[0] = static_cast<uint8_t>(m.kind);
    p[1] = static_cast<uint8_t>(m.sens);
    p[2] = (m.gone ? 1 : 0) | (topic ? 2 : 0);
    p[3] = static_cast<uint8_t>(source);
    Put32(p + 4, m.id);
    Put32(p + 8, m.at);
    Put32(p + 12, m.replaces);
    Put16(p + 16, text);
    Put16(p + 18, why);
    std::memcpy(p + kFixed, m.source, source);
    std::memcpy(p + kFixed + source, m.text, text);
    std::memcpy(p + kFixed + source + text, m.why, why);
    std::memcpy(p + kFixed + source + text + why, m.topic, topic);
    return kFixed + source + text + why + topic;
}

bool Unpack(const uint8_t* p, int n, Memory* m) {
    if (n < kFixed) return false;
    const int source = p[3], text = Get16(p + 16), why = Get16(p + 18), topic = n - kFixed - source - text - why;
    if (source > kMaxSource || text > kMaxText || why > kMaxWhy || topic < 0 || topic > kMaxTopic || (p[2] & 2) != (topic ? 2 : 0) || p[0] >= static_cast<int>(Kind::kCount) || p[1] > 2) return false;
    m->kind = static_cast<Kind>(p[0]);
    m->sens = static_cast<Sens>(p[1]);
    m->gone = p[2] & 1;
    m->id = Get32(p + 4);
    m->at = Get32(p + 8);
    m->replaces = Get32(p + 12);
    const char* s = reinterpret_cast<const char*>(p + kFixed);
    std::memcpy(m->source, s, source); m->source[source] = 0;
    std::memcpy(m->text, s + source, text); m->text[text] = 0;
    std::memcpy(m->why, s + source + text, why); m->why[why] = 0;
    std::memcpy(m->topic, s + source + text + why, topic); m->topic[topic] = 0;
    return true;
}

// ---- words: a text as a set of hashes, pairs of neighbouring Chinese characters and whole words of letters ------------------------------
constexpr int kUnits = 160;
struct Units { uint16_t h[kUnits]; int n; };

uint32_t Next(const char** s) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(*s);
    uint32_t c = p[0]; int n = 1;
    if (c >= 0xF0 && p[1] && p[2] && p[3]) { c = (c & 7) << 18 | (p[1] & 63) << 12 | (p[2] & 63) << 6 | (p[3] & 63); n = 4; }
    else if (c >= 0xE0 && c < 0xF0 && p[1] && p[2]) { c = (c & 15) << 12 | (p[1] & 63) << 6 | (p[2] & 63); n = 3; }
    else if (c >= 0xC0 && c < 0xE0 && p[1]) { c = (c & 31) << 6 | (p[1] & 63); n = 2; }
    *s += n;
    return c;
}

bool Wide(uint32_t c) { return (c >= 0x3400 && c < 0xA000) || (c >= 0x3040 && c < 0x3100) || (c >= 0xAC00 && c < 0xD7B0) || c >= 0x20000; }
bool Letter(uint32_t c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 0xC0 && c < 0x250) || (c >= 0x370 && c < 0x530); }
// Characters that say nothing about the matter.
bool Empty(uint32_t c) {
    static const char* const kWords = "的了吗呢吧啊是我你他她它们在有和就都也很这那个什么怎么";
    for (const char* s = kWords; *s;) if (Next(&s) == c) return true;
    return false;
}

void Take(const char* s, Units* u) {
    uint32_t last = 0, word = 0; int letters = 0;
    auto add = [&](uint32_t x) {
        x = x * 2654435761u; const uint16_t h = x >> 16;
        for (int i = 0; i < u->n; ++i) if (u->h[i] == h) return;
        if (u->n < kUnits) u->h[u->n++] = h;
    };
    while (true) {
        uint32_t c = *s ? Next(&s) : 0;
        if (c >= 'A' && c <= 'Z') c += 32;
        if (Letter(c)) { word = word * 31 + c; ++letters; last = 0; continue; }
        if (letters > 1) add(word ^ 0x5A5A0000u);
        word = 0; letters = 0;
        if (Wide(c)) {
            if (last && !(Empty(last) && Empty(c))) add(last << 16 ^ c);
            last = c;
        } else last = 0;
        if (!c) break;
    }
}

int Shared(const Units& a, const Units& b) {
    int n = 0;
    for (int i = 0; i < a.n; ++i) for (int k = 0; k < b.n; ++k) if (a.h[i] == b.h[k]) { ++n; break; }
    return n;
}

int Alike(const Units& a, const Units& b) {
    if (!a.n || !b.n) return 0;
    const int s = Shared(a, b);
    return 100 * s / (a.n + b.n - s);
}

struct Names { const char* en; const char* zh; };
constexpr Names kKinds[] = {{"fact", "事实"}, {"like", "喜好"}, {"choice", "决定"}, {"person", "人"}, {"work", "项目"}, {"view", "想法"}, {"event", "经历"}, {"words", "原话"}, {"thread", "未了"}};
constexpr Names kSens[] = {{"open", "公开"}, {"private", "私密"}, {"sealed", "封存"}};

template <int N>
int Which(const Names (&names)[N], const char* word) {
    while (*word == ' ') ++word;
    int n = static_cast<int>(std::strlen(word));
    while (n > 0 && word[n - 1] == ' ') --n;
    for (int i = 0; i < N; ++i)
        for (const char* s : {names[i].en, names[i].zh}) if (static_cast<int>(std::strlen(s)) == n && strncasecmp(s, word, n) == 0) return i;
    return -1;
}

}  // namespace

const char* KindName(Kind kind) { return kKinds[static_cast<int>(kind) % static_cast<int>(Kind::kCount)].en; }
const char* SensName(Sens sens) { return kSens[static_cast<int>(sens) % 3].en; }
bool KindFrom(const char* word, Kind* out) { const int i = Which(kKinds, word); if (i < 0) return false; *out = static_cast<Kind>(i); return true; }
bool SensFrom(const char* word, Sens* out) { const int i = Which(kSens, word); if (i < 0) return false; *out = static_cast<Sens>(i); return true; }

int Alike(const char* a, const char* b) {
    auto* u = static_cast<Units*>(std::calloc(2, sizeof(Units)));
    if (!u) return 0;
    Take(a, &u[0]); Take(b, &u[1]);
    const int r = Alike(u[0], u[1]);
    std::free(u);
    return r;
}

bool Vault::ReadAll(bool (*sink)(const Memory&, bool, void*), void* arg) {
    FILE* f = std::fopen(path_, "rb");
    if (!f) return false;
    struct Room { uint8_t sealed[kMostPlain], plain[kMostPlain]; Memory m; };
    auto* r = static_cast<Room*>(std::malloc(sizeof(Room)));
    bool good = r != nullptr && std::fseek(f, kHead, SEEK_SET) == 0;
    uint32_t at = kHead;
    while (good && at < end_) {
        uint8_t h[kFrame], extra[20];
        if (std::fread(h, 1, kFrame, f) != kFrame || h[0] != 0xA1 || h[1] != 0x4D) { good = false; break; }
        const uint32_t n = Get16(h + 2);
        if (n < kFixed || n > kMostPlain || std::fread(r->sealed, 1, n, f) != n) { good = false; break; }
        std::memcpy(extra, file_id_, 16);
        Put32(extra + 16, at);
        if (crypto_aead_unlock(r->plain, h + 28, key_, h + 4, extra, sizeof(extra), r->sealed, n) || !Unpack(r->plain, n, &r->m)) { good = false; break; }
        r->m.place = at;
        at += kFrame + n;
        if (!sink(r->m, Dead(r->m.id), arg)) break;
    }
    if (r) { crypto_wipe(r, sizeof(Room)); std::free(r); }
    std::fclose(f);
    return good;
}

bool Vault::At(uint32_t place, Memory* out) {
    const uint32_t end = end_;
    if (place < kHead || place >= end) return false;
    FILE* f = std::fopen(path_, "rb");
    if (!f) return false;
    struct Room { uint8_t h[kFrame], extra[20], sealed[kMostPlain], plain[kMostPlain]; };
    auto* r = static_cast<Room*>(std::malloc(sizeof(Room)));
    bool good = r && std::fseek(f, place, SEEK_SET) == 0 && std::fread(r->h, 1, kFrame, f) == kFrame && r->h[0] == 0xA1 && r->h[1] == 0x4D;
    const uint32_t n = good ? Get16(r->h + 2) : 0;
    good = good && n >= kFixed && n <= kMostPlain && std::fread(r->sealed, 1, n, f) == n;
    if (good) {
        std::memcpy(r->extra, file_id_, 16);
        Put32(r->extra + 16, place);
        good = !crypto_aead_unlock(r->plain, r->h + 28, key_, r->h + 4, r->extra, sizeof(r->extra), r->sealed, n) && Unpack(r->plain, n, out);
        out->place = place;
    }
    if (r) { crypto_wipe(r, sizeof(Room)); std::free(r); }
    std::fclose(f);
    return good && !Dead(out->id);
}

bool Vault::Open(const char* path, const uint8_t* key, Random random) {
    Close();
    std::memcpy(key_, key, 32);
    random_ = random;
    if (!dead_) dead_ = static_cast<uint8_t*>(std::calloc(1, kMaxId / 8 + 1));
    if (!dead_) return false;
    std::memset(dead_, 0, kMaxId / 8 + 1);
    next_ = 1;
    stats_ = {};
    std::snprintf(path_, sizeof(path_), "%s", path);
    // A new file that was finished but not yet put in place, or none at all.
    char fresh[72];
    std::snprintf(fresh, sizeof(fresh), "%s", path);
    if (char* dot = std::strrchr(fresh, '.')) std::snprintf(dot, 5, ".new");
    FILE* f = std::fopen(path_, "rb");
    if (!f && std::rename(fresh, path_) == 0) f = std::fopen(path_, "rb");
    uint8_t h[kHead] = {};
    if (!f) {
        std::memcpy(h, kMagic, 8);
        h[8] = 1;
        random_(h + 16, 16);
        f = std::fopen(path_, "wb");
        const bool ok = f && std::fwrite(h, 1, kHead, f) == kHead;
        if (f && std::fclose(f)) { path_[0] = 0; return false; }
        if (!ok) { path_[0] = 0; return false; }
        std::memcpy(file_id_, h + 16, 16);
        stats_.bytes = end_ = kHead;
        return true;
    }
    if (std::fread(h, 1, kHead, f) != kHead || std::memcmp(h, kMagic, 8) || h[8] != 1) { std::fclose(f); path_[0] = 0; return false; }
    std::memcpy(file_id_, h + 16, 16);
    std::fseek(f, 0, SEEK_END);
    const uint32_t size = static_cast<uint32_t>(std::ftell(f));
    // The borders of the records first: a record that was cut off by a loss of power ends the file.
    uint32_t at = kHead;
    bool sound = true;
    while (at + kFrame <= size) {
        uint8_t q[4];
        if (std::fseek(f, at, SEEK_SET) || std::fread(q, 1, 4, f) != 4) { sound = false; break; }
        const uint32_t n = Get16(q + 2);
        if (q[0] != 0xA1 || q[1] != 0x4D || n < kFixed || n > kMostPlain) { sound = false; break; }
        if (at + kFrame + n > size) break;
        at += kFrame + n;
    }
    // What is cut off is kept beside the file (mind.cut): a damaged length looks like a loss of power.
    if (sound && at < size) {
        char cut[72];
        std::snprintf(cut, sizeof(cut), "%s", fresh);
        std::snprintf(std::strrchr(cut, '.') ? std::strrchr(cut, '.') : cut, 5, ".cut");
        FILE* c = std::fopen(cut, "ab");
        std::fseek(f, at, SEEK_SET);
        uint8_t piece[64];
        size_t got;
        while (c && (got = std::fread(piece, 1, sizeof(piece), f)) > 0) sound = std::fwrite(piece, 1, got, c) == got && sound;
        sound = c && std::fclose(c) == 0 && sound;
    }
    std::fclose(f);
    if (!sound) { path_[0] = 0; return false; }
    end_ = at;
    struct Count { Vault* v; bool first; int n; } c{this, false, 0};
    const bool whole = ReadAll([](const Memory& m, bool, void* arg) {
        auto* c = static_cast<Count*>(arg);
        Vault* v = c->v;
        ++c->n;
        if (m.id >= v->next_) v->next_ = m.id + 1;
        if (m.replaces && m.replaces <= static_cast<uint32_t>(kMaxId)) v->dead_[m.replaces >> 3] |= 1 << (m.replaces & 7);
        if (m.gone && m.id <= static_cast<uint32_t>(kMaxId)) v->dead_[m.id >> 3] |= 1 << (m.id & 7);
        if (!m.gone && m.at > v->stats_.newest) v->stats_.newest = m.at;
        return true;
    }, &c);
    if (!whole && c.n == 0 && end_ > kHead) { path_[0] = 0; return false; }   // another key: leave the file as it is
    if (!whole) { path_[0] = 0; return false; }                                // damaged in the middle: never write over it
    if (end_ < size && truncate(path_, end_)) { path_[0] = 0; return false; }
    int living = 0;
    ReadAll([](const Memory&, bool dead, void* arg) { *static_cast<int*>(arg) += !dead; return true; }, &living);
    stats_.living = living;
    stats_.gone = c.n - living;
    stats_.bytes = end_;
    return true;
}

void Vault::Close() {
    path_[0] = 0;
    crypto_wipe(key_, sizeof(key_));
    std::free(dead_);
    dead_ = nullptr;
}

bool Vault::Write(const Memory& m) {
    struct Room { uint8_t plain[kMostPlain], out[kFrame + kMostPlain]; };
    auto* r = static_cast<Room*>(std::malloc(sizeof(Room)));
    if (!r) return false;
    const int n = Pack(m, r->plain);
    uint8_t extra[20];
    std::memcpy(extra, file_id_, 16);
    Put32(extra + 16, end_);
    r->out[0] = 0xA1; r->out[1] = 0x4D;
    Put16(r->out + 2, n);
    random_(r->out + 4, 24);
    crypto_aead_lock(r->out + kFrame, r->out + 28, key_, r->out + 4, extra, sizeof(extra), r->plain, n);
    FILE* f = std::fopen(path_, "ab");
    bool ok = f && std::fwrite(r->out, 1, kFrame + n, f) == static_cast<size_t>(kFrame + n);
    if (f) { ok = std::fflush(f) == 0 && fsync(fileno(f)) == 0 && ok; ok = std::fclose(f) == 0 && ok; }
    crypto_wipe(r, sizeof(Room));
    std::free(r);
    if (!ok) { if (truncate(path_, end_)) path_[0] = 0; return false; }
    end_ += kFrame + n;
    stats_.bytes = end_;
    return true;
}

Vault::Added Vault::Add(Memory* m) {
    if (!Ready() || !m->text[0]) return Added::kFailed;
    if (end_ > kMaxFile || next_ > static_cast<uint32_t>(kMaxId)) return Added::kFull;
    struct Look { Units mine, other; Kind kind; int best; uint32_t id; int length; Sens sens; };
    auto* k = static_cast<Look*>(std::calloc(1, sizeof(Look)));
    if (!k) return Added::kFailed;
    Take(m->text, &k->mine);
    k->kind = m->kind;
    ReadAll([](const Memory& o, bool dead, void* arg) {
        auto* k = static_cast<Look*>(arg);
        if (dead) return true;
        k->other.n = 0;
        Take(o.text, &k->other);
        const int a = Alike(k->mine, k->other);
        if (a > k->best) { k->best = a; k->id = o.id; k->length = static_cast<int>(std::strlen(o.text) + std::strlen(o.why)); k->sens = o.sens; }
        return true;
    }, k);
    const int best = k->best, length = k->length;
    const uint32_t id = k->id;
    const Sens sens = k->sens;
    std::free(k);
    // Nearly word for word the same: the longer one stays. Much the same: the newer one stands for the older.
    if (best >= 85 && static_cast<int>(std::strlen(m->text) + std::strlen(m->why)) <= length + 6) return Added::kSame;
    if (best >= 62) {
        m->replaces = id;
        if (sens > m->sens) m->sens = sens;      // what was private stays private
        return Replace(m) ? Added::kBetter : Added::kFailed;
    }
    m->replaces = 0;
    return Replace(m) ? Added::kNew : Added::kFailed;
}

bool Vault::Replace(Memory* m) {
    if (!Ready() || next_ > static_cast<uint32_t>(kMaxId)) return false;
    m->id = next_;
    if (!Write(*m)) return false;
    ++next_;
    const bool had = m->replaces && !Dead(m->replaces) && m->replaces < m->id;
    if (m->replaces && m->replaces <= static_cast<uint32_t>(kMaxId)) dead_[m->replaces >> 3] |= 1 << (m->replaces & 7);
    if (m->gone) { dead_[m->id >> 3] |= 1 << (m->id & 7); ++stats_.gone; }
    else { ++stats_.living; if (m->at > stats_.newest) stats_.newest = m->at; }
    if (had) { --stats_.living; ++stats_.gone; }
    return true;
}

bool Vault::Forget(uint32_t id) {
    if (!id || id >= next_ || Dead(id)) return false;
    auto* m = static_cast<Memory*>(std::calloc(1, sizeof(Memory)));
    if (!m) return false;
    m->gone = true;
    m->replaces = id;
    const bool ok = Replace(m);
    std::free(m);
    return ok;
}

bool Vault::Each(Sink sink, void* arg) {
    struct Pass { Sink sink; void* arg; } p{sink, arg};
    return ReadAll([](const Memory& m, bool dead, void* q) { auto* p = static_cast<Pass*>(q); return dead || p->sink(m, p->arg); }, &p);
}

bool Vault::Get(uint32_t id, Memory* out) {
    struct Look { uint32_t id; Memory* out; bool found; } k{id, out, false};
    Each([](const Memory& m, void* arg) { auto* k = static_cast<Look*>(arg); if (m.id != k->id) return true; *k->out = m; k->found = true; return false; }, &k);
    return k.found;
}

int Vault::Find(const char* question, Sens most, uint32_t* places, int capacity) {
    struct Look { Units q, o; Sens most; uint32_t* out; int capacity, n; int score[24]; };
    auto* k = static_cast<Look*>(std::calloc(1, sizeof(Look)));
    if (!k) return 0;
    Take(question, &k->q);
    k->most = most; k->out = places; k->capacity = std::min(capacity, 24);
    Each([](const Memory& m, void* arg) {
        auto* k = static_cast<Look*>(arg);
        if (m.sens > k->most) return true;
        k->o.n = 0;
        Take(m.text, &k->o); Take(m.why, &k->o); Take(m.topic, &k->o);
        const int s = Shared(k->q, k->o);
        if (!s) return true;
        // shared pieces count, a short memory that is all about it more than a long one; the newer of two equals goes first
        const int score = s * 1000 + 600 * s / (k->o.n + 4);
        int at = k->n;
        while (at > 0 && k->score[at - 1] <= score) --at;
        if (at >= k->capacity) return true;
        const int last = std::min(k->n, k->capacity - 1);
        for (int i = last; i > at; --i) { k->out[i] = k->out[i - 1]; k->score[i] = k->score[i - 1]; }
        k->out[at] = m.place; k->score[at] = score;
        k->n = last + 1;
        return true;
    }, k);
    const int n = k->n;
    std::free(k);
    return n;
}

int Vault::Find(const char* question, Sens most, Memory* out, int capacity) {
    uint32_t places[24];
    const int n = Find(question, most, places, capacity);
    int got = 0;
    for (int i = 0; i < n; ++i) got += At(places[i], out + got);
    return got;
}

bool Vault::Tidy() {
    if (!Ready() || stats_.gone == 0) return Ready();
    char fresh[72];
    std::snprintf(fresh, sizeof(fresh), "%s", path_);
    char* dot = std::strrchr(fresh, '.');
    if (!dot) return false;
    std::snprintf(dot, 5, ".new");
    unlink(fresh);
    Vault* v = new (std::nothrow) Vault;
    if (!v) return false;
    char old[64];
    std::snprintf(old, sizeof(old), "%s", path_);
    uint8_t key[32];
    std::memcpy(key, key_, 32);
    bool ok = v->Open(fresh, key, random_);
    struct Copy { Vault* v; bool ok, anew; } c{v, ok, next_ > static_cast<uint32_t>(kMaxId) * 3 / 4};
    const uint32_t next = next_;
    // Living records keep their numbers, for a tool may still speak of them, until the numbers run out; what they replaced is gone, so the link goes too.
    if (ok) ok = Each([](const Memory& m, void* arg) {
        auto* c = static_cast<Copy*>(arg);
        auto* n = static_cast<Memory*>(std::malloc(sizeof(Memory)));
        if (!n) { c->ok = false; return false; }
        *n = m;
        n->replaces = 0;
        if (!c->anew) c->v->next_ = m.id;
        c->ok = c->v->Replace(n);
        std::free(n);
        return c->ok;
    }, &c) && c.ok;
    v->Close();
    delete v;
    const Random random = random_;
    if (ok) ok = unlink(old) == 0 && std::rename(fresh, old) == 0;
    else unlink(fresh);
    ok = Open(old, key, random) && ok;
    if (ok && !c.anew) next_ = std::max(next_, next);      // a number is not given out twice while the card runs
    crypto_wipe(key, sizeof(key));
    return ok;
}

namespace { constexpr char k32[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"; }

void KeyToCode(const uint8_t key[32], char out[kCodeChars]) {
    uint8_t all[33];
    std::memcpy(all, key, 32);
    uint8_t check[16];
    crypto_blake2b(check, sizeof(check), key, 32);
    all[32] = check[0];
    int bit = 0; char* p = out;
    for (int i = 0; i < 52; ++i, bit += 5) {
        const int at = bit >> 3, off = bit & 7;
        const uint32_t w = all[at] << 8 | (at + 1 < 33 ? all[at + 1] : 0);
        if (i && i % 4 == 0) *p++ = '-';
        *p++ = k32[w >> (11 - off) & 31];
    }
    *p = 0;
    crypto_wipe(all, sizeof(all));
}

bool CodeToKey(const char* code, uint8_t key[32]) {
    uint8_t all[33] = {}; int n = 0;
    for (; *code; ++code) {
        char c = *code;
        if (c == '-' || c == ' ') continue;
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c == 'O') c = '0';
        if (c == 'I' || c == 'L') c = '1';
        const char* at = std::strchr(k32, c);
        if (!at || n >= 52) return false;
        const uint32_t v = static_cast<uint32_t>(at - k32);
        for (int b = 4; b >= 0; --b) { const int bit = n * 5 + 4 - b; if (v >> b & 1) all[bit >> 3] |= 0x80 >> (bit & 7); }
        ++n;
    }
    uint8_t check[16];
    crypto_blake2b(check, sizeof(check), all, 32);
    const bool good = n == 52 && (check[0] & 0xF0) == (all[32] & 0xF0);
    if (good) std::memcpy(key, all, 32);
    crypto_wipe(all, sizeof(all));
    return good;
}

}  // namespace mind
