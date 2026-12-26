#include "rooms.h"

#include <cstring>

namespace games::palace_ {
namespace {

// how hard room n is: waves of seven, each begins easier than the last one ended
struct Measure { num e; int steps, turns, bad; num beats, wax; };
Measure Hard(int n, int type) {
    const int w = n / 7, k = n % 7; const num e = std::min(1.6, 0.06 + 0.085 * k + 0.3 * w - 0.02 * w * k);
    return {e, Round(4.6 + 5.4 * e), Round(1.2 + 3.6 * e) - (type == kAttic || type == kObservatory ? 1 : 0), Round(6 + 7 * e), std::max(2.0, 4.6 - 2.1 * e), 1 - 0.28 * std::min(1.0, e)};
}

// The first rooms are set by hand: s start, t the thing, 1 where it lies before the cat has carried it off
constexpr const char* kFirst[3][4] = {{"...o..o.", "sccccc..", "..oo.t..", "o.....o."}, {"......o.", "s#...t..", "......o.", "oo.#...."}, {"..##..o.", "s.....t.", ".o.o1...", "..#.o..."}};

int Corners(const Path& p) { int n = 0; for (int i = 2; i < p.n; ++i) n += p[i] - p[i - 1] != p[i - 1] - p[i - 2]; return n; }

// a way that never touches itself, n steps long
Path Walk(Random& r, int s, int n) {
    Path p; p.Add(s);
    while (p.n <= n) {
        const int at = p[p.n - 1], was = p.n > 1 ? at - p[p.n - 2] : 0;
        int best = -1; num top = -1;
        for (int q : Around(at)) {
            bool ok = !p.Has(q) && ((q & 7) || !(at & 7));
            for (int z : Around(q)) ok = ok && (z == at || !p.Has(z));
            if (!ok) continue;
            const num v = r() + (q - at == 1 ? 0.35 : 0) + (q - at == was ? -0.12 : 0);
            if (v > top) { top = v; best = q; }
        }
        if (best < 0) return {};
        p.Add(best);
    }
    return p;
}
// how many separate patches the bad places form
int Patches(const char* map) {
    int n = 0; uint32_t seen = 0; int8_t d[32];
    for (int i = 0; i < 32; ++i) if (map[i] == 'o' && !(seen >> i & 1)) { ++n; Reach(map, i, d, [](char s, int) { return s == 'o'; }); for (int k = 0; k < 32; ++k) if (d[k] >= 0) seen |= 1u << k; }
    return n;
}
// the tile of the last column that is nearest, for the way out
int Last(const int8_t* d, int no = -1) { int e = -1; for (int k = 7; k < 32; k += 8) if (d[k] >= 0 && k != no && (e < 0 || d[k] < d[e])) e = k; return e; }

void Lay(Random& r, int row, const Measure& m, int solid, bool only, Room& best) {
    num top = -99; bool some = false;
    for (int i = 0; i < 90 || !some; ++i) {
        const Path p = Walk(r, row * 8, m.steps + (i % 3) - 1);
        if (!p.n || p[1] < p[0] - 1) continue;
        const int s = p[0], t = p[p.n - 1];
        if ((t & 7) < 3) continue;
        char map[32]; std::memset(map, '.', 32);
        // beside the way it is dangerous, first where a short cut would be; but what cannot be seen is safe
        struct { num v; int k; } side[32]; int sides = 0;
        for (int k = 0; k < 32; ++k) if (!p.Has(k)) {
            int z = 0; for (int q : Around(k)) z += p.Has(q);
            if (!only && (!z || k == s - 8)) continue;
            const num v = z + (z == 1 && Around(k).Has(s) ? -1.4 : 0) + r() * 1.5;
            int a = sides++; for (; a > 0 && side[a - 1].v < v; --a) side[a] = side[a - 1];      // sorted, the highest first
            side[a] = {v, k};
        }
        for (int k = 0; k < std::min(sides, only ? 32 : m.bad); ++k) map[side[k].k] = 'o';
        // the way out, at the far side; where there is none the shortest one is cleared, away from the way that came
        const auto off = [&](char, int k) { return !p.Has(k); };
        int8_t d[32]; Reach(map, t, d, Free); int e = Last(d, t);
        if (e < 0) {
            if ((t & 7) == 7) e = t;
            else { Reach(map, t, d, off); e = Last(d); if (e < 0) continue; for (int k : Way(map, t, e, off)) map[k] = '.'; }
        }
        // some of it only stands in the way
        for (int k = 0, n = solid; k < sides && n > 0; ++k) {
            const int z = side[(k * 5 + i) % sides].k, b = z - 8;
            if (map[z] == 'o' && (b < 0 || (map[b] != 'o' && b != s && b != t && b != e)) && (z < 4 || z > 7)) { map[z] = '#'; --n; }
        }
        const Path w = Way(map, s, t);
        const num v = w.n - std::abs(Corners(w) - m.turns) * 1.2 - Patches(map) * 0.55 - std::abs(w.n - 1 - m.steps) * 1.5 - d[e] * 0.35 + r() * 0.5;
        if (v > top) { top = v; some = true; std::memcpy(best.map, map, 32); best.s = s; best.t = t; best.e = e; }
    }
}

}  // namespace

int Tune(int type, int n) {
    static constexpr const char* kTunes[] = {"0235435765789a", "3235424654687a", "53565758758a8a", "035768758a8bac", "41464698698b9e", "0131343546568a", "036758bca8bcde"};
    const char c = kTunes[type][n % 14]; return c <= '9' ? c - '0' : c - 'a' + 10;
}

Room MakeRoom(Random& r, int type, int n, int side, int row, int kind) {
    static constexpr uint8_t kSolid[] = {0, 4, 2, 0, 0, 3, 0};
    const Measure m = Hard(n, type); Room q; int8_t d[32];
    if (n < 3) {
        for (int i = 0; i < 32; ++i) {
            const char c = kFirst[type][row > 1 ? 3 - (i >> 3) : i >> 3][i & 7]; q.map[i] = c == 's' || c == 't' || c == '1' ? '.' : c;
            if (c == 's') q.s = i; else if (c == 't') q.t = i; else if (c == '1') q.first = i;
        }
        Reach(q.map, q.t, d, Free); q.e = Last(d);
    } else Lay(r, row, m, kSolid[type], type == kObservatory, q);
    if (type == kKitchen && q.first < 0) {      // where the thing lies before the cat has it: a few steps from there
        Path c; Reach(q.map, q.t, d, Free);
        for (int i = 0; i < 32; ++i) if (d[i] > 1 && d[i] < 5 && i != q.s && i != q.e && q.At(i + 8) != '#') c.Add(i);
        if (c.n) q.first = c[Floor(r() * c.n)];
    }
    if (side) { q.s ^= 7; q.t ^= 7; q.e ^= 7; if (q.first >= 0) q.first ^= 7; for (int i = 0; i < 32; ++i) if ((i & 7) < 4) std::swap(q.map[i], q.map[i ^ 7]); }
    q.path = Way(q.map, q.s, q.t); if (q.first >= 0) q.cat_way = Way(q.map, q.first, q.t);
    const Path& p = q.path; const int len = p.n - 1; const num b = m.beats * kBeat;
    // later halls: the carpet lies on a piece of the way, the longest straight one
    if (type == kHall && n) {
        int a = 0, z = 0;
        for (int i = 0; i < len;) { int j = i + 1; while (j < len && p[j + 1] - p[j] == p[i + 1] - p[i]) ++j; if (j - i > z - a) { a = i; z = j; } i = j; }
        for (; a <= z; ++a) q.map[p[a]] = 'c';
    }
    // how long the light stays, in steps: pace is the time for one tile where it goes along the way
    q.type = type; q.n = n; q.side = side; q.kind = kind; q.pace = type == kLibrary ? std::max(11, Round(18 - 5 * m.e)) : type == kObservatory ? 16 : 0;
    if (type == kGreenhouse) for (int i = 2; i < len; i += 3) q.flowers |= 1u << p[i];
    num light = b;
    switch (type) {
        case kLibrary: light = len * q.pace + kBeat; break;
        case kGreenhouse: light = b + kBeat; break;
        case kAttic: light = 2.2 * kBeat; break;
        case kCellar: light = Round(m.beats + 1) * kBeat; break;
        case kObservatory: light = len * q.pace + b * 0.55; break;
    }
    q.light = Round(light); q.wax = Round((330 + (len + q.cat_way.n) * 58) * m.wax * (type == kAttic ? 1.35 : 1));
    return q;
}

bool Shows(const Room& q, int i, int s) {
    if (q.echo) return Flicker(s);
    const int c = (i & 7) * 18 + 17, k = q.pace ? std::min(q.path.n - 1, s / q.pace) : 0;
    switch (q.type) {
        case kHall: return s > 4;
        case kLibrary: { const int z = q.path[k]; return std::abs((z & 7) - (i & 7)) + std::abs((z >> 3) - (i >> 3)) < 2; }
        case kKitchen: return s > 8 && (q.side ? 160 - c : c) > Shut(q, s);
        case kGreenhouse: return s > 14 && c - 8 > Cloud(q, s);
        case kAttic: return Flash(s) > 0;
        case kCellar: return std::abs(c - Swing(q, s)) < 34;
        default: { const int z = q.path.Find(i); return z >= 0 && z <= k; }
    }
}
num Cloud(const Room& q, int s) { return -20 + std::max(0.0, (s - q.light * 0.45) / (q.light * 0.5)) * 190; }
num Shut(const Room& q, int s) { return -10 + std::max(0.0, (s - q.light * 0.5) / (q.light * 0.45)) * 180; }
num Swing(const Room& q, int s) { return 80 + std::cos(static_cast<num>(s) / kBeat * kPi / 2) * 62 * (1 - 0.25 * std::min(1.0, static_cast<num>(s) / q.light)); }

// Six columns, floors -1 (cellar) to 3. Cellars lie below, greenhouses outside, attics and observatories on top, nothing is built above those
bool Place(Random& r, const std::vector<Room>& rooms, int type, const Room& from, int8_t cell[2]) {
    bool full[kWide + 2][5] = {}, closed[kWide] = {}; int top[kWide];      // columns with one more at each side
    std::fill(top, top + kWide, -1);
    for (const Room& q : rooms) { const int c = q.cell[0], f = q.cell[1]; full[c + 1][f + 1] = true; top[c] = std::max(top[c], f); if (q.type >= kGreenhouse && q.type != kCellar) closed[c] = true; }
    num score = -35; bool found = false;
    for (int c = 0; c < kWide; ++c) for (int f = -1; f < 4; ++f) {
        if (full[c + 1][f + 1]) continue;
        const int t = top[c]; const bool beside = full[c][f + 1] || full[c + 2][f + 1];
        num v = r() * 1.2 - std::abs(c - 2.5) * 0.16;
        if (type == kCellar) v += (f < 0 ? 0 : -20) + (full[c + 1][1] ? 0 : -2) + (beside ? 1 : 0);
        else if (f < 0) v -= 40;
        else if (closed[c]) v -= 30;
        else if (type == kAttic || type == kObservatory) v += (f == t + 1 + (type == kObservatory && t == 0 ? 1 : 0) ? 0 : -12) + (f < 1 ? -10 : 0) + f * (type == kAttic ? -0.3 : 1.1);
        else if (type == kGreenhouse) v += (f > 0 ? -6 - f : 0) + std::abs(c - 2.5) * 0.3 + (beside ? 0 : -3);
        else v -= (f != t + 1 || f > 2 ? 12 : 0) + (beside || f ? 0 : 3) + f * 0.35;
        if (f == from.cell[1]) v += (c > from.cell[0]) == !from.side ? 0.5 : -0.6;
        if (v > score) { score = v; found = true; cell[0] = c; cell[1] = f; }
    }
    return found;
}

}  // namespace games::palace_
