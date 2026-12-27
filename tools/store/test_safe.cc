// The safe writing of flash blocks: cut off at every step of every operation, also while it repairs. What was there before a write, or what was written, and nothing else.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#include "../../firmware/main/safe_block.h"
static std::mt19937 rng(5); static int wrong = 0;
#define CHECK(c, ...) do { if (!(c)) { ++wrong; std::printf("WRONG: " __VA_ARGS__); std::printf("\n"); if (wrong > 10) std::exit(1); } } while (0)
constexpr uint32_t B = SafeBlock::kBlock;
struct Chip : SafeBlock::Flash {
    std::vector<uint8_t> spare, vol; long ops = 0, cut = -1; bool off = false; std::vector<int> erased;
    Chip(int s, int v) : spare(s * B), vol(v * B, 0), erased(s) { for (auto& b : spare) b = rng(); }      // whatever lay there before
    // An operation that is cut: an erase leaves bits half gone, a write stops somewhere, its last byte is anything between.
    bool Go(std::vector<uint8_t>& m, uint32_t at, const uint8_t* from, uint32_t n) {
        if (off) return false;
        const bool last = ++ops == cut;
        const uint32_t to = last ? rng() % (n + 1) : n;
        if (!last) { if (!from) std::memset(&m[at], 0xFF, n); else for (uint32_t i = 0; i < n; ++i) m[at + i] &= from[i]; return true; }
        for (uint32_t i = 0; i < n; ++i) if (!from) { if (i < to) m[at + i] = 0xFF; else if (last) m[at + i] |= rng(); } else if (i < to) m[at + i] &= from[i]; else if (last && i == to) m[at + i] &= from[i] | rng();
        if (last) off = true;
        return !last;
    }
    bool SpareRead(uint32_t at, void* to, uint32_t n) override { if (off) return false; std::memcpy(to, &spare[at], n); return true; }
    bool SpareWrite(uint32_t at, const void* f, uint32_t n) override { uint8_t bad = 0; for (uint32_t i = 0; i < n && !off; ++i) bad |= static_cast<const uint8_t*>(f)[i] & ~spare[at + i]; CHECK(!bad, "written where it was not erased, %u", at); return Go(spare, at, static_cast<const uint8_t*>(f), n); }
    bool SpareErase(uint32_t b) override { if (!off) ++erased[b]; return Go(spare, b * B, nullptr, B); }
    bool Read(uint32_t b, uint32_t at, void* to, uint32_t n) override { if (off) return false; std::memcpy(to, &vol[b * B + at], n); return true; }
    bool Rewrite(uint32_t b, const void* f) override { return Go(vol, b * B, nullptr, B) && Go(vol, b * B, static_cast<const uint8_t*>(f), B); }
    bool Copy(uint32_t b, uint32_t at) override { std::vector<uint8_t> c(spare.begin() + at, spare.begin() + at + B); return Rewrite(b, c.data()); }
};
// new, old, new: a write of the new version is cut off, an older version runs and writes on without spares (at times it is cut off as well), then the new one starts again
static void Between() {
    long kept = 0, repaired = 0, open = 0;
    for (int round = 0; round < 6000; ++round) {
        Chip c(6, 7); SafeBlock s; uint32_t gen = 1; s.Begin(&c, 6, 7, gen); std::vector<uint8_t> model(c.vol), buf(B); auto fill = [&] { for (size_t i = 0; i < B; i += 4) { const uint32_t x = rng() % 5 ? rng() : 0; std::memcpy(&buf[i], &x, 4); } };
        for (int i = rng() % 5; i--;) { fill(); const int b = rng() % 7; s.Write(b, buf.data()); std::memcpy(&model[b * B], buf.data(), B); }
        fill(); const int cut = rng() % 7; c.cut = c.ops + 1 + rng() % 6; const bool whole = s.Write(cut, buf.data()); const std::vector<uint8_t> meant(buf); if (whole) std::memcpy(&model[cut * B], buf.data(), B); else ++open;
        c.off = false; c.cut = -1; std::vector<int> wrote(7, whole);        // blocks that are whole again
        const bool other = rng() % 4; if (other) { ++gen; for (int i = rng() % 6; i--;) { fill(); const int b = rng() % 2 ? cut : rng() % 7; c.Rewrite(b, buf.data()); std::memcpy(&model[b * B], buf.data(), B); wrote[b] = 1; } }
        const auto r = s.Begin(&c, 6, 7, gen); CHECK(r != SafeBlock::Start::kFailed, "start after the other version"); kept += r == SafeBlock::Start::kKept; repaired += r == SafeBlock::Start::kRepaired;
        for (int b = 0; b < 7; ++b) { const bool same = !std::memcmp(&c.vol[b * B], &model[b * B], B), now = b == cut && !whole && !std::memcmp(&c.vol[b * B], meant.data(), B);
            if (b != cut || wrote[b]) CHECK(same, "round %d: block %d written by the other version was replaced", round, b); else if (!other) CHECK(same || now, "round %d: neither old nor new", round); }
        CHECK(s.Begin(&c, 6, 7, gen) == SafeBlock::Start::kClean, "closed");
    }
    std::printf("another version in between: %ld writes were cut off, %ld repaired, %ld left as they are\n", open, repaired, kept);
    struct Ota : SafeBlock::Marks { std::vector<uint8_t> m[2] = {std::vector<uint8_t>(kRoom, 0xFF), std::vector<uint8_t>(kRoom, 0xFF)}; int most = 1 << 30; bool Read(int s, uint32_t a, void* t, uint32_t n) override { std::memcpy(t, &m[s][a], n); return true; } bool Write(int s, uint32_t a, const void* f, uint32_t n) override { for (uint32_t i = 0; i < n; ++i) { if (most-- <= 0) return false; m[s][a + i] &= static_cast<const uint8_t*>(f)[i]; } return true; } } o;
    uint32_t g = SafeBlock::Generation(&o, rng()); CHECK(SafeBlock::Generation(&o, rng()) == g, "the same as long as nothing was installed");
    for (int i = 0; i < 2000; ++i) { const int what = rng() % 4; if (what == 0) for (auto& m : o.m) std::fill(m.begin(), m.end(), 0xFF); else if (what < 3) std::fill(o.m[what - 1].begin(), o.m[what - 1].end(), 0xFF); if (what == 3) { CHECK(SafeBlock::Generation(&o, rng()) == g, "same"); continue; }
        if (rng() % 3 == 0) { o.most = rng() % 33; SafeBlock::Generation(&o, rng()); o.most = 1 << 30; const uint32_t now = SafeBlock::Generation(&o, rng()); CHECK(now != g, "cut off: new"); g = now; } else { const uint32_t now = SafeBlock::Generation(&o, rng()); CHECK(now != g, "new after an installation"); g = now; } CHECK(SafeBlock::Generation(&o, rng()) == g, "it stays"); }
}
int main() {
    long cuts = 0, repaired = 0, second = 0;
    for (int spare : {4, 5, 9}) for (long before : {0L, 1L, 126L, 127L, 128L, 129L, 254L, 255L, 256L, 257L, 383L}) for (long at = 1; at <= 14; ++at) for (int again = 0; again < 6; ++again) {
        const uint32_t gen = 77; Chip c(spare, 7); SafeBlock s; CHECK(s.Begin(&c, spare, 7, gen) != SafeBlock::Start::kFailed, "begin"); std::vector<uint8_t> model(c.vol), buf(B); auto fill = [&] { for (size_t i = 0; i < B; i += 4) { const uint32_t x = rng(); std::memcpy(&buf[i], &x, 4); } };
        for (long i = 0; i < before; ++i) { fill(); const int b = rng() % 7; CHECK(s.Write(b, buf.data()), "write"); std::memcpy(&model[b * B], buf.data(), B); if (rng() % 40 == 0) CHECK(s.Begin(&c, spare, 7, gen) == SafeBlock::Start::kClean, "clean start"); }
        c.cut = c.ops + at; int b = 0; bool done = true; for (int i = 0; i < 3 && done; ++i) { fill(); b = rng() % 7; done = s.Write(b, buf.data()); if (done) std::memcpy(&model[b * B], buf.data(), B); }
        if (done) continue;
        ++cuts; auto r = SafeBlock::Start::kFailed;
        for (int tries = 0; tries < 9; ++tries) { c.off = false; c.cut = tries < again ? c.ops + 1 + rng() % 4 : -1; r = s.Begin(&c, spare, 7, gen); if (r != SafeBlock::Start::kFailed) break; ++second; }
        CHECK(r != SafeBlock::Start::kFailed, "no start"); repaired += r == SafeBlock::Start::kRepaired; c.cut = -1; c.off = false;
        for (int k = 0; k < 7; ++k) { const bool old = !std::memcmp(&c.vol[k * B], &model[k * B], B), now = k == b && !std::memcmp(&c.vol[k * B], buf.data(), B); CHECK(old || now, "spare %d, after %ld, step %ld: block %d is neither old nor new", spare, before, at, k); if (now) std::memcpy(&model[k * B], buf.data(), B); }
        for (int i = 0; i < 5; ++i) { fill(); const int k = rng() % 7; CHECK(s.Write(k, buf.data()), "goes on"); std::memcpy(&model[k * B], buf.data(), B); } CHECK(c.vol == model, "after going on"); CHECK(s.Begin(&c, spare, 7, gen) == SafeBlock::Start::kClean, "clean after going on"); CHECK(c.vol == model, "the last start");
    }
    std::printf("cut off %ld times, repaired %ld, cut again while starting %ld\n", cuts, repaired, second);
    Between();
    Chip c(32, 7); SafeBlock s; s.Begin(&c, 32, 7, 1); std::vector<uint8_t> buf(B, 1); for (int i = 0; i < 30000; ++i) s.Write(i % 7, buf.data()); int most = 0; for (int e : c.erased) most = std::max(most, e); std::printf("30000 writes: a spare block was erased %d times at most\n", most);
    std::printf(wrong ? "%d wrong\n" : "all good\n", wrong); return wrong != 0;
}
