#include "plan.h"

#include "walls.h"

namespace games::palace_ {
namespace {

constexpr uint32_t kNight = 0x17141c;
constexpr int CW = Plan::w, CH = Plan::h;
constexpr int X(int c) { return Plan::x + c * CW; }
constexpr int Y(int f) { return Plan::y - (f + 1) * CH; }

// The outlines of the hills, far and near: the same in every picture
struct Hills {
    int8_t far[160], near[160];
    Hills() { for (int x = 0; x < 160; ++x) { far[x] = Round(5 * std::sin(x * 0.035 + 0.6) + 2 * std::sin(x * 0.09)); near[x] = Round(3 * std::sin(x * 0.05 + 2) + 2 * std::sin(x * 0.12)); } }
};

// sky, stars, moon, hills, and the ground from the row G on; n rooms make the hour. The colours of that hour
Tones Land(Hand& p, int n, int t, int G, int mx, num high) {
    static const Hills hills;
    const num h = n < 14 ? 0.85 + 0.15 * n / 14 : n < 21 ? 1 : std::min(0.12, 0.012 * (n - 21)); const Tones L = Light(h); const num dark = h > 0.8 ? Clamp((h - 0.86) / 0.08) : Clamp(0.5 - h * 5);
    for (int i = 0; i < 10; ++i) { const num k = i / 8.0; const uint32_t c = k < 0.55 ? Mix(L.top, L.mid, k / 0.55) : Mix(L.mid, L.low, std::min(1.0, (k - 0.55) / 0.45)); p.Rect(0, i * 8, 160, 8, c); if (i) p.Veil(0, i * 8 - 1, 160, 1, c); }
    for (int i = 0; i < 26; ++i) { const num k = dark * 1.5 - i % 9 / 14.0 - ((t + i * 53) % 260 < 24 ? 0.5 : 0); if (k > 0) p.Dot((i * 61 + 23) % 159, (i * 17 + 5) % 47, Mix(L.top, kWhite, std::min(0.85, k))); }
    const int my = Round(high); p.Disc(mx, my, 6, Mix(L.mid, kPaint['f'], 0.4 + 0.6 * dark)); p.Disc(mx - 3, my - 1, 5, Mix(L.top, L.mid, Clamp(my / 40.0)));
    const uint32_t haze = Mix(L.far, L.low, 0.3);
    for (int x = 0; x < 160; ++x) { p.Rect(x, G - 9 - hills.far[x], 1, 30, haze); p.Rect(x, G - 3 - hills.near[x], 1, 24, L.far); }
    p.Rect(0, G, 160, 40, L.ground); p.Rect(0, G, 160, 1, Mix(L.edge, L.ground, 0.35)); for (int i = 0; i < 40; ++i) { const int x = i * 43 % 160; p.Dot(x, G - 1, L.ground); p.Dot(x + 1, G + 3 + i * 7 % 13, L.ground3); }
    return L;
}

// A room of 16 x 11 pixels: its wall, its floor and what one knows it by
constexpr const char* kMini[] = {
    "W00g9 A09g2 a39a1 T05g1 D06g3 K1138 i2211 l251261118111a111 jb143 hc221 c62518011", "K00g9 A09g2 V02g105g108g1 m7331 l6451 i6951", "W00g9 B09g2 E05a4 i04a1 K2455 o3632 a3232 ib148 xb441 d8112 g0122", "", "",
    "W00g9 K116891682041a041 A09g2 ua544 ta641 b23114711 m43112511 c45112711 l7222", "V00g9 A09g2 w1211441161113611d611 J9722 c86219521a421b321c221"};

// What light(q, i) says of a room: 0 dark, 1 there is light, 2 the one that is meant
struct Lit {
    const void* self; int (*call)(const void*, const Room&, int);
    template <class F> Lit(const F& f) : self(&f), call([](const void* s, const Room& q, int i) -> int { return (*static_cast<const F*>(s))(q, i); }) {}
    int operator()(const Room& q, int i) const { return call(self, q, i); }
};

void Roof(Hand& p, int c, int x, int y, int T, bool tower, int t, const Tones& L, uint32_t roof, uint32_t edge, uint32_t lo) {
    // a gable, a dome, a house of glass, else a tower with its flag, or battlements; the kitchen has a chimney
    const auto R = [&](int x, int y, int w, int h, uint32_t c) { p.Rect(x, y, w, h, c); };
    if (T == kGreenhouse) return;
    if (T == kAttic) { for (int k = 0; k < 11; ++k) { R(x - 1 + k, y + 11 - k, 20 - 2 * k, 1, roof); p.Dot(x - 1 + k, y + 11 - k, edge); p.Dot(x + 18 - k, y + 11 - k, lo); } return; }
    if (T == kObservatory) {
        for (int k = 0; k < 9; ++k) { const num u = (k + 0.5) / 9; const int w = Round(std::sqrt(1 - u * u) * 9); R(x + 9 - w, y - k, 2 * w, 1, roof); p.Dot(x + 9 - w, y - k, edge); }
        R(x + 10, y - 8, 4, 8, kNight); p.Line(x + 8, y - 1, x + 16, y - 10, kPaint['c'], 2); R(x, y, 18, 1, edge); return;
    }
    if (tower) { for (int k = 0; k < 9; ++k) { R(x + k, y - 1 - k, 18 - 2 * k, 1, roof); p.Dot(x + k, y - 1 - k, edge); } R(x + 8, y - 15, 1, 6, roof); R(x + 9, y - 15, 4, 3, kPaint['a']); R(x + 13, y - (std::sin(t * 0.09 + c) > 0 ? 14 : 15), 3, 2, kPaint['a']); }
    else for (int k = -1; k < 19; k += 5) { R(x + k, y - 5, 3, 3, roof); R(x + k, y - 5, 3, 1, edge); R(x + k, y - 2, 5, 2, roof); R(x + k, y - 2, 5, 1, edge); }
    if (T == kKitchen) {
        R(x + 12, y - 11, 4, 10, roof); R(x + 11, y - 12, 6, 1, edge);
        for (int k = 0; k < 6; ++k) { const num a = Mod(t * 0.007 + k / 6.0, 1); const int w = a > 0.4 ? 2 : 1; R(x + 13 + Round(std::sin(t * 0.03 + k) * 2 * a + a * 6), y - 14 - Round(a * 14), w, w, Mix(Mix(L.near, L.low, 0.35), L.mid, a)); }
    }
}
void Build(Hand& p, const Room* rooms, int n, const Lit& lit, int t, const Tones& L) {
    const uint32_t stone = Mix(L.back, kPaint['H'], 0.35), hi = Mix(stone, L.low, 0.3), lo = Mix(stone, 0, 0.3), roof = Mix(stone, kNight, 0.5), edge = Mix(L.low, roof, 0.45), pane = Mix(lo, 0, 0.3);
    const auto R = [&](int x, int y, int w, int h, uint32_t c) { p.Rect(x, y, w, h, c); };
    int top[kWide + 2], cap[kWide + 2] = {}; bool full[kWide + 2][5] = {}; std::fill(top, top + kWide + 2, -1);      // one more at each side
    for (int i = 0; i < n; ++i) { const int c = rooms[i].cell[0] + 1, f = rooms[i].cell[1]; full[c][f + 1] = true; if (f > top[c]) { top[c] = f; cap[c] = rooms[i].type; } }
    for (int c = 0; c < kWide; ++c) {
        const int f = top[c + 1], T = cap[c + 1], x = X(c); if (f < 0) continue;
        Roof(p, c, x, Y(f), T, (c + rooms[0].cell[0]) % 3 == 0, t, L, roof, edge, lo);
        for (int z = 0; z <= f; ++z) if (z < f || (T != kAttic && T != kGreenhouse)) {
            const int y = Y(z); R(x, y, CW, CH, stone); R(x, y, CW, 1, hi); if (top[c] < z) R(x, y, 1, CH, hi); if (top[c + 2] < z) R(x + CW - 1, y, 1, CH, lo);
            if (!full[c + 1][z + 1]) for (int k : {3, 11}) { R(x + k, y + 4, 4, 6, pane); R(x + k + 1, y + 3, 2, 1, pane); }
        }
    }
    for (int i = 0; i < n; ++i) {
        const Room& q = rooms[i]; if (q.twice) continue;
        const int on = lit(q, i), T = q.type, x = X(q.cell[0]), y = Y(q.cell[1]); const num k = on > 1 ? 0.35 : 0.16; const auto warm = [&](uint32_t c) { return Mix(c, kLamp, k); };
        if (T == kGreenhouse) {
            const uint32_t g = on ? warm(kPaint['m']) : Mix(L.far, stone, 0.5), r = on ? kPaint['i'] : Mix(L.low, stone, 0.55);
            for (int k = 0; k < 13; ++k) { const int w = k ? std::min(8, 6 + (k >> 1)) : 4; R(x + 9 - w, y + k, 2 * w + 1, 1, r); if (k) R(x + 10 - w, y + k, 2 * w - 1, 1, g); }
            R(x + 9, y, 1, 13, r); R(x + 1, y + 5, 17, 1, r); if (on) Boxes(p, "e4814d814 n36532751c633b7517a12 q6921ba11", kPaint, x, y);
            R(x, y + 12, 18, 1, stone);
        } else if (T == kAttic) {
            R(x, y + 11, 18, 2, stone); if (on) Boxes(p, "O5a91 ub832", kPaint, x, y);
            p.Disc(x + 8, y + 7, 3, lo); p.Disc(x + 8, y + 7, 2, on ? warm(kLamp) : pane); R(x + 8, y + 5, 1, 5, lo); R(x + 6, y + 7, 5, 1, lo);
        } else if (!on) { R(x + 1, y + 1, 16, 11, lo); R(x + 2, y + 2, 14, 9, pane); }
        else {
            const Inks& C = kTone[T]; if (q.cell[1] < 0) R(x, y, CW, CH, lo);
            Boxes(p, kMini[T], C, x + 1, y + 1, 0, k);
            if (T == kLibrary) { uint32_t c[5]; for (int u = 0; u < 5; ++u) c[u] = warm(C["acgib"[u]]); for (int k = 0; k < 48; ++k) { const int u = k % 16, j = k / 16, h = k * 5 % 3 ? 2 : 1; if ((u * 7 + j * 3) % 11 && !(j == 1 && u > 5 && u < 11)) R(x + 1 + u, y + 3 - h + j * 3, 1, h, c[(u * 3 + j * 2) % 5]); } }
            for (int u : {0, 17}) p.Veil(x + u, y + 1, 1, 11, Mix(stone, kLamp, 0.4));
            p.Veil(x + 1, y, 16, 1, Mix(stone, kLamp, 0.3));
        }
    }
}

}  // namespace

void DrawPalace(Hand& p, const Visit& v, int t, bool blink) {
    const auto& rooms = v.rooms; const State st = v.state; const int s = v.s, n = static_cast<int>(rooms.size()), F = 83, Q = n > 1 ? 24 : 46;      // at first the sign of the shelf stands in the corner
    const bool gate = st == State::kGate, ask = st == State::kAsk, told = st == State::kTold, right = told && v.right;
    const Tones L = Land(p, n, t, Plan::y, 15, 26 - 13 * Clamp(n / 6.0));
    Build(p, n ? rooms.data() : &v.next, n ? n : 1, [&](const Room& q, int i) { return gate ? 0 : ask ? (n - i < 5 && s < 39 - (n - i) * 6 ? 0 : i == v.at ? 2 : 1) : told && q.kind == v.asked ? 2 : 1; }, t, L);
    if (gate) {      // its door
        const int x = X(v.next.cell[0]) + 6, y = Plan::y - 9; const bool open = s > 32; p.Rect(x - 1, y - 1, 8, 10, kNight); p.Rect(x, y, 6, 9, open ? kLamp : kPaint['a']); if (!open) Boxes(p, "k2019 l4512", kPaint, x, y);
        if (s > 7) { p.Rect(x + 2, y - 4, 2, 2, kLamp); p.Dot(x + 2 + (t >> 3 & 1), y - 5, kFlame); }
    }
    if (ask && s > 40 && v.at >= 0) {      // the one that is chosen
        const Room& q = rooms[v.at]; const int o = t % 32 < 16 ? 1 : 2, x = X(q.cell[0]) - o, y = Y(q.cell[1]) - o, w = CW + 2 * o, h = CH + 2 * o;
        for (int a : {0, 1}) for (int b : {0, 1}) { p.Rect(x + a * (w - 5), y + b * (h - 1), 5, 1, kFlame); p.Rect(x + a * (w - 1), y + b * (h - 4), 1, 4, kFlame); }
    }
    // three candles in the grass: the tries that are left
    bool lit[3]; int m = 0; for (int i = 0; i < 3; ++i) m += lit[i] = gate ? s > 7 + i * 6 : i < v.lights && !(v.won && right && i == v.lights - 1 && s < 34);
    if (m) for (int k : {4, 2}) p.Disc(Q + 14 + m * 3, 80, k + m * 2, Mix(L.ground, kLamp, k > 2 ? 0.08 : 0.16));
    for (int i = 0; i < 3; ++i) { const int x = Q + 14 + i * 5; p.Rect(x, 79, 2, 4, lit[i] ? kPaint['f'] : Mix(L.ground, kPaint['f'], 0.35)); if (lit[i]) { p.Rect(x, 76, 2, 2, kLamp); p.Dot(x + ((t + i * 9) >> 3 & 1), 75, kFlame); p.Dot(x, 78, kPaint['o']); } }
    p.Rect(Q - 6, F, 13, 1, Mix(L.ground, 0, 0.4));
    Face o; o.eyes = blink ? Eyes::kShut : Eyes::kOpen; o.look[0] = ask && s % 128 > 63 ? 0 : 1; o.look[1] = told ? 0 : -1; o.mouth = right ? Mouth::kOpen : told && s < 40 ? Mouth::kO : gate ? Mouth::kSmile : Mouth::kFlat;
    p.Face(Q, F - (right && s < 70 ? Round(std::abs(std::sin(s / 11.0)) * 5) : 0), o);
    // what it thinks of: the thing one is asked for; it flies to its room, or lies there
    if (Thought(p, 10, 32, 28, 19, 28, 55, ask ? (s - 24) / 9.0 : told && s < 8 ? 1 : 0)) ThingOf(p, v.asked, 24, t % 64 < 32 ? 41 : 40);
    if (told && (right || s > 22)) {
        const Room* q = &rooms[0]; if (right) q = &rooms[v.at]; else for (const Room& z : rooms) if (z.kind == v.asked) { q = &z; break; }
        const num a = right ? Ease((s - 2) / 24.0) : 1; const int x = X(q->cell[0]) + 9, y = Y(q->cell[1]) + 6;
        ThingOf(p, v.asked, Round(24 + (x - 24) * a), Round(41 + (y - 41) * a - (right ? std::sin(kPi * a) * 16 : s < 28 ? 2 : 0)));
        if (right && s > 24 && s < 46) for (int i = s & 1; i < 8; i += 2) { const num g = i * kPi / 4, r = 11 + (s - 24) * 0.6; p.Dot(Round(x + std::cos(g) * r), Round(y + std::sin(g) * r * 0.8), kWhite); }
    }
}

// The windows lit one after the other within a second, and all of it once more in the water. The shelf writes over it: the score into the
// sky, two words along the lower edge (from y 73 on), so the feet stay above them
void DrawFar(Hand& p, const Visit& v, int t, bool blink) {
    const int G = 78, n = static_cast<int>(v.rooms.size()); const Tones L = Land(p, n, t, G, 132, 30); const uint32_t K = Mix(L.back, kNight, 0.55); uint32_t* o = p.pen.data;
    const auto at = [&](auto f) { for (const Room& q : v.rooms) if (!q.twice) f(q, 57 + q.cell[0] * 8, G - 5 - q.cell[1] * 5); };
    at([&](const Room& q, int x, int y) { p.Rect(x, y, 8, q.cell[1] < 0 ? 1 : G - y, K); for (int k = 0; k < 4; ++k) p.Rect(x + k, y - 1 - k, 8 - 2 * k, 1, K); });
    static constexpr uint32_t kWindow[] = {kLamp, kPaint['h'], kPaint['f'], kPaint['i'], kLamp, kPaint['o'], kPaint['J']};
    at([&](const Room& q, int x, int y) { if (q.known && v.s > 26 + q.n * 44.0 / n) for (int k = 1; k < 6; k += q.type == kGreenhouse ? 2 : 4) p.Rect(x + k, y + 1, 2, 3, kWindow[q.type]); });
    // the lake: what is above it, pressed flat and a little moved. Its colour has red and blue exchanged, as on the page
    const uint32_t w = Mix(L.mid, kNight, 0.5), W = kInk | (w & 255) << 16 | (w & 0xff00) | w >> 16;
    for (int y = 0; y < 86 - G; ++y) {
        const int d = Round(std::sin(y * 1.9 + t * 0.04) * y * 0.16); const uint32_t* from = o + (G - 1 - y * 2) * 160;
        for (int x = 0; x < 160; ++x) { const uint32_t a = from[std::clamp(x + d, 0, 159)]; o[(G + y) * 160 + x] = ((((a ^ W) & 0xfefefe) >> 1) + (a & W)) | kInk; }
    }
    // the shore, and who sits there
    p.Disc(16, 99, 34, L.ground);
    Face f; f.pose = Pose::kSit; f.leg = Round(std::sin(t * 0.06)); f.eyes = blink ? Eyes::kShut : Eyes::kOpen; f.look[0] = 1; f.look[1] = -1; p.Face(13, 69, f);
    if (n > 2) p.Draw(kSit, 26, 56, Inks{{'k', kNight}, {'m', kPaint['j']}, {'y', kNight}}, true);
}

// Six seconds that go round: the smiley before the palace at nightfall; the windows go on one after the other, some time to look, then all is
// dark at once and it thinks; the next time they come in another order
void DrawLabel(Pen& label, num time) {
    static constexpr Room kRooms[5] = {{.cell = {0, 0}, .type = kHall}, {.cell = {1, 0}, .type = kKitchen}, {.cell = {2, 0}, .type = kLibrary}, {.cell = {1, 1}, .type = kObservatory}, {.cell = {0, 1}, .type = kAttic}};
    const int s = Floor(time * 60), k = s % 360, n = s / 360; const bool on = k < 230, glad = on && k > 58; Hand p(label); p.x = -31; p.y = -25;
    const Tones L = Land(p, 9, s, Plan::y, 95, 35);
    Build(p, kRooms, 5, [&](const Room&, int i) { return on && k > 12 + (i * (1 + n % 4) + n) % 5 * 9 ? 1 : 0; }, s, L);
    Face o; o.mouth = glad ? Mouth::kOpen : on ? Mouth::kSmile : Mouth::kFlat; o.eyes = s % 210 > 202 ? Eyes::kShut : Eyes::kOpen; if (!glad) { o.look[0] = 1; o.look[1] = -1; }
    p.Face(41, 71 - (glad && k > 62 && k < 82 ? Round(std::sin((k - 62) / 20.0 * kPi) * 4) : 0), o);
}

}  // namespace games::palace_
