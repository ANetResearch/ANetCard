// The five places of the day. o: where a place begins on the picture, end: where the next one does.
#include "small/view.h"

namespace games::small_ {

// a wall with holes in it
void View::Wall(uint32_t c, int x0, int x1, std::span<const Hole> holes, int o) {
    x0 = std::max(0, x0); x1 = std::min(VW, x1);
    for (int x = x0; x < x1; ++x) {
        int y = 0; const int u = x - o;
        for (auto& h : holes) if (u >= h.u && u < h.u + h.w) { p_.Rect(x, y, 1, h.y - y, c); y = h.y + h.h; }
        p_.Rect(x, y, 1, GY - y, c);
    }
}
void View::Pane(int x, int y, int w, int h, int nx, int ny) {        // the frame of a window
    const uint32_t c = l_.back3;
    p_.Box(x - 1, y - 1, w + 2, h + 2, c);
    for (int i = 1; i < nx; ++i) p_.Rect(x + Round(static_cast<num>(i * w) / nx), y, 1, h, c);
    for (int i = 1; i < ny; ++i) p_.Rect(x, y + Round(static_cast<num>(i * h) / ny), w, 1, c);
}
void View::Clock(int x, int y, num rim, num face, num shorter, num longer, uint32_t c) {
    const num h = 5 + w_.Progress() * 17, a = h / 12 * 2 * kPi - kPi / 2, m = Mod(h, 1) * 2 * kPi - kPi / 2;
    p_.Disc(x, y, rim, c); p_.Disc(x, y, face, l_.shine);
    p_.Line(x, y, x + std::cos(a) * shorter, y + std::sin(a) * shorter, c); p_.Line(x, y, x + std::cos(m) * longer, y + std::sin(m) * longer, c);
}

void View::Kitchen(int o, int end) {
    static constexpr Hole holes[] = {{14, 9, 52, 40}, {196, 9, 52, 40}};
    static constexpr int curtain[] = {7, 6, 5, 4, 3, 3, 2, 2, 2};      // 7 - 5 sin(0..1.6)
    Pen& p = p_; const Tones& L = l_; const uint32_t c = L.back, d = L.back3, b = L.back2;
    Wall(c, -1, end, holes, o);
    for (auto& [u, y, w, h] : holes) {
        Pane(o + u, y, w, h);
        p.Rect(o + u - 4, y + h + 1, w + 8, 2, b); p.Rect(o + u - 4, y + h + 3, w + 8, 1, d);
        // curtains, tied at the sides
        for (int k = 0; k < 9; ++k) { const int q = curtain[k]; p.Rect(o + u, y + k * 3, q, 3, b); p.Rect(o + u + w - q, y + k * 3, q, 3, b); }
        p.Rect(o + u - 3, y - 3, w + 6, 2, d);
    }
    // a pot of herbs in the window
    p.Rect(o + 26, 42, 9, 7, d); p.Rect(o + 25, 41, 11, 2, d); for (int i = 0; i < 6; ++i) p.Line(o + 30, 41, o + 24 + i * 2.6, 34 + std::abs(i - 2.5), L.near2);
    // the shelf: jars, bowls; and what hangs under it
    const int s = o + 84;
    p.Rect(s, 27, 92, 2, b); p.Rect(s, 29, 92, 1, d); p.Rect(s + 8, 30, 2, 4, d); p.Rect(s + 82, 30, 2, 4, d);
    static constexpr int jars[7][3] = {{4, 9, 11}, {16, 7, 14}, {26, 10, 9}, {42, 8, 12}, {53, 13, 6}, {69, 7, 13}, {79, 9, 10}};
    for (int i = 0; i < 7; ++i) { const auto& [u, w, h] = jars[i]; p.Rect(s + u, 27 - h, w, h, i % 2 ? d : L.near2); p.Rect(s + u + 1, 27 - h - 2, w - 2, 2, b); if (i % 2) p.Rect(s + u + 1, 27 - h + 2, 1, h - 4, b); }
    p.Rect(s + 14, 36, 62, 1, d);
    static constexpr int hooks[5][2] = {{20, 9}, {32, 6}, {46, 7}, {59, 8}, {70, 9}};
    for (auto& [u, n] : hooks) { p.Rect(s + u, 36, 1, 4, d); p.Rect(s + u, 40, 1, n, d); }
    p.Disc(s + 20, 51, 3, d);
    p.Disc(s + 32, 51, 5, d); p.Disc(s + 32, 51, 3, L.near2);
    Ring(s + 46, 51, 4, d); p.Rect(s + 46, 47, 1, 8, d);
    p.Rect(s + 57, 47, 5, 7, d);
    p.Disc(s + 70, 51, 2, d);
    // the lamp over the table
    const int l = o + 182;
    p.Rect(l, 0, 1, 14, d); for (int k = 0; k < 6; ++k) p.Rect(l - 1 - k, 14 + k, 3 + 2 * k, 1, k ? L.near2 : d);
    p.Rect(l - 5, 20, 11, 1, L.lamp); p.Rect(l - 1, 21, 3, 2, L.lamp);
    if (L.warm > 0.2) for (int k = 0; k < 14; ++k) p.Rect(l - 5 - k, 21 + k, 11 + 2 * k, 1, Mix(c, L.lamp, 0.16 * L.warm * (1 - k / 15.0)));
    // tiles above the counter
    for (int x = std::max(0, o - 99); x < std::min(VW, end); ++x) {
        const int u = x - o; bool open = false;
        for (auto& h : holes) if (u >= h.u - 4 && u < h.u + h.w + 4) open = true;
        if (open) continue;
        if ((u + 900) % 9 == 0) p.Rect(x, 58, 1, 12, d);
        p.Dot(x, 57, d); p.Dot(x, 63, d);
    }
    // the refrigerator with its notes, a clock
    const int f = o + 268;
    p.Rect(f, 24, 32, GY - 24, d); p.Rect(f + 1, 25, 30, 14, L.near2); p.Rect(f + 1, 41, 30, GY - 43, L.near2); p.Rect(f + 27, 29, 2, 7, b); p.Rect(f + 27, 44, 2, 11, b); p.Rect(f + 3, 68, 26, 2, d);
    p.Rect(f + 5, 43, 8, 9, L.shine); p.Rect(f + 7, 46, 1, 1, d); p.Rect(f + 10, 46, 1, 1, d); p.Rect(f + 7, 48, 4, 1, d); p.Rect(f + 15, 47, 7, 6, Mix(L.shine, 0x8d3751, 0.35)); p.Rect(f + 8, 42, 2, 2, kRed);
    p.Rect(f + 6, 28, 6, 7, Mix(L.shine, L.near2, 0.3)); p.Rect(f + 7, 30, 4, 1, d); p.Rect(f + 7, 32, 3, 1, d);
    if (end > o + 262) Clock(o + 316, 22, 7, 5.4, 2.6, 4, d);
    // the door frame: here the house ends
    if (end < VW + 6) { p.Rect(end - 5, 0, 5, GY, d); p.Rect(end - 7, 0, 1, GY, b); }
}

void View::Station(int o, int end) {
    Pen& p = p_; const Tones& L = l_; const uint32_t d = L.back, e = L.back3;
    // the train on the other track; it leaves
    const int t0 = o + 70 - (train_ ? Round(train_x_) : 0);
    for (int i = 0; i < 4; ++i) {
        const int x = t0 + i * 66;
        if (x > VW || x < -66 || x > end + 60) continue;
        p.Rect(x, 37, 63, 26, L.near2); p.Rect(x + 1, 35, 61, 2, L.near2); p.Rect(x, 48, 63, 1, L.back2); p.Rect(x + 63, 56, 3, 2, e);
        for (int k = 0; k < 5; ++k) { p.Rect(x + 5 + k * 11, 40, 8, 7, L.lamp); if (At(i * 7 + k) < 0.45) { p.Rect(x + 7 + k * 11, 43, 3, 4, e); p.Rect(x + 7 + k * 11, 41, 3, 2, e); } }
        p.Rect(x + 3, 63, 57, 3, e); for (int q : {9, 18, 44, 53}) p.Disc(x + q, 66, 3, e);
    }
    // the roof on its pillars
    const int r0 = o + 34, r1 = o + 262;
    p.Rect(r0, 9, r1 - r0, 3, e); p.Rect(r0 - 3, 6, r1 - r0 + 6, 2, d);
    for (int x = r0; x < r1; x += 12) { p.Line(x, 11, x + 6, 17, d); p.Line(x + 6, 17, x + 12, 11, d); }
    p.Rect(r0, 18, r1 - r0, 1, d);
    static constexpr int arch[6][2] = {{1, 27}, {2, 24}, {3, 22}, {4, 21}, {6, 20}, {9, 19}};
    for (int x = r0 + 16; x < r1; x += 62) {
        p.Rect(x, 12, 3, GY - 12, e); p.Rect(x - 1, GY - 6, 5, 6, e);
        for (auto& [k, y] : arch) { const int w = k > 4 ? 3 : 2, h = k < 3 ? 3 : 2; p.Rect(x - k, y, w, h, e); p.Rect(x + 1 + k, y, w, h, e); }
    }
    p.Rect(o + 113, 18, 1, 4, e); Clock(o + 113, 28, 7.5, 5.6, 3, 4.6, e);
    // the sign
    p.Rect(o + 172, 18, 1, 5, e); p.Rect(o + 204, 18, 1, 5, e); p.Rect(o + 168, 23, 41, 9, e); p.Rect(o + 172, 25, 22, 1, L.lamp); p.Rect(o + 172, 27, 31, 1, L.lamp); p.Rect(o + 172, 29, 14, 1, L.lamp);
    // a signal beyond the roof
    if (end - o > 260) { p.Rect(o + 282, 14, 2, GY - 14, e); p.Rect(o + 277, 18, 12, 1, e); p.Rect(o + 279, 26, 7, 12, e); p.Rect(o + 281, 28, 3, 3, kRed); p.Rect(o + 281, 33, 3, 3, d); }
}

void View::Workshop(int o, int end) {
    static constexpr Hole holes[] = {{16, 6, 44, 20}, {76, 6, 44, 20}, {136, 6, 44, 20}, {196, 6, 44, 20}};
    Pen& p = p_; const Tones& L = l_; const uint32_t c = L.back, d = L.back3, b = L.back2;
    Wall(c, o, end, holes, o);
    p.Rect(o, 0, 5, GY, d);
    for (auto& [u, y, w, h] : holes) Pane(o + u, y, w, h, 4, 2);
    // the sun comes in at a slant
    if (w_.Progress() < 0.64) for (int k = 1; k < GY - 26; ++k) {
        const uint32_t ray = Mix(c, L.low, 0.17 * (1 - k / 70.0)); const int s = Round(k * 0.55);
        for (auto& h : holes) p.Rect(std::max(o + 5, o + h.u + 2 - s), 26 + k, h.w - 6, 1, ray);
    }
    // the board with the tools
    const int s = o + 66;
    p.Rect(s, 31, 66, 25, b); p.Box(s, 31, 66, 25, d);
    for (int i = 0; i < 10; ++i) for (int j = 0; j < 3; ++j) p.Dot(s + 5 + i * 6, 35 + j * 8, c);
    p.Rect(s + 6, 35, 9, 4, d); p.Rect(s + 9, 39, 3, 13, d);                                             // hammer
    p.Rect(s + 21, 35, 4, 6, d); for (int k = 0; k < 12; ++k) p.Rect(s + 21, 41 + k, std::max(2, 9 - Round(k * 0.6)), 1, d);      // saw
    Ring(s + 39, 38, 3, d); p.Rect(s + 38, 41, 3, 9, d); Ring(s + 39, 51, 2, d);                         // spanner
    p.Rect(s + 50, 35, 2, 9, d); p.Rect(s + 49, 44, 4, 8, d); p.Rect(s + 57, 35, 2, 12, d); p.Rect(s + 56, 47, 4, 5, d);
    // wheels on the wall
    auto wheel = [&](int x, int y, int r) {
        if (x + r < 0 || x - r >= VW) return;
        Ring(x, y, r, d); Ring(x, y, r - 1, d);
        for (int k = 0; k < 6; ++k) { const num a = k * kPi / 6, u = std::cos(a) * r, v = std::sin(a) * r; p.Line(x - u, y - v, x + u, y + v, d); }
        p.Disc(x, y, 1, d);
    };
    wheel(o + 34, 44, 11); wheel(o + 158, 42, 12); wheel(o + 186, 47, 9);
    // a lamp on its arm
    const int l = o + 224; p.Line(l - 14, 56, l - 6, 42, d); p.Line(l - 6, 42, l + 4, 38, d); p.Rect(l + 1, 37, 8, 3, d); p.Rect(l, 40, 10, 2, d); p.Rect(l + 2, 42, 6, 1, L.lamp);
    p.Rect(o + 200, 56, 52, 3, d); p.Rect(o + 204, 59, 3, 11, d); p.Rect(o + 245, 59, 3, 11, d);
    if (end < VW + 6) { p.Rect(end - 6, 0, 6, GY, d); p.Rect(end - 8, 0, 1, GY, b); }
}

void View::Harbour(int o, int end) {
    Pen& p = p_; const Tones& L = l_; const uint32_t d = L.back, e = L.back3; const int x0 = std::max(0, o), x1 = std::min(VW, end);
    p.Rect(x0, 60, x1 - x0, 10, Mix(L.far, L.back, 0.45));
    for (int i = 0; i < 34; ++i) { const int x = o + (i * 23 + Round(std::sin(t_ * 0.8 + i) * 3)) % 300; if (x > x0 && x < x1 - 5) p.Rect(x, 61 + (i * 3) % 9, 3 + i % 3, 1, L.far); }
    auto boat = [&](int u, int h, int s, num k) {
        const int x = o + u, y = 58 + Round(std::sin(t_ * 1.1 + u) * 0.9);
        if (x > VW + 30 || x < -40) return;
        for (int j = 0; j < 7; ++j) p.Rect(x + Round(j * 0.8), y + j, s - Round(j * 1.5), 1, e);
        p.Rect(x + 3, y - 5, Round(s * 0.36), 5, e); p.Rect(x + 5, y - 4, 3, 2, L.lamp);
        const int m = x + Round(s * k); p.Rect(m, y - h, 1, h, e); p.Line(m, y - h, x + s - 2, y, d); p.Line(m, y - h, x, y - 1, d); p.Rect(m - 5, y - Round(h * 0.72), 11, 1, d);
        p.Rect(m + 1, y - h, 4, 2, 0x8d3751);
    };
    boat(24, 44, 36, 0.55); boat(78, 34, 28, 0.5); boat(196, 48, 40, 0.6); boat(248, 36, 28, 0.5);
    // the crane
    const int c = o + 140, sway = Round(std::sin(t_ * 0.5) * 2), hy = 27 + sway;
    for (int y = 8; y < 62; y += 6) { p.Line(c, y, c + 7, y + 6, d); p.Line(c + 7, y, c, y + 6, d); }
    p.Rect(c - 1, 6, 2, 60, e); p.Rect(c + 7, 6, 2, 60, e); p.Rect(c - 34, 6, 62, 2, e); p.Rect(c - 30, 10, 54, 1, e);
    for (int x = c - 34; x < c + 28; x += 6) p.Line(x, 8, x + 3, 10, e);
    p.Rect(c + 20, 8, 8, 6, e); p.Rect(c - 27, 10, 1, 17 + sway, d); p.Rect(c - 32, hy, 11, 8, e); p.Rect(c - 32, hy + 3, 11, 1, d);
}

// The cafe, two houses before it; behind the terrace, where the day ends, the view is open: the sea, the moon.
void View::Cafe(int o) {
    static constexpr const char* kCat[] = {"k..k....", "kkkk....", "kykyk...", "kkkkk...", ".kkkkk..", ".kkkkkk.", ".kkkkkk.", ".kkkkkkk"};      // on the window sill; its tail hangs down and is never quite still
    Pen& p = p_; const Tones& L = l_; const uint32_t d = L.back, e = L.back3, b = L.back2;
    const int x0 = Round((w_.day->home - kRest - w_.day->places[kCafe].from) * kBackPace) - 64 + 34 - 116;       // where the cafe begins, so that at the end its corner stands at x 34
    auto house = [&](int u, int w, int y, uint32_t c, int n) {
        p.Rect(o + u, y, w, GY - y, c); p.Rect(o + u - 1, y - 2, w + 2, 2, e);
        for (int i = 0; i < n; ++i) for (int j = 0; j < 3; ++j) {
            const int x = o + u + 6 + i * 15, yy = y + 6 + j * 16;
            if (yy > 52) continue;
            p.Rect(x, yy, 7, 9, L.warm > 0.3 + At(u + i * 3 + j) * 0.95 ? L.lamp : e); p.Rect(x + 3, yy, 1, 9, c); p.Rect(x, yy + 4, 7, 1, c); p.Rect(x - 1, yy + 9, 9, 1, b);
        }
    };
    for (int i = 0, u = 4; u < x0 - 24; ++i) { const int w = std::min(x0 - 4 - u, 50 - (i % 2) * 12); house(u, w, i % 2 ? 19 : 13, i % 2 ? Mix(d, e, 0.3) : d, (w - 4) / 15); u += w + 2; }
    // the cafe: a large window, lit, people as shapes; the awning; the sign over it
    house(x0, 116, 5, Mix(d, e, 0.35), 0);
    const int x = o + x0 + 6;
    p.Rect(x, 33, 74, 31, L.lamp); p.Box(x - 1, 32, 76, 33, e); for (int k : {24, 49}) p.Rect(x + k, 33, 1, 31, e);
    // people at their tables, turned to each other; now and then one nods
    auto man = [&](int v, int y, num k = 0.55) { const uint32_t c = Mix(L.lamp, e, k); const int q = x + v; p.Rect(q - 1, y - 3, 3, 1, c); p.Rect(q - 2, y - 2, 5, 5, c); p.Rect(q - 1, y + 3, 3, 1, c); p.Rect(q - 3, y + 4, 7, 1, c); p.Rect(q - 4, y + 5, 9, 64 - y - 5, c); };
    auto nod = [&](num n, num m) { return Mod(t_, n) < m ? 1 : 0; };
    man(7, 50 + nod(4.1, 0.5)); man(18, 51); p.Rect(x + 9, 60, 7, 1, e); p.Rect(x + 12, 61, 1, 3, e); p.Rect(x + 11, 58, 2, 2, L.shine);
    man(37, 48 + nod(5, 2.2), 0.45); p.Rect(x + 26, 58, 22, 6, Mix(L.lamp, e, 0.75)); p.Rect(x + 26, 58, 22, 1, Mix(L.lamp, e, 0.35));
    man(61, 51); man(69, 50 + nod(3.6, 0.6));
    const uint32_t half = Mix(L.lamp, e, 0.5);
    p.Rect(x + 25, 40, 24, 1, half); for (int k = 0; k < 6; ++k) p.Rect(x + 27 + k * 4, 36, 2, 4, half);
    p.Draw(kCat, x + 50, 56, {{'k', e}, {'y', Mod(t_, 4.3) < 0.14 ? e : 0xffe9c4}}, true);
    const int s = Round(std::sin(t_ * 1.7) * 1.4); p.Rect(x + 50, 64, 1, 3, e); p.Rect(x + 50 - (s < 0 ? 1 : 0), 66, 1, 2, e); p.Dot(x + 50 + s, 68, e);
    p.Rect(x + 82, 34, 20, 36, e); p.Rect(x + 85, 37, 14, 18, L.lamp); p.Rect(x + 91, 37, 1, 18, e);
    for (int k = 0; k < 14; ++k) { const uint32_t c = Mix(k % 2 ? 0x8d3751 : L.shine, L.back, 0.25); p.Rect(x - 4 + k * 8, 22, 8, 8, c); p.Rect(x - 3 + k * 8, 30, 6, 1, c); }
    p.Rect(x - 4, 21, 112, 1, e);
    static constexpr int letters[] = {2, 2, 1, 3, 2, 0, 2, 1, 3, 2};
    p.Rect(x + 14, 9, 66, 9, e); for (int i = 0; i < 10; ++i) if (letters[i]) p.Rect(x + 20 + i * 6, 12, 4, 3, L.lamp);
}

}  // namespace games::small_
