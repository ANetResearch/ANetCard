// The pocket edition of "Tidings" on a computer (built with -DTIDE_POCKET=1, see build_pocket.sh):
//   pocket play <seed> <minutes> [zh]                   it plays by itself at twenty pictures a second, with every sound mixed; prints how far it got, its memory, and what was missing
//   pocket sheet <out.ppm> <columns> <word>...          pictures, driven by words: l r u d a b s (a short press), L R U D A (held until .), start, wait<steps>, shot, zh, en, time<min>, sky<n>,
//                                                       seed<n>, know<n>, fight<n>, sign<n>, fish<n>:<mm10> (it has just been caught), day<n>
//   pocket carry <in> <out> <minutes>                      goes on with a record and writes it again; GAMES_SMALL=1: with the small content
//   pocket saves <rounds>                               a record is damaged, or cannot be read, or there is no memory
#include <malloc.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "../src/angler/app.h"
#include "../src/angler/pocket_test.h"
#include "../src/angler/sea.h"
#include "games/pocket.h"
#include "games/pocket_sound.h"
using namespace games;
using namespace games::tide;
namespace {
struct Card : Sink {
    bool zh = false, shut = false; std::map<std::string, std::vector<uint8_t>> disk; int saves = 0, rumble = 0; PocketMixer mix;
    void Sound(const char* s, int n) override { const uint32_t was = mix.missed; mix.Start(s, n); if (mix.missed != was) std::printf("no sound: %s %d\n", s, n); }
    void Rumble(int ms) override { rumble += ms; if (ms > 120 || ms < 1) std::printf("motor %d ms\n", ms); }
    void Hold(float hz, float level, float noise) override { mix.Hold(hz, level, noise); }
    int Load(const char* n, void* d, int most) override { if (shut) return -1; auto i = disk.find(n); if (i == disk.end()) return 0; const int k = std::min<int>(most, static_cast<int>(i->second.size())); std::memcpy(d, i->second.data(), k); return k; }
    bool Save(const char* n, const void* d, int k) override { auto* b = static_cast<const uint8_t*>(d); disk[n].assign(b, b + k); ++saves; return true; }
    bool Chinese() override { return zh; }
};
struct Fingers : HandSource { Hands h; Hands Next() override { return h; } };
alignas(8) uint8_t frame[kPocketFrame + 64];
// The panel: only what is sent to it changes. After each picture it must show the whole of it.
const char* page_name[16]; uint16_t panel[320 * 172], line[640]; long rows_sent = 0, runs_sent = 0, by_page[16][3]; bool wrong = false;
void Panel(Pocket* g, const Pen& p) {
    Pocket::Rows r[Pocket::kMostRuns]; const int n = g->Changed(r); int rows = 0; for (int i = 0; i < n; ++i) { rows += r[i].n; for (int y = r[i].from; y < r[i].from + r[i].n; ++y) {      // as SendTask in main/pocket_page.cc does it: each row twice, but for one with a portrait
        const uint16_t* c = g->Copy(y); bool face = false; for (int h = 0; h < 2; ++h) { uint16_t fine[320]; if (!g->Faced(y, h, fine)) break; face = true; std::memcpy(panel + (2 * y + h) * 320, fine, 640); }
        if (!face) for (int i = 0; i < 640; ++i) panel[y * 640 + i] = c[i % 320 / 2]; } } rows_sent += rows; runs_sent += n;
    static const char* names[16]; int k = 0; while (names[k] && std::strcmp(names[k], g->Where())) ++k; names[k] = g->Where(); ++by_page[k][0]; by_page[k][1] += rows; by_page[k][2] += n; page_name[k] = names[k];
    for (int y = 0; y < 86; ++y) { Pocket::Row(p, y, line); for (int i = 0; i < 640; ++i) if (const uint16_t a = panel[y * 640 + i], b = line[i]; a != b && !(b == 1 && !a)) {      // 1 marks the portrait (kKey); black stands for it
        if (!wrong) std::printf("the panel shows %04x and not %04x at %d,%d on %s\n", a, b, i % 320, 2 * y + i / 320, g->Where()); wrong = true; break; } }
}      // what lies behind it must never change
void Shown(const Pen& p, std::vector<uint32_t>* d) { d->resize(320 * 172); uint16_t two[640]; for (int y = 0; y < 86; ++y) { Pocket::Row(p, y, two); for (int i = 0; i < 640; ++i) { const uint32_t v = two[i]; (*d)[y * 640 + i] = (v & 0xf800) << 8 | (v & 0x07e0) << 5 | (v & 31) << 3; } } }
void Know(World& w, int n) { for (int i = 0; i < kFishCount && n > 0; ++i) if (w.Lives(i, 0) && kFish[i].rare != kLegend && !w.s.count[i]) w.s.count[i] = 1 + i % 9, w.s.first[i] = 1, w.s.best[i] = w.SizeOf(i, 0.6f), --n; }
}  // namespace
int main(int argc, char** v) {
    if (argc < 3) return 1; const std::string what = v[1]; std::memset(frame + kPocketFrame, 0x5a, 64); const auto used = [] { const struct mallinfo2 m = mallinfo2(); return m.uordblks + m.hblkhd; };
    if (what == "play") {
        const uint32_t seed = std::strtoul(v[2], nullptr, 10); const int minutes = std::atoi(v[3]); Card c; c.zh = argc > 4; const Pack::Block s = OpenContent() ? Content("sounds") : Pack::Block{}; if (!c.mix.Open(s.data, s.size)) return 2; int16_t b[240]; Fingers f; const size_t before = used();
        Pocket* g = Pocket::Open(seed, frame); if (!g) return 3; g->Auto(); App& a = PocketApp(*g); if (const char* q = std::getenv("CLUMSY")) a.clumsy = std::atoi(q); size_t most = 0; int drawn = 0; double loud = 0; long quiet = 0, blocks = 0; std::map<std::string, int> seen;
        for (int m = 1; m <= minutes; ++m) {
            for (int i = 0; i < 1200; ++i) { g->Run(0.05 + 1e-7, f, c); if (g->Fresh()) { Panel(g, g->Draw()); ++drawn; } if (i % 97 == 0) g->Forget(), g->Spread(), std::memset(panel, 0, sizeof panel); for (int k = 0; k < 3; ++k) { const bool on = c.mix.Mix(b, 240); if (i % 3 && k == 2) break; ++blocks; quiet += !on; for (int16_t q : b) loud = std::max(loud, std::fabs(q / 32768.0)); } most = std::max(most, used() - before); ++seen[g->Where()]; }
            if (m % 10 == 0 || m == minutes) std::printf("%4d min  day %3d  %2d kinds  %4u landed  %3u lost  %u stamps  lamps %d  works %d  earned %u\n", m, a.w.s.day + 1, a.w.Kinds(), a.w.s.landed, a.w.s.lost, a.w.s.stamps, __builtin_popcountll(a.w.s.lights), a.w.s.works, a.w.s.earned);
        }
        const auto& q = a.tally; std::printf("fights %d  signs %d  answered %d  eaten %d, and won %d  sharks %d, and taken %d  leaps that hurt %d  loudest %.2f  pictures %d\npages:", q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7], loud, drawn); for (auto& [k, n] : seen) std::printf(" %s %d", k.c_str(), n);
        std::printf("\n%.1f rows of 86 in %.2f runs for a picture:", rows_sent / double(drawn), runs_sent / double(drawn)); for (int k = 0; k < 16; ++k) if (by_page[k][0]) std::printf(" %s %.1f/%.2f", page_name[k], by_page[k][1] / double(by_page[k][0]), by_page[k][2] / double(by_page[k][0])); if (wrong) return 5;
        std::printf("\nmemory %zu bytes at most (pointers of 8 bytes), one piece of %d; ", most, Pocket::Largest()); g->Rest(c); delete g; std::printf("after it is closed %zd\n", static_cast<ssize_t>(used() - before)); for (int i = 0; i < 64; ++i) if (frame[kPocketFrame + i] != 0x5a) return std::printf("written behind the picture memory\n"), 4;
        return 0;
    }
    if (what == "bouts") {      // hands against the real animals, with the tackle one has when one meets them: <fights for each class>
        const int n = std::atoi(v[2]); Pocket* g = Pocket::Open(5, frame); if (!g) return 3; Card c0; Fingers f0; for (int i = 0; i < 20; ++i) g->Run(0.05, f0, c0); static const char* names[] = {"early, up to 2.5", "to 5, second line", "to 9, third line", "above 9, steel"}; static constexpr fl low[] = {0, 2.5f, 5, 9}, high[] = {2.5f, 5, 9, 99}; static constexpr int hands[] = {hHuman, hFeel, hHammer, hHold};
        for (int c = 0; c < 4; ++c) {
            const LineRow& line = kLineRows[c]; const RodRow& rod = kRodRows[c]; const ReelRow& reel = kReelRows[c]; std::printf("%-18s", names[c]);
            for (int who : hands) {
                Random r(77 + c); Orders past; int won = 0, lost[kBouts] = {}, end[8] = {}, bad = 0; std::map<int, std::set<int>> of; std::vector<fl> secs; fl most = 0;
                for (int i = 0; i < n; ++i) {
                    int fish = 0; fl force = 0; do { fish = static_cast<int>(r() * kFishCount); force = kFish[fish].force * (0.72f + 0.5f * static_cast<fl>(r() * r())); } while (force < low[c] || force >= high[c] || kFish[fish].rare == kLegend);
                    Tackle t; t.wait = line.warn * (c ? 1 : 1.25f); t.heat = 4.9f + 0.16f * line.strength; t.light = 0.86f + 0.14f * rod.quick; t.metres = 0.55f + 0.095f * reel.speed; t.spool = reel.spool; t.tire = 0.55f + 0.32f * rod.press; t.leap = rod.leap * line.leap; t.give = reel.give; t.jar = line.jar;
                    const fl far = 10 + static_cast<fl>(r()) * (12 + 9 * c), hook[] = {1, 0.8f, 0.8f, 0.6f}; Bout b; b.Begin(sea::TemperOf(fish), force, line.strength, far, hook[i & 3], t, i * 31 + c, -1, c > 0, &past, fish); BoutHand h(who, i * 17 + 3); Bout::Say s; int k; fl at = 0; while (!b.Over() && at < 200) { while (b.Next(&s, &k)) h.Hear(s, k); b.Step(h.Step(b, kDt), kDt); at += kDt; }
                    most = std::max(most, at); ++end[b.Over()]; if (b.Over() == Bout::eLanded) ++won, secs.push_back(at); else ++lost[b.Fault()];
                }
                std::sort(secs.begin(), secs.end()); const int gone = std::max(1, n - won); if (who == hHuman) std::printf(" human %d%% (%.0f s, longest %.0f), lost in beat %d hammer %d hold %d give %d of 100; cut %d heat %d slack %d empty %d off %d gull %d |", won * 100 / n, secs.empty() ? 0 : secs[secs.size() / 2], most, lost[0] * 100 / gone, lost[1] * 100 / gone, lost[2] * 100 / gone, lost[3] * 100 / gone, end[2] * 100 / gone, end[3] * 100 / gone, end[4] * 100 / gone, end[5] * 100 / gone, end[6] * 100 / gone, end[7] * 100 / gone); else std::printf(" %s %d%%", who == hFeel ? "by feel" : who == hHammer ? "hammers" : "holds", won * 100 / n); (void)bad; (void)of;
            }
            std::puts("");
        }
        int same = 0, tried = 0; for (int f = 0; f < kFishCount; f += 7) { Orders past; std::set<int> seen; const Species& s = kFish[f]; for (int i = 0; i < 20; ++i) { Bout b; b.Begin(sea::TemperOf(f), s.force, std::max<fl>(6, s.force * 0.8f), 24, 0.8f, Tackle{}, i * 97 + f, -1, false, &past, f); same += !seen.insert(b.Order()).second; ++tried; } } std::printf("orders: %d of %d fights began like another of the same twenty\n", same, tried);
        std::map<int, int> t[5]; for (int f = 0; f < kFishCount; ++f) { const Temper q = sea::TemperOf(f); ++t[0][q.steady], ++t[1][q.dash], ++t[2][q.weave], ++t[3][q.dive], ++t[4][q.nerve]; } static const char* what5[] = {"steady", "dash", "weave", "dive", "nerve"}; for (int i = 0; i < 5; ++i) { std::printf("%-7s", what5[i]); for (auto [k, m] : t[i]) std::printf(" %d:%d", k, m); std::puts(""); } return 0;
    }
    if (what == "carry") {      // the record goes on, whichever content is there: from <in> (or -) it plays <minutes> by itself and writes <out>
        Card c; Fingers f; if (FILE* i = std::fopen(v[2], "rb")) { std::vector<uint8_t> d(sizeof(Saved)); if (std::fread(d.data(), 1, d.size(), i) != d.size()) return 1; std::fclose(i); Keep k("tidepock"); k.Write(c, d.data(), static_cast<int>(d.size()), kSaveVersion); }
        Pocket* g = Pocket::Open(3, frame); if (!g) return 3; App& a = PocketApp(*g); const Pack::Block snd = Content("sounds"); c.mix.Open(snd.data, snd.size); for (int i = 0; i < 20; ++i) g->Run(0.05, f, c), g->Draw();
        const auto tell = [&](const char* when) { const Saved& s = a.w.s; int pets = 0, orders = 0, finds = 0, animals = 0; for (const Pet& q : s.pets) pets += q.mm10 != 0; for (const Order& q : s.orders) orders += q.pay != 0; for (int n : s.finds) finds += n; for (int n : s.count) animals += n; std::printf("%-6s day %u  %02u:%02u  base %d  place %d  kinds %d  animals %d  hold %d  pets %d  orders %d  mail %d  letters %u  finds %d  stamps %u  boat %d  lamps %llx  works %d\n", when, s.day + 1u, s.minute / 60u, s.minute % 60u, s.base, s.place, a.w.Kinds(), animals, s.hold_n, pets, orders, s.mail_n, s.letters, finds, s.stamps, s.boat, static_cast<unsigned long long>(s.lights), s.works); };
        tell("before"); if (std::atoi(v[4])) { g->Auto(); for (int i = 0; i < std::atoi(v[4]) * 1200; ++i) { g->Run(0.05 + 1e-7, f, c); if (g->Fresh()) g->Draw(); } a.automatic = false; } tell("after"); g->Rest(c);
        FILE* o = std::fopen(v[3], "wb"); if (!o) return 1; std::fwrite(&a.w.s, 1, sizeof(Saved), o); std::fclose(o); delete g; return 0;
    }
    if (what == "turns") {      // the content goes and comes between two openings: whole, small, whole ... Nothing may still point into the one before
        Card c; Fingers f; int bad = 0; for (int k = 0; k < std::atoi(v[2]); ++k) {
            const bool small = k % 3 == 1; if (small) setenv("GAMES_SMALL", "1", 1); else unsetenv("GAMES_SMALL"); void* at = k & 1 ? std::memset(std::malloc(Pocket::Largest()), 0xa5, Pocket::Largest()) : nullptr;      // every second one lives in a room given to it, which is not empty
            Pocket* g = Pocket::Open(k + 1, frame, at); if (!g) return 3; if ((Pocket::Content() == 0) != small || (at && g != at)) ++bad; const Pack::Block snd = Content("sounds"); c.mix.Open(snd.data, snd.size);
            g->Auto(); for (int i = 0; i < 9 * 1200; ++i) { g->Run(0.05 + 1e-7, f, c); if (g->Fresh()) g->Draw(); } c.mix.Stop(); if (at) g->~Pocket(), std::free(at); else delete g; Pocket::Release();
        }
        std::printf("%s turns, %d wrong\n", v[2], bad); return bad;
    }
    if (what == "saves") {
        int bad = 0; OpenContent(); for (int k = 0; k < std::atoi(v[2]); ++k) {
            Card c; Fingers f; { Pocket* g = Pocket::Open(k + 1, frame); for (int i = 0; i < 20; ++i) g->Run(0.05, f, c); PocketApp(*g).w.s.stamps = 77; g->Rest(c); PocketApp(*g).w.s.stamps = 78; g->Rest(c); delete g, Pocket::Release(); }
            auto it = c.disk.begin(); if (k & 1) ++it; const bool newer = it->first == "tidepock.0"; it->second[k * 37 % it->second.size()] ^= 1 << (k & 7); if (k % 3 == 0) it->second.resize(k * 13 % it->second.size());
            Pocket* g = Pocket::Open(99, frame); for (int i = 0; i < 20; ++i) g->Run(0.05, f, c); const uint32_t s = PocketApp(*g).w.s.stamps; bad += s != 77 && s != 78; (void)newer; delete g, Pocket::Release();
        }
        for (int k = 0; k < 8; ++k) {      // a record from a later version stays as it is, whether longer or only of a later number; B leaves
            Card c; Keep a("tidepock"); std::vector<uint8_t> big(sizeof(Saved) + 700); World o; std::memcpy(big.data(), &o.s, sizeof o.s); if (k & 4) a.Write(c, big.data(), sizeof(Saved), kSaveVersion); static constexpr int n[] = {sizeof(Saved), sizeof(Saved) + 1, sizeof(Saved) + 700, 300}; a.Write(c, big.data(), n[k & 3], kSaveVersion + 1);
            const auto before = c.disk; Fingers f; Pocket* g = Pocket::Open(5, frame); for (int i = 0; i < 300; ++i) f.h.a = i / 6 & 1, g->Run(0.05, f, c), g->Draw(); g->Start(); for (int i = 0; i < 9; ++i) g->Run(0.05, f, c), g->Draw(); g->Rest(c); const bool good = PocketApp(*g).Strange() && c.disk == before && !g->Over(); f.h.a = false; f.h.b = true; for (int i = 0; i < 9; ++i) g->Run(0.05, f, c); bad += !good || !g->Over(); if (!good || !g->Over()) std::printf("later record, case %d: wrong\n", k); delete g, Pocket::Release();
        }
        Card c; c.shut = true; Fingers f; Pocket* g = Pocket::Open(5, frame); for (int i = 0; i < 200; ++i) g->Run(0.05, f, c), g->Draw(); g->Rest(c); bad += c.saves != 0; delete g, Pocket::Release(); std::printf("%s rounds, %d wrong; one record %zu bytes\n", v[2], bad, sizeof(Saved) + kKeepHead); return bad;
    }
    Card c; Fingers f; uint32_t seed = 7; int from = 4; if (argc > from && !std::strncmp(v[from], "seed", 4)) seed = std::atoi(v[from++] + 4); OpenContent(); const Pack::Block s = Content("sounds"); c.mix.Open(s.data, s.size); int16_t b[240];
    Pocket* g = Pocket::Open(seed, frame); if (!g) return 3; App& a = PocketApp(*g); World& w = a.w; std::vector<std::vector<uint32_t>> shots; int turn = 0; auto step = [&](int n) { while (n-- > 0) { g->Run(kStep + 1e-7, f, c); if (++turn % 3 == 0 && g->Fresh()) g->Draw(); c.mix.Mix(b, 240); } }; step(3);
    for (int i = from; i < argc; ++i) {
        const std::string q = v[i]; const auto is = [&](const char* p) { return q.rfind(p, 0) == 0; }; const auto n = [&](int at) { return std::atoi(q.c_str() + at); };
        if (q.size() == 1 && std::strchr("lrudabs", q[0])) { bool& k = q[0] == 'l' ? f.h.left : q[0] == 'r' ? f.h.right : q[0] == 'u' ? f.h.up : q[0] == 'd' ? f.h.down : q[0] == 'a' ? f.h.a : q[0] == 'b' ? f.h.b : f.h.select; k = true; step(3); k = false; step(3); }
        else if (q == "L") f.h.left = true; else if (q == "R") f.h.right = true; else if (q == "U") f.h.up = true; else if (q == "D") f.h.down = true; else if (q == "A") f.h.a = true; else if (q == ".") f.h = Hands{}; else if (q == "start") g->Start();
        else if (is("wait")) step(n(4)); else if (q == "zh") c.zh = true; else if (q == "en") c.zh = false; else if (is("time")) w.s.minute = static_cast<uint16_t>(n(4)); else if (is("sky")) w.sky_test = n(3); else if (is("day")) w.s.day = static_cast<uint16_t>(n(3)); else if (is("know")) Know(w, n(4));
        else if (is("fight")) a.fight_test = n(5); else if (is("sign")) a.sign_test = n(4); else if (is("fish")) { a.got.fish = n(4); a.got.find = -1; a.got.mm10 = n(static_cast<int>(q.find(':')) + 1); a.Go(pgCatch); } else if (is("find")) { a.got.fish = -1; a.got.find = n(4); a.Go(pgCatch); }
        else if (is("go:")) { g->Auto(); step(9); if (!g->GoTo(q.c_str() + 3)) return std::printf("no such page: %s\n", v[i]), 6; }
        else if (is("row:")) { a.tale = {n(4), pgHarbour, 0, -1, -1, false}; a.Go(pgTale); } else if (is("works")) w.s.works = static_cast<uint8_t>(n(5)); else if (is("page")) a.Go(static_cast<PageId>(n(4))); else if (is("boat")) w.s.boat = static_cast<uint8_t>(n(4)); else if (is("stamps")) w.s.stamps = n(6); else if (is("place")) w.s.place = static_cast<uint8_t>(n(5)), a.Go(pgSea);
        else if (q == "auto") g->Auto(); else if (q == "shot" || q == "pic") { if (q == "shot") g->Anew(); const Pen& p = g->Draw(); std::vector<uint32_t> d; Shown(p, &d); shots.push_back(d); g->Spread(); auto* r = reinterpret_cast<uint16_t*>(frame); for (int k = 0; k < 320 * 172; ++k) { const uint32_t x = r[k]; if (((x & 0xf800) << 8 | (x & 0x07e0) << 5 | (x & 31) << 3) != d[k]) return std::printf("Spread differs at %d\n", k), 5; } }
        else std::printf("? %s\n", v[i]);
    }
    const int cols = std::atoi(v[3]), rows = (static_cast<int>(shots.size()) + cols - 1) / cols, W = cols * 328, H = rows * 180; std::vector<uint32_t> img(static_cast<size_t>(W) * H, 0x101010); for (size_t k = 0; k < shots.size(); ++k) for (int y = 0; y < 172; ++y) for (int x = 0; x < 320; ++x) img[(k / cols * 180 + y + 4) * W + k % cols * 328 + x + 4] = shots[k][y * 320 + x];
    FILE* o = std::fopen(v[2], "wb"); if (!o) return 1; std::fprintf(o, "P6 %d %d 255\n", W, H); for (uint32_t p : img) { const uint8_t e[3] = {static_cast<uint8_t>(p >> 16), static_cast<uint8_t>(p >> 8), static_cast<uint8_t>(p)}; std::fwrite(e, 1, 3, o); } std::fclose(o); delete g; return 0;
}
