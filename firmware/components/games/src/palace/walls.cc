#include "walls.h"

namespace games::palace_ {
namespace {

uint32_t White(uint32_t c, num k) { return Mix(c, 0xffffff, k); }
uint32_t Dark(uint32_t c, num k) { return Mix(c, 0, k); }
// lines at every so many pixels
void Rows(Hand& p, int y, int h, int d, uint32_t c) { for (; y < h; y += d) p.Rect(0, y, 160, 1, c); }
void Posts(Hand& p, int x, int d, int y, int w, int h, uint32_t c) { for (; x < 160; x += d) p.Rect(x, y, w, h, c); }

// ---- the floor
// for each kind of room the pattern of a tile, twice where two of them take turns; and where one falls
constexpr const char *kSlab[] = {"L2a11", "L03i107i10bi151119511d911", "L00i1001c D0032g0220b31gb21", "L0bi1h01c", "L05i10bi1001c1211g2111811g811", "L0bi1h01c"}, *kParquet = "L501cb01ch01c24118711ea110bi1";
constexpr const char *kHole = "L00ic X11ga W11g3 K14g2 D5113a113f113 f0bi1", *kPan = "D3ad1 ed352 d22c8 F3aa1 h31a121126 k32a3 c25c1 h4712";

// water between the slabs, with leaves on it
void Pond(Hand& p, const Room& q, int i, int x, int y) {
    constexpr uint32_t W = 0x3d5866, S = 0x2a3f49; const bool up = i > 7 && q.map[i - 8] == 'o';
    p.Rect(x, y, kTileW, kTileH, W); if (!up) { p.Rect(x, y, kTileW, 3, 0x7f8a7c); p.Rect(x, y + 3, kTileW, 1, S); }
    if (!(i & 7) || q.map[i - 1] != 'o') p.Rect(x, y + (up ? 0 : 3), 1, kTileH, S);
    for (int k = 0; k < 3; ++k) p.Rect(x + 2 + (i * 5 + k * 7) % 11, y + 5 + k * 2, 4, 1, k == 1 ? kPaint['g'] : S);
    if (i * 7 % 3 == 0) { Boxes(p, "m56736551 n9831", kPaint, x, y); p.Rect(x + 8, y + 7, 1, 1, W); if (i % 2) p.Rect(x + 7, y + 4, 2, 2, kPaint['q']); }
}
void Carpet(Hand& p, const Room& q, int i, int x, int y) {
    const int c = i & 7; const auto on = [&](int k) { return q.At(k) == 'c' || (k == q.t && !q.n); };
    const int l = c > 0 && on(i - 1) ? 0 : 1, r = c < 7 && on(i + 1) ? 0 : 1, u = on(i - 8) ? 0 : 1, d = on(i + 8) ? 0 : 1; const uint32_t B = kPaint['b'], h = kPaint['h'], a = kPaint['a'];
    const auto b = [&](int s, int t, int k, int j, uint32_t z) { p.Rect(x + s, y + t, k, j, z); };
    b(l, u, kTileW - l - r, kTileH - u - d, a);
    if (u) b(l * 2, 2, kTileW - 2 * l - 2 * r, 1, B);
    if (d) b(l * 2, 9, kTileW - 2 * l - 2 * r, 1, B);
    if (l) b(2, u * 2, 1, kTileH - 2 * u - 2 * d, B);
    if (r) b(15, u * 2, 1, kTileH - 2 * u - 2 * d, B);
    for (int k = 1; k < kTileH; k += 2) { if (l) b(0, k, 1, 1, h); if (r) b(17, k, 1, 1, h); }
    b(7, 5, 4, 2, h); b(8, 4, 2, 4, h); b(8, 5, 2, 2, a);
}
void Ground(Hand& p, const Inks& C, const Room& q, int i, Random& r) {
    const int T = q.type, c = i & 7, w = i >> 3, odd = (c + w) & 1, x = Px(i), y = Py(i); const char s = q.map[i]; const bool hole = s == 'o'; const uint32_t a = C[odd ? 'A' : 'B'];
    const auto b = [&](num u, num v, int k, int h, uint32_t z) { p.Rect(x + u, y + v, k, h, z); }; const auto put = [&](const char* d) { Boxes(p, d, C, x, y); };
    if (hole && T == kGreenhouse) { Pond(p, q, i, x, y); return; }
    b(0, 0, kTileW, kTileH, a);
    if (T == kAttic) for (int k : {0, 6}) { b(0, k, kTileW, 5, Mix(a, C['L'], (c * 3 + w * 5 + k) % 4 * 0.12)); if ((c + k + w) % 3 == 0) b(5, k + 3, 6, 1, C['L']); }
    if (T % 5 == 0 || T == kGreenhouse) b(0, 0, kTileW, 1, White(a, 0.35));
    put(T == kLibrary && !odd ? kParquet : kSlab[T]);
    if (s == 'c' || (!T && !q.n && i == q.t)) Carpet(p, q, i, x, y);
    if (T == kGreenhouse || T == kCellar) {
        if (r() < 0.6) { const num u = 3 + r() * 9, v = 3 + r() * 5; b(u, v, 3, 1, C['L']); }
        if (T == kGreenhouse && r() < 0.45) put("m09323a11");
    }
    if (!hole) return;
    if (T != kAttic) { put(T == kKitchen ? kPan : kHole); return; }
    b(0, 0, kTileW, kTileH, C['X']);
    for (int k : {0, 6}) { const int l = 2 + (i * 7 + k) % 4, m = 1 + (i * 5 + k) % 4; b(0, k, l, 5, C['B']); b(kTileW - m, k, m, 5, C['A']); b(l, k + 2, 1, 1, C['B']); b(kTileW - m - 1, k + 3, 1, 1, C['A']); }
    put("K6062 T0bi1");
}
// the observatory has no floor at all, only stars; between those of the way run lines
void Heaven(Hand& p, const Inks& C, const Room& q) {
    p.Rect(kX0, kY0, 144, 48, C['N']);
    const auto X = [](int i) { return Px(i) + 9; }; const auto Y = [](int i) { return Py(i) + 6; }; const Path& w = q.path;
    for (int k = 1; k < w.n; ++k) p.Line(X(w[k - 1]), Y(w[k - 1]), X(w[k]), Y(w[k]), C['Z']);
    const Inks star{{'l', C['I']}, {'w', C['w']}};
    for (int i = 0; i < 32; ++i) if (q.map[i] != 'o') { if (w.Has(i)) p.Draw(kSky, X(i) - 5, Y(i) - 4, star); else Boxes(p, "I02512015 w2211", C, X(i) - 2, Y(i) - 2); }
}

// a row of books: put(x, y, width, height, colour)
template <class F> void Books(int x, int y, int end, int h, Random& r, F put) {
    while (x < end) { const int w = 2 + (r() < 0.38 ? 1 : 0), k = h - Floor(r() * 2.6); if (x + w > end) break; if (r() > 0.06) put(x, y - k, w, k, kPaint["abgcysxz"[Floor(r() * 8)]]); x += w; }
}
void Shelf(Hand& p, const Inks& C, int x, int y, Random& r) {
    p.Rect(x + 1, y + 20, kTileW, 2, Dark(C['L'], 0.35)); Boxes(p, "e00ik u00i4 y00i1", C, x, y);
    for (int k : {12, 19}) { Books(x + 1, y + k, x + 17, 6, r, [&](int a, int b, int w, int h, uint32_t c) { p.Rect(a, b, w, h, c); p.Dot(a, b + 1, White(c, 0.35)); }); p.Rect(x, y + k, kTileW, 1, C['u']); }
    p.Rect(x, y, 1, 20, C['u']);
}
void Barrel(Hand& p, const Inks& C, int x, int y) {
    p.Rect(x + 3, y + 18, 15, 2, Dark(C['L'], 0.35));
    for (int k = 0; k < 19; ++k) { const int o = k < 2 || k > 16 ? 3 : k < 5 || k > 13 ? 2 : 1; p.Rect(x + o, y + k, kTileW - 2 * o, 1, C['u']); p.Rect(x + 14 - o, y + k, 4, 1, C['e']); }
    Boxes(p, "c30c1 v21e2 e33c1 t713115g11eg1 e561896187618 v3617", C, x, y);
}

// ---- the walls
struct Wall {
    Hand& p; const Inks& C; Random& r; const Room& q; Pen& mirror;
    void B(int x, int y, int w, int h, char c) { p.Rect(x, y, w, h, C[c]); }
    void Set(const char* s, int x = 0) { Boxes(p, s, C, x); }

    // hall: striped paper, a clock taller than anybody, pictures of friends, a stand with an umbrella
    void Hall() {
        Posts(p, 0, 6, 0, 3, 22, C['V']); B(0, 0, 160, 2, 'K'); B(0, 2, 160, 1, 'E'); B(0, 21, 160, 1, 'T'); B(0, 22, 160, 10, 'D'); B(0, 31, 160, 1, 'E');
        for (int x = kX0; x < 150; x += kTileW) { p.Box(x + 2, 24, 14, 6, C['E']); p.Rect(x + 3, 29, 12, 1, Mix(C['D'], C['T'], 0.25)); }
        Set("K12dt H02f20sf4241n k4h7a", 28); p.Disc(35, 10, 4.4, C['f']); Set("K77148a119b11", 28);
        Boxes(p, "d03lg c03l113 1g j14je", kPaint, 45); Set("d05je c05j1 j16hc h17f6 g1df4 fb825 ab921 K4c516913 f7a21", 100);
        mirror.Clear(); { games::Face o; o.front = true; o.line = C['x']; Smiley(mirror, 10, 24, o); }
        for (int i = 0; i < 266; ++i) if (const uint32_t v = mirror.data[(i / 19 + 3) * 21 + i % 19 + 1]) p.pen.data[(4 + i / 19) * 160 + 46 + i % 19] = v;
        Set("K872p38c13712e7125u82 ac933bc5b bcc1b Kdn14 g19530c71", 123);
    }
    // library: books up to the ceiling, their uprights stand where the tiles meet; a ladder, a globe
    void Library() {
        B(0, 0, 160, 32, 'K'); B(0, 0, 160, 3, 'D'); B(0, 3, 160, 1, 'T'); B(0, 31, 160, 1, 'E');
        for (int u = kX0; u < 152; u += kTileW) for (int y : {12, 21, 30}) {
            Books(u + 1, y, u + 17, 7, r, [&](int x, int v, int w, int h, uint32_t c) { c = Mix(c, C['W'], 0.22); p.Rect(x, v, w, h, c); p.Rect(x, v, 1, h, White(c, 0.12)); if (h > 6) p.Dot(x + 1, v + 2, C['l']); });
            p.Rect(u, y, kTileW, 1, C['V']);
        }
        Posts(p, 7, kTileW, 4, 2, 27, C['V']);
        for (int x : {118, 125}) p.Line(x + 3, 3, x, 31, C['v']);
        for (int k = 0; k < 6; ++k) p.Rect(119 + (k < 3 ? 1 : 0), 6 + k * 5, 7, 1, C['v']);
        p.Rect(27, 13, 16, 17, C['K']); p.Disc(35, 19, 5, C['g']); Set("O5g438k33 c7q33 d4t92", 27); p.Ring(35, 19, 6, C['c'], -1.2, 1.9);
    }
    // kitchen: tiles, a window, pans on their rail, the stove; the refrigerator stands at the far side
    void Kitchen() {
        Rows(p, 0, 21, 5, C['V']); for (int y = 0; y < 20; y += 5) Posts(p, y % 2 * 5, 10, y, 1, 5, C['V']);
        const auto b = [&](int x, const char* s) { Boxes(p, s, C, x, 0, q.side ? 160 : 0); };
        b(0, "i0kY2Ykc2 D0mYaYmca"); b(61, "i0kY2 D0mYa"); for (int x = 10; x < 130; x += 18) b(x, "E0nf8 T6o41 F1ud1");
        b(10, "D23mf j34kd C3ck5 Dc42d fh633 i0iq1 b3449j445 a342dl42d"); b(40, "T06r13712 d1965 h1961 Tb714 c9b55aa37 Tk713 Fha84 Vha81");
        b(97, "E09pc K0cp12jlc F1jn2 k4nh6 o6qd2 p7p31dp41 T4k218k21hk21 a6c97 b7b71 K9932 afd22hc12 q7d14"); b(134, "i02hu w02h1 V0ch1 D0uh225152f18 O7f56 D8h318j21 r9e11 gd622");
    }
    // greenhouse: iron and glass before the night, palms, a watering can
    void Greenhouse() {
        constexpr uint32_t N = 0x2f3a46; const uint32_t S = C['V']; p.Rect(0, 0, 160, 9, N); p.Veil(0, 9, 160, 1, N); p.Rect(0, 20, 160, 6, S); p.Veil(0, 19, 160, 1, S);
        for (int i = 0; i < 16; ++i) p.Dot(6 + i * 47 % 150, 2 + i * 13 % 14, i % 3 ? C['J'] : C['f']);
        p.Disc(121, 9, 5.4, C['f']); for (int x = 0; x < 160; ++x) p.Rect(x, 24 - Round(3 * std::sin(x * 0.09) + 2 * std::sin(x * 0.21 + 1)), 1, 8, 0x34454b);
        Posts(p, 7, kTileW, 0, 2, 27, C['T']); B(0, 12, 160, 1, 'T'); B(0, 0, 160, 2, 'D'); B(0, 26, 160, 6, 'D'); B(0, 26, 160, 1, 'T'); Posts(p, 3, 12, 29, 9, 1, C['E']);
        static constexpr int16_t kPalm[2][2] = {{22, 12}, {141, 14}}, kFrond[5][2] = {{-10, 2}, {-8, -4}, {0, -6}, {8, -4}, {10, 2}};
        for (const auto& [x, y] : kPalm) { p.Rect(x - 1, y, 2, 14, C['e']); for (const auto& [i, j] : kFrond) { p.Line(x, y, x + i, y + j, C['m']); p.Line(x, y + 1, x + i, y + j + 2, C['n']); } Set("d1na8 v0mc2 u8o37", x - 6); }
        for (int x : {43, 50, 57, 98, 105}) Set(x % 2 ? "m2l151n113o11 q1j33 a2k11 d0q54 v0q51" : "m2l151n113o11 O1j33 a2k11 d0q54 v0q51", x);
        Set("g0n88 x0n81 gcl31", 114); p.Line(122, 28, 127, 22, C['g']); p.Ring(118, 22, 3, C['z'], 3, 6);
    }
    // attic: beams under the roof, a round window with the storm in it, a trunk, a gramophone, a dress on its stand
    void Attic() {
        Rows(p, 3, 32, 5, C['V']); for (int i = 0; i < 26; ++i) p.Rect(i * 37 % 160, 3 + i % 6 * 5, 1, 5, C['V']);
        for (int k = 0; k < 2; ++k) { const int x = k ? 152 : 8, u = k ? 114 : 46; p.Line(x, 31, u, -1, C['K'], 4); p.Line(x, 30, u, -2, C['D']); }
        B(0, 0, 160, 2, 'K'); p.Disc(56, 13, 9.4, C['K']); p.Disc(56, 13, 7.6, C['G']); B(55, 5, 2, 17, 'K'); B(48, 12, 17, 2, 'K');
        Set("e0kob u0ho4 v1gm1 t0lo1 y3g2fjg2f cak44 tbm21", 99); Set("e1nd8 d0mf1 K6k33 c7f16ac23bb25ca27d929e82b hf72b", 19); Set("K3c1j0u71 s0e791c52 b2e19", 127);
        p.Line(26, 15, 30, 13, C['c']);
    }
    // cellar: vaults, bottles, barrels on their side, jam
    void Cellar() {
        Rows(p, 3, 32, 4, C['D']); for (int y = 0; y < 32; y += 4) { Posts(p, y % 8 ? 6 : 0, 12, y, 1, 4, C['D']); if (y % 8) p.Rect(y * 31 % 150, y, 8, 3, C['V']); }
        for (int x : {10, 46, 82, 118}) Set("E19un36q374i2 V0c331833453383d236333n53r833uc33", x);
        B(13, 13, 26, 18, 'e'); for (int i = 0; i < 12; ++i) { const int x = 15 + i % 4 * 6, y = 14 + (i >> 2) * 6; B(x, y, 5, 5, 'K'); if (i % 7) { B(x + 1, y + 1, 3, 3, i % 3 ? 'n' : 'a'); B(x + 2, y + 2, 1, 1, 'c'); } }
        for (int x : {92, 104}) { p.Disc(x, 24, 5.4, C['u']); p.Ring(x, 24, 5.4, C['t']); B(x, 19, 1, 11, 'e'); B(x, 26, 2, 2, 'c'); }
        B(86, 30, 24, 2, 'e'); B(122, 15, 24, 1, 'd'); B(122, 24, 24, 1, 'd');
        for (int i = 0; i < 8; ++i) { const int x = 123 + i % 4 * 6, y = i > 3 ? 19 : 10; B(x, y, 4, 5, "acso"[(i + (i >> 2)) & 3]); B(x, y, 4, 1, 'f'); B(x, y + 2, 1, 1, 'w'); }
        B(50, 11, 24, 21, 'K'); B(52, 14, 20, 18, 'k'); for (int x : {56, 61, 66}) B(x, 12, 1, 20, 'V');
    }
    // observatory: the dome stands open to the sky; the telescope
    void Observatory() {
        B(0, 22, 160, 10, 'V'); p.Veil(0, 21, 160, 1, C['V']);
        for (int i = 0; i < 58; ++i) p.Dot(i * 59 % 160, i * 23 % 30, C[i % 7 ? i % 3 ? 'Z' : 'I' : 'w']);
        for (int i = 0; i < 68; ++i) p.Dot(96 + (i >> 1), 4 + i * 7 % 9 + (i >> 3), C[i % 2 ? 'Y' : 'Z']);
        static constexpr int16_t kRib[4][2] = {{0, 15}, {8, 26}, {160, 145}, {152, 134}};
        for (const auto& [x, u] : kRib) p.Line(x, 32, u, 0, C['D'], 2);
        B(0, 30, 160, 2, 'D'); B(0, 30, 160, 1, 'T');
        static constexpr struct { uint8_t x, y, u, v; char c; uint8_t w; } kTube[] = {{108, 22, 126, 8, 'E', 6}, {108, 21, 126, 7, 'J', 2}, {124, 6, 129, 12, 'c', 2}, {106, 21, 110, 26, 'c', 2}, {116, 20, 109, 30, 'Y', 2}, {116, 20, 116, 29, 'Y', 2}, {116, 20, 123, 30, 'Y', 2}};
        for (const auto& k : kTube) p.Line(k.x, k.y, k.u, k.v, C[k.c], k.w);
    }
};

}  // namespace

void PaintRoom(Pen& page, const Room& q, Pen& mirror) {
    const int T = q.type; const Inks& C = kTone[T]; Random r(static_cast<uint32_t>(q.n * 977 + T * 131 + 5)); Hand p(page);
    p.Rect(0, 0, 160, 86, C['W']);
    Wall w{p, C, r, q, mirror};
    switch (T) {
        case kHall: w.Hall(); break;
        case kLibrary: w.Library(); break;
        case kKitchen: w.Kitchen(); break;
        case kGreenhouse: w.Greenhouse(); break;
        case kAttic: w.Attic(); break;
        case kCellar: w.Cellar(); break;
        default: w.Observatory();
    }
    if (T == kObservatory) Heaven(p, C, q); else for (int i = 0; i < 32; ++i) Ground(p, C, q, i, r);
    // what stands in the way: as wide as its tile, and higher
    for (int i = 0; i < 32; ++i) if (q.map[i] == '#') {
        const int x = Px(i), y = Py(i);
        if (T == kLibrary) Shelf(p, C, x, y - 9, r); else if (T == kKitchen) Boxes(p, "L2gg6 d1d29fd29 c05i9 O05i1 d0ei2 d2871ba71 i5276c321d412c621 w5271 g5672", C, x, y - 10); else Barrel(p, C, x, y - 8);
    }
    // the walls at the sides, seen from above, with their doorways, and the front edge
    for (int x : {0, 152}) {
        p.Rect(x, 0, 8, 86, C['K']); p.Rect(x ? 152 : 7, 0, 1, 80, C['E']); const int y = Py(!x == !q.side ? q.s : q.e);
        p.Rect(x, y - 13, 8, 25, C['X']); p.Rect(x, y - 15, 8, 2, C['T']); p.Rect(x, y + 11, 8, 1, C['L']);
    }
    p.Rect(0, 80, 160, 1, C['T']); p.Rect(0, 81, 160, 5, Dark(C['K'], 0.2)); for (int x = 5; x < 160; x += 23) p.Rect(x, 82, 1, 4, Dark(C['K'], 0.4));
}

}  // namespace games::palace_
