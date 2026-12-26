// What the painters of the shores work with: scenery.cc (the home coast) and lands.cc (the rest of the world).
#pragma once
#include "app.h"

namespace games::tide {
inline int H(int a, int b = 0) { return static_cast<int>(Dice(static_cast<uint32_t>(a + 1000), static_cast<uint32_t>(b)) & 0x7fffffff); }      // signed: "H(i) % 8 - 8" is meant to go below nought
inline fl S(fl a) { return std::sin(a); }
struct Tool {      // what the painters of the places need
    Pen& p; const Air& a; int cam, surf; fl t;
    int X(fl x, fl depth) const { return R(x - cam * depth); }
    uint32_t C(uint32_t c, fl far) const { return Tint(Tint(c, a.back, 0.42f + 0.2f * a.warm), a.low, far); }      // a colour in this light; far: into the haze
    bool Lit(int i) const { return a.dark > 0.45f && (H(i, 3) & 7) < 5; }
    bool Seen(int x, int left, int right) const { return x + right >= 0 && x - left < 160; }
    // ground with an edge that goes up and down; height in rows, one wave of `wide`
    void Ridge(fl depth, int high, int wide, uint32_t c, int seed, uint32_t edge = 0, int rough = 0) {
        for (int x = 0; x < 160; ++x) {
            const fl u = (x + cam * depth) / wide; const int k = static_cast<int>(std::floor(u)); const fl f = u - k, a0 = (H(k, seed) & 255) / 255.0f, a1 = (H(k + 1, seed) & 255) / 255.0f, g = f * f * (3 - 2 * f);
            const int h = R((0.35f + 0.65f * Lerp(a0, a1, g)) * high) + (rough ? static_cast<int>(H(static_cast<int>(x + cam * depth), seed + 1) % (rough + 1)) : 0); p.Rect(x, surf - h, 1, h, c); if (edge) p.Dot(x, surf - h, edge);
        }
    }
    // a pointed row: mountains
    void Peaks(fl depth, int high, int wide, uint32_t c, uint32_t light, uint32_t snow, int seed) {
        const int from = static_cast<int>(std::floor(cam * depth / wide)) - 1;
        for (int k = from; k < from + 160 / wide + 3; ++k) { const int h = high * (60 + static_cast<int>(H(k, seed) % 41)) / 100, cx = X(k * wide + static_cast<int>(H(k, seed + 1) % (wide / 2 + 1)), depth); const fl m = 0.8f + (H(k, seed + 2) & 3) * 0.12f; for (int j = 0; j < h; ++j) { const int l = R(j * m) + (static_cast<int>(H(j, k)) & 1), r = R(j * m * 0.9f) + (static_cast<int>(H(j, k + 9)) & 1); p.Rect(cx - l, surf - h + j, l + r + 1, 1, c); p.Rect(cx - l, surf - h + j, std::max(1, l - j / 5), 1, light); if (snow && j < h / 3 - (static_cast<int>(H(j, k)) & 1)) p.Rect(cx - l, surf - h + j, l + r + 1 - j / 4, 1, snow); } }
    }
    void House(int x, int w, int h, int roof, uint32_t wall, uint32_t top, int seed) {      // on the shore
        p.Rect(x, surf - h, w, h, wall); if (roof) for (int j = 0; j < roof; ++j) p.Rect(x - 1 + j, surf - h - 1 - j, w + 2 - 2 * j, 1, top); else p.Rect(x - 1, surf - h - 1, w + 2, 1, top);
        for (int v = 0; v * 6 + 5 < h; ++v) for (int u = 0; u * 5 + 5 < w; ++u) p.Rect(x + 2 + u * 5, surf - h + 3 + v * 6, 2, 3, Lit(seed * 37 + u * 5 + v) ? 0xf6c98a : Tint(wall, 0x17151d, 0.3f));
        if (seed & 1) p.Rect(x + w - 4, surf - h - roof - 3, 2, 4, top);
    }
    void Fir(int x, int y, int h, uint32_t c) { for (int j = 0; j < h; ++j) { const int w = j * 5 / 12 - (j % 4 == 3 ? 1 : 0); p.Rect(x - w, y - h + j, 2 * w + 1, 1, c); } p.Rect(x, y - 2, 1, 2, Tint(c, 0x17151d, 0.4f)); }
    void Tree(int x, int y, int h, uint32_t c, uint32_t light) { p.Rect(x, y - h / 2, 2, h / 2, Tint(c, 0x17151d, 0.35f)); const fl r = h * 0.32f; Blob(p, x, y - h + r, r, c); Blob(p, x + r * 0.7f, y - h + r * 1.5f, r * 0.8f, c); Blob(p, x - r * 0.7f, y - h + r * 1.5f, r * 0.75f, c); p.Rect(x - r * 0.4f, y - h + 1, r * 0.8f, 1, light); p.Rect(x - r * 1.1f, y - h + r, r * 0.6f, 1, light); }
    void Gull(fl x, fl y, fl f) { const int k = S(f * 6) > 0; p.Dot(R(x) - 2, R(y) - k, a.near2); p.Dot(R(x) - 1, R(y), a.near2); p.Dot(R(x), R(y) + 1 - k, a.near2); p.Dot(R(x) + 1, R(y), a.near2); p.Dot(R(x) + 2, R(y) - k, a.near2); }
};

// the shores abroad; water: an index of kWaters from kPlaces on
struct Shore { uint32_t sea, haze; void (*draw)(Tool& g); };
const Shore& ShoreOf(int water);
}  // namespace games::tide
