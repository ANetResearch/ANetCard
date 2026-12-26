#include "course.h"

#include <cstring>

namespace games::run_ {

const Way kWays[oPuddle + 1] = {
    {14, 10, {1, 13, 0, 10}, 0, 0}, {14, 19, {1, 13, 0, 19}, 0, 0}, {13, 0, {3, 11, 0, 8}, 0, 1}, {25, 0, {3, 22, 0, 8}, 0, 3},            // parcel tower cat cats
    {26, 0, {5, 21, 0, 10}, 0, 1}, {26, 0, {5, 21, 0, 13}, 0.5, 2}, {30, 9, {1, 29, 0, 9}, 0, 0},                                           // bike comes log
    {13, 0, {3, 10, 0, 6}, 0.12, 1}, {27, 0, {3, 23, 0, 6}, 0.12, 3}, {18, 0, {4, 14, 0, 12}, 0, 1}, {16, 13, {0, 16, 0, 13}, 0, 0},      // hedgehog hedgehogs bush crate
    {9, 0, {1, 8, 0, 9}, 0, 1}, {24, 0, {1, 23, 0, 9}, 0, 3}, {12, 0, {2, 10, 0, 14}, 0, 1}, {22, 0, {2, 20, 0, 14}, 0, 4},               // bollard bollards chimney chimneys
    {20, 7, {1, 19, 0, 7}, 0, 0}, {15, 0, {4, 11, 0, 11}, 0, 1}, {28, 0, {4, 24, 0, 11}, 0, 3}, {15, 0, {3, 12, 0, 15}, 0, 1},            // sledge fir firs snowman
    {11, 0, {2, 9, 0, 9}, 0.6, 1}, {17, 0, {3, 14, 28, 33}, 0.25, 0}, {17, 0, {3, 14, 5, 11}, 0.25, 1}, {0, 0, {0, 0, 0, 0}, 0, 0}};      // snowball high low puddle

namespace {

constexpr Place kYear[10] = {pStreet, pPark, pPark, pHarbour, pHarbour, pRoofs, pRoofs, pFlight, pSnow, pSnow};
// Everything grows like a root. For the hundred k: pixels in a step, steps in a beat, how hard the figures are (0 .. 5)
num Pace(int k) { return std::min(2.75, 1.5 + 0.27 * std::sqrt(k)); }
int Steps(int k) { return std::max(24, Round(30 - k * 0.3)); }
num Level(num k) { return std::min(5.0, std::sqrt(std::max(0.0, k - 1))); }
num Room(num l) { return 18 - 2.4 * l; }                       // for a press that comes too early or too late, in steps
constexpr int kStart[pPlaces] = {1400, 1580, 1400, 1580, 1200, 1460};      // so much of a place lies behind one when a run begins there

// what the signs of the figures mean in each place
struct Mean { int n; What v[4]; };
constexpr Mean kLow{1, {oLow}}, kMeans[pPlaces][3] = {
    {{3, {oParcel, oCat, oCats}}, {2, {oTower, oBike}}, {1, {oComes}}},
    {{4, {oLog, oHedgehog, oHedgehogs, oCat}}, {2, {oBush, oLog}}, {2, {oHedgehog, oHedgehogs}}},
    {{3, {oCrate, oBollard, oBollards}}, {2, {oCrate, oBollards}}, {1, {oBollard}}},
    {{2, {oCat, oCats}}, {2, {oChimney, oChimneys}}, {1, {oCat}}},
    {},
    {{3, {oSledge, oFir, oFirs}}, {2, {oSnowman, oFirs}}, {1, {oSnowball}}}};
struct Like { int n; uint8_t v[6]; };
constexpr Like kLikes[pPlaces] = {{4, {kLoaf, kTicket, kCup, kBell}}, {3, {kLeaf, kPaw, kBell}}, {3, {kTicket, kCup, kLeaf}}, {3, {kCandle, kCup, kCandle}}, {6, {kCandle, kLeaf, kCup, kPaw, kBell, kLoaf}}, {4, {kCup, kCandle, kLoaf, kPaw}}};

// The figures: eight signs a bar, one for every half beat.  _ water or a hole   = a wide one   o something low   O something high
// c something that comes towards one   ^ over the head: no jump now   v in the air, low   . nothing
struct Figures { int n; const char* v[9]; };
constexpr Figures kFigures[6] = {
    {2, {"_.......", "o......."}},
    {7, {"_...o...", "o...o...", "o..._...", "O.......", "=.......", "..o.....", "^...o..."}},
    {8, {"o...O...", "O...o...", "_..o....", "o...^...", "=...o...", "v.......", "_...O...", "c...o..."}},
    {9, {"o.o.....", "_.o.....", "o..O....", "O..o....", "^...O...", "v...o...", "=..._...", "o..o..o.", "c..o...."}},
    {9, {"o.o.o...", "_.o..o..", "O..O....", "=..=....", "o..^..o.", "v..O....", "o.o..O..", "c..c....", "o.o..^.."}},
    {8, {"o.o.o.o.", "O..O..o.", "=..o.o..", "o.o.=...", "v..v..o.", "o..^.O..", "_.o._.o.", "c.o..O.."}}};
constexpr int kWave[4] = {0, 0, 1, -1};                        // it begins, says it again, goes further, comes home

}  // namespace

Course::Course(uint32_t s, int f, int sk, bool g) : seed(s), from(f), skip(sk), guide(g), r_(s) {
    xs_[0] = 0;
    Pave(0); Pave(1);
    floors.push({-num(kStart[place(0)]), 1e9, 0, place(0), false});
    Write();
}
Place Course::place(int k) const { return kYear[(from + k) % 10]; }
num Course::Beat(int n) const {
    if (n <= 0) return 0;
    int k = paved_ - 1; while (k > 0 && hundred_[k & 15].start >= n) --k;
    const Hundred& h = hundred_[k & 15];
    return k * 16 + num(n - h.start) / h.b;
}

const Heights& Course::Arc(int beat, int hold) {
    static constexpr uint8_t kSlot[15] = {0, 0, 0, 0, 0, 0, 1, 2, 2, 3, 4, 4, 5, 5, 6};      // 4 6 7 9 10 12 14
    Heights& o = arcs_[(beat & 1) * 7 + kSlot[hold]];
    if (o.key == beat * 100 + hold) return o;
    const num u = 30.0 / beat; num h = 0, v = Jump::V, held = 0; bool up = true;
    o.key = beat * 100 + hold; o.h[0] = 0;
    for (o.n = 1; h >= -40 && o.n < 56;) {
        if (up && held >= Jump::MIN && o.n > hold) { up = false; v = std::min(v, Jump::CUT); }
        held += u; if (v <= 0) up = false;
        v -= (v > 0 ? Jump::G : Jump::F) * kStep * u; h += v * kStep * u;
        o.h[o.n++] = h;
    }
    return o;
}
Course::Span Course::Above(int b, int hold, num y) {
    const Heights& a = Arc(b, hold); int i = -1, n = 0;
    for (int k = 0; k < a.n; ++k) if (a.h[k] >= y) { if (i < 0) i = k; ++n; }
    return {i, i + n};
}
// how wide the window for a press is before a kind: the steps at which a jump may begin and all goes well
num Course::Window(What kind, int hold, num v, int b) {
    const Way& w = kWays[kind]; const Span s = Above(b, hold, w.top ? w.top - kEdge : w.hit[3]);
    return s.to - s.from - (w.top ? 1 : (w.hit[1] - w.hit[0] + 2 * kHalf) / (v + w.by));
}

// the way of the next hundred, step by step; the first beat takes the speed from the one before to the new one
void Course::Pave(int k) {
    const int b = Steps(k + skip), n = 16 * b; const num v0 = k ? Pace(k + skip - 1) : 0, v1 = Pace(k + skip);
    hundred_[k & 15] = {end_, b, 30.0 / b};
    for (int i = 1; i <= n; ++i) xs_[(end_ + i) & (kSteps - 1)] = X(end_ + i - 1) + v0 + (v1 - v0) * std::min(1.0, num(i) / b);
    end_ += n; paved_ = k + 1;
    hundred_[paved_ & 15] = {end_, b, 30.0 / b};               // where the next will begin
}

void Course::Write() {
    const int k = k_++; const Place pl = place(k); const int b = Steps(k + skip), n0 = hundred_[k & 15].start; const num x0 = X(n0);
    Pave(k + 2);
    if (pl != floors.back().place) Ground(x0, 0, pl, x0);
    arches.push({X(hundred_[(k + 1) & 15].start), (k + 1) * 100, k});
    if (pl == pFlight) { Fly(k, b, n0); return; }
    for (int j = 1; j < 4; ++j) posts.push(X(n0 + j * 4 * b));      // a post at the beginning of every bar
    auto hard = [&](int j) { return std::max(0.0, Level(k + skip / 2.0) + (k + skip ? kWave[j] : 0)); };
    auto figure = [&](int j) {
        const num h = hard(j); const Figures& a = kFigures[std::min(5, Floor(h) + (r_() < Mod(h, 1) ? 1 : 0))]; const char* f;
        do f = a.v[Floor(r_() * a.n)]; while (!std::strcmp(f, recent_));
        return recent_ = f;
    };
    const char* bars[4]; const char* a = figure(0);
    bars[0] = k ? a : "........"; bars[1] = k && r_() < 0.5 ? a : figure(1); bars[2] = figure(2); bars[3] = figure(3);
    // two small things in a hundred, three in the first: one that is easy to get and one that asks for something; in the second year only this one
    int t[3] = {1, 2, 3}, tn = 3;
    if (k) { tn = 2; if (r_() < 0.5) { t[0] = Floor(r_() * 2); t[1] = 2; } else { t[0] = 0; t[1] = 2 + Floor(r_() * 2); } }
    for (int& w : wants_) w = 0;
    for (int i = 0; i < tn; ++i) if (i || k + skip < 10) wants_[t[i]] = k && i ? 2 : 1;
    // One line of 32 signs. It begins a beat after the lamps, and what does not fit before the next lamps is left out; and where a bar ends
    // with a jump on its last beat, the next one begins with a rest.
    char line[33] = {};
    for (int j = 0; j < 4; ++j) { std::memcpy(line + j * 8, bars[j], 8); if (j && line[j * 8 - 2] > '.') line[j * 8] = '.'; }
    if (k) std::memset(line + 28, '.', 4);
    for (int e = 0; e < 32; ++e) {
        const int j = e >> 3; const num n = n0 + (e / 2.0 + (k ? 1 : 0)) * b;
        if (!(e & 7)) want_ = wants_[j];
        if (line[e] == '.') continue;
        if (!k) cues.push(At(n));
        Put(line[e], n, b, pl, hard(j), k, line, e);
    }
}

// one sign: c begins at step p
void Course::Put(char c, num p, int b, Place pl, num l, int k, const char* f, int e) {
    const int kk = k + skip, base = level_; const num v = Pace(kk);
    // half beats until the next one; where one jump follows hard upon another, both get more room
    int rest = 9; for (int i = e + 1; i < 32; ++i) if (f[i] != '.') { rest = i - e; break; }
    auto wants = [](char q) { return q == '=' || q == 'O' ? 4 : 3; };
    int was = e - 1; while (was >= 0 && f[was] == '.') --was;
    const num space = Room(l) + (rest < wants(c) || (was >= 0 && e - was < wants(f[was])) ? 3 : 0);
    // the press for which the place is measured; in a quick row a tap is enough for everything
    const int hold = c == '=' ? 12 : c == 'O' || c == 'v' ? 9 : rest < 3 ? 4 : 6;
    if (c == '_' || c == '=') {
        // t: the step at which it is down again on the other side
        const int up = pl == pRoofs ? NextLevel() - base : 0, t = Above(b, hold, up).to, w = std::max(12, Round(v * (t - space)) + 2); const num m = At(p + t / 2.0 + 0.5);
        const bool wide = w > v * (Above(b, 4, up).to - 6);      // where a tap is not enough one sees it where the water begins
        if (pl == pHarbour || pl == pRoofs) { floors.back().wide = wide; Ground(m + w / 2.0 + 2, base + up, pl, m - w / 2.0 - 2); }
        else items.push({m - w / 2.0, p + t / 2.0, w, 0, ids_++, oPuddle, wide, false, false});
        if (want_) { Give(m, base + (want_ == 2 && rest > 2 ? 51 : 37), pl); want_ = 0; }
        return;
    }
    if (c == '^') { Fits(oHigh, p, base); if (want_ && rest > 7 - (e & 7)) { Give(At(p), base + 11, pl); want_ = 0; } return; }
    // of what may stand here one that leaves enough room, and not much more; if none does, the easiest. In the first hundred only what one can
    // stand on, or water; and nothing wide right after something with a top
    const Mean& mean = c == 'v' ? kLow : kMeans[pl][c == 'o' ? 0 : c == 'O' ? 1 : 2];
    What all[4], good[3]; num wide[4]; int n = 0, g = 0;
    for (int i = 0; i < mean.n; ++i) {
        const What q = mean.v[i]; const Way& w = kWays[q];
        if (w.from > kk || !(k || w.top) || (e - was < 3 && before_ != oNone && kWays[before_].top && w.w > 22)) continue;
        const num s = Window(q, hold, v, b); int j = n++;
        for (; j && wide[j - 1] > s; --j) { wide[j] = wide[j - 1]; all[j] = all[j - 1]; }
        wide[j] = s; all[j] = q;
    }
    if (!n) { Put('_', p, b, pl, l, k, f, e); return; }
    for (int i = 0; i < n && g < 3; ++i) if (wide[i] >= space - 1.5) good[g++] = all[i];
    const int i = Floor(r_() * g);
    const What kind = before_ = !g ? all[n - 1] : good[i] == before_ ? good[(i + 1) % g] : good[i];
    // it stands under the middle of the time in which a jump on the beat is above it
    const int top = kWays[kind].hit[3]; const Span s = Above(b, hold, top); const num mid = p + (s.from + s.to - 1) / 2.0;
    Fits(kind, mid, base);
    // something to take: right over it, or so high that only a long press gets there
    if (want_) { Give(At(mid), base + (want_ == 2 && rest > 2 ? 51 : std::max(37, top + 24)), pl); want_ = 0; }
}
// puts a kind where the smiley is at step n
void Course::Fits(What kind, num n, int base) { const int w = kWays[kind].w; items.push({At(n) - w / 2.0, n, w, base, ids_++, kind, false, false, false}); }
void Course::Give(num x, num h, Place pl) { const Like& a = kLikes[pl]; const uint8_t kind = a.v[liked_++ % a.n]; gifts.push({x, h, 0, ids_++, kind, false, false, -1}); }
int Course::NextLevel() { int a[3], n = 0; for (int q : {0, 7, -6}) if (q != level_) a[n++] = q; return a[Floor(r_() * n)]; }
// the ground goes on from x in another height or another place; to: where the one before ends
void Course::Ground(num x, int h, Place pl, num to) { floors.back().x1 = to; floors.push({x, 1e9, h, pl, false}); level_ = h; }

// from the last roof to the snow on a paper plane; nothing can happen there
void Course::Fly(int k, int b, int n0) {
    const num n1 = n0 + 1.5 * b, n2 = n0 + 14.5 * b, x0 = At(n1), x1 = At(n2);
    Ground(x1, 0, pSnow, x0);
    flights.push({x0, x1, n1, n2, k});
    for (int i = 0; i < 6; ++i) { const num t = 4 + i * 1.75, h = 30 + 17 * std::sin(i * 1.05 + r_() * 0.6); Give(At(n0 + t * b), h, pFlight); }
}

}  // namespace games::run_
