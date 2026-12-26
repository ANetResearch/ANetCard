// "Tidings" on a computer: pictures, long games, saving.
//   angler play <seed> <minutes>                        it plays by itself; prints how far it got, hour by hour
//   angler sheet <out.ppm> <columns> <word>...          driven by words, as in arcade.cc:
//       l r u d a b s (a short press)  L R U D A (held until the next word .)  wait<n> steps  shot  zh  en
//       time<min>  sky<n>  place<n>  boat<n>  rich<n>  know<n>  tanks  page<n>[:arg]  fish<n>:<mm10>  seed<n>
//   angler film <dir> <every> <word>...                 the same, but each picture between "roll" and "cut" as a file
//   angler saves <rounds>                               power cuts and broken records
//   angler old <file>                                   goes on from a record of version 1
//   angler png <out.png>                                a postcard as the card writes it
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <string>
#include <vector>

#include "../src/angler/app.h"
#include "angler/film.h"
#include "angler/tale.h"
#include "games/fine.h"
#include "games/sound.h"
using namespace games;
using namespace games::tide;
namespace {
struct Card : Sink {
    bool zh = false; std::map<std::string, int> heard; std::map<std::string, std::vector<uint8_t>> disk; int rumble = 0, saves = 0, pictures = 0; std::vector<int> motor;
    void Sound(const char* s, int n) override { ++heard[s]; Tone t[2]; if (n < 0) n = 0; if (!Resolve(s, n, 1, t)) std::printf("no sound: %s\n", s); }
    void Rumble(int ms) override { rumble += ms; motor.push_back(ms); if (ms > 120 || ms < 1) std::printf("motor %d ms\n", ms); }
    int Load(const char* n, void* d, int most) override { auto i = disk.find(n); if (i == disk.end()) return 0; const int k = std::min<int>(most, i->second.size()); std::memcpy(d, i->second.data(), k); return k; }
    bool Save(const char* n, const void* d, int k) override { auto* b = static_cast<const uint8_t*>(d); disk[n].assign(b, b + k); ++saves; return true; }
    bool Chinese() override { return zh; }
    void KeepPicture(const char*, const Pen&) override { ++pictures; } Picture PictureState() override { return pictures ? Picture::kKept : Picture::kNone; }
};
struct Ppm { static void Write(const char* f, const uint32_t* d, int w, int h, int s) { FILE* o = std::fopen(f, "wb"); std::fprintf(o, "P6 %d %d 255\n", w * s, h * s); std::vector<uint8_t> row(w * s * 3); for (int y = 0; y < h * s; ++y) { for (int x = 0; x < w * s; ++x) { const uint32_t c = d[y / s * w + x / s]; row[x * 3] = c >> 16; row[x * 3 + 1] = c >> 8; row[x * 3 + 2] = c; } std::fwrite(row.data(), 1, row.size(), o); } std::fclose(o); } };
std::vector<uint32_t> Shown(const Pen& p) { std::vector<uint32_t> d(p.w * p.h * 4); for (int y = 0; y < p.h * 2; ++y) DisplayRow(p, y, d.data() + y * p.w * 2); return d; }      // as the display shows it
struct Fingers : HandSource { Hands h; Hands Next() override { return h; } };
void Know(World& w, int n) { for (int i = 0, k = 0; k < n && i < kFishCount * 3; ++i) { const int f = i * 7 % kFishCount; if (w.s.count[f] || kFish[f].rare == kLegend) continue; w.s.count[f] = 1 + f % 9; w.s.first[f] = 1; w.s.best[f] = w.SizeOf(f, 0.5f); ++k; } }
}  // namespace
int main(int argc, char** v) {
    if (argc < 3) return 1; const std::string what = v[1];
    if (what == "play") {
        const uint32_t seed = std::strtoul(v[2], nullptr, 10); const int minutes = std::atoi(v[3]); Card card; std::unique_ptr<Game> g(BeginTidings(seed, 0)); g->Auto(); AppOf(*g).watch = std::getenv("WATCH"); Fingers f; World& w = AppOf(*g).w; int drawn = 0; setvbuf(stdout, nullptr, _IOLBF, 0); if (argc > 4) AppOf(*g).clumsy = std::atoi(v[4]);
        for (int m = 1; m <= minutes; ++m) { for (int i = 0; i < 3600; ++i) { g->Run(kStep + 1e-7, f, card); if (i % 13 == 0) { g->Draw(); ++drawn; } } if (m == 5 || m == 15 || m == 30 || m % 60 == 0) { int lamps = 0; for (int p = 0; p < kWaterCount; ++p) lamps += w.s.lights >> p & 1; const std::string at = WaterName(w.s.base, false); std::printf("%4d min  day %3d  kinds %3d  landed %4u  lost %3u  snapped %3u  stamps %6u of %7u  boat %d rod %d line %d reel %d crate %d tanks %2d  lamps %2d  old %2d  orders %3u  visitors %4u  marks %d  %s, %d waters, %u km, page %d\n", m, w.s.day + 1, w.Kinds(), w.s.landed, w.s.lost, w.s.snapped, w.s.stamps, w.s.earned, w.s.boat, w.s.rod, w.s.line, w.s.reel, w.s.crate, w.s.tanks, lamps, [&] { int n = 0; for (int i = 0; i < kFishCount; ++i) n += kFish[i].rare == kLegend && w.s.count[i]; return n; }(), w.s.delivered, w.s.visitors, __builtin_popcount(w.s.marks[0]) + __builtin_popcount(w.s.marks[1]), at.c_str(), 12 + __builtin_popcountll(w.s.visited & ~1ull), w.s.sailed, AppOf(*g).page); } }
        std::printf("films"); for (int k = 0; k < FilmCount(); ++k) std::printf(" %d", w.FilmSeen(k)); std::printf("\nold ones"); for (int k = 0; k < kPlaces; ++k) std::printf(" %d/%d", w.Trail(k), w.s.count[w.LegendOf(k)]); { int told = 0; for (int k = 0; k < TaleCount(); ++k) told += w.Told_(TaleAt(k).slot); std::printf("\ntales %d of %d\n", told, TaleCount()); } for (auto& [a, b] : card.heard) std::printf("%s %d ", a.c_str(), b); std::printf("\nmotor %d s of %d\n", card.rumble / 1000, minutes * 60); return 0;
    }
    if (what == "old") {      // a record written by version 1 (the file is what the card keeps); is everything still there, and does the game go on?
        Card card; FILE* o = std::fopen(v[2], "rb"); std::vector<uint8_t> d(20000); d.resize(o ? std::fread(d.data(), 1, d.size(), o) : 0); if (o) std::fclose(o); card.disk["tidings.0"] = d;
        std::unique_ptr<Game> g(BeginTidings(3, 0)); Fingers f; World& w = AppOf(*g).w; for (int i = 0; i < 90; ++i) g->Run(kStep + 1e-7, f, card);
        std::printf("day %d  kinds %d  stamps %u  boat %d  landed %u  letters %d  lights %llx  tanks %d  orders %u\n", w.s.day + 1, w.Kinds(), w.s.stamps, w.s.boat, w.s.landed, w.s.mail_n, static_cast<unsigned long long>(w.s.lights), w.s.tanks, w.s.delivered); g->Auto();
        for (int i = 0; i < 3600 * 20; ++i) { g->Run(kStep + 1e-7, f, card); if (i % 13 == 0) g->Draw(); } std::printf("after 20 minutes more: day %d  kinds %d\n", w.s.day + 1, w.Kinds()); return 0;
    }
    if (what == "grades") {      // how rare things are: many days of fishing in every water, by the rules alone
        OpenContent(); OpenTales(); World w; const int n = std::atoi(v[2]); long all[kGrades] = {}, none = 0; int worst = 0, worst_far = 0; long forms[kForms1] = {}; std::map<int, int> kinds; double gold = 0, big = 0; long c = 0;
        for (int p = 0; p < kWaterCount; ++p) {
            w.Fresh(1 + p); w.s.boat = 5; w.s.reel = w.s.rod = 4; w.s.base = p >= kPlaces ? p : 0; w.s.place = p; w.s.lantern = 1; for (int i = 0; i < 60; ++i) w.s.count[i] = 1; long at[kGrades] = {}; int got = 0;
            for (int k = 0; k < n; ++k) { if (k % 9 == 0) ++w.s.day, w.s.minute = 330; w.s.minute = 330 + w.Pick(1000); const int f = w.Choose(p, w.Pick(kWaters[p].layers), static_cast<fl>(w.Rnd() * 0.8), w.Pick(kBaits)); if (f == -2) { ++none; continue; } if (f < 0) continue; const int g = w.GradeOf(f, p); ++at[g]; ++got; ++c; const int form = w.FormOf(), mm = w.SizeOf(f, 0.4f); ++forms[form]; w.Note(f, mm, form); gold += w.Rank(f, mm) == 3; big += mm > kFish[f].to * 10; worst = std::max<int>(worst, w.s.dry); worst_far = std::max<int>(worst_far, w.s.dry_far); w.s.day_catch = 1; }
            std::printf("%-34s", WaterName(p, false)); for (int g = 0; g < kGrades; ++g) all[g] += at[g], std::printf(" %6.2f", 100.0 * at[g] / std::max(1, got)); std::printf("  kinds %d\n", w.Kinds());
        }
        std::printf("%-34s", "all"); for (long g : all) std::printf(" %6.2f", 100.0 * g / c); std::printf("\nlongest wait: %d without a rare one, %d without a very rare one; gold %.2f %%, beyond the book %.2f %%; forms", worst, worst_far, 100 * gold / c, 100 * big / c); for (long f : forms) std::printf(" %.2f", 100.0 * f / c); std::printf("; empty asks %ld of %ld\n", none, static_cast<long>(n) * kWaterCount); return 0;
    }
    if (what == "cost") {      // the time of a picture and of its rows, film by film, in microseconds of this computer: <film> or all, to compare with what the card says about one of them
        Card card; std::unique_ptr<Game> g(BeginTidings(7, 0)); Fingers f; g->Run(kStep + 1e-7, f, card); App& app = AppOf(*g); Know(app.w, 60); const int only = std::atoi(v[2]); static uint32_t row[2 * kViewW]; auto now = [] { timespec q; clock_gettime(CLOCK_MONOTONIC, &q); return q.tv_sec * 1e6 + q.tv_nsec * 1e-3; };
        for (int id = 0; id < FilmCount(); ++id) { if (only >= 0 && id != only) continue; for (int k = 0; k < 40; ++k) g->Run(kStep + 1e-7, f, card); app.Show(id, 40, pgHarbour, 0); for (int k = 0; k < 20; ++k) g->Run(kStep + 1e-7, f, card); double a = 0, b = 0, worst_a = 0, worst_b = 0; int n = 0; for (int k = 0; k < 480; ++k) { g->Run(kStep + 1e-7, f, card); if (k % 4) continue; double q[3] = {1e9, 1e9, 0}; for (int again = 0; again < 5; ++again) { const double t0 = now(); Pen& p = g->Draw(); const double t1 = now(); for (int y = 0; y < 2 * p.h; ++y) DisplayRow(p, y, row); const double t2 = now(); q[0] = std::min(q[0], t1 - t0); q[1] = std::min(q[1], t2 - t1); } a += q[0]; b += q[1]; worst_a = std::max(worst_a, q[0]); worst_b = std::max(worst_b, q[1]); ++n; if (app.page != pgFilm || app.Going()) break; } while (app.page == pgFilm) g->Run(kStep + 1e-7, f, card); std::printf("film %2d  picture %4.0f, at most %4.0f   rows %4.0f, at most %4.0f\n", id, a / n, worst_a, b / n, worst_b); }
        return 0;
    }
    if (what == "saves") {      // a record is cut short or damaged at any byte: the other must be read
        Random r(5); int bad = 0; for (int k = 0; k < std::atoi(v[2]); ++k) { Card c; Keep a("tidings"); Saved s; for (int i = 1; i <= 3 + k % 5; ++i) { s.day = i; a.Write(c, &s, sizeof s, kSaveVersion); } const int last = s.day; auto it = c.disk.begin(); if (r() < 0.5) ++it; Saved t; uint16_t ver; const std::string hit = it->first; auto& d = it->second; const double q = r(); if (q < 0.4) d.resize(static_cast<size_t>(r() * d.size())); else if (q < 0.8) d[static_cast<size_t>(r() * d.size())] ^= 1 << static_cast<int>(r() * 8); else d.clear(); Keep b("tidings"); const int n = b.Read(c, &t, sizeof t, &ver); if (n != sizeof t || (t.day != last && t.day != last - 1)) ++bad; b.Write(c, &s, sizeof s, kSaveVersion); s.day = 99; b.Write(c, &s, sizeof s, kSaveVersion); Keep e("tidings"); if (e.Read(c, &t, sizeof t, &ver) != sizeof t || t.day != 99) ++bad; }
        OpenContent(); World w; Random q(9); for (int k = 0; k < 3000; ++k) { auto* b = reinterpret_cast<uint8_t*>(&w.s); for (size_t i = 0; i < sizeof w.s; ++i) b[i] = static_cast<uint8_t>(q() * 256); w.Mend(); w.Check(); w.FillOrders(); Told t; while (w.News(&t)) {} for (int p = 0; p < kWaterCount; ++p) w.Choose(p, 0, 0.5f, w.s.bait); w.NextDay(); }      // nonsense that has a right checksum must still not break anything
        std::printf("%s rounds, %d wrong; one record %zu bytes\n", v[2], bad, sizeof(Saved) + kKeepHead); return bad;
    }
    Card card; uint32_t seed = 7; int from = 4; if (what == "png") from = 3; const bool film = what == "film"; if (argc > from && !std::strncmp(v[from], "seed", 4)) seed = std::atoi(v[from] + 4), ++from;
    std::unique_ptr<Game> g(BeginTidings(seed, 0)); App& app = AppOf(*g); World& w = app.w; Fingers f; std::vector<std::vector<uint32_t>> shots; bool roll = false; int n = 0; FILE* log = film ? std::fopen((std::string(v[2]) + "/motor.txt").c_str(), "w") : nullptr;
    auto step = [&](int k) { while (k-- > 0) { card.motor.clear(); g->Run(kStep + 1e-7, f, card); if (log) for (int m : card.motor) std::fprintf(log, "%d %d\n", n, m); if (roll && n++ % std::atoi(v[3]) == 0) { Pen& p = g->Draw(); char b[300]; std::snprintf(b, sizeof b, "%s/%05d.ppm", v[2], n / std::atoi(v[3])); Ppm::Write(b, Shown(p).data(), p.w * 2, p.h * 2, 1); } else if (k % 3 == 0) g->Draw(); } };
    step(1);
    for (int i = from; i < argc; ++i) {
        const std::string q = v[i]; auto num_ = [&](int at) { return std::atoi(q.c_str() + at); }; auto is = [&](const char* p) { return q.rfind(p, 0) == 0; };
        if (q.size() == 1 && std::strchr("lrudabs", q[0])) { bool& b = q[0] == 'l' ? f.h.left : q[0] == 'r' ? f.h.right : q[0] == 'u' ? f.h.up : q[0] == 'd' ? f.h.down : q[0] == 'a' ? f.h.a : q[0] == 'b' ? f.h.b : f.h.select; b = true; step(3); b = false; step(3); }
        else if (q == "L") f.h.left = true; else if (q == "R") f.h.right = true; else if (q == "U") f.h.up = true; else if (q == "D") f.h.down = true; else if (q == "A") f.h.a = true; else if (q == ".") f.h = Hands{};
        else if (is("wait")) step(num_(4)); else if (q == "zh") card.zh = true; else if (q == "en") card.zh = false; else if (is("date")) w.s.day = num_(4); else if (is("time")) w.s.minute = num_(4); else if (is("sky")) w.sky_test = num_(3); else if (is("place")) { w.s.place = num_(5); if (w.s.place >= kPlaces) w.s.base = w.s.place, w.s.visited |= 1ull << w.s.place; } else if (is("ship")) { w.s.boat = 5; w.s.routes = num_(4); w.s.stamps = std::max<uint32_t>(w.s.stamps, 9000); } else if (is("watch")) { app.watch = true; for (auto& k : w.s.films) k = 0; { const size_t c = q.find(':'); app.Show(num_(5), c == std::string::npos ? 0 : num_(c + 1), pgHarbour); } step(6); } else if (is("boat")) w.s.boat = num_(4); else if (is("rich")) w.s.stamps = num_(4); else if (is("know")) Know(w, num_(4)); else if (q == "hush") { w.Check(); Told t; while (w.News(&t)) {} app.TakeLamp(); } else if (is("auto")) app.automatic = num_(4);
        else if (is("gear")) w.s.rod = w.s.line = w.s.reel = std::min(4, num_(4)), w.s.lantern = 1, w.s.baits = 63; else if (is("luck")) w.s.luck = num_(4); else if (is("lamps")) w.s.lights = std::strtoull(q.c_str() + 5, nullptr, 10); else if (is("hold")) { for (int k = 0; k < num_(4); ++k) { const int fish = (k * 37 + 11) % kFishCount; if (kFish[fish].rare < kLegend && kFish[fish].to < 250) w.Store(fish, w.SizeOf(fish, 0.6f)); } }
        else if (q == "tanks") { w.s.tanks = 6; int k = 0; for (int fish = 3; fish < kFishCount && k < 26; fish += 9) if (kFish[fish].rare < kLegend && kFish[fish].to < 250) { w.s.pets[k] = {static_cast<uint16_t>(fish), static_cast<uint16_t>(w.SizeOf(fish, 0.6f)), static_cast<uint8_t>(k / 5), 1}; ++k; } w.s.finds[2] = w.s.finds[9] = w.s.finds[0] = 1; w.s.decor[0][0] = 10; w.s.decor[1][1] = 3; w.s.decor[2][0] = 1; }
        else if (is("form")) { app.got.form = num_(4); } else if (is("certs")) { w.s.landed = 1400; w.s.sailed = 412000; w.s.letters = 160; w.s.empties = 8; w.s.freed = 41; w.s.visitors = 700; w.s.farthest = 780; w.s.day = 63; for (int i = 0; i < kPlaces; ++i) { const int f = w.LegendOf(i); if (i % 3 == 0) w.s.count[f] = 1, w.s.best[f] = w.SizeOf(f, 1), w.s.first[f] = 3; } for (int i = 0; i < kFishCount; ++i) if (kFish[i].kin == famHorse || kFish[i].kin == famTurtle) w.s.count[i] = 2, w.s.best[i] = w.SizeOf(i, 0.6f), w.s.first[i] = 2; w.outside = 20814; app.Go(pgBook, 2 + (kWaterCount + 4) * 4); step(20); } else if (is("cert")) { app.Go(pgCert, num_(4)); step(30); } else if (is("told")) { for (int i = 0; i < TaleCount(); ++i) if (static_cast<int>(Dice(i, 5) % 100) < num_(4)) w.Tell_(TaleAt(i).slot); app.Go(pgBook, 2 + (kWaterCount + 3) * 4); step(20); } else if (q == "signs") { for (int i = 0; i < kSigns; ++i) w.s.signs[i] = static_cast<uint8_t>(i * 3); app.Go(pgBook, 2 + (kWaterCount + 2) * 4); step(20); } else if (is("sign")) { app.sign_test = num_(4); step(2); } else if (is("tale")) { const int c = q.find(':'); app.tale = {TaleOf(num_(4)), pgHarbour, 0, -1, -1, false}; if (c > 0) w.s.minute = num_(c + 1); app.Go(pgTale); step(18); } else if (is("page")) { const size_t c = q.find(':'); app.Go(static_cast<PageId>(num_(4)), c == std::string::npos ? 0 : num_(c + 1)); step(18); } else if (is("fish")) { { const int form = app.got.form; app.got = {}; app.got.form = form; } app.got.fish = num_(4); app.got.mm10 = num_(q.find(':') + 1); app.Go(pgCatch); step(10); } else if (is("old")) { app.got = {}; app.got.fish = w.LegendOf(num_(3)); app.got.mm10 = kFish[app.got.fish].to * 9; w.s.place = num_(3); app.Go(pgCatch); step(10); } else if (is("find")) { app.got = {}; app.got.fish = -1; app.got.find = num_(4); app.Go(pgCatch); step(10); } else if (is("card")) { app.card = {num_(4), kFish[num_(4)].to * 8, -1, 18 * 60, 0, w.s.place, true}; app.Go(pgCard); step(30); }
        else if (q == "roll") roll = true; else if (q == "cut") roll = false; else if (q == "shot") { Pen& p = g->Draw(); shots.push_back(Shown(p)); } else std::printf("? %s\n", v[i]);
    }
    if (what == "png") { Pen p(kViewW, kViewH); app.card = {40, 320, -1, 18 * 60, 0, 0, true}; DrawPostcard(p, app); FILE* o = std::fopen(v[2], "wb"); const int k = WritePng(p, [](void* to, const uint8_t* d, int n2) { std::fwrite(d, 1, n2, static_cast<FILE*>(to)); }, o); std::fclose(o); std::printf("%d bytes\n", k); return 0; }
    if (film) { std::fclose(log); std::printf("%d steps, %zu sounds\n", n, card.heard.size()); return 0; }
    const int cols = std::atoi(v[3]), rows = (static_cast<int>(shots.size()) + cols - 1) / cols, W = cols * 328, H = rows * 180; std::vector<uint32_t> img(W * H, 0x101010); for (size_t k = 0; k < shots.size(); ++k) for (int y = 0; y < 2 * kViewH; ++y) for (int x = 0; x < 2 * kViewW; ++x) img[(k / cols * 180 + 4 + y) * W + k % cols * 328 + 4 + x] = shots[k][y * 2 * kViewW + x]; Ppm::Write(v[2], img.data(), W, H, 1); std::printf("%zu pictures\n", shots.size());
}
