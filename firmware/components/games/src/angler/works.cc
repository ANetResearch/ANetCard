#include "works.h"

#include "app.h"

namespace games::tide {
void DrawWork(Pen& p, int work, int x, int y, fl t, int minute, bool dark, uint32_t back, fl k) {
    const auto c = [&](uint32_t v) { return Tint(v, back, k); }; const auto R4 = [&](int u, int v, int w, int h, uint32_t q) { p.Rect(x + u, y + v, w, h, q); };
    switch (work) {
        case woLamps:
            R4(0, -25, 1, 25, c(0x3d3846)); R4(-1, -2, 3, 2, c(0x3d3846)); R4(-2, -25, 5, 1, c(0x3d3846)); R4(-2, -30, 5, 5, dark ? kWarm : c(0xb8b4ac)); R4(-1, -31, 3, 1, c(0x3d3846));
            if (dark) for (int v = -11; v <= 11; ++v) for (int u = -11; u <= 11; ++u) { const fl d = std::sqrt(static_cast<fl>(u * u + v * v)); const int X = x + u, Y = y - 28 + v; if (d > 3 && d < 11 && X >= 0 && Y >= 0 && X < p.w && Y < p.h) { uint32_t& o = p.data[Y * p.w + X]; o = Tint(o & 0xffffff, kWarm, 0.3f * (1 - d / 11)) | kInk; } }
            break;
        case woBench: R4(-9, -6, 19, 1, c(0x9a7250)); R4(-9, -10, 19, 1, c(0x9a7250)); R4(-9, -8, 19, 1, c(0x7c5a42)); R4(-8, -5, 1, 5, c(0x3d3846)); R4(8, -5, 1, 5, c(0x3d3846)); R4(-8, -10, 1, 5, c(0x3d3846)); R4(8, -10, 1, 5, c(0x3d3846)); break;
        case woFlowers:
            R4(-7, -4, 15, 4, c(0x7c4a3a)); R4(-7, -4, 15, 1, c(0xa06a50)); for (int i = 0; i < 7; ++i) { const int h = 2 + (i * 5) % 3; R4(-6 + i * 2, -4 - h, 1, h, c(0x66803f)); R4(-6 + i * 2 - (i & 1), -5 - h, 2, 2, c(i % 3 == 0 ? 0xe2c893 : i % 3 == 1 ? 0xa86a86 : 0xd8d2d5)); } break;
        case woTree: {      // a pine in a tub, bent by the wind
            R4(-5, -6, 11, 6, c(0x5f757a)); R4(-5, -6, 11, 1, c(0x86999c)); for (int i = 0; i < 18; ++i) R4(R(std::sin(i * 0.16f) * 4), -7 - i, 2, 1, c(0x5c463c)); const fl s = std::sin(t * 0.8f) * 0.6f;
            static constexpr int8_t crown[4][3] = {{5, -17, 8}, {-4, -20, 7}, {6, -24, 9}, {1, -29, 6}}; for (const auto& q : crown) for (int v = -2; v <= 2; ++v) { const int half = q[2] - std::abs(v) * 2; R4(q[0] - half + R(s), q[1] + v, half * 2, 1, c(v < 0 ? 0x6b8460 : 0x4c654e)); } break;
        }
        case woFlags: {      // from here to 46 pixels further
            fl was = 0; for (int i = 0; i <= 46; ++i) { const fl d = std::sin(i / 46.0f * kPi) * 6 + std::sin(t * 1.3f + i * 0.1f) * 0.5f; R4(i, R(d), 1, 1 + (std::fabs(d - was) > 0.9f), c(0x4a4450)); was = d; if (i % 6 == 3 && i < 45) { const uint32_t q = c(i % 18 == 3 ? 0xa86a50 : i % 18 == 9 ? 0xd0a662 : 0x6f8a86); R4(i - 1, R(d) + 1, 4, 2, q); R4(i, R(d) + 3, 2, 1, q); } } break;
        }
        case woClock: {
            R4(0, -24, 2, 24, c(0x3f4f56)); R4(-2, -3, 6, 3, c(0x3f4f56)); for (int v = -7; v <= 7; ++v) { const int h = static_cast<int>(std::sqrt(56.0f - v * v)); R4(1 - h, -31 + v, h * 2, 1, c(0x3f4f56)); } for (int v = -5; v <= 5; ++v) { const int h = static_cast<int>(std::sqrt(33.0f - v * v)); R4(1 - h, -31 + v, h * 2, 1, dark ? 0xffeec0 : c(0xf3ead8)); }
            const fl m = minute % 60 / 60.0f * 2 * kPi, h = (minute % 720) / 720.0f * 2 * kPi; p.Line(x + 0.5f, y - 31, x + 0.5f + std::sin(m) * 4.4f, y - 31 - std::cos(m) * 4.4f, 0x2b2430); p.Line(x + 0.5f, y - 31, x + 0.5f + std::sin(h) * 2.6f, y - 31 - std::cos(h) * 2.6f, 0x8d3751); break;
        }
        case woGulls: {      // a house for the gulls, which they do not use
            R4(0, -19, 2, 19, c(0x7c5a42)); R4(-6, -28, 14, 9, c(0xd9cdb8)); for (int j = 0; j < 5; ++j) R4(-8 + j * 2, -29 - j, 18 - j * 4, 1, c(0x8d5a50)); R4(-3, -25, 2, 3, 0x2b2430); R4(3, -25, 2, 3, 0x2b2430); R4(-7, -19, 16, 1, c(0x7c5a42));
            const int g = std::sin(t * 0.5f) > 0.6f; R4(-1, -36 - g, 4, 2, c(0xf0ece4)); R4(2, -37 - g, 2, 2, c(0xf0ece4)); R4(4, -36 - g, 1, 1, 0xd0a040); R4(-3, -36 - g, 2, 1, c(0x8b929c)); break;
        }
        case woGlass: R4(-3, -13, 1, 13, c(0x3d3846)); R4(3, -13, 1, 13, c(0x3d3846)); R4(0, -14, 1, 14, c(0x55505e)); for (int i = 0; i < 11; ++i) R4(-5 + i, -15 - i / 3, 1, i > 7 ? 4 : 3, c(i > 7 ? 0xd0a662 : 0x97774a)); break;
        case woBoot: {      // on a plinth: the left one
            R4(-8, -7, 17, 7, c(0x8b858f)); R4(-9, -8, 19, 1, c(0xaaa4ae)); R4(-9, -1, 19, 1, c(0x6b6470)); R4(-4, -5, 9, 2, c(0xd0a662)); R4(-4, -22, 6, 14, c(0x9c7a3e)); R4(-5, -23, 8, 2, c(0xd0a662)); R4(-4, -13, 11, 4, c(0x9c7a3e)); R4(4, -14, 3, 1, c(0xb98f4a)); R4(-5, -9, 13, 1, c(0x6b5230)); R4(-3, -20, 1, 9, c(0xc7a05a)); break;
        }
        default: {      // the ferry, seen from afar
            R4(-22, -5, 44, 5, c(0x41515c)); R4(-24, -5, 3, 2, c(0x41515c)); R4(20, -4, 4, 2, c(0x41515c)); R4(-22, -5, 44, 1, c(0xd8d2d5)); R4(-17, -10, 32, 5, c(0xe6ded0)); R4(-10, -14, 17, 4, c(0xd9cfbe)); for (int i = 0; i < 8; ++i) R4(-15 + i * 4, -8, 2, 2, dark ? kWarm : c(0x55606c)); R4(1, -20, 5, 6, c(0x8d5a50)); R4(1, -20, 5, 1, c(0x2b2430)); for (int i = 0; i < 4; ++i) R4(2 - i * 4 - R(std::sin(t + i)), -23 - i * 2, 3 + i, 2, Tint(c(0xb8b0b4), back, 0.2f + i * 0.2f)); break;
        }
    }
}
void DrawWorksBehind(Pen& p, const World& w, int cam, int ground, fl t, bool dark, uint32_t back, fl k) {
    static constexpr struct { uint8_t work; int16_t x; int8_t y; } kPlace[] = {{woTree, 119, 0}, {woGulls, 14, 0}, {woClock, 166, 0}, {woLamps, 66, 0}, {woLamps, 152, 0}, {woLamps, 330, 0}, {woBench, 154, 0}, {woFlowers, 108, 0}, {woFlowers, 78, 0}, {woFlags, 176, -34}, {woBoot, 288, 0}, {woGlass, 319, 0}};
    for (const auto& q : kPlace) if (q.work < w.s.works) { const int x = q.x - cam; if (x > -50 && x < 180) DrawWork(p, q.work, x, ground + q.y, t, w.s.minute, dark, back, k); }
}
void DrawFerry(Pen& p, const World& w, int cam, int horizon, fl t, bool dark, uint32_t back, fl k) {
    if (w.s.works <= woFerry || w.s.minute < 450 || w.s.minute > 510) return; DrawWork(p, woFerry, 250 - R((w.s.minute - 450) * 4.4f) - cam / 8 + 20, horizon + 2, t, 0, dark, back, std::min(0.7f, k + 0.15f));
}
}  // namespace games::tide
