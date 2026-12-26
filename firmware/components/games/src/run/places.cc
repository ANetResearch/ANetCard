#include "places.h"

#include <bit>

namespace games::run_ {
namespace {

constexpr num kFar = 0.16, kBack = 0.5;      // how fast these layers move
// where a border lies on the screen in a layer that moves f times as fast as the ground: it comes in together with that of the ground
int Edge(int s, num f) { return Round(VW - (VW - s) * f); }

constexpr Bar kChurch[] = {{'f', 0, 43, 7, 20}, {'f', 0, 42, 7, 3}, {'f', 1, 39, 5, 3}, {'f', 2, 36, 3, 3}, {'f', 3, 27, 1, 9}};
constexpr Bar kSteamer[] = {{'f', 0, 52, 24, 4}, {'f', 6, 48, 12, 4}, {'f', 10, 43, 3, 5}, {'h', 14, 42, 4, 2}, {'h', 19, 40, 4, 2}, {'h', 24, 38, 4, 2}, {'h', 29, 36, 4, 2}, {'l', 8, 49, 1, 1}, {'l', 14, 49, 1, 1}};
constexpr Bar kBakery[] = {{'g', 8, 46, 26, 16}, {'d', 7, 45, 28, 1}, {'d', 7, 62, 28, 1}, {'d', 7, 45, 1, 18}, {'d', 34, 45, 1, 18}, {'d', 20, 46, 1, 16}, {'d', 10, 58, 4, 2}, {'d', 16, 58, 4, 2}, {'d', 22, 58, 4, 2}, {'d', 28, 58, 4, 2}, {'d', 9, 60, 24, 1}, {'d', 5, 38, 34, 1}, {'d', 42, 46, 11, 24}, {'g', 44, 48, 7, 9}, {'b', 50, 60, 1, 2}, {'d', 12, 11, 4, 8}};
constexpr Bar kPost[] = {{'d', 175, 19, 1, 4}, {'d', 175, 22, 3, 1}, {'d', 164, 48, 22, 22}, {'e', 166, 50, 8, 20}, {'e', 176, 50, 8, 20}, {'c', 147, 49, 12, 9}, {'D', 147, 49, 153, 54}, {'D', 158, 49, 153, 54}, {'d', 146, 48, 14, 1}, {'d', 146, 58, 14, 1}, {'d', 146, 48, 1, 11}, {'d', 159, 48, 1, 11}, {'r', 192, 50, 10, 11}, {'d', 194, 53, 6, 1}, {'d', 196, 61, 2, 9}};
constexpr Bar kWall[] = {{'a', 256, 60, 98, 10}, {'d', 256, 59, 98, 1}, {'e', 270, 54, 7, 16}, {'d', 269, 52, 9, 2}, {'e', 338, 54, 7, 16}, {'d', 337, 52, 9, 2}, {'a', 91, 58, 50, 12}, {'d', 91, 57, 50, 1}};
constexpr Bar kSwing[] = {{'D', 222, 34, 216, 69}, {'D', 266, 34, 272, 69}, {'d', 221, 33, 47, 2}, {'d', 326, 40, 2, 30}, {'d', 323, 33, 8, 1}, {'d', 325, 31, 4, 2}};
constexpr Bar kPavilion[] = {{'a', 104, 62, 56, 8}, {'d', 102, 61, 60, 1}, {'d', 106, 38, 2, 23}, {'d', 122, 38, 2, 23}, {'d', 140, 38, 2, 23}, {'d', 156, 38, 2, 23}, {'d', 131, 20, 2, 5}, {'r', 133, 20, 4, 2}};
constexpr Bar kCrane[] = {{'d', -1, 6, 2, 60}, {'d', 7, 6, 2, 60}, {'d', -34, 6, 62, 2}, {'d', -30, 10, 54, 1}, {'d', 20, 8, 8, 6}, {'l', 1, 14, 5, 4}};
constexpr Bar kTown[] = {{'d', 74, 32, 16, 10}, {'b', 73, 31, 18, 1}, {'D', 75, 42, 73, 47}, {'D', 88, 42, 90, 47}, {'d', 81, 42, 1, 4}, {'a', 146, 26, 16, 44}, {'b', 145, 25, 18, 1}, {'a', 154, 2, 1, 6}, {'l', 152, 44, 5, 8}, {'a', 154, 44, 1, 8}, {'d', 216, 14, 1, 10}, {'d', 213, 17, 7, 1}, {'d', 240, 40, 5, 8}};
constexpr Bar kHut[] = {{'d', 108, 50, 34, 20}, {'a', 108, 53, 34, 1}, {'a', 108, 58, 34, 1}, {'a', 108, 63, 34, 1}, {'a', 108, 68, 34, 1}, {'d', 132, 37, 5, 8}, {'w', 131, 36, 7, 2}, {'l', 113, 55, 9, 8}, {'d', 117, 55, 1, 8}, {'d', 113, 58, 9, 1}, {'a', 128, 55, 8, 15}, {'l', 130, 57, 4, 4}};
constexpr int16_t kBlocks[8][3] = {{0, 34, 40}, {38, 25, 28}, {66, 40, 46}, {110, 30, 34}, {166, 36, 44}, {206, 22, 24}, {232, 44, 48}, {280, 36, 36}};
constexpr int16_t kFirs[13][2] = {{8, 26}, {40, 33}, {92, 24}, {150, 30}, {186, 26}, {232, 35}, {262, 25}, {296, 30}, {22, 38}, {64, 30}, {204, 42}, {246, 32}, {282, 40}};
constexpr int16_t kGrove[4][3] = {{28, 44, 15}, {74, 50, 11}, {196, 40, 17}, {300, 47, 13}};
constexpr int kLong[pPlaces] = {356, 340, 330, 320, 100000, 310};      // how long the pattern of a place is
// what hides the border between two places: a gate, a tower, a tall house, a house
constexpr Bar kToPark[] = {{'a', -6, 40, 7, 30}, {'d', -7, 38, 9, 2}, {'d', -6, 66, 7, 4}, {'a', 14, 40, 7, 30}, {'d', 13, 38, 9, 2}, {'d', 14, 66, 7, 4}};
constexpr Bar kToHarbour[] = {{'a', -10, 34, 22, 36}, {'d', -12, 31, 26, 3}, {'a', -6, 24, 14, 7}, {'d', -7, 22, 16, 2}};
constexpr Bar kToRoofs[] = {{'a', -14, 18, 26, 52}, {'d', -15, 16, 28, 2}}, kToStreet[] = {{'a', -10, 20, 24, 50}, {'d', -11, 18, 26, 2}};

}  // namespace

// ---- the pen -----------------------------------------------------------------------------------------------------------------------
void Frame::Line(num ax, num ay, num bx, num by, uint32_t c) {
    int x0 = Round(ax), y0 = Round(ay); const int x1 = Round(bx), y1 = Round(by);
    const int dx = std::abs(x1 - x0), dy = -std::abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    for (int e = dx + dy;;) {
        Dot(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        const int f = 2 * e;
        if (f >= dy) { e += dy; x0 += sx; }
        if (f <= dx) { e += dx; y0 += sy; }
    }
}
void Frame::Disc(int x, int y, num r, uint32_t c) {
    Shape& s = shapes_[std::bit_cast<uint64_t>(r) * 0x9E3779B97F4A7C15ull >> 58];
    if (s.r != r) { s.r = r; s.n = static_cast<int8_t>(Floor(r)); for (int j = 0; j <= s.n; ++j) s.half[j] = static_cast<int8_t>(Floor(std::sqrt(std::max(0.0, r * r - j * j)) + 0.35)); }
    for (int j = -s.n; j <= s.n; ++j) { const int q = s.half[std::abs(j)]; Rect(x - q, y + j, 2 * q + 1, 1, c); }
}
void Frame::Ring(int x, int y, int r, uint32_t c) {
    Loop& o = loops_[r == 5 ? 0 : r == 17 ? 1 : 2]; const int n = r * 7;
    if (o.r != r) { o.r = r; for (int i = 0; i <= n; ++i) { const num a = 6.3 * i / n; o.at[i][0] = static_cast<int8_t>(Round(std::cos(a) * r)); o.at[i][1] = static_cast<int8_t>(Round(std::sin(a) * r)); } }
    for (int i = 0; i <= n; ++i) Dot(x + o.at[i][0], y + o.at[i][1], c);
}

num Scene::Own(num n) {
    const uint64_t key = std::bit_cast<uint64_t>(n); Kept& k = own_[key * 0x9E3779B97F4A7C15ull >> 54];
    if (k.key != key) { const num s = std::sin(n * 127.1 + 311.7) * 43758.5453; k.key = key; k.v = s - std::floor(s); }
    return k.v;
}
void Scene::Stamp(const Bar* a, int n, int x, int y, const Inks& inks) {
    for (; n--; ++a) { const bool line = a->c < 'a'; const uint32_t c = inks[line ? a->c + 32 : a->c]; if (line) p.Line(x + a->x, y + a->y, x + a->w, y + a->h, c); else p.Rect(x + a->x, y + a->y, a->w, a->h, c); }
}
void Scene::Smoke(int x, int y, num t, int wide, int high, uint32_t c) {
    for (int k = 0; k < 4; ++k) { const num s = Mod(t + k / 4.0, 1); p.Rect(x + Round(s * wide + std::sin(t * 3 + k) * 1.3), y - Round(s * high), s > 0.4 ? 4 : 3, 2, c); }
}

// ---- sky ---------------------------------------------------------------------------------------------------------------------------
void Scene::Sky() {
    for (int i = 0; i < 9; ++i) { p.Rect(0, i * 8, VW, 8, L.sky[i]); if (i) p.Veil(0, i * 8 - 1, VW, 1, L.sky[i]); }
    // stars, when it is dark enough; now and then one blinks
    if (L.dark > 0.2) for (int i = 0; i < 26; ++i) { const num on = L.dark * 1.5 - Own(i + 3); if (on > 0) p.Dot(3 + Own(i + 40) * 154, 2 + Own(i + 80) * 42, Mod(t * 0.5 + Own(i) * 7, 7) < 0.4 ? L.sky[4] : on > 0.5 ? L.star : L.star2); }
}
// day: 0 first light ... 1 night, on to 1.15: the next first light
void Scene::Lights(num day) {
    if (day < 0.9) { const num s = (day + 0.02) / 0.9; const int x = Round(18 + s * 128), y = Round(57 - std::sin(std::min(1.0, s) * kPi) * 45); p.Disc(x, y, 10.5, L.halo); p.Disc(x, y, 7.5, L.sun); }
    if (day > 0.86) {
        const int y = Round(46 - std::min(1.0, (day - 0.86) / 0.08) * 28 + std::max(0.0, day - 1.02) * 260);
        if (y < 80) for (int j = -8; j < 9; ++j) for (int i = -8; i < 9; ++i) if (i * i + j * j < 70 && (i + 4) * (i + 4) + (j + 2) * (j + 2) > 47) p.Dot(112 + i, y + j, L.moon);
    }
}

// ---- far away: hills, a sea, a town, mountains; the line changes from place to place ---------------------------------------------------
const Scene::Hill& Scene::Hills(Place q, int u) {
    Hill& o = hills_[(u + (u < 0 ? 0 : q * 32)) & 255]; const int key = u * 8 + q;
    if (o.key == key) return o;
    o.key = key;
    auto wave = [&](num f, num a = 0) { return std::sin(u * f + a); };
    switch (q) {
        case pStreet: o.low = 8 + 4 * wave(0.063, 2) + 2 * wave(0.13); o.high = 13 + 5 * wave(0.041) + 3 * wave(0.083, 1); break;
        case pPark: o.low = 10 + 3 * wave(0.055); o.high = 17 + 6 * wave(0.035, 2) + 2 * wave(0.1); break;
        case pHarbour: o.low = 0; o.high = 15; break;
        case pRoofs: { const int b = Floor(u / 9.0), k = u - b * 9; o.low = 9 + Floor(Own(Floor(u / 13.0) + 60) * 11); o.high = 15 + Floor(Own(b) * 22) + (Own(b + 5) < 0.3 && k > 3 && k < 6 ? 4 : 0); break; }
        case pFlight: o.low = 4 + 5 * std::abs(wave(0.07, 2)); o.high = 10 + 5 * std::abs(wave(0.09)) + 4 * std::abs(wave(0.043, 1)); break;
        default: { const int a = (u + 871) % 58, b = (u + 930) % 37; o.low = 7 + (b < 18 ? b : 37 - b) * 0.5; o.high = 14 + (a < 29 ? a : 58 - a) * 0.95; }
    }
    return o;
}
void Scene::Far(const Part* A, int m) {
    for (int i = 0; i < m; ++i) {
        const Place q = A[i].place; const bool more = i + 1 < m; const int o = Edge(A[i].s, kFar), end = more ? Edge(A[i + 1].s, kFar) : 10000, to = std::min(VW, end);
        if (o > VW || end < 0) continue;
        for (int x = std::max(0, o); x < to; ++x) {
            const Hill& u = Hills(q, x - o); num a = u.high, b = u.low; const int w = end - x;
            if (w < 24) { const num k = 1 - w / 24.0; const Hill& v = Hills(A[i + 1].place, -w); a += (v.high - a) * k; b += (v.low - b) * k; }
            const int h = Round(a), g = Round(b); p.Rect(x, GY - h, 1, h, L.h); if (g > 0) p.Rect(x, GY - g, 1, g, L.f);
        }
        p.end = to;
        switch (q) { case pStreet: FarStreet(o, end); break; case pPark: FarPark(o, end); break; case pHarbour: FarHarbour(o, end); break; case pRoofs: FarRoofs(o, end); break; case pSnow: FarSnow(o, end); break; default:; }
        p.end = VW;
    }
}
// the roofs of a small town, a church
void Scene::FarStreet(int o, int end) {
    for (int i = 0; i < 40; ++i) {
        const int x = o + i * 17 + Round(Own(i) * 8), w = 9 + Round(Own(i + 9) * 6), y = GY - 8 - 8 - Round(Own(i + 5) * 7); if (x < -16 || x > VW || x + 16 > end) continue;
        if (i % 9 == 3) { Stamp(kChurch, x); p.Rect(x + 3, 46, 1, 3, On(i)); continue; }
        p.Rect(x, y, w, 56 - y + 8, L.f); for (int k = 0; k <= w / 2; ++k) p.Rect(x + k - 1, y - 1 - Floor(k * 0.7), w + 2 - 2 * k, 1, L.f);
        p.Rect(x + 2, y + 3, 2, 2, On(i)); p.Rect(x + w - 4, y + 3, 2, 2, On(i + 1));
    }
}
// the big wheel turns, a cabin a beat
void Scene::FarPark(int o, int end) {
    for (int x = o + 92; x < std::min(VW + 30, end - 26); x += 236) if (x > -30) {
        p.Ring(x, 36, 20, L.f); p.Ring(x, 36, 17, L.f); p.Line(x, 36, x - 9, 62, L.f); p.Line(x, 36, x + 9, 62, L.f); p.Rect(x - 1, 35, 3, 3, L.f);
        for (int k = 0; k < 12; ++k) { const num a = (k + t * 0.25) * kPi / 6, c = std::cos(a), s = std::sin(a); if (k % 2) p.Line(x, 36, x + c * 17, 36 + s * 17, L.f); p.Rect(Round(x + c * 20) - 1, Round(36 + s * 20), 3, 3, k % 3 ? L.f : L.rose); }
    }
}
// the lighthouse on its rock, a steamer far out
void Scene::FarHarbour(int o, int end) {
    for (int i = 0; i < 40; ++i) { const int x = o + (i * 37 + Round(std::sin(t * 0.7 + i) * 2)) % 420; if (x + 6 < end) p.Rect(x, 56 + (i * 5) % 12, 3 + i % 4, 1, L.f); }
    for (int x = o + 88; x < std::min(VW + 40, end - 20); x += 260) if (x > -40) {
        p.Rect(x - 11, 53, 26, 3, L.f); p.Rect(x - 6, 51, 14, 3, L.f); for (int j = 0; j < 24; ++j) { const int k = j > 11 ? 3 : 2; p.Rect(x - k + 1, 28 + j, 2 * k, 1, (j >> 2) % 3 == 1 ? L.h : L.f); }
        const bool on = Mod(t, 8) < 2; p.Rect(x - 1, 24, 4, 4, on ? 0xfff4dc : L.l); p.Rect(x - 2, 23, 6, 1, L.f);
        if (on) for (int k = 4; k < 36; ++k) { const uint32_t c = Mix(L.sky[4], 0xfff4dc, 0.34 * (1 - k / 38.0)); for (int s = -1; s < 2; s += 2) p.Rect(x + 1 + s * k, 26 - (k >> 3), 1, 1 + 2 * (k >> 3), c); }
    }
    for (int i = 0; i < 3; ++i) { const int x = o + 190 + i * 240 - Round(t * 0.4) % 60; if (x > -30 && x + 30 < end) Stamp(kSteamer, x); }
}
// windows of the town: some go on, some go off
void Scene::FarRoofs(int o, int end) {
    for (int i = 0; i < 90; ++i) {
        const int u = i * 9 + 2, x = o + u; if (x < 0 || x > VW - 3 || x + 6 > end) continue;
        const int h = static_cast<int>(Hills(pRoofs, u).high);
        for (int j = 0; j < h / 5.0 - 2; ++j) { const int now = Floor((t + Own(i + j) * 32) / 32); for (int k = 0; k < 2; ++k) if (Own(i * 7 + j * 3 + k + now) < 0.42) p.Rect(x + k * 3, GY - h + 3 + j * 5, 1, 2, L.l); }
    }
}
// white tops
void Scene::FarSnow(int o, int end) {
    for (int x = std::max(0, o); x < std::min(VW, end); ++x) { const int h = Round(Hills(pSnow, x - o).high), n = h - 28 + Round(Own(x - o) * 2); if (n > 1) p.Rect(x, GY - h, 1, n, L.white); }
}

// ---- behind the way: the places themselves ---------------------------------------------------------------------------------------------
// a house: windows n x m; what is drawn on it comes after
void Scene::House(int x, int w, int y, uint32_t c, int n, int m, int id, num gable) {
    const uint32_t d = L.d, dim = Mix(c, d, 0.75); const num s = num(w - n * 7) / (n + 1);
    if (gable) for (int k = 0; k < w / 2.0; ++k) { const int v = y - Round(k * gable); p.Rect(x - 2 + k, v, w + 4 - 2 * k, 1, k < 2 ? d : c); if (v < y) { p.Dot(x - 2 + k, v, d); p.Dot(x + w + 1 - k, v, d); } }
    p.Rect(x, y, w, GY - y, c); if (!gable) p.Rect(x - 1, y - 2, w + 2, 2, d);
    for (int i = 0; i < n; ++i) for (int j = 0; j < m; ++j) {
        const int u = Round(x + s + i * (7 + s)), v = y + 5 + j * 13; if (v > GY - 28) continue;
        p.Rect(u, v, 7, 9, On(id + i * 3 + j * 5, dim)); p.Rect(u + 3, v, 1, 9, c); p.Rect(u, v + 4, 7, 1, c); p.Rect(u - 1, v + 9, 9, 1, L.b);
    }
}
// a tree: its crown is made of clusters, each with its shadow below and its light at the upper left
void Scene::Tree(int x, int y, int r, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    static constexpr num kCrown[6][3] = {{-0.85, 0.02, 0.5}, {0.88, -0.02, 0.5}, {0.05, 0.1, 0.55}, {-0.5, -0.55, 0.62}, {0.5, -0.6, 0.6}, {0, -1.02, 0.6}};
    if (x < -30 || x > VW + 30) return;
    p.Rect(x - 1, y, 3, GY - y, d); p.Line(x, y + 7, x - 6, y - 1, d); p.Line(x + 1, y + 5, x + 7, y - 2, d);
    for (int i = 0; i < 12; ++i) {
        const num* e = kCrown[i % 6]; const num q = e[2] * r; const int m = Round(x + e[0] * r), n = Round(y + e[1] * r);
        p.Disc(m, n + 1, q, c); if (i < 6) continue;
        p.Disc(m, n, q, a); p.Disc(m - Round(q * 0.2), n - Round(q * 0.35), q * 0.55, b);
        for (int k = 0; k < 4; ++k) p.Dot(m + Round(q * (0.45 - k * 0.3)), n + Round(q * (0.02 + (k & 1) * 0.25)), k & 1 ? b : c);
    }
}
void Scene::Boat(int x, int h, int s, num k, int id, int end) {
    if (x > VW + 24 || x < -s - 24 || x + s > end) return;
    const int y = 58 + Round(std::sin(t * kPi / 2 + id) * 0.9), m = x + Round(s * k); const uint32_t d = L.d;
    for (int j = 0; j < 7; ++j) p.Rect(x + Round(j * 0.8), y + j, s - Round(j * 1.5), 1, j == 1 ? L.a : d);
    p.Rect(x + 3, y - 6, Round(s * 0.36), 6, d); p.Rect(x + 5, y - 4, 3, 2, L.l); p.Rect(x + 10, y - 4, 2, 2, L.l);
    p.Rect(m, y - h, 1, h, d); p.Line(m, y - h, x + s - 2, y, L.a); p.Line(m, y - h, x, y - 1, L.a); p.Rect(m - 5, y - Round(h * 0.72), 11, 1, L.a); p.Rect(m + 1, y - h, 4 + Floor(t + id) % 2, 2, L.r);
    for (int i = 1; i < 6; ++i) { const num u = i / 6.0; p.Rect(Round(m + (x + s - 2 - m) * u), Round(y - h + h * u) + 1, 2, 2, i % 2 ? L.c : L.r); }
}
void Scene::Block(int x, int w, int y, uint32_t c, int id) {
    if (x > VW || x + w < 0) return;
    p.Rect(x, y, w, GY - y, c); p.Rect(x, y, w, 1, L.b);
    for (int i = 0; i < (w - 4) / 5.0 - 0.5; ++i) for (int j = 0; j < (GY - y - 6) / 7.0; ++j) if (Own(id + i * 3.1 + j * 7.3) < 0.5) p.Rect(x + 3 + i * 5, y + 4 + j * 7, 2, 3, Own(id + i + j * 5 + Floor((t + Own(i + j * 9) * 16) / 16)) < 0.55 ? L.l : L.d);
}
void Scene::Fir(int x, int h, uint32_t c, uint32_t s, int end) {
    if (x > VW + 14 || x < -14 || x + 8 > end) return;
    for (int j = 0; j < h - 3; ++j) { const num w = 1 + (j % 7) * 0.8 + j * 0.2; const int y = GY - h + j, u = Round(x - w); p.Rect(u, y, Round(2 * w) + 1, 1, c); if (j % 7 > 4) p.Rect(u, y, Round(w * 0.9), 1, s); }
    p.Rect(x - 1, GY - 3, 3, 3, L.d);
}

// ---- the street: bread, post, washing between the houses
void Scene::Street(int x, int q) {
    const uint32_t a = L.a, b = L.b, d = L.d, e = L.e;
    House(x + 2, 56, 22, a, 3, 1, q * 40 + 1, 0.62); Stamp(kBakery, x);
    for (int k = 0; k < 7; ++k) { const uint32_t c = k % 2 ? L.r : L.c; const int n = k < 6 ? 5 : 4; p.Rect(x + 5 + k * 5, 39, n, 5, c); p.Rect(x + 6 + k * 5, 44, n - 2, 1, c); }
    Smoke(x + 13, 9, t * 0.25, 5, 9, L.sky[1]);
    // a narrow house with flowers in the windows
    House(x + 61, 30, 8, e, 2, 3, q * 40 + 9); for (int j = 21; j < 48; j += 13) for (int i = 65; i < 79; i += 13) { p.Rect(x + i, j, 9, 2, L.r); p.Dot(x + i + 2, j - 1, L.bloom); p.Dot(x + i + 6, j - 1, L.bloom); }
    p.Rect(x + 70, 48, 12, 22, d); p.Rect(x + 72, 50, 8, 7, On(q + 77)); p.Rect(x + 68, 47, 16, 1, d);
    // a wall, a tree behind it, washing across; and further on the open sky
    Tree(x + 116, 46, 12, e, a, d, d); Stamp(kWall, x); Tree(x + 306, 48, 9, e, a, d, d); p.Disc(x + 273, 49, 2.4, d); p.Disc(x + 341, 49, 2.4, d);
    for (int k = 0; k < 28; ++k) if (k < 10) p.Rect(x + 93 + (k * 23) % 46, 60 + (k * 7) % 9, 4, 1, b); else p.Rect(x + 258 + (k * 31 + 58) % 92, 62 + (k * 5) % 7, 5, 1, b);
    for (int i = 0, sway = 0; i < 50; ++i) {
        const int y = Round(20 + 5 * std::sin(i / 50.0 * kPi)), k = i / 11, h = 6 + k * 5 % 7, u = i - k * 11; p.Dot(x + 91 + i, y, d);
        if (!u) sway = Round(std::sin(t * kPi / 2 + k) * 0.8);
        if (k < 4 && u > 1 && u < 9) { const uint32_t c = k & 1 ? L.r : L.c; p.Rect(x + 91 + i, y + 1, 1, h, c); p.Rect(x + 91 + i + sway, y + 1 + h, 1, 2, c); }
    }
    // the post office
    House(x + 142, 66, 25, a, 4, 1, q * 40 + 20, 0.4); p.Disc(x + 175, 22, 5, d); p.Disc(x + 175, 22, 3.6, L.shine); Stamp(kPost, x); p.Rect(x + 168, 53, 4, 6, On(q + 31)); p.Rect(x + 178, 53, 4, 6, On(q + 32));
    // a tall one with a balcony, and a cat on it
    House(x + 212, 40, 10, e, 3, 2, q * 40 + 30); for (int k = 0; k < 15; ++k) p.Rect(x + 211 + k * 3, 41, 1, 6, d);
    p.Rect(x + 210, 40, 44, 1, d); p.Rect(x + 210, 47, 44, 2, d); p.Rect(x + 224, 51, 13, 19, d); p.Rect(x + 226, 53, 9, 6, On(q + 12));
    const int s = Floor(t) % 2; p.Rect(x + 240, 35, 5, 5, d); p.Rect(x + 239, 32, 4, 4, d); p.Dot(x + 239, 31, d); p.Dot(x + 242, 31, d); p.Rect(x + 245, 38 + s, 1, 5 - s, d);
}
// ---- the park: blossom, a pavilion where somebody plays, a swing that goes to and fro in four beats
void Scene::Park(int x, int q) {
    const uint32_t d = L.d; const num s = std::sin(t * kPi / 2) * 9, u = x + s; const int y = 56 - Round(std::abs(s) * 0.25);
    for (int k = 0; k < 12; ++k) { p.Disc(x + k * 30 + 2, 66, 9, L.hedge); p.Disc(x + k * 30 + 14, 67, 7, L.hedge); }
    for (auto& e : kGrove) Tree(x + e[0], e[1], e[2], L.bloom, L.bloom2, L.bloom3, d);
    for (int k = 0; k < 13; ++k) p.Rect(x + 102 + k * 2, 37 - k, 60 - 4 * k, 1, (k >> 1) % 2 ? L.r : L.c);
    Stamp(kPavilion, x); p.Rect(x + 100, 38, 64, 1, d);
    for (int k = 0; k < 3; ++k) { const int v = x + 112 + k * 17, n = (Floor(t * 2) + k) % 2; p.Rect(v, 49 + n, 5, 5, d); p.Rect(v - 1, 55, 7, 6, d); }
    Stamp(kSwing, x); p.Rect(x + 324, 34, 6, 6, On(q + 3, L.c)); p.Line(x + 238, 35, u + 238, 56, d); p.Line(x + 246, 35, u + 246, 56, d);
    p.Rect(Round(u + 236), y, 13, 2, d); p.Rect(Round(u + 239), y - 8, 7, 8, d); p.Rect(Round(u + 241), y - 12, 5, 5, d); p.Rect(Round(u + 245), y, 4 + Round(s / 5), 2, d);
}
// ---- the harbour: boats that rock on the beat, a crane that swings its load
void Scene::Harbour(int x, int end) {
    const uint32_t d = L.d, a = L.a; const int c = x + 150, h = 26 + Round(std::sin(t * kPi / 4) * 4); p.Rect(x, 60, kLong[pHarbour], 10, L.sea2);
    for (int i = 0; i < 34; ++i) p.Rect(x + (i * 53 + Round(std::sin(t * 0.8 + i) * 3)) % 326, 61 + (i * 3) % 9, 3 + i % 3, 1, L.f);
    Boat(x + 24, 44, 38, 0.55, 0, end); Boat(x + 76, 33, 28, 0.5, 1, end); Boat(x + 206, 48, 42, 0.6, 2, end); Boat(x + 262, 36, 30, 0.5, 3, end);
    if (c < -40 || c + 30 > end) return;
    for (int y = 8; y < 62; y += 6) { p.Line(c, y, c + 7, y + 6, a); p.Line(c + 7, y, c, y + 6, a); }
    Stamp(kCrane, c); for (int u = c - 34; u < c + 28; u += 6) p.Line(u, 8, u + 3, 10, d);
    p.Rect(c - 27, 10, 1, h - 10, a); p.Rect(c - 32, h, 11, 8, d); p.Rect(c - 32, h + 3, 11, 1, a);
}
// ---- the roofs: the town by night, a tank on legs, the church with its clock
void Scene::Roofs(int x) {
    const uint32_t a = L.a, d = L.d; for (int i = 0; i < 8; ++i) Block(x + kBlocks[i][0], kBlocks[i][1], kBlocks[i][2], i % 2 ? L.town : a, i + 1);
    Stamp(kTown, x); for (int k = 0; k < 9; ++k) { p.Rect(x + 146 + k, 24 - k * 2, 16 - 2 * k, 2, a); if (k < 8) p.Rect(x + 74 + k, 30 - (k >> 1), 16 - 2 * k, 1, d); }
    p.Disc(x + 154, 33, 4.6, L.l); p.Rect(x + 154, 30, 1, 4, d); p.Rect(x + 154, 33, 3, 1, d); p.Dot(x + 216, 13, Mod(t, 2) < 1 ? 0xe93024 : d); Smoke(x + 241, 38, t * 0.2, 9, 14, L.sky[2]);
}
// ---- the snow: firs, a hut with a light in it
void Scene::Snow(int x, int end) {
    for (int i = 0; i < 13; ++i) Fir(x + kFirs[i][0], kFirs[i][1], i < 8 ? L.town : L.a, i < 8 ? L.v : L.w, end);
    Stamp(kHut, x); for (int k = 0; k < 11; ++k) p.Rect(x + 104 + k * 2, 50 - k, 42 - 4 * k, 1, L.w);
    p.Rect(x + 104, 50, 42, 2, L.v); Smoke(x + 133, 34, t * 0.2, 8, 16, L.sky[1]);
}
void Scene::Seam(int x, Place to) {
    const uint32_t d = L.d;
    if (x < -30 || x > VW + 30) return;
    switch (to) {
        case pPark: Stamp(kToPark, x); p.Disc(x - 3, 35, 2.6, d); p.Disc(x + 17, 35, 2.6, d); for (int k = 0; k < 7; ++k) p.Rect(x + 1 + k * 2, 46 - Round(std::sin(k / 6.0 * kPi) * 4), 1, 24, d); break;
        case pHarbour: Stamp(kToHarbour, x); for (int k = 0; k < 5; ++k) p.Rect(x - 8 + (k * 7) % 16, 38 + k * 6, 5, 1, L.b); p.Rect(x - 3, 40, 7, 8, On(5)); break;
        case pRoofs: Stamp(kToRoofs, x); for (int i = 0; i < 15; ++i) p.Rect(x - 11 + i / 5 * 8, 22 + i % 5 * 9, 4, 5, On(i / 5 * 3 + i % 5)); break;
        case pStreet: Stamp(kToStreet, x); for (int j = 0; j < 3; ++j) p.Rect(x - 2, 24 + j * 12, 7, 7, On(j + 8)); break;
        default:;
    }
}
void Scene::Behind(const Part* A, int m) {
    for (int i = 0; i < m; ++i) {
        const Place q = A[i].place; const int D = kLong[q], o = Edge(A[i].s, kBack), end = i + 1 < m ? Edge(A[i + 1].s, kBack) : 10000;
        if (o > VW || end < 0) continue;
        p.end = std::min(VW, end);
        for (int k = std::max(0, Floor(-o / num(D))); k * D + o < p.end; ++k) {
            const int x = o + k * D;
            switch (q) { case pStreet: Street(x, k); break; case pPark: Park(x, k); break; case pHarbour: Harbour(x, end); break; case pRoofs: Roofs(x); break; case pSnow: Snow(x, end); break; default:; }
        }
        p.end = VW;
    }
    for (int i = 1; i < m; ++i) Seam(Edge(A[i].s, kBack), A[i].place);
}

}  // namespace games::run_
