// The label of its cartridge, 72 x 48: dusk, the smiley of the logo in its chair with closed eyes, a dome of calm over it, and on every beat
// something that wants something bounces off (cover.js).
#include "art.h"
#include "games/game.h"
#include "scene.h"

namespace games {
using namespace quiet_;

void CoverQuiet(Pen& p, num t) {
    constexpr int W = 72, H = 48, G = 43, X = 37, Y = 41, R = 24;
    enum Kind : uint8_t { kLetter, kDot, kBell, kDay, kTalk };
    static constexpr struct { num a; Kind kind; } kComes[] = {{-1.95, kLetter}, {-0.85, kDot}, {-2.35, kBell}, {-1.3, kDay}, {-2.05, kTalk}, {-0.95, kLetter}, {-2.4, kDot}, {-1.2, kBell}};      // where each of them meets the dome
    static constexpr int kHouses[][3] = {{-2, 13, 9}, {11, 8, 14}, {19, 12, 8}, {31, 16, 11}, {47, 7, 7}, {54, 11, 12}, {65, 9, 9}};      // x, width, height
    static const Tones L = Light(0.86);
    const num b = t / 0.62, grow = std::min(1.0, t / 0.45), r = R * grow * (2 - grow) + (Mod(b, 1) < 0.14 && t > 0.6 ? 1 : 0);
    for (int i = 0; i < 8; ++i) { const num q = i / 7.0; const uint32_t k = q < 0.55 ? Mix(L.top, L.mid, q / 0.55) : Mix(L.mid, L.low, (q - 0.55) / 0.45); p.Rect(0, i * 6, W, 6, k); if (i) p.Veil(0, i * 6 - 1, W, 1, k); }
    Moon(p, 9, 9, 4.4, 1, 0, 0xfff6e2, Mix(L.top, kHoney, 0.3));
    p.Disc(60, 33, 5.4, Mix(L.low, 0xffe0b4, 0.55));
    const uint32_t wall = Mix(L.back, L.far, 0.3);
    for (int i = 0; i < 7; ++i) {
        const auto [x, w, h] = kHouses[i];
        p.Rect(x, G - h, w, h, wall);
        if (i & 1) { for (int k = 0; k <= w / 2; ++k) p.Rect(x + k - 1, G - h - 1 - (k >> 1), w + 2 - 2 * k, 1, L.back2); } else p.Rect(x - 1, G - h - 1, w + 2, 1, L.back2);
        p.Rect(x + 3, G - h + 3, 2, 3, i % 3 ? L.lamp : L.back2); if (w > 9) p.Rect(x + 8, G - h + 3, 2, 3, i % 3 == 1 ? L.back2 : L.lamp);
    }
    // the dome: inside it all is a little lighter, with a sixth of honey
    for (int j = -1; j <= r && Y - j >= 0; ++j) {
        const int w = Floor(std::sqrt(std::max(0.0, r * r - j * j)));
        for (int i = (Y - j) * W + X - w, e = i + 2 * w; i <= e; ++i) { const uint32_t v = p.data[i]; p.data[i] = kInk | ((v >> 16 & 255) * 5 + 255) / 6 << 16 | ((v >> 8 & 255) * 5 + 226) / 6 << 8 | ((v & 255) * 5 + 176) / 6; }
    }
    if (r > 1) for (int i = 0, n = Ceil(r * 2.2); i <= n; ++i) { const num a = -kPi * i / n; if ((i + Cut(b * 2)) % 4 < 3) p.Dot(Round(X + std::cos(a) * r), Round(Y + std::sin(a) * r), kHoney); }
    p.Rect(0, G, W, H - G, L.ground); p.Rect(0, G, W, 1, L.edge); p.Rect(0, G + 1, W, 1, Mix(L.edge, L.ground, 0.55));
    // the chair, a table, a cup
    p.Line(27, G - 5, 19, G - 17, kBerry, 2); p.Line(27, G - 5, 44, G - 5, kBerry, 2); p.Line(24, G - 1, 38, G - 9, L.near); p.Line(30, G - 9, 42, G - 1, L.near);
    p.Rect(48, G - 7, 9, 1, L.near); p.Rect(52, G - 6, 1, 6, L.near); p.Rect(50, G - 11, 5, 4, kPaper); p.Dot(55, G - 10, kPaper); p.Dot(52 + (std::sin(t * 3) > 0 ? 1 : 0), G - 13, Mix(L.mid, 0xffffff, 0.6));
    Face f; f.pose = Pose::kSit; f.leg = Round(std::sin(t * 1.4)); f.eyes = t > 0.35 && t < 0.95 ? Eyes::kOpen : Eyes::kShut; f.look[1] = -1;
    Smiley(p, 33, G - 2 - (std::sin(t * 2.2) > 0.5 ? 1 : 0), f);
    // what comes: it falls towards the dome, meets it on the beat, hops, and runs down on the outside like rain from an umbrella
    for (int i = std::max(1, Floor(b) - 2); i <= b + 2; ++i) {
        const auto [a, kind] = kComes[i % 8]; const num u = b - i, far = R + 6; const int s = a > -kPi / 2 ? 1 : -1;
        num ax, ay;
        if (u < 0) { ax = X + std::cos(a) * far - std::cos(a) * 7 * u; ay = Y + std::sin(a) * far + (28 + 6 * -u) * u; }
        else { const num g = a + s * (0.1 * u + 0.4 * u * u), q = far + std::max(0.0, 14 * u - 14 * u * u); ax = X + std::cos(g) * q; ay = Y + std::sin(g) * q; }
        if (ay < -10 || ay > H + 10 || ax < -12 || ax > W + 12) continue;
        const int x = Round(ax), y = Round(ay), m = u > 0.15 ? 1 + s : 1 + Round(std::sin(b * kPi + i));
        switch (kind) {
            case kDot: Badge(p, i % 9 + 1, x, y, 3.4, kPlain); break;
            case kTalk: Put(p, pic::talk, x, y, kPlain); for (int k = 0; k < 3; ++k) p.Rect(x - 5 + k * 4, y - 2, 2, 2, kBerry); break;
            case kLetter: Put(p, pic::letter[m], x, y, kPlain); break;
            case kBell: Put(p, pic::bell[m], x, y, kPlain); break;
            case kDay: Put(p, pic::day[m], x, y, kPlain); Figures(p, 1 + i % 30, x, y - 2, kBerry); break;
        }
        if (u >= 0 && u < 0.3) for (num k : {-0.25, 0.0, 0.25}) p.Dot(Round(X + std::cos(a + k) * (R + 2 + u * 8)), Round(Y + std::sin(a + k) * (R + 2 + u * 8)), 0xffffff);
    }
}

}  // namespace games
