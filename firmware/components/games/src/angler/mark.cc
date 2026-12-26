#include "mark.h"

#include "app.h"

namespace games::tide {
namespace {
// Shapes for the fine layer. Everything is given in a space of its own; the frame says where that lies on the display.
struct Shaper {
    static constexpr int kMost = 72;
    Pen& p; fl ox = 0, oy = 0, xx = 1, xy = 0, yx = 0, yy = 1; Fine::Light light = {}; bool tag = true; fl rim = 0, deep = 0;
    struct V { fl x, y; };
    // Lay turns the corners where they lie, so that no second list stands on the stack (a task has 8 KB, and the pages call each other); Poly leaves them as they are.
    void Lay(V* v, int n, uint32_t c) { if (!p.fine) return; for (int i = 0; i < n; ++i) { const V a = v[i]; v[i] = {ox + a.x * xx + a.y * xy, oy + a.x * yx + a.y * yy}; } static_assert(sizeof(V) == 2 * sizeof(float)); p.fine->Add(p, &v->x, n, c, light, tag, rim, deep); }
    void Poly(const V* v, int n, uint32_t c) { V o[40]; n = std::min(n, 40); std::copy(v, v + n, o); Lay(o, n, c); }
    // The same with every corner rounded: the shape, and all that is not farther than r from it. Its corners go round clockwise (y down).
    void Round(const V* v, int n, fl r, uint32_t c) {
        V o[kMost]; int m = 0; const fl px = r * std::sqrt(std::fabs(xx * yy - xy * yx)), step = px > 40 ? 0.13f : px > 12 ? 0.22f : px > 4 ? 0.39f : 0.8f;
        for (int i = 0; i < n; ++i) { const V &a = v[(i + n - 1) % n], &b = v[i], &d = v[(i + 1) % n]; const fl from = std::atan2(-(b.x - a.x), b.y - a.y); fl to = std::atan2(-(d.x - b.x), d.y - b.y); while (to < from - 0.001f) to += 2 * kPiF; const int k = std::max(1, static_cast<int>(std::ceil((to - from) / step))); for (int j = 0; j <= k && m < kMost; ++j) { const fl q = from + (to - from) * j / k; o[m++] = {b.x + std::cos(q) * r, b.y + std::sin(q) * r}; } }
        Lay(o, m, c);
    }
    void Box(fl x0, fl y0, fl x1, fl y1, fl r, uint32_t c) { const V v[] = {{x0 + r, y0 + r}, {x1 - r, y0 + r}, {x1 - r, y1 - r}, {x0 + r, y1 - r}}; Round(v, 4, r, c); }
    void Bar(V a, V b, fl w, uint32_t c, bool round) {      // a stroke
        const fl dx = b.x - a.x, dy = b.y - a.y, n = std::sqrt(dx * dx + dy * dy) + 1e-4f, ux = dx / n * w / 2, uy = dy / n * w / 2; if (!round) { const V v[] = {{a.x + uy, a.y - ux}, {b.x + uy, b.y - ux}, {b.x - uy, b.y + ux}, {a.x - uy, a.y + ux}}; Poly(v, 4, c); return; }
        V v[20]; const fl q = std::atan2(dy, dx); for (int i = 0; i < 10; ++i) { const fl k = q - kPiF / 2 + i * kPiF / 9; v[i] = {b.x + std::cos(k) * w / 2, b.y + std::sin(k) * w / 2}; v[10 + i] = {a.x - std::cos(k) * w / 2, a.y - std::sin(k) * w / 2}; } Lay(v, 20, c);
    }
    // An oval, cut off above a line that slopes: a lid. slope: how much lower it stands at the right end.
    void Oval(fl x, fl y, fl a, fl b, uint32_t c, fl lid = -9, fl slope = 0) {
        V o[40]; auto at = [&](int i) { const fl q = i * kPiF / 16; return V{x + std::cos(q) * a, y + std::sin(q) * b}; }; int m = 0; auto over = [&](const V& u) { return u.y - (y + lid * b + slope * (u.x - x)); };
        V u = at(0); for (int i = 0; i < 32; ++i, u = at(i)) { const V w = at((i + 1) % 32); const fl d0 = over(u), d1 = over(w); if (d0 >= 0) o[m++] = u; if ((d0 < 0) != (d1 < 0)) { const fl q = d0 / (d0 - d1); o[m++] = {u.x + (w.x - u.x) * q, u.y + (w.y - u.y) * q}; } } if (m > 2) Lay(o, m, c);
    }
};
using V = Shaper::V;
uint32_t Dark(uint32_t c, fl k) { const int q = static_cast<int>(Sat(k) * 256); return ((c & 0xff00ff) * q >> 8 & 0xff00ff) | ((c & 0xff00) * q >> 8 & 0xff00); }      // darker, never another hue

void Cat(Shaper& s, const Near& f) {      // the harbour cat, in units of a nineteenth of its width: ears, whiskers, two lamps
    const uint32_t fur = Dark(0x242327, f.body), rim = Dark(0x5a5562, f.body), eye = Dark(0xe8c25a, std::max(f.body, 0.9f));
    for (int q : {-1, 1}) { const V a[] = {{q * 6.8f, -4.2f}, {q * 3.0f, -5.5f}, {q * 6.7f, -10.6f}}, b[] = {{a[1].x, a[1].y}, {a[0].x, a[0].y}, {a[2].x, a[2].y}}, i[] = {{q * 7.0f, -5.6f}, {q * 4.7f, -6.0f}, {q * 6.5f, -8.7f}}, j[] = {{i[1].x, i[1].y}, {i[0].x, i[0].y}, {i[2].x, i[2].y}}; s.Round(q < 0 ? a : b, 3, 0.75f, rim); s.Round(q < 0 ? a : b, 3, 0.42f, fur); s.Round(q < 0 ? i : j, 3, 0.2f, Dark(0x5d4148, f.body)); }
    V o[40]; for (int k = 0; k < 2; ++k) { const fl a = k ? 8.7f : 9.05f, b = k ? 6.75f : 7.1f; for (int i = 0; i < 40; ++i) { const fl q = i * kPiF / 20, c = std::cos(q), n = std::sin(q); o[i] = {(c < 0 ? -1 : 1) * std::pow(std::fabs(c), 0.62f) * a, (n < 0 ? -1 : 1) * std::pow(std::fabs(n), 0.7f) * b}; } s.Poly(o, 40, k ? fur : rim); s.tag = !k; }
    s.tag = false; for (int q : {-1, 1}) { const fl x = q * 4.1f, h = 2.6f * std::max(0.05f, f.eyes); s.Oval(x, -1.2f, 2.7f, h, eye, f.frown > 0 ? -1 + f.frown * 1.1f : -9, f.frown > 0 ? -q * 0.34f * f.frown : 0); if (f.eyes > 0.2f) s.Oval(x + f.look * 1.1f, -1.2f, 0.52f + 0.3f * Sat(f.eyes - 0.8f), h * 0.92f, 0x08070a, f.frown > 0 ? -1 + f.frown * 1.15f : -9, f.frown > 0 ? -q * 0.34f * f.frown : 0); s.Oval(x - 0.9f + f.look * 0.5f, -1.2f - h * 0.35f, 0.32f, 0.32f * std::min(1.0f, f.eyes), Dark(0xfff6dc, f.body)); }
    const V n[] = {{-0.7f, 2.1f}, {0.7f, 2.1f}, {0, 2.9f}}; s.Round(n, 3, 0.25f, Dark(0xc48490, f.body)); for (int q : {-1, 1}) { s.Bar({0, 3}, {q * 1.3f, 4.1f}, 0.24f, rim, true); }
    s.tag = true; for (int q : {-1, 1}) for (int i = 0; i < 2; ++i) s.Bar({q * 4.0f, 2.9f + i * 0.9f}, {q * 11.0f, 1.9f + i * 2.4f}, 0.2f, Dark(0x8d8792, f.body), false);
}
// The parts of the face, each a function of its own: none of them needs much of the stack while another is at work.
[[gnu::noinline]] void Network(Shaper& s, const Near& f, uint32_t own) {
    // the network. The light can run through it: from the lowest node on the left, along the lines, to the white one.
    struct Node { fl x, y, at; }; constexpr Node nodes[] = {{222, 641, 0}, {222, 248, 0.16f}, {510, 248, 0.32f}, {510, 461, 0.46f}, {811, 461, 0.62f}, {984, 248, 0.8f}, {811, 880, 0.86f}}; const fl run = f.net < 0 ? 9 : f.net * 1.12f;
    auto lit = [&](fl at) { return Sat((run - at) / 0.05f); }; auto flare = [&](fl at) { const fl d = run - at; return d > 0 && d < 0.14f ? 1 - d / 0.14f : 0.0f; };
    auto wire = [&](V a, V b, fl from, fl to) { const fl q = Sat((run - from) / (to - from)); if (q > 0) s.Bar(a, {a.x + (b.x - a.x) * q, a.y + (b.y - a.y) * q}, 23, Dark(0xffffff, f.net < 0 ? f.line : 1), false); };
    wire({222, 580}, {222, 309}, 0.03f, 0.16f); wire({283, 248}, {449, 248}, 0.19f, 0.32f); wire({510, 309}, {510, 400}, 0.35f, 0.46f); wire({571, 461}, {750, 461}, 0.49f, 0.62f); wire({872, 461}, {967, 461}, 0.65f, 0.71f); wire({966, 461}, {978.7f, 455.7f}, 0.70f, 0.72f); wire({978.7f, 455.7f}, {984, 443}, 0.71f, 0.73f); wire({984, 444}, {984, 309}, 0.72f, 0.80f); wire({811, 522}, {811, 819}, 0.65f, 0.86f);
    for (int i = 0; i < 7; ++i) { const Node& n = nodes[i]; const fl on = lit(n.at); if (on <= 0) continue; const fl r = 43 + 16 * flare(n.at); s.Box(n.x - r, n.y - r, n.x + r, n.y + r, 14 + (r - 43), Dark(i == 6 ? 0xffffff : own, f.net < 0 ? f.line : on)); if (flare(n.at) > 0.4f && i < 6) s.Box(n.x - 20, n.y - 20, n.x + 20, n.y + 20, 8, 0xffffff); }
}
[[gnu::noinline]] void Eyes(Shaper& s, const Near& f, uint32_t white) {
    // eyes: squares with soft corners. Wide: larger; narrow: from above and below; a frown cuts them off, lower towards the middle.
    s.light = {}; const fl big = std::max(1.0f, f.eyes), ew = 41 * (f.frown > 0 ? 1.18f : big), eh = 41 * (f.frown > 0 ? 1.7f * f.eyes : f.eyes);
    if (f.who == kFen) for (fl q : {-1.0f, 1.0f}) { const fl gx = 539 + q * 112 + f.look * 14; s.Box(gx - 92, 661 - 84, gx + 92, 661 + 84, 22, Dark(0xe2c893, f.body)); s.Box(gx - 66, 661 - 58, gx + 66, 661 + 58, 12, 0); }
    if (f.eyes > 0.02f) for (int q : {-1, 1}) { const fl ex = 539 + q * (100.5f + (f.who == kFen ? 11 : 0)) + f.look * 26, ey = 661; if (f.frown <= 0) { s.Box(ex - ew, ey - eh, ex + ew, ey + eh, std::min(14.0f, eh * 0.9f), white); continue; } const fl a = ey - eh + f.frown * eh * 0.15f, b = ey - eh + f.frown * eh * 1.75f; const V v[] = {{ex - ew + 6, (q < 0 ? a : b) + 6}, {ex + ew - 6, (q < 0 ? b : a) + 6}, {ex + ew - 6, ey + eh - 6}, {ex - ew + 6, ey + eh - 6}}; s.Round(v, 4, 6, white); }
}
[[gnu::noinline]] void Mouth(Shaper& s, const Near& f, fl k) {
    // the mouth: the arc of the mark (radius 272, 42 thick), bent less or the other way for other moods
    if (f.body < 0.3f) return; const uint32_t lip = Dark(0xffffff, (f.body - 0.3f) / 0.5f); const fl mx = 539 + f.look * 20, my = 789 - f.lift * 6; if (f.open > 0) { s.Oval(mx, my + 8, 34 + 26 * f.open, 28 + 48 * f.open, lip); s.Oval(mx, my + 8, 8 + 20 * f.open, 4 + 38 * f.open, 0); return; }
    if (std::fabs(f.smile) < 0.04f) { s.Bar({mx - 113, my}, {mx + 113, my}, 42, lip, true); return; }
    constexpr int kSteps = 14; V up[kSteps + 1], down[kSteps + 1]; for (int i = 0; i <= kSteps; ++i) { const fl d = 181.65f * (2.0f * i / kSteps - 1), root = std::sqrt(272.0f * 272 - d * d), slope = -d / root * f.smile, n = 21 / std::sqrt(1 + slope * slope), y = my + (root - 202.4f - 34.8f) * f.smile; up[i] = {mx + d + slope * n, y - n}; down[i] = {mx + d - slope * n, y + n}; }
    for (int i = 0; i < kSteps; ++i) { const fl more = i + 1 < kSteps ? 0.7f / k : 0, dx = up[i + 1].x - up[i].x, dy = up[i + 1].y - up[i].y, n = more / std::sqrt(dx * dx + dy * dy); const V q[] = {up[i], {up[i + 1].x + dx * n, up[i + 1].y + dy * n}, {down[i + 1].x + dx * n, down[i + 1].y + dy * n}, down[i]}; s.Poly(q, 4, lip); }      // a little into the next one, so that no seam shows
    for (int i : {0, kSteps}) s.Oval((up[i].x + down[i].x) / 2, (up[i].y + down[i].y) / 2, 21, 21, lip);
}
}  // namespace

void DrawNear(Pen& p, fl X, fl Y, fl size, const Near& f) {
    // The measures of the mark: its outline is 1114 wide and its middle lies at 596.5 | 544. From here on in pixels of the display.
    const fl U = p.fine ? p.fine->unit : 2; const bool cat = f.who == kInkCat; const fl k = U * size / (cat ? 19.0f : 1114.0f), wide = k * (1 + 0.5f * f.squash), high = k * (1 - 0.5f * f.squash), ca = std::cos(f.tilt), sa = std::sin(f.tilt); constexpr fl MX = 596.5f, MY = 544;
    Shaper s{p}; s.xx = wide * ca; s.xy = -high * sa; s.yx = wide * sa; s.yy = high * ca; X *= U; Y *= U; s.ox = X; s.oy = Y; const fl half = size * 0.48f * U; s.light = {Y - half, Y + half, 1 - 0.55f * f.below, f.side > 0 ? X - half : X + half, f.side > 0 ? X + half : X - half, 1 - 0.75f * std::fabs(f.side)}; if (f.side < 0) s.light.x1 = X - half;
    if (cat) { Cat(s, f); return; }
    s.ox -= MX * s.xx + MY * s.xy; s.oy -= MX * s.yx + MY * s.yy;
    const uint32_t own = f.who < kWhos ? kPeople[f.who].line : f.who >= 16 && f.who < 200 ? 0x6f8a86 : kSignal, line = Dark(own, f.line), white = Dark(0xffffff, std::max(f.body, 0.94f));
    // the sheet: a black edge outside, the line, the black inside; the tail belongs to all three
    const V body[] = {{177, 176}, {1016, 176}, {1016, 912}, {177, 912}}, tail[] = {{656, 1000}, {874, 1000}, {874, 1031}, {775, 1150}, {656, 1031}}, in[] = {{651.2f, 1000}, {875.8f, 1000}, {773.8f, 1122.6f}};
    s.Round(tail, 5, 58.5f, 0); if (f.tilt == 0) s.rim = 1.25f * 40 * wide, s.deep = 190 * high; s.Round(body, 4, 177.5f, 0); s.rim = 0; s.tag = false; s.Round(tail, 5, 18.5f, line); if (f.tilt == 0) s.rim = 1.25f * 37 * wide, s.deep = 190 * high; s.Round(body, 4, 137.5f, line); s.rim = 0; s.Round(body, 4, 100.5f, 0); s.Poly(in, 3, 0);
    // what makes a neighbour, in nineteenths of the width, from the middle: hats, an aerial, a lamp
    auto bit = [&](fl a, fl b, fl w, fl h, uint32_t c) { constexpr fl u = 1114 / 19.0f; s.tag = true; s.Box(MX + a * u, MY + b * u, MX + (a + w) * u, MY + (b + h) * u, 9, Dark(c, f.body)); s.tag = false; };
    if (f.who == kBo) bit(-7, -13.2f, 14, 4.4f, 0x5f757a), bit(-5.4f, -14.2f, 10.8f, 2, 0x5f757a), bit(-7, -10.4f, 14, 0.9f, 0x3a464c), bit(-9.6f, -9.7f, 21, 1.7f, 0x4a5a60);
    if (f.who == kSeven) bit(-0.3f, -13, 0.6f, 4.4f, 0x97a0ae), bit(-1.1f, -14.8f, 2.2f, 2.2f, 0x9be0d0);
    if (f.who == kPip) for (int i = -1; i < 2; ++i) { s.tag = true; s.Bar({MX + i * 80, 40}, {MX + i * 130, -80.0f - (i == 0) * 40}, 34, Dark(0xc48464, f.body), true); s.tag = false; }
    if (f.who == kKeeper) bit(-3, -15.2f, 6, 6.2f, kWarm), bit(-1.2f, -14, 2.4f, 4, 0xfffbe8), bit(-4.4f, -16.2f, 8.8f, 1.2f, 0x6b4c3a), bit(-5.4f, -9.6f, 10.8f, 1.2f, 0x6b4c3a);
    Network(s, f, own);
    Eyes(s, f, white);
    Mouth(s, f, k);
}

void DrawEyes(Pen& p, fl x, fl y, fl s, fl open, uint32_t c) {
    Shaper h{p}; h.ox = 2 * x; h.oy = 2 * y; const fl r = 0.84f * s; for (int d : {-1, 1}) { h.tag = true; h.Oval(d * 2 * s, 0, r * 1.25f, std::max(0.9f, r * open), Dark(c, 0.92f)); h.tag = false; if (r * open > 1.5f) h.Oval(d * 2 * s, 0, r * 0.24f + 0.5f, r * open * 0.93f, 0x050508); }
}

void FineStroke(Pen& p, fl x0, fl y0, fl x1, fl y1, fl w, uint32_t c) { Shaper h{p}; h.Bar({2 * x0, 2 * y0}, {2 * x1, 2 * y1}, 2 * w, c, false); }
void FineDot(Pen& p, fl x, fl y, fl r, uint32_t c) { Shaper h{p}; h.Oval(2 * x, 2 * y, 2 * r, 2 * r, c); }

void DrawArm(Pen& p, fl x0, fl y0, fl x1, fl y1, fl w, fl k, fl line) {      // out of the dark: a sleeve, a fist, and one finger that means it
    Shaper s{p}; x0 *= 2; y0 *= 2; x1 *= 2; y1 *= 2; w *= 2; const fl e = 2 * line, dx = x1 - x0, dy = y1 - y0, n = std::sqrt(dx * dx + dy * dy) + 0.01f, ux = -dx / n, uy = -dy / n, side = ux > 0 ? 1 : -1; const uint32_t red = Dark(kSignal, k), white = Dark(0xffffff, k);
    s.ox = x1; s.oy = y1; s.xx = ux; s.yx = uy; s.xy = -uy * side; s.yy = ux * side;                      // along the arm, measured back from the tip; across it, towards the palm
    if (s.xy * ux + s.yy * uy > 1) return; const fl f = w * 0.27f, palm = w * 1.75f; auto bar = [&](fl a, fl b, fl off, fl r, uint32_t c) { s.Bar({a, off}, {b, off}, 2 * r, c, true); };
    auto box = [&](fl a0, fl b0, fl a1, fl b1, fl r, fl g, uint32_t c) { s.Box(a0 - g, b0 - g, a1 + g, b1 + g, r + g, c); };
    for (int pass = 0; pass < 2; ++pass) {      // all outlines first, then all insides: so that they become one
        const fl g = pass ? 0 : e; const uint32_t c = pass ? 0u : red; s.tag = !pass; bar(palm + w * 1.3f, n + w, w * 0.14f, w * 0.54f + g, c); box(palm - w * 0.12f, -w * 0.36f, palm + w * 1.02f, w * 0.72f, w * 0.26f, g, c); bar(f, palm + w * 0.4f, 0, f + g, c);
    }
    for (int i = 2; i >= 0; --i) { s.tag = true; const fl a = palm + w * (-0.12f + i * 0.33f); box(a, w * 0.42f, a + w * 0.34f, w * 0.9f, w * 0.15f, e, red); s.tag = false; box(a, w * 0.42f, a + w * 0.34f, w * 0.9f, w * 0.15f, 0, 0); }      // three fingers, folded
    s.Bar({palm - w * 0.3f, w * 0.44f}, {palm + w * 0.62f, w * 0.2f}, w * 0.34f + 2 * e, red, true); s.Bar({palm - w * 0.3f, w * 0.44f}, {palm + w * 0.72f, w * 0.18f}, w * 0.34f, 0, true);      // the thumb lies over them
    s.tag = true; box(palm + w * 1.04f, -w * 0.52f, palm + w * 1.44f, w * 0.84f, w * 0.12f, e, red); s.tag = false; box(palm + w * 1.04f, -w * 0.52f, palm + w * 1.44f, w * 0.84f, w * 0.12f, 0, 0);      // the cuff
    // and the lines of the network run on into the sleeve
    const fl q = palm + w * 2.35f, h = w * 0.17f; s.Bar({palm + w * 1.62f, w * 0.12f}, {q - h * 1.4f, w * 0.12f}, e * 0.62f, white, false); s.Bar({q + h * 1.4f, w * 0.12f}, {n + w, w * 0.12f}, e * 0.62f, white, false); s.Box(q - h, w * 0.12f - h, q + h, w * 0.12f + h, h * 0.33f, red); s.Box(palm + w * 1.24f - h, w * 0.16f - h, palm + w * 1.24f + h, w * 0.16f + h, h * 0.33f, red);
}
}  // namespace games::tide
