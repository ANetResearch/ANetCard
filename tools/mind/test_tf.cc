// The archive on the TF card: against a model, with the card pulled out at every write, with damaged files, with old copies; and what a search costs.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>
#include <unistd.h>
#include "monocypher.h"
#include "../../firmware/main/mind_core.h"
#include "../../firmware/main/mind_tf.h"
using namespace mind;
struct Rng { std::mt19937 g; explicit Rng(uint32_t s) : g(s) {} void seed(uint32_t s) { g.seed(s); } uint32_t operator()() { return static_cast<uint32_t>(g()); } };
static Rng rng(7); static void Rand(uint8_t* p, size_t n) { while (n--) *p++ = rng(); }
static int wrong = 0;
#define CHECK(c, ...) do { if (!(c)) { ++wrong; std::printf("WRONG line %d: ", __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); if (wrong > 6) std::exit(1); } } while (0)

// A FAT volume as far as it matters: what was flushed is there; of the rest each sector is old, new or, the last ones, rubbish; a length that was not flushed may be the old one.
struct File { std::vector<uint8_t> now, safe; bool there = false; std::vector<uint32_t> last; };
struct Card : Disk {
    std::map<std::string, File> f; long writes = 0, pull = -1; bool out = false; long reads = 0, opens = 0; int open = 0, most_open = 0;
    struct Handle { File* f; };
    void* Open(const char* n, bool make) override { ++opens; if (out) return nullptr; auto i = f.find(n); if (i == f.end()) { if (!make) return nullptr; i = f.emplace(n, File{}).first; } most_open = std::max(most_open, ++open); return new Handle{&i->second}; }
    bool Read(void* h, uint32_t at, void* to, size_t n) override { ++reads; auto& v = static_cast<Handle*>(h)->f->now; if (out || at + n > v.size()) return false; std::memcpy(to, v.data() + at, n); return true; }
    bool Write(void* h, uint32_t at, const void* from, size_t n) override {
        if (out) return false;
        File& x = *static_cast<Handle*>(h)->f; const bool last = ++writes == pull;
        for (size_t k = x.now.size(); k < at + n; ++k) x.now.push_back(k < at ? uint8_t(rng()) : 0);       // FAT makes a file longer without clearing it
        std::memcpy(x.now.data() + at, from, n);
        for (uint32_t s = at / 512; s <= (at + n - 1) / 512; ++s) x.last.push_back(s);
        if (last) { out = true; return false; }
        return true;
    }
    bool Flush(void* h) override { if (out) return false; File& x = *static_cast<Handle*>(h)->f; x.safe = x.now; x.there = true; x.last.clear(); return true; }
    void Close(void* h) override { if (!out) Flush(h); --open; delete static_cast<Handle*>(h); }
    void Remove(const char* n) override { if (!out) f.erase(n); }
    void Back() {       // put in again
        for (auto i = f.begin(); i != f.end();) {
            File& x = i->second;
            if (!x.last.empty() || !x.there) {
                if (!x.there && rng() % 2) { i = f.erase(i); continue; }
                std::vector<uint8_t> v = rng() % 2 ? x.now : x.safe; if (rng() % 3 == 0) v.resize(std::max(x.now.size(), x.safe.size()));
                for (uint32_t s : std::set<uint32_t>(x.last.begin(), x.last.end())) for (uint32_t b = s * 512, r = rng() % 5; b < (s + 1) * 512 && b < v.size(); ++b) v[b] = r < 2 && b < x.now.size() ? x.now[b] : r < 4 ? (b < x.safe.size() ? x.safe[b] : 0) : uint8_t(rng());
                x.now = x.safe = v; x.there = true; x.last.clear();
            }
            ++i;
        }
        out = false; pull = -1;
    }
};

static const char* const kWords[] = {"外壳", "屏幕", "供应商", "合同", "女儿", "价格", "木头", "油漆", "会议", "周四", "咖啡", "跑步", "医院", "过敏", "房租", "机器", "客户", "图纸", "学校", "旅行", "battery", "speaker", "lamp", "ash wood", "dimmer", "garden", "Lisbon", "violin", "invoice", "archive"};
static std::string Say(int n) { std::string s; for (int i = 0; i < n; ++i) { s += kWords[rng() % 30]; s += rng() % 2 ? "与" : " "; s += std::to_string(rng() % 100000); } return s; }
static Memory Some(int n = 5) { Memory m{}; std::snprintf(m.text, sizeof m.text, "%s", Say(n).c_str()); if (rng() % 2) std::snprintf(m.why, sizeof m.why, "%s", Say(2).c_str()); if (rng() % 3 == 0) std::snprintf(m.topic, sizeof m.topic, "p%u", rng() % 9u); std::snprintf(m.source, sizeof m.source, "rec S%06u", rng() % 1000000u); m.kind = Kind(rng() % 9); m.sens = Sens(rng() % 3); m.at = 1766700000 + rng() % 1000000; return m; }
using Model = std::map<uint32_t, std::string>;
static std::string Sum(const Memory& m) { return std::string(m.text) + "|" + m.why + "|" + m.topic + "|" + m.source + "|" + std::to_string(int(m.kind)) + std::to_string(int(m.sens)) + std::to_string(m.at); }

static void Same(Vault& v, const Model& model, const char* when) {
    struct P { Vault* v; const Model* m; size_t n; uint32_t last; const char* when; } p{&v, &model, 0, 0, when};
    const bool ok = v.Metas([](const Meta& m, void* a) { auto* p = static_cast<P*>(a); ++p->n; CHECK(m.id > p->last, "order"); p->last = m.id; auto i = p->m->find(m.id); Memory x; CHECK(i != p->m->end(), "%s: memory %u should be gone", p->when, m.id); if (i != p->m->end()) { const bool got = p->v->At(m.place, &x); CHECK(got && Sum(x) == i->second && x.id == m.id, "memory %u differs", m.id); } return true; }, &p);
    CHECK(ok, "%s: cannot be read", when); CHECK(p.n == model.size() && v.GetStats().living == int(model.size()), "%s: %zu of %zu, counted %d", when, p.n, model.size(), v.GetStats().living);
}
// What the index finds is what reading everything finds.
static void Finds(Vault& v, const char* q, Sens most) {
    uint32_t a[24]; const int n = v.Find(q, most, a, 24); struct P { parts::Units q; Sens most; std::vector<std::pair<int, uint32_t>> all; } p; p.q.n = 0; p.most = most; parts::Take(q, &p.q);
    v.Each([](const Memory& m, void* x) { auto* p = static_cast<P*>(x); if (m.sens > p->most) return true; parts::Units u; u.n = 0; parts::Take(m.text, &u); parts::Take(m.why, &u); parts::Take(m.topic, &u); const int s = parts::Shared(p->q, u); if (s) p->all.push_back({parts::Score(s, u.n), m.id}); return true; }, &p);
    std::sort(p.all.rbegin(), p.all.rend()); CHECK(n == int(std::min<size_t>(24, p.all.size())), "%s: %d found, %zu there", q, n, p.all.size());
    for (int i = 0; i < n; ++i) { Memory m; CHECK(v.At(a[i], &m) && m.id == p.all[i].second, "%s: place %d", q, i); }
}
static bool Step(Vault& v, Model& model, bool shorter = false) {
    const int what = rng() % 10; Memory m = Some(shorter ? 2 : 5);
    if (what < 7 || model.empty()) { if (!v.Replace(&m)) return false; model[m.id] = Sum(m); return true; }
    auto i = model.begin(); std::advance(i, rng() % model.size()); const uint32_t old = i->first;
    if (what < 9) { m.replaces = old; if (!v.Replace(&m)) return false; model.erase(old); model[m.id] = Sum(m); return true; }
    if (!v.Forget(old)) return false;
    model.erase(old);
    return true;
}
static const uint8_t kKey[32] = {9, 9, 9};

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    const std::string dir = argv[1], path = dir + "/front.log"; auto fresh = [&] { unlink(path.c_str()); unlink((dir + "/front.new").c_str()); };
    {   // in and out, against the model
        fresh(); Card c; Vault v; Archive a; Model model; CHECK(v.Open(path.c_str(), kKey, Rand), "open"); CHECK(a.Open(&c, kKey, Rand) == Archive::Found::kNone && a.Create(&c, kKey, Rand), "create"); CHECK(v.Attach(&a), "attach");
        for (int i = 0; i < 2600; ++i) {
            CHECK(Step(v, model), "step %d", i);
            if (i % 5 == 0) a.Tend();
            if (i % 97 == 0) { v.Detach(); a.Close(); for (int k = rng() % 12; k--;) CHECK(Step(v, model) || true, "step"); if (rng() % 2) v.Tidy(); if (rng() % 3 == 0) { v.Close(); CHECK(v.Open(path.c_str(), kKey, Rand), "open again"); } CHECK(a.Open(&c, kKey, Rand) == Archive::Found::kOk && v.Attach(&a), "back"); }
            if (i % 400 == 0) { Same(v, model, "in and out"); for (int k = 0; k < 6; ++k) Finds(v, Say(3).c_str(), Sens(k % 3)); }
        }
        while (a.Tend()) {}
        Same(v, model, "at the end"); for (int k = 0; k < 40; ++k) Finds(v, Say(1 + k % 6).c_str(), Sens(k % 3)); std::printf("%zu living of %d, most files open %d\n", model.size(), a.Records(), c.most_open);
        // without the card: the newest part goes on
        v.Detach(); uint32_t p[8]; const std::string last = model.rbegin()->second; CHECK(v.GetStats().living > 100 && v.GetStats().living < int(model.size()), "the front has %d", v.GetStats().living); v.Find(last.substr(0, 40).c_str(), Sens::kSealed, p, 8);
        // an old copy of the folder is not taken
        Card old = c; a.Close(); CHECK(a.Open(&c, kKey, Rand) == Archive::Found::kOk && v.Attach(&a), "attach"); for (int i = 0; i < 1500; ++i) Step(v, model); v.Detach(); a.Close(); CHECK(a.Open(&c, kKey, Rand) == Archive::Found::kOk && v.Attach(&a), "the front is cut back"); v.Detach(); a.Close(); Archive b; CHECK(b.Open(&old, kKey, Rand) == Archive::Found::kOk && !v.Attach(&b), "an old copy was taken"); b.Close();
        uint8_t other[32] = {1}; CHECK(b.Open(&c, other, Rand) == Archive::Found::kOtherKey, "another key"); CHECK(!b.Create(&c, other, Rand), "made over an existing one"); CHECK(a.Open(&c, kKey, Rand) == Archive::Found::kOk && v.Attach(&a), "attach"); Same(v, model, "after all that");
        // every derived file damaged or gone: noticed, and made anew
        v.Detach(); a.Close(); std::vector<std::string> names; for (auto& x : c.f) if (x.first != "LOG") names.push_back(x.first);
        for (auto& n : names) for (int how = 0; how < 2; ++how) {
            Card d = c; if (how) d.f.erase(n); else for (size_t k = 100; k < d.f[n].now.size(); k += 777) d.f[n].now[k] ^= 0x55;
            Archive e; auto r = e.Open(&d, kKey, Rand); if (r == Archive::Found::kOk && v.Attach(&e)) { for (int k = 0; k < 30 && !e.Damaged(); ++k) { uint32_t q[8]; v.Find(Say(6).c_str(), Sens::kSealed, q, 8); } } v.Detach();
            if (r != Archive::Found::kOk || e.Damaged()) { CHECK(r == Archive::Found::kOk || r == Archive::Found::kDamaged, "%s: %d", n.c_str(), int(r)); CHECK(e.Rebuild(), "%s: not made anew", n.c_str()); } else e.Rebuild();
            CHECK(v.Attach(&e), "%s: attach", n.c_str()); Same(v, model, n.c_str()); Finds(v, Say(3).c_str(), Sens::kPrivate); v.Detach(); e.Close();
        }
        { Card d = c; d.f.erase("STATE.A"); d.f.erase("STATE.B"); Archive e; CHECK(e.Open(&d, kKey, Rand) == Archive::Found::kDamaged && e.Rebuild() && v.Attach(&e), "both states gone"); Same(v, model, "both states gone"); v.Detach(); }
        for (int from : {0, 8}) {   // the head of LOG: repaired from STATE; without any STATE never written over
            Card d = c; for (int k = from; k < 24; ++k) d.f["LOG"].now[k] ^= 0x3C;
            Card g = d; Archive e; CHECK(e.Open(&d, kKey, Rand) == Archive::Found::kOk && v.Attach(&e), "head %d", from); Same(v, model, "head"); v.Detach(); e.Close(); CHECK(!std::memcmp(d.f["LOG"].now.data(), c.f["LOG"].now.data(), 24), "head %d not repaired", from);
            g.f.erase("STATE.A"); g.f.erase("STATE.B"); const auto was = g.f["LOG"].now; CHECK(e.Open(&g, kKey, Rand) == Archive::Found::kOtherKey && !e.Create(&g, kKey, Rand) && g.f["LOG"].now == was, "head %d: written over", from);
        }
        // a new card, the same key, nothing in it
        fresh(); Vault n; CHECK(n.Open(path.c_str(), kKey, Rand) && a.Open(&c, kKey, Rand) == Archive::Found::kOk && n.Attach(&a), "a new card"); Same(n, model, "a new card"); for (int i = 0; i < 40; ++i) Step(n, model); Same(n, model, "a new card goes on");
    }
    {   // to another card: its own memories come along, once, also when it was broken off; and a large file is cut back
        rng.seed(21); fresh(); const std::string side = dir + "/side.log"; unlink(side.c_str()); const uint8_t own[32] = {7}; Card c; Archive a; Model model; { Vault first; first.Open(path.c_str(), kKey, Rand); a.Create(&c, kKey, Rand); first.Attach(&a); for (int i = 0; i < 300; ++i) Step(first, model); } a.Close(); fresh();
        Vault mine; mine.Open(side.c_str(), own, Rand); std::vector<std::string> texts; for (int i = 0; i < 60; ++i) { Memory m = Some(8); m.replaces = 0; if (mine.Replace(&m)) texts.push_back(m.text); }
        Vault v; v.Open(path.c_str(), kKey, Rand); CHECK(a.Open(&c, kKey, Rand) == Archive::Found::kOk && v.Attach(&a), "attach"); const int before = v.GetStats().living; c.pull = c.writes + 40; v.TakeOver(&mine); CHECK(!v.Attached(), "not pulled"); a.Close(); c.Back(); CHECK(a.Open(&c, kKey, Rand) == Archive::Found::kOk && v.Attach(&a), "again"); CHECK(v.TakeOver(&mine) >= 0, "take"); CHECK(v.TakeOver(&mine) == 0, "twice");
        int have = 0; for (auto& t : texts) { uint32_t p[1]; Memory m; have += v.Find(t.c_str(), Sens::kSealed, p, 1) == 1 && v.At(p[0], &m) && t == m.text; } CHECK(have == 60 && v.GetStats().living == before + 60, "%d of 60, %d + 60 = %d", have, before, v.GetStats().living);
        uint32_t most = 0; for (int i = 0; i < 2500; ++i) { Memory m = Some(5); CHECK(v.Replace(&m), "write"); if (v.FileBytes() > 2 * kFront) { v.Detach(); CHECK(v.Attach(&a), "cut"); CHECK(v.FileBytes() <= kFront, "not cut: %u", v.FileBytes()); } most = std::max(most, v.FileBytes()); } CHECK(v.GetStats().living == before + 2560, "after cutting: %d", v.GetStats().living); std::printf("moved to another card; the internal file at most %u bytes\n", most);
    }
    {   // the key that is handed on: everything but the texts of sealed ones; and those are nowhere in the open files
        rng.seed(31); fresh(); Card c; Vault v; Archive a; v.Open(path.c_str(), kKey, Rand); a.Create(&c, kKey, Rand); v.Attach(&a); int sealed = 0, open = 0; for (int i = 0; i < 90; ++i) { Memory m = Some(4); v.Replace(&m); (m.sens == Sens::kSealed ? sealed : open)++; a.Tend(); } while (a.Tend()) {} const uint32_t end = a.Bytes(); v.Detach(); a.Close();
        struct Peek { uint8_t k[32]; } heir; crypto_blake2b_keyed(heir.k, 32, kKey, 32, reinterpret_cast<const uint8_t*>("anet memory: handed on"), 22); auto& log = c.f["LOG"].now; int reads = 0, shut = 0;
        for (uint32_t at = 512; at < end;) { const uint8_t* h = log.data() + at; CHECK(h[0] == 0xA1, "no record at %u", at); const int n = h[2] | h[3] << 8; uint8_t ad[20], plain[1200]; std::memcpy(ad, log.data() + 8, 16); parts::Put32(ad + 16, at); (crypto_aead_unlock(plain, h + 28, heir.k, h + 4, ad, 20, h + 44, n) == 0 ? reads : shut)++; at += (44 + n + 511) / 512 * 512; }
        std::printf("behind the end: %02X\n", log[end]); CHECK(sealed > 10 && reads == open && shut == sealed, "read %d of %d, shut %d of %d", reads, open, shut, sealed);
    }
    {   // pulled out while it is read: the newest part answers at once
        rng.seed(11); fresh(); Card c; Vault v; Archive a; Model model; v.Open(path.c_str(), kKey, Rand); a.Create(&c, kKey, Rand); v.Attach(&a); for (int i = 0; i < 400; ++i) { Step(v, model); a.Tend(); }
        for (int how = 0; how < 3; ++how) { CHECK(v.Attached(), "attached"); const uint32_t last = model.rbegin()->first; c.out = true; uint32_t p[8]; Memory m; const std::string q = model.rbegin()->second.substr(0, 60); if (how == 2) { int n = 0; const bool ok = v.Metas([](const Meta&, void* x) { ++*static_cast<int*>(x); return true; }, &n); CHECK(!ok || n > 50, "metas %d", n); if (!ok) v.Detach(); } else if (how) CHECK(v.Get(last, &m) && m.id == last, "get"); else { const int n = v.Find(q.c_str(), Sens::kSealed, p, 8); CHECK(n > 0 && v.At(p[0], &m) && m.id == last, "find: %d", n); } CHECK(!v.Attached() && v.Linked(), "still attached"); a.Close(); c.Back(); CHECK(a.Open(&c, kKey, Rand) == Archive::Found::kOk && v.Attach(&a), "back"); Same(v, model, "pulled while read"); }
    }
    {   // pulled out at every write
        long total = 0; int pulls = 0, rebuilt = 0;
        for (long at = 1; at < 100000; ++at) {
            const uint32_t seed = 1000 + at; rng.seed(seed); fresh(); Card c; Vault v; Archive a; Model model; v.Open(path.c_str(), kKey, Rand); c.pull = at; bool ready = a.Create(&c, kKey, Rand) && v.Attach(&a);
            for (int i = 0; i < 230; ++i) { CHECK(Step(v, model, true), "the front has to go on"); if (ready && i % 3 == 0) a.Tend(); if (c.out) break; }
            total = c.writes; const bool pulled = c.out; v.Detach(); a.Close(); c.Back();
            for (int i = 0; i < 5; ++i) { CHECK(Step(v, model, true), "without the card"); }
            if (at % 3 == 0) v.Tidy();
            if (at % 5 == 0) { v.Close(); v.Open(path.c_str(), kKey, Rand); }
            auto r = a.Open(&c, kKey, Rand); if (r == Archive::Found::kNone) CHECK(a.Create(&c, kKey, Rand), "at %ld: cannot begin again", at); else if (r == Archive::Found::kDamaged) { ++rebuilt; CHECK(a.Rebuild(), "at %ld: rebuild", at); } else CHECK(r == Archive::Found::kOk, "at %ld: %d", at, int(r));
            CHECK(v.Attach(&a), "at %ld: attach", at); while (a.Tend()) {} CHECK(!a.Damaged(), "at %ld: damaged", at); Same(v, model, ("pulled at " + std::to_string(at)).c_str()); Finds(v, Say(3).c_str(), Sens::kSealed); ++pulls; if (!pulled) break;
        }
        std::printf("pulled out at each of %ld writes: %d times, rebuilt %d times\n", total, pulls, rebuilt);
        // and while it is made anew
        rng.seed(5); fresh(); Card c; Vault v; Archive a; Model model; v.Open(path.c_str(), kKey, Rand); a.Create(&c, kKey, Rand); v.Attach(&a); for (int i = 0; i < 300; ++i) { Step(v, model, true); a.Tend(); } v.Detach(); a.Close(); int k = 0;
        for (long at = 1; at < 100000; ++at) { Card d = c; d.f.erase("META"); Archive e; auto r = e.Open(&d, kKey, Rand); CHECK(r == Archive::Found::kOk || r == Archive::Found::kDamaged, "open"); d.writes = 0; d.pull = at; e.Rebuild(); const bool pulled = d.out; e.Close(); d.Back(); r = e.Open(&d, kKey, Rand); if (r == Archive::Found::kOk) { bool fine = v.Attach(&e) && v.Metas([](const Meta&, void*) { return true; }, nullptr) && !e.Damaged(); v.Detach(); if (!fine) CHECK(e.Rebuild(), "at %ld: second rebuild", at); } else CHECK(r == Archive::Found::kDamaged && e.Rebuild(), "at %ld: %d", at, int(r)); CHECK(v.Attach(&e), "at %ld", at); Same(v, model, "after a pull while made anew"); v.Detach(); ++k; if (!pulled) break; at += at / 9; }
        std::printf("pulled out while it was made anew: %d times\n", k);
    }
    if (argc > 2) {   // what it costs
        for (int size : {1000, 5000, 20000}) {
            rng.seed(3); Card c; Archive a; a.Create(&c, kKey, Rand); for (int i = 1; i <= size; ++i) { Memory m = Some(5); m.id = i; a.Append(m); if (i % 32 == 0) { a.Commit(); while (a.Tend()) {} } } a.Commit(); while (a.Tend()) {}
            long worst = 0, sum = 0, opens = 0; for (int k = 0; k < 50; ++k) { parts::Units q; q.n = 0; parts::Take(Say(4).c_str(), &q); Archive::Hit h[8]; c.reads = c.opens = 0; a.Find(q, Sens::kPrivate, h, 8); sum += c.reads; opens += c.opens; worst = std::max(worst, c.reads); }
            c.reads = 0; a.Metas([](const Meta&, void*) { return true; }, nullptr); size_t bytes = 0; for (auto& x : c.f) bytes += x.second.now.size(); std::printf("%d memories: %zu KB; a search reads %ld times on average, %ld at most, opens %ld files; the overview %ld\n", size, bytes / 1024, sum / 50, worst, opens / 50, c.reads);
        }
    }
    std::printf(wrong ? "%d wrong\n" : "all good\n", wrong); return wrong != 0;
}
