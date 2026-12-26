// The twelve waters of "Tidings", the sky and the weather over them, the boats, and the tower at home. All of it is drawn from rules, in the tones of the
// day (parts.h, Light), a little of the colour of each place in it, warm light only in windows and lamps.
#include "land.h"
#include "piece.h"

namespace games::tide {
namespace {
// the water of each place, and the haze that lies over what is far
constexpr uint32_t kSea[kPlaces] = {0x2b4a5e, 0x3a4c3c, 0x3c5e64, 0x4a4a38, 0x25504e, 0x2a3850, 0x2f6c74, 0x4c4430, 0x3e5a70, 0x20406c, 0x1a1a2c, 0x2c3656};
constexpr uint32_t kHaze[kPlaces] = {0x8b8794, 0x7f8a72, 0x8a94a0, 0x8a8468, 0x7c8a8c, 0x7a7488, 0xa0a89a, 0x76806a, 0xa8b6c4, 0x8490a8, 0x5a5474, 0x7e7894};

void Town(Tool& g) {
    Pen& p = g.p; g.Ridge(0.1f, 9, 60, g.C(0x7a6f80, 0.5f), 4);
    for (int i = 0; i < 9; ++i) { const int x = g.X(i * 27 - 20, 0.22f), h = 12 + static_cast<int>(H(i, 8) % 9); if (x > -30 && x < 160) g.House(x, 17 + static_cast<int>(H(i, 9) % 8), h, i % 3 ? 5 : 0, g.C(i & 1 ? 0x6d6270 : 0x7b6a68, 0.3f), g.C(0x4a3a48, 0.2f), i); }
    { const int x = g.X(150, 0.22f); const uint32_t c = g.C(0x4d4654, 0.2f); p.Rect(x, g.surf - 30, 2, 30, c); p.Rect(x - 12, g.surf - 31, 26, 2, c); for (int j = 0; j < 28; j += 4) p.Line(x - 2, g.surf - j, x + 3, g.surf - j - 4, c); p.Rect(x - 10, g.surf - 29, 1, 9 + R(S(g.t * 0.4f) * 3), c); }      // a crane that loads something slowly
    p.Rect(0, g.surf - 2, 160, 2, g.C(0x4a4350, 0.1f));
}
void Lake(Tool& g) {
    Pen& p = g.p; g.Ridge(0.08f, 24, 70, g.C(0x7d8a76, 0.6f), 11); g.Ridge(0.16f, 15, 48, g.C(0x66765e, 0.35f), 12, g.C(0x8c9a78, 0.4f));
    for (int i = 0; i < 12; ++i) { const int x = g.X(i * 22 + H(i, 13) % 12 - 10, 0.25f); if (x > -14 && x < 174) g.Tree(x, g.surf - 1, 13 + H(i, 14) % 8, g.C(i % 4 == 2 ? 0x8a7348 : 0x4f6148, 0.16f), g.C(0x8c9a6c, 0.16f)); }
    { const int x = g.X(112, 0.25f); g.House(x, 15, 8, 6, g.C(0x7a5a46, 0.1f), g.C(0x4a3a3a, 0.1f), 3); }
    p.Rect(0, g.surf - 2, 160, 2, g.C(0x46543c, 0.05f));
}
void Reeds(Tool& g, int from, int to, fl depth, int tall) { for (int i = from; i < to; ++i) { const int x = g.X(i * 3 + H(i, 15) % 3, depth), h = tall / 2 + H(i, 16) % (tall / 2 + 1); const fl sway = S(g.t * 1.3f + i * 0.6f) * 1.6f; const uint32_t c = g.C(i & 1 ? 0x66753f : 0x8a8348, 0); if (x < -3 || x > 163) continue; for (int j = -3; j < h; ++j) g.p.Dot(x + R(sway * j * j / (h * h)), g.surf - j, c); if (i % 3 == 0) g.p.Rect(x + R(sway), g.surf - h - 4, 2, 5, g.C(0x6b4632, 0)); } }
void Brook(Tool& g) {
    Pen& p = g.p; g.Peaks(0.06f, 37, 46, g.C(0x7b7f90, 0.45f), g.C(0x9ca0ae, 0.5f), g.C(0xf3f3f4, 0.2f), 21); g.Ridge(0.14f, 17, 38, g.C(0x4f6160, 0.3f), 22, 0, 2);
    for (int i = 0; i < 26; ++i) { const int x = g.X(i * 11 + H(i, 23) % 8 - 12, 0.22f); if (x > -9 && x < 169) g.Fir(x, g.surf - 2 - H(i, 25) % 3, 14 + H(i, 24) % 12, g.C(i & 1 ? 0x35504a : 0x43604f, 0.1f)); }
    const int x = g.X(124, 0.22f); p.Rect(x - 7, g.surf - 26, 17, 26, g.C(0x5c5a62, 0.1f)); for (int k = 0; k < 9; ++k) for (int j = 0; j < 26; ++j) { const int q = (static_cast<int>(g.t * 26) - j + H(k, 26) % 9 + 900) % 9; p.Dot(x - 3 + k, g.surf - 26 + j, q < 5 ? g.C(0xe8f0f2, 0.05f) : g.C(0xa9c2cc, 0.05f)); } for (int k = 0; k < 9; ++k) p.Dot(x - 5 + H(k, static_cast<int>(g.t * 8)) % 14, g.surf - 1 - H(k, 5 + static_cast<int>(g.t * 8)) % 4, g.C(0xf6f8f8, 0));
    p.Rect(0, g.surf - 2, 160, 2, g.C(0x4a4c50, 0.05f));
}
void Mangrove(Tool& g) {
    Pen& p = g.p; g.Ridge(0.1f, 13, 30, g.C(0x7c8468, 0.5f), 31, 0, 1);
    for (int i = 0; i < 10; ++i) {
        const int x = g.X(i * 30 + H(i, 32) % 12 - 14, 0.26f), h = 15 + H(i, 33) % 7; if (x < -26 || x > 186) continue; const uint32_t c = g.C(0x4a4436, 0.1f), l = g.C(i & 1 ? 0x4f6040 : 0x5e6e44, 0.12f), l2 = g.C(0x7c8a54, 0.12f);
        for (int k = -3; k <= 3; ++k) for (int j = 0; j < h / 2 + 2; ++j) p.Dot(x + R(k * 3.2f * std::sqrt(j / (h * 0.5f))), g.surf - h / 2 + j, c);
        p.Rect(x - 1, g.surf - h, 3, h / 2, c); p.Rect(x - 13, g.surf - h - 5, 27, 6, l); p.Rect(x - 10, g.surf - h - 8, 20, 4, l); p.Rect(x - 5, g.surf - h - 10, 12, 3, l); p.Rect(x - 9, g.surf - h - 8, 8, 1, l2); p.Rect(x - 12, g.surf - h - 5, 5, 1, l2); for (int k = 0; k < 6; ++k) p.Rect(x - 12 + k * 5, g.surf - h + 1, 1, 2 + (H(i, k) & 3), l);
    }
    { const int x = g.X(76, 0.3f); const uint32_t w = g.C(0xf3f0ea, 0); p.Rect(x, g.surf - 5, 1, 5, g.C(0x55504a, 0)); p.Rect(x + 2, g.surf - 5, 1, 5, g.C(0x55504a, 0)); p.Rect(x - 1, g.surf - 9, 6, 4, w); p.Rect(x + 4, g.surf - 13, 1, 5, w); p.Rect(x + 4, g.surf - 14, 2, 1, w); p.Rect(x + 6, g.surf - 14, 2, 1, g.C(0xb98238, 0)); }      // an egret that waits, too
}
void Kelp(Tool& g) {
    Pen& p = g.p; g.Ridge(0.08f, 12, 60, g.C(0x7e8890, 0.5f), 41);
    const uint32_t c = g.C(0x5c6468, 0.18f), l = g.C(0x8a9090, 0.2f), d = g.C(0x444a50, 0.12f), green = g.C(0x5f7052, 0.15f);
    for (const auto& [wx, w, h] : {std::tuple{-20, 78, 25}, {120, 15, 19}, {144, 9, 11}, {182, 84, 22}, {290, 13, 16}}) { const int x = g.X(wx, 0.24f); if (x > 170 || x + w < -10) continue; for (int j = 0; j < h; ++j) { const int in = (h - j) / 6 + (H(j, wx) & 1); p.Rect(x + in, g.surf - h + j, w - 2 * in, 1, H(j, 42) & 3 ? c : d); p.Rect(x + in, g.surf - h + j, 2, 1, l); } p.Rect(x + h / 6, g.surf - h - 1, w - h / 3, 2, green); }
    { const int x = g.X(36, 0.24f); p.Rect(x, g.surf - 32, 7, 7, g.C(0xc4bcae, 0.1f)); p.Rect(x - 1, g.surf - 33, 9, 1, g.C(0x4a3a48, 0.1f)); p.Rect(x + 1, g.surf - 35, 5, 2, g.C(0x4a3a48, 0.1f)); p.Rect(x + 3, g.surf - 30, 2, 3, g.a.dark > 0.45f ? 0xf6c98a : d); }
    { const fl f = std::fmod(g.t * 0.12f, 1.0f); const int x = g.X(96, 0.5f), up = f < 0.6f ? 4 : 0; if (up) { p.Rect(x, g.surf - 3, 5, 3, g.C(0x4a4650, 0)); p.Rect(x + 1, g.surf - 5, 5, 3, g.C(0x4a4650, 0)); p.Dot(x + 4, g.surf - 4, 0x17151d); } }      // a seal
    for (int i = 0; i < 3; ++i) g.Gull(20 + i * 47 + S(g.t * 0.2f + i) * 16, 12 + i * 5 + S(g.t * 0.5f + i * 2) * 3, g.t + i);
}
void Wreck(Tool& g) {
    Pen& p = g.p; g.Ridge(0.07f, 7, 70, g.C(0x7a7488, 0.6f), 51);
    const int x = g.X(74, 0.34f), y = g.surf; const uint32_t hull = g.C(0x5b5560, 0.05f), dk = g.C(0x3c3742, 0.05f), wh = g.C(0xb9b0ae, 0.05f), rust = g.C(0x8a5a44, 0.05f), band = g.C(0x7a4458, 0.05f);
    for (int i = 0; i < 74; ++i) { const int h = 4 + i * 20 / 74 - (i > 66 ? (i - 66) * 2 : 0); p.Rect(x + i, y - h, 1, h, hull); p.Rect(x + i, y - h, 1, 1, wh); p.Rect(x + i, y - h + 2, 1, 1, band); if (H(i, 52) % 5 == 0) p.Rect(x + i, y - h + 4, 1, 3 + H(i, 53) % 6, rust); }      // the stern stands out of the water
    for (int i = 0; i < 40; ++i) { const int h = 9 + (i + 22) * 20 / 74; p.Rect(x + 24 + i, y - h - 7, 1, 9, wh); p.Rect(x + 24 + i, y - h - 8, 1, 1, dk); }
    for (int i = 0; i < 6; ++i) { const int u = x + 28 + i * 6, h = 9 + (i * 6 + 26) * 20 / 74; p.Rect(u, y - h - 4, 3, 3, (i == 3 && std::fmod(g.t, 11) < 7) || (g.a.dark > 0.45f && i == 1) ? 0xf6c98a : dk); }
    p.Rect(x + 40, y - 40, 9, 14, band); p.Rect(x + 40, y - 40, 9, 3, dk); p.Rect(x + 40, y - 35, 9, 2, wh); p.Line(x + 18, y - 15, x + 12, y - 38, dk); p.Line(x + 12, y - 38, x + 38, y - 33, Tint(dk, g.a.low, 0.3f)); p.Line(x + 12, y - 38, x + 1, y - 5, Tint(dk, g.a.low, 0.3f));
    for (int i = 0; i < 2; ++i) g.Gull(x + 6 + i * 50 + S(g.t * 0.3f + i) * 6, y - 42 - i * 3, g.t + i);
}
void Atoll(Tool& g) {
    Pen& p = g.p; const uint32_t sand = g.C(0xe6d3ae, 0.12f), green = g.C(0x62805a, 0.12f), palm = g.C(0x7a6248, 0.1f), leaf = g.C(0x55734f, 0.08f);
    p.Rect(0, g.surf - 3, 160, 3, Tint(g.a.sea, g.a.shine, 0.35f)); p.Rect(0, g.surf - 5, 160, 2, Tint(g.a.sea, g.a.low, 0.3f));
    for (const auto& [wx, w] : {std::pair{-10, 58}, {106, 44}, {190, 66}}) { const int x = g.X(wx, 0.2f); for (int i = 0; i < w; ++i) { const int h = R(S(i * 3.14f / w) * 5); p.Rect(x + i, g.surf - 4 - h / 2, 1, 2 + h / 2, sand); if (i > w / 4 && i < w * 3 / 4) p.Rect(x + i, g.surf - 5 - h / 2 - (H(i, 62) & 1), 1, 2, green); } for (int k = 0; k < 3; ++k) { const int tx = x + w / 4 + k * w / 5, th = 13 + H(k, wx + 70) % 7, lean = k - 1; for (int j = 0; j < th; ++j) p.Dot(tx + lean * j * j / (th * 3), g.surf - 6 - j, palm); const int hx = tx + lean * th / 3, hy = g.surf - 6 - th; for (int l = -2; l <= 2; ++l) for (int j = 0; j < 8; ++j) p.Dot(hx + l * j / 2 + (l < 0 ? -1 : 1) * (l ? j / 2 : 0), hy + j * j * (l ? 1 : 0) / 12 - (l ? 0 : j / 3) + R(S(g.t + k) * j / 9), leaf); } }
    { const int x = g.X(74, 0.28f); const uint32_t w = g.C(0x8a6a50, 0.05f), r = g.C(0xb49468, 0.05f); for (int u : {0, 7, 15}) p.Rect(x + u, g.surf - 8, 1, 8, w); p.Rect(x - 2, g.surf - 9, 20, 1, w); p.Rect(x, g.surf - 16, 16, 7, w); for (int j = 0; j < 6; ++j) p.Rect(x - 3 + j, g.surf - 17 - j, 22 - 2 * j, 1, r); p.Rect(x + 6, g.surf - 14, 4, 5, g.a.dark > 0.45f ? 0xf6c98a : Tint(w, 0x17151d, 0.4f)); }
}
void Jungle(Tool& g) {
    Pen& p = g.p; g.Ridge(0.07f, 37, 34, g.C(0x7f8c74, 0.55f), 71, 0, 2);
    for (int layer = 0; layer < 2; ++layer) { const fl d = 0.16f + layer * 0.12f; const uint32_t c = g.C(layer ? 0x3a4f3a : 0x54694c, 0.28f - layer * 0.2f), l = g.C(layer ? 0x5f7848 : 0x74875a, 0.28f - layer * 0.2f); for (int i = 0; i < 13; ++i) { const int x = g.X(i * 25 + H(i, 72 + layer) % 14 - 20, d), h = 21 - layer * 5 + H(i, 74 + layer) % 10; if (x < -20 || x > 180) continue; p.Rect(x - 1, g.surf - h, 3, h, Tint(c, 0x17151d, 0.25f)); Blob(p, x, g.surf - h, 7.4f, c); Blob(p, x - 7, g.surf - h + 5, 6.2f, c); Blob(p, x + 7, g.surf - h + 4, 6.8f, c); p.Rect(x - 5, g.surf - h - 7, 8, 1, l); p.Rect(x - 12, g.surf - h, 5, 1, l); p.Rect(x + 5, g.surf - h - 2, 5, 1, l); if (layer) for (int k = 0; k < 3; ++k) for (int j = 0, n = 5 + H(i, k) % 9; j < n; ++j) p.Dot(x - 7 + k * 6 + R(S(g.t * 0.8f + i + j * 0.2f) * j / 9), g.surf - h + 9 + j, l); } g.Ridge(d, 6 + layer * 2, 12, c, 76 + layer, 0, 2); }
    for (int i = 0; i < 2; ++i) { const fl f = std::fmod(g.t * 0.05f + i * 0.13f, 1.0f); g.Gull(-10 + f * 190, 14 + i * 4 + S(f * 20) * 2, g.t * 1.6f + i); }
}
void Ice(Tool& g) {
    Pen& p = g.p; const uint32_t c = g.C(0xe6eef2, 0.14f), d = g.C(0xa9c0cf, 0.14f), dd = g.C(0x7d9ab0, 0.12f);
    if (g.a.dark > 0.6f) for (int x = 0; x < 160; ++x) { const fl u = S(x * 0.05f + g.t * 0.15f) * 5 + S(x * 0.021f - g.t * 0.1f) * 6; const int y0 = 12 + R(u), h = 9 + R(S(x * 0.11f + g.t * 0.5f) * 5); for (int j = 0; j < h; ++j) { const int y = y0 + j; uint32_t& v = p.data[std::clamp(y, 0, 85) * 160 + x]; v = Tint(v & 0xffffff, 0x8fc4b0, 0.34f * g.a.dark * (1 - j / static_cast<fl>(h)) * ((x + y) & 1 ? 1 : 0.55f)) | kInk; } }      // the northern light
    g.Peaks(0.06f, 14, 50, g.C(0xb4c4d2, 0.4f), g.C(0xd6e0e8, 0.35f), 0, 81);
    for (const auto& [wx, w, h] : {std::tuple{6, 44, 21}, {92, 27, 13}, {140, 52, 30}, {236, 34, 16}, {300, 44, 24}}) { const int x = g.X(wx, 0.22f); if (x > 164 || x + w < -4) continue; for (int i = 0; i < w; ++i) { const fl q = i / static_cast<fl>(w); const int top = R(h * (q < 0.3f ? 0.45f + q * 1.8f : q < 0.62f ? 1 - (q - 0.3f) * 0.5f : 0.84f - (q - 0.62f) * 1.7f)) - (H(i / 3, wx) & 1); p.Rect(x + i, g.surf - top, 1, top, q < 0.42f ? c : d); if (q > 0.42f && (i + H(i, 5)) % 7 == 0) p.Rect(x + i, g.surf - top + 3, 1, top - 3, dd); p.Dot(x + i, g.surf - top, g.C(0xffffff, 0)); } p.Rect(x, g.surf - 1, w, 1, dd); }
    { const int x = g.X(60, 0.5f), y = g.surf - 1 + R(S(g.t) * 0.6f); p.Rect(x - 9, y - 1, 26, 2, c); p.Rect(x - 6, y + 1, 20, 1, d); const uint32_t s = g.C(0x6c6670, 0); p.Rect(x - 3, y - 4, 11, 3, s); p.Rect(x + 6, y - 6, 4, 4, s); p.Rect(x - 5, y - 3, 3, 1, s); p.Dot(x + 8, y - 5, 0x17151d); }      // somebody rests on a floe
}
void HighSea(Tool& g, bool trench) {
    Pen& p = g.p;
    if (!trench) {
        { const int x = R(150 - std::fmod(g.t * 0.9f, 220)); const uint32_t c = g.C(0x5b5765, 0.35f); p.Rect(x, g.surf - 3, 27, 3, c); for (int i = 0; i < 5; ++i) p.Rect(x + 2 + i * 4, g.surf - 5 - (H(i, 91) & 2), 3, 3 + (H(i, 91) & 2), g.C(i & 1 ? 0x7a5a5a : 0x5a6a70, 0.35f)); p.Rect(x + 22, g.surf - 8, 3, 5, c); if (g.a.dark > 0.45f) { p.Dot(x + 23, g.surf - 7, kWarm); p.Dot(x + 1, g.surf - 5, kWarm); } }      // a ship that goes somewhere else
        const fl f = std::fmod(g.t, 19); if (f < 3.4f) { const int x = g.X(126, 0.3f), up = R(S(f / 3.4f * 3.14f) * 10); const uint32_t c = g.C(0x4a5162, 0.12f); if (up > 1) { p.Rect(x, g.surf - up, 3, up, c); if (up > 5) { p.Rect(x - 5, g.surf - up - 2, 6, 2, c); p.Rect(x + 2, g.surf - up - 2, 6, 2, c); p.Rect(x - 7, g.surf - up - 3, 3, 1, c); p.Rect(x + 7, g.surf - up - 3, 3, 1, c); } } }      // a tail says goodbye
        for (int i = 0; i < 2; ++i) g.Gull(40 + i * 60 + S(g.t * 0.15f + i * 2) * 30, 14 + i * 6, g.t * 0.6f + i);
    } else {
        for (int i = 0; i < 7; ++i) { const int x = g.X(i * 44 + 10, 0.3f), y = g.surf + R(S(g.t * 1.1f + i) * 0.7f); const uint32_t c = g.C(0x4a4656, 0.12f); if (x < -6 || x > 166) continue; p.Rect(x - 2, y - 3, 5, 3, c); p.Rect(x, y - 9, 1, 6, c); const bool on = std::fmod(g.t + i * 0.35f, 2.5f) < 0.45f; p.Rect(x - 1, y - 11, 3, 2, on ? kWarm : Tint(c, kWarm, 0.25f)); }      // a row of buoys, one after the other
        g.Ridge(0.05f, 3, 80, g.C(0x5a5474, 0.55f), 99);
    }
}
void FarRock(Tool& g) {
    Pen& p = g.p; const int x = g.X(92, 0.3f); const uint32_t c = g.C(0x55505c, 0.08f), l = g.C(0x7b7680, 0.1f), d = g.C(0x3a3642, 0.06f);
    for (int i = 0; i < 62; ++i) { const fl q = i / 62.0f; const int h = R(17 * std::pow(S(q * 3.14f), 0.6f)) - static_cast<int>(H(i / 3, 95) % 3); p.Rect(x + i, g.surf - h, 1, std::max(0, h), H(i, 96) % 5 == 0 ? d : c); p.Dot(x + i, g.surf - h, l); }
    Tower(p, x + 31, g.surf - 14, g.a, true, g.t);
    for (int i = 0; i < 3; ++i) g.Gull(x + 10 + i * 22 + S(g.t * 0.4f + i * 2) * 14, 8 + i * 4 + S(g.t + i) * 2, g.t + i * 0.4f);
}
}  // namespace

int g_day_of_year = 0;
#if TIDE_POCKET
const Shore& ShoreOf(int) { static constexpr Shore none{0, 0, nullptr}; return none; }      // the shores abroad (lands.cc) stay at home
#endif
void SetDay(int day) { g_day_of_year = day; }
Air AirAt(int minute, int sky, int water) {
    const int place = kWaters[water].scene; static constexpr uint32_t kDeep[4][2] = {{0x1f6f86, 0xa0a89a}, {0x1d3a52, 0x8490a8}, {0x27445c, 0x9a94a0}, {0x4c7f96, 0xc4bcb4}}; const int deep = DeepOf(water); const uint32_t sea = deep >= 0 ? kDeep[deep][0] : water < kPlaces ? kSea[place] : ShoreOf(water).sea, haze = deep >= 0 ? kDeep[deep][1] : water < kPlaces ? kHaze[place] : ShoreOf(water).haze;
    fl day = LightOf(minute); if (const fl lat = std::fabs(kWaters[water].lat); lat > 66) { const int q = (g_day_of_year / kSeasonDays + (kWaters[water].lat < 0 ? 2 : 0)) % 4; if (q == kSummer) day = day > 0.79f ? 0.79f : day < 0.1f ? 0.1f : day; else if (q == kWinter) day = day < 0.8f ? 0.86f + 0.06f * std::sin(day * 4) : day; }      // beyond the circle: a summer without night, a winter without day
    const Tones L = Light(day); Air a; static_cast<Tones&>(a) = L; a.day = day; a.sky = sky; a.dark = Sat((day - 0.78f) / 0.16f) + Sat((0.07f - day) / 0.07f) * 0.6f;
    const fl grey = sky == kCloud ? 0.3f : sky == kRainy ? 0.62f : sky == kFoggy ? 0.55f : sky == kStormy ? 0.82f : sky == kSnowy ? 0.5f : 0, bright = Sat(1 - a.dark * 0.8f);
    const uint32_t g = Tint(0x26242f, sky == kStormy ? 0x55525e : sky == kSnowy ? 0xa9abb4 : sky == kFoggy ? 0xa8a5a8 : 0x7d7a82, bright);
    auto c = [&](uint32_t v, fl k) { return Tint(v, g, grey * k); }; a.top = c(a.top, 1); a.mid = c(a.mid, 1); a.low = Tint(c(a.low, 0.8f), haze, 0.12f * bright); a.back = Tint(c(a.back, 0.45f), haze, 0.1f); a.far = c(a.far, 0.7f); a.edge = c(a.edge, 0.7f); a.shine = c(a.shine, 0.5f);
    a.haze = Tint(a.low, haze, 0.3f); a.sea = Tint(Tint(a.back, sea, 0.68f), 0x10131f, a.dark * 0.24f + (sky == kStormy ? 0.15f : 0)); a.deep = Tint(a.sea, 0x080a12, deep == 1 || deep == 2 ? 0.7f : place == kTrench ? 0.92f : place == kBlueWater ? 0.72f : 0.58f); a.foam = Tint(a.sea, a.shine, 0.62f);
    if (sky == kFoggy) a.sea = Tint(a.sea, a.low, 0.25f);
    return a;
}
void Heaven(Pen& p, const Air& a, int to, fl t, int moon, int minute, int shift) {
    if (to <= 0) return;
    extra::Sky(p, a, to); Stars(p, a.top, to - 4, a.dark * (a.sky == kClear ? 1 : a.sky == kCloud || a.sky == kSnowy ? 0.5f : 0), t);
    const bool veiled = a.sky >= kRainy && a.sky != kSnowy;
    const bool high = minute > 5 * 60 && minute < 19 * 60 + 40; if (high && a.dark > 0.5f && a.day > 0.8f && minute > 6 * 60 && minute < 17 * 60) minute = 0; else if (!high && a.day < 0.8f && a.day > 0.09f && (minute >= 20 * 60 || minute < 4 * 60 + 20)) minute = minute > 720 ? 18 * 60 + 40 : 5 * 60 + 40;      // polar night and midnight sun
    if (minute > 5 * 60 && minute < 19 * 60 + 40 && !veiled) { const fl q = (minute - 300) / 880.0f; const int x = R(16 + 128 * q) - shift / 12, y = R(to - 4 - S(q * 3.14f) * (to - 13)); const fl r = 5.4f + (q < 0.12f || q > 0.86f ? 1.6f : 0); const uint32_t c = Tint(q < 0.1f || q > 0.84f ? 0xf0a27c : 0xfffaf0, a.low, a.sky == kClear ? 0 : 0.4f); for (int j = -R(r); j <= R(r); ++j) if (y + j < to) { const int w = R(std::sqrt(std::max(0.0f, r * r - j * j))); p.Rect(x - w, y + j, 2 * w + 1, 1, c); } }
    if ((minute > 19 * 60 + 30 || minute < 4 * 60 + 40) && !veiled) { const fl q = ((minute < 720 ? minute + 1440 : minute) - 1170) / 560.0f; const int x = R(20 + 120 * q) - shift / 14, y = R(18 - S(q * 3.14f) * 8); Blob(p, x, y, 6.4, Tint(a.top, kWarm, 0.14f)); for (int j = -5; j <= 5; ++j) { const fl w = std::sqrt(27.0f - j * j), k = std::cos(moon * 0.785f) * w; for (int i = -5; i <= 5; ++i) if (std::fabs(static_cast<fl>(i)) <= w && (moon <= 4 ? i > k - 0.01f : i < -k + 0.01f)) p.Dot(x + i, y + j, (i == -2 || i == -1) && (j == -2 || j == -1) ? 0xe8d9b4 : j == 1 && (i == 1 || i == 2) ? 0xe8d9b4 : 0xfff3d6); } }
    // clouds: flat below, one behind the other
    const int n = a.sky == kClear ? 2 : a.sky == kFoggy ? 0 : 6; const uint32_t c = Tint(Tint(a.low, 0xffffff, 0.35f), a.top, a.sky == kStormy ? 0.75f : a.sky == kRainy ? 0.55f : a.dark * 0.62f + 0.1f), d = Tint(c, a.top, 0.35f);
    for (int i = 0; i < n; ++i) { const int w = 22 + H(i, 101) % 26, y = 4 + H(i, 102) % std::max(4, to * 5 / 10); const int x = static_cast<int>(std::fmod(H(i, 103) % 230 + t * (1 + (i & 1)) * (a.sky == kStormy ? 5 : 1.1f), 230.0f)) - 50 - shift / 10; p.Rect(x, y + 4, w, 2, c); p.Rect(x + w / 6, y + 2, w * 3 / 5, 2, c); p.Rect(x + w / 4, y, w / 3, 2, c); p.Rect(x + 3, y + 6, w - 8, 1, d); p.Rect(x + w / 2, y + 3, w / 4, 1, d); }
}
void Backdrop(Pen& p, const Air& a, int place, int cam, int surf, fl t) {
    if (surf < 2) return;
    Tool g{p, a, cam, surf, t};
    if (const int deep = DeepOf(place); deep >= 0) {      // out at sea: nothing stands there. Over the hole the reef makes a pale ring; in the calm the sky lies in the water
        HighSea(g, false); if (!deep) for (int i = 0; i < 9; ++i) { const int x = i * 23 - cam % 23 - 8; p.Rect(x, surf - 1, 9 + H(i + cam / 23, 175) % 9, 1, Tint(0xdfe9d8, a.low, 0.25f)); }
        return;
    }
    if constexpr (kPocket && kPocketWaters == 1) Town(g); else if (place >= kPlaces) ShoreOf(place).draw(g); else switch (place) {
        case kPier: Town(g); break; case kReed: Lake(g); break; case kBrook: Brook(g); break; case kMangrove: Mangrove(g); break; case kKelp: Kelp(g); break; case kFerry: Wreck(g); break;
        case kReef: Atoll(g); break; case kRain: Jungle(g); break; case kIceEdge: Ice(g); break; case kBlueWater: HighSea(g, false); break; case kTrench: HighSea(g, true); break; default: FarRock(g); break;
    }
    if (a.sky == kFoggy || a.sky == kRainy || a.sky == kStormy) for (int y = 0; y < surf; ++y) { const int k = y * 4 / std::max(1, surf); for (int x = (y * 3) & 3; x < 160; x += a.sky == kFoggy ? 2 : 4 - k / 2) if (a.sky == kFoggy || (y & 1)) p.Dot(x, y, Tint(a.low, a.mid, 0.5f)); }
}
namespace { fl Swell(const Air& a, int place) { return a.sky == kStormy ? 2.2f : a.sky == kRainy ? 1.1f : place == kBlueWater || place == kFarLight ? 1.2f : place == kReed || place == kMangrove || place == kRain ? 0.5f : 0.8f; } }
void UnderWater(Pen& p, const Air& a, int water, int cam, int surf, int layers, fl t) {
    const int place = kWaters[water].scene;
    const int bed = surf + layers * kLayer + 2, H0 = 86;
    for (int y = std::max(0, surf); y < std::min(H0, bed + 14); ++y) p.Rect(0, y, 160, 1, Tint(a.sea, a.deep, Sat((y - surf) / static_cast<fl>(place == kTrench ? 70 : std::max(48, bed - surf)))));
    // light falls in from above by day
    if (a.dark < 0.5f && surf > -30 && a.sky != kStormy && place != kTrench) for (int i = 0; i < 5; ++i) { const int x0 = static_cast<int>(H(i, 111) % 190) - cam % 190 + (cam % 190 > static_cast<int>(H(i, 111) % 190) + 20 ? 190 : 0), w = 5 + H(i, 112) % 7; const fl k = 0.10f + 0.05f * S(t * 0.6f + i); for (int j = 1; j < 40; ++j) { const int y = surf + j; if (y < 0 || y >= H0) continue; const int part = Part(k * (1 - j / 40.0f)); for (int u = 0; u < w; ++u) { const int x = x0 + j / 2 + u; if (x >= 0 && x < 160 && ((x + y) & 1)) { uint32_t& v = p.data[y * 160 + x]; v = TintBy(v & 0xffffff, a.shine, part) | kInk; } } } }
    // the ground, and what grows or lies there
    const uint32_t ground = Tint(place == kReef || place == kPier ? 0x9a8a70 : place == kIceEdge ? 0x4c5a68 : place == kTrench ? 0x25212e : place == kBrook ? 0x6a6a6c : 0x5c5444, a.deep, 0.55f), gl = Tint(ground, a.shine, 0.16f), gd = Tint(ground, 0x080a10, 0.35f);
    auto wx = [&](int x) { return x + cam; };
    if (place != kBlueWater) for (int x = 0; x < 160; ++x) { const int w = wx(x), h = R(S(w * 0.07f) * 1.5f + S(w * 0.023f + 1) * 2); const int y = bed - h; if (y < H0) { p.Rect(x, y, 1, H0 - y + 6, ground); p.Dot(x, y, gl); if (H(w, 113) % 9 == 0) p.Dot(x, y + 2 + H(w, 114) % 4, gd); } }
    for (int k = cam / 14 - 2; k < (cam + 160) / 14 + 2; ++k) {
        const int x = k * 14 + H(k, 115) % 10 - cam, y = bed + 1, kind = H(k, 116) % 10; if (y > H0 + 34) break; const fl s = t * 1.1f + k;
        auto weed = [&](int h, uint32_t c, int wide) { c = Tint(c, a.deep, 0.35f); for (int j = 0; j < h; ++j) { const int u = x + R(S(s + j * 0.22f) * j * 0.11f); p.Dot(u, y - j, c); if (wide && j % 3 == 1) { p.Rect(u + (j % 6 < 3 ? 1 : -wide), y - j, wide, 1, c); } } };
        switch (place) {
            case kPier: if (kind < 4) weed(6 + kind * 2, 0x55704c, 1); else if (kind == 4) { p.Rect(x, y - 4, 5, 5, gd); p.Rect(x + 1, y - 5, 3, 1, gl); } else if (kind == 5) Hoop(p, x, y - 2, 4, gd); break;
            case kReed: if (kind < 6) weed(9 + kind * 4, kind & 1 ? 0x6a7a44 : 0x4f6340, 2); else if (kind == 6) { p.Rect(x - 5, y - 3, 14, 3, Tint(0x5a4434, a.deep, 0.3f)); p.Rect(x - 2, y - 6, 2, 4, Tint(0x5a4434, a.deep, 0.3f)); } break;
            case kBrook: { const int w = 5 + kind; for (int j = 0; j < w * 2 / 3; ++j) { const int q = j < 2 ? 2 - j : 0; p.Rect(x + q, y - w * 2 / 3 + j, w + 3 - 2 * q, 1, j < 2 ? gl : kind & 1 ? ground : gd); } break; }
            case kMangrove: if (kind < 6) for (int j = 0; j < 50; ++j) p.Rect(x + R(S(j * 0.12f + k) * 3), surf + 1 + j, 1 + (j < 20), 1, Tint(0x4c4234, a.deep, Sat(0.2f + j / 60.0f))); else weed(7, 0x5e6e44, 1); break;
            case kKelp: if (kind < 7) weed(30 + kind * 7, kind & 1 ? 0x6d7440 : 0x57683c, 3); break;
            case kFerry: if (k >= 6 && k < 22) { const int h = 14 - (k > 18 ? (k - 18) * 3 : 0); p.Rect(k * 14 - cam, y - h, 14, h + 1, Tint(0x54495a, a.deep, 0.45f)); p.Rect(k * 14 - cam, y - h, 14, 1, Tint(0x8a7a7a, a.deep, 0.4f)); if (k % 2 == 0) { const bool on = H(k, 117) % 3 == 0 && std::fmod(t + k, 13) < 9; p.Rect(k * 14 - cam + 5, y - h + 4, 4, 4, on ? Tint(kWarm, a.deep, 0.35f) : Tint(0x1a1622, a.deep, 0.3f)); } if (k % 3 == 0) p.Rect(k * 14 - cam + 2, y - h - 9, 1, 9, Tint(0x54495a, a.deep, 0.45f)); } else if (kind < 3) weed(8, 0x4c6460, 1); break;
            case kReef: { static constexpr uint32_t c[] = {0xc46a5e, 0xd59aa0, 0xdda54c, 0x8b7192, 0x5f9c9a, 0xecb68e}; const uint32_t v = Tint(c[kind % 6], a.deep, 0.3f), v2 = Tint(v, a.shine, 0.2f); if (kind % 3 == 0) { for (int b = -3; b <= 3; ++b) for (int j = 0; j < 9 - std::abs(b); ++j) p.Dot(x + 4 + b * (j + 2) / 5, y - j, v); } else if (kind % 3 == 1) { Blob(p, x + 4, y, 5, v); p.Rect(x + 1, y - 4, 4, 1, v2); for (int j = 0; j < 4; ++j) p.Dot(x + 1 + j * 2, y - 2, Tint(v, a.deep, 0.35f)); } else { p.Rect(x + 3, y - 7, 2, 8, v); p.Rect(x - 2, y - 9, 12, 2, v); p.Rect(x - 1, y - 10, 10, 1, v2); } break; }
            case kRain: if (kind < 3) for (int j = 0; j < 34; ++j) p.Rect(x + R(S(j * 0.1f + k) * 4), y - j, 2, 1, Tint(0x4a3c2c, a.deep, 0.3f)); else if (kind < 7) weed(12 + kind, 0x5e7440, 2); else { p.Rect(x, y - 2, 4, 1, Tint(0x9a6a3c, a.deep, 0.4f)); p.Rect(x + 5, y - 1, 3, 1, Tint(0x7a5a34, a.deep, 0.4f)); } break;
            case kIceEdge: { const int h = 5 + kind * 2; if (surf > -26) for (int j = 0; j < h; ++j) p.Rect(x + j / 3, surf + j, std::max(1, 13 - j * 2 / 3), 1, Tint(j < 2 ? 0xe6eef2 : 0xa9c4d4, a.sea, Sat(0.25f + j / 26.0f + a.dark * 0.3f))); if (kind < 3) { p.Rect(x, y - 3, 6, 3, gd); p.Dot(x + 2, y - 4, Tint(0xc46a5e, a.deep, 0.4f)); } break; }
            case kTrench: if (kind < 2) { for (int j = 0; j < 10; ++j) p.Rect(x - j / 4, y - 10 + j, 4 + j / 2, 1, gd); for (int j = 0; j < 14; ++j) p.Dot(x + 2 + R(S(s * 2 + j * 0.5f) * j * 0.2f), y - 11 - j, Tint(0x8a7a8c, a.deep, 0.4f + j * 0.04f)); } else if (kind == 2) { for (int j = 0; j < 5; ++j) Hoop(p, x + j * 5, y, 5, Tint(0xbcb4a8, a.deep, 0.5f), 3.3, 6.1); p.Rect(x - 4, y - 4, 28, 1, Tint(0xbcb4a8, a.deep, 0.5f)); } break;
            case kFarLight: if (kind < 4) { p.Rect(x, y - 4 - kind, 9, 6 + kind, gd); p.Rect(x + 1, y - 5 - kind, 7, 1, gl); } else if (kind < 7) weed(10 + kind, 0x4c5a50, 1); break;
            default: break;
        }
    }
    if (const int d = DeepOf(water); !d) {      // under the sill of the hole: stones that hang, as long as a cave had time to make them
        const int sill = surf + 2 * kLayer - 6; for (int i = (cam - 20) / 9; i < (cam + 180) / 9; ++i) { const int x = i * 9 + H(i, 176) % 5 - cam, h = 5 + H(i, 177) % 22; if (H(i, 178) % 5 == 0) continue; for (int j = 0; j < h && sill + j < H0; ++j) if (sill + j >= 0) { const int w = std::max(1, (h - j) * 5 / h); p.Rect(x - w / 2, sill + j, w, 1, Tint(j & 3 ? 0xa08c74 : 0xc0ac90, a.deep, 0.25f)); } } if (sill >= 0) for (int x = 0; x < 160; ++x) p.Rect(x, sill - 2 - (H(wx(x) / 5, 179) & 1), 1, 5, Tint(0xb09a7e, a.deep, 0.3f));
    }
    // small lights and drifting things
    const int specks = place == kTrench ? 26 : 12; for (int i = 0; i < specks; ++i) { const fl vy = place == kTrench ? -1.6f : 1.2f; const int x = (static_cast<int>(H(i, 121) % 400) - cam + R(S(t * 0.3f + i) * 5) + 800) % 200 - 20; const int span = layers * kLayer; const int y = surf + 5 + static_cast<int>(std::fmod(H(i, 122) % 997 + t * vy + 5000, static_cast<fl>(std::max(10, span - 6)))); if (x < 0 || x >= 160 || y < std::max(0, surf + 2) || y >= H0) continue; const uint32_t v = p.data[y * 160 + x] & 0xffffff; if (place == kTrench && y - surf > 44) p.Dot(x, y, Tint(v, i & 1 ? 0x9be0d0 : kWarm, 0.3f + 0.3f * S(t * 1.3f + i))); else p.Dot(x, y, Tint(v, a.shine, 0.16f)); }
}
// The ground of the salt well and of the whale fall. Painted after the haze of the water: the lamp on the line shows it, and only from near.
void Ground(Pen& p, const Air& a, int water, int cam, int surf, int layers, fl t) {
    const int d = DeepOf(water), bed = surf + layers * kLayer + 2, H0 = 86; if (bed > H0 + 34) return; auto wx = [&](int x) { return x + cam; };
    if (d == 1) {      // the lake on the ground of the sea: heavier water, with a shore, a skin of its own and mist over it
        const int top = bed - 9; for (int x = 0; x < 160 && top < H0; ++x) {
            const int w = wx(x), at = ((w % 260) + 260) % 260 - 130; const fl shore = 12 + 9 * S(w * 0.021f) + 5 * S(w * 0.057f + 2), low = 9 - std::min(9.0f, shore - (std::abs(at) - 96) * 0.5f); if (low > 9) continue; const uint32_t skin = Tint(0xc4e6e0, a.deep, 0.12f + 0.2f * S(w * 0.2f + t * 0.8f));
            for (int y = std::max(top, 0); y < std::min(H0, bed + 6); ++y) { if (y - top > 9 - low) break; p.Dot(x, y, y == top ? skin : Tint(0x4f8f8c, a.deep, 0.2f + (y - top) * 0.05f)); }
        }
        for (int i = 0; i < 26; ++i) { const int x = (static_cast<int>(H(i, 171) % 400) - cam + R(t * (1 + i % 3)) + 8000) % 200 - 20, y = top - 1 - i % 4; if (y > 0 && y < H0) p.Rect(x, y, 5 + i % 7, 1, Tint(0x7fa6a8, a.deep, 0.6f)); }
    } else if (d == 2) {      // the whale: a spine of a hundred and fifty pixels, its ribs, the skull; small lamps have moved in
        const uint32_t bone = Tint(0xe6dfd0, a.deep, 0.16f), old = Tint(0x9a9488, a.deep, 0.3f); const int x0 = 96 - cam, y0 = bed - 20; for (int i = 0; i < 26; ++i) { const int x = x0 + i * 6, y = y0 + R(6 * S(i * 0.12f) + i * 0.25f); p.Rect(x, y, 5, 3, bone); p.Rect(x + 1, y + 3, 3, 1, old); if (i > 3 && i < 17) { const int h = 20 - std::abs(i - 9); for (int j = 0; j < h; ++j) { const int u = x + R(std::sin(j * kPiF / h) * 5); if (y + j < H0) p.Rect(u, y + j, j < h / 2 ? 2 : 1, 1, i & 1 ? bone : old); } } }
        for (int j = 0; j < 14; ++j) p.Rect(x0 - 34 + j * 2, y0 - 2 + j - (j > 9 ? j - 9 : 0), 34 - j, 1, j < 3 ? bone : old); p.Rect(x0 - 12, y0 + 3, 4, 3, a.deep); for (int i = 0; i < 9; ++i) if (std::fmod(t * 0.5f + i * 0.37f, 1.0f) < 0.7f) p.Dot(x0 + 8 + i * 15, y0 + 10 + H(i, 173) % 9, 0x9be0d0);
    }
}
// Below the sill of the blue hole there is no light but the one on the line.
void Hollow(Pen& p, int surf, int x, int y) {
    const int from = std::max(0, surf + 2 * kLayer - 6); for (int j = from; j < 86; ++j) { const int k = std::min(12, j - from); for (int i = 0; i < 160; ++i) { const int d = (i - x) * (i - x) + (j - y) * (j - y) * 5 / 4; int q = 18 * k; if (d < 1500) q = q * d / 1500; uint32_t& c = p.data[j * 160 + i]; const uint32_t o = 256 - q; c = (c & 0xff000000) | ((c >> 16 & 255) * o >> 8) << 16 | ((c >> 8 & 255) * o >> 8) << 8 | ((c & 255) * o >> 8); } }
}
void Skin(Pen& p, const Air& a, int water, int cam, int surf, fl t) {
    const int place = kWaters[water].scene;
    if (DeepOf(water) == 3) {      // the calm: the sky once more, upside down and a little darker
        for (int y = 0; y < 26 && surf + y < 86; ++y) if (surf + y >= 0 && surf - 1 - y * 3 / 2 >= 0) { const fl k = 0.3f + y * 0.026f; const uint32_t* from = p.data + (surf - 1 - y * 3 / 2) * 160; for (int x = 0; x < 160; ++x) { uint32_t& c = p.data[(surf + y) * 160 + x]; c = Tint(from[x] & 0xffffff, c & 0xffffff, Sat(k)) | kInk; } }
        if (surf >= 0) p.Rect(0, surf, 160, 1, Tint(a.sea, a.low, 0.55f)); return;
    }
    if (surf < -2) return; const fl amp = Swell(a, place); const uint32_t low = Tint(a.sea, a.haze, 0.35f), edge = Tint(a.sea, a.foam, 0.55f);
    for (int x = 0; x < 160; ++x) { const fl w = S((x + cam) * 0.13f + t * 1.7f) + 0.6f * S((x + cam) * 0.29f - t * 1.1f); const int h = R(w * amp * 0.6f); if (h > 0) p.Rect(x, surf - h, 1, h, a.sea); else if (h < 0 && surf > 0) p.Rect(x, surf, 1, -h, low); const int y = surf - h; if (y >= 0 && y < 86) p.Dot(x, y, w > 0.4f ? a.foam : edge); if (amp > 1.5f && w > 1.1f && y > 0) p.Dot(x, y - 1, 0xe8ecee); }
}
void Weather(Pen& p, const Air& a, fl t, int wind, int floor) {
    if (a.sky == kRainy || a.sky == kStormy) { const int n = a.sky == kStormy ? 34 : 20; const uint32_t c = Tint(a.low, 0xe8eef6, 0.4f); for (int i = 0; i < n; ++i) { const fl sp = 150 + H(i, 131) % 60; const int y = static_cast<int>(std::fmod(H(i, 132) % 100 + t * sp, 100.0f)) - 8, x = (static_cast<int>(H(i, 133) % 200 + y * (wind + (a.sky == kStormy ? 2 : 0)) / 3) % 180 + 180) % 180 - 10; if (y > floor) { if (y < floor + 6) { p.Dot(x - 1, floor, c); p.Dot(x + 1, floor, c); } continue; } p.Rect(x, y, 1, 3, c); if (a.sky == kStormy) p.Dot(x - 1, y + 3, c); } }
    if (a.sky == kSnowy) for (int i = 0; i < 34; ++i) { const int y = static_cast<int>(std::fmod(H(i, 134) % 100 + t * (13 + H(i, 135) % 12), 96.0f)) - 6, x = (R(H(i, 136) % 190 + S(t * 0.9f + i) * 6 + y * wind * 0.15f) % 180 + 180) % 180 - 10; if (y <= floor) p.Rect(x, y, 1 + (i % 7 == 0), 1 + (i % 7 == 0), i & 1 ? 0xfbf9f6 : 0xd6dce4); }
    if (a.sky == kFoggy) for (int k = 0; k < 4; ++k) { const int y = 16 + k * 9, x0 = R(S(t * 0.12f + k * 2) * 40) - 60; for (int j = 0; j < 7 && y + j < floor; ++j) for (int x = x0 + (j & 1) + (j < 2 || j > 4 ? 14 : 0) + k * 30; x < x0 + 190 - k * 12; x += j == 3 ? 1 : 2) if (x >= 0 && x < 160 && y + j < 86) { uint32_t& v = p.data[(y + j) * 160 + x]; v = Tint(v & 0xffffff, a.low, 0.5f) | kInk; } }
}

// ---- boats, and where one stands ----
void Boat(Pen& p, int boat, int x, int y, fl t, const Air& a, bool lit) {      // x: the middle; the deck is 7 rows above the water
    auto c = [&](uint32_t v) { return Tint(v, a.back, 0.18f + 0.14f * a.dark); };
    struct Kind { int len, high; uint32_t hull, band, deck; }; static constexpr Kind k[6] = {{0, 0, 0, 0, 0}, {44, 7, 0x8a6248, 0xb98a66, 0xd0a47c}, {52, 8, 0xd8cfc0, 0x5f757a, 0xb98a66}, {66, 9, 0x55656e, 0xd8cfc0, 0xb98a66}, {80, 10, 0x8d3751, 0xf1e8d8, 0xb9a898}, {84, 11, 0x7a3148, 0x3a3642, 0xb9a898}};
    const Kind& b = k[std::clamp(boat, 1, 5)]; const int l = x - b.len / 2;
    auto win = [&](int u, int v, int w, int h) { p.Rect(u, v, w, h, lit ? 0xf6c98a : c(0x3a3a48)); if (lit) p.Rect(u, v, w, 1, 0xffe2b0); };
    if (boat == 2) { const int m = x - 8; p.Rect(m, y - 40, 2, 34, c(0x8a6248)); for (int j = 0; j < 27; ++j) { const int w = 2 + j * 15 / 27 + R(S(t * 1.2f + j * 0.12f)); p.Rect(m - w, y - 38 + j, w, 1, c(j > 12 && j < 16 ? 0x8d5a6a : 0xf1e8d8)); } p.Rect(m - 18, y - 11, 20, 1, c(0x8a6248)); p.Line(m + 1, y - 40, l + b.len - 2, y - b.high, c(0x6b5a50)); }
    if (boat == 3) { p.Rect(l + 8, y - 22, 21, 14, c(0xe4dccc)); p.Rect(l + 6, y - 24, 25, 2, c(0x5f757a)); win(l + 11, y - 19, 6, 5); win(l + 20, y - 19, 6, 5); p.Rect(l + 12, y - 33, 4, 9, c(0x4d4654)); p.Rect(l + 12, y - 33, 4, 2, c(0x8d5a6a)); for (int i = 0; i < 4; ++i) { const fl f = std::fmod(t * 0.5f + i * 0.25f, 1.0f); Blob(p, l + 12 - f * 14, y - 36 - f * 9, 1 + f * 2, Tint(a.mid, 0xb8b2b8, 0.5f * (1 - f))); } p.Rect(l + 34, y - 28, 1, 20, c(0x6b5a50)); }
    if (boat >= 4) { p.Rect(l + 6, y - 20, 30, 11, c(0xf1e8d8)); p.Rect(l + 5, y - 21, 32, 1, c(0x4d4654)); win(l + 9, y - 17, 4, 4); win(l + 16, y - 17, 4, 4); win(l + 29, y - 17, 4, 4); const int m = l + 23; for (int j = 0; j < 22; ++j) { const int w = 2 + j / 8; p.Rect(m - w, y - 43 + j, 2 * w + 1, 1, c(j / 5 & 1 ? 0xf1e8d8 : 0x8d3751)); } p.Rect(m - 4, y - 44, 9, 1, c(0x3a3642)); p.Rect(m - 2, y - 50, 5, 6, kWarm); p.Rect(m - 1, y - 49, 3, 4, 0xfffbe8); p.Rect(m - 3, y - 51, 7, 1, c(0x3a3642)); p.Rect(m - 1, y - 53, 3, 2, c(0x3a3642)); if (a.dark > 0.3f) Hoop(p, m, y - 47, 8 + S(t * 2), Tint(a.top, kWarm, 0.3f)); }
    for (int j = 0; j < b.high + 2; ++j) {      // the hull: a raised bow on the right, water at y
        const int in = j < 2 ? 0 : (j - 1) * (j - 1) / (boat == 1 ? 7 : 11), bow = boat == 5 ? (b.high - j) * 2 / 3 : 0; const int y1 = y - b.high + j; const uint32_t v = j == 0 ? b.deck : j == 2 || (boat > 2 && j == 3) ? b.band : b.hull;
        p.Rect(l + in, y1, b.len - 2 * in + bow, 1, y1 > y ? Tint(c(v), a.sea, 0.6f) : c(v)); if (j < 3) p.Rect(l + b.len - 6 + bow, y1 - 2, 6 + (2 - j), 1, c(v)); if (j == b.high - 1) p.Rect(l + in, y1, b.len - 2 * in, 1, Tint(c(b.hull), 0x17151d, 0.3f));
    }
    if (boat == 1) { p.Rect(l + 8, y - 6, 6, 1, c(0x6b4c3a)); p.Line(l + 4, y - 8, l - 6, y + 1, c(0xb98a66)); }
    if (boat >= 3) for (int i = 0; i < 3; ++i) Hoop(p, l + 14 + i * 17, y - b.high + 6, 1.6, Tint(c(b.hull), 0x17151d, 0.4f));
    if (lit && boat <= 2) { p.Rect(l + 3, y - 13, 1, 6, c(0x4a3630)); p.Rect(l + 1, y - 17, 5, 5, kWarm); p.Rect(l + 2, y - 16, 3, 3, 0xfffbe8); p.Rect(l + 1, y - 18, 5, 1, c(0x4a3630)); }
    if (lit) for (int j = 1; j < 9; j += 2) p.Rect(x - b.len / 3 + R(S(t * 2 + j)), y + j, b.len * 2 / 3 - j * 3, 1, Tint(a.sea, kWarm, 0.3f - j * 0.03f));
}
void Bank(Pen& p, const Air& a, int water, int cam, int surf) {
    const int place = kWaters[water].scene;
    auto c = [&](uint32_t v) { return Tint(v, a.back, 0.22f + 0.16f * a.dark); }; const int o = -cam;
    if (place == kPier) {
        const uint32_t wood = c(0x8a6248), top = Tint(c(0xb98a66), a.low, 0.15f), dark = c(0x4a342c); for (int x : {-6, 14, 36}) { p.Rect(o + x, surf - 7, 4, 86, wood); p.Rect(o + x, surf - 7, 1, 86, top); p.Rect(o + x + 3, surf - 7, 1, 86, dark); for (int j = 4; j < 60; j += 9) p.Rect(o + x - 1, surf + j, 6, 2, Tint(0x55664c, a.deep, 0.3f)); }
        p.Rect(o - 20, surf - 11, 64, 5, wood); p.Rect(o - 20, surf - 11, 64, 1, top); p.Rect(o - 20, surf - 7, 64, 1, dark); for (int x = -16; x < 44; x += 8) p.Rect(o + x, surf - 10, 1, 3, dark);
        p.Rect(o + 3, surf - 28, 1, 17, dark); p.Rect(o + 1, surf - 33, 5, 5, a.dark > 0.2f ? kWarm : c(0xcfc4b0)); p.Rect(o, surf - 34, 7, 1, dark); p.Rect(o + 1, surf - 28, 5, 1, dark);
    } else {
        const uint32_t earth = c(place == kBrook ? 0x74726f : 0x6a5a44), top = c(place == kBrook ? 0x9a9894 : 0x7c8a50), dark = c(place == kBrook ? 0x504e52 : 0x463a30);
        for (int x = 0; x < 48; ++x) { const int h = x < 40 ? 9 : 9 - (x - 40), d = x > 34 ? (x - 34) * 5 : 0; const int k = H(x / 5, 141) % 2; p.Rect(o + x - 4, surf - h - k, 1, 90 - d, earth); p.Rect(o + x - 4, surf - h - k, 1, 2, top); if (H(x, 142) % 6 == 0) p.Rect(o + x - 4, surf - h + 5 + H(x, 143) % 40, 2, 1, dark); }
        if (place == kReed) { Tool r{p, a, cam, surf, std::fmod(cam * 0.01f, 6.0f)}; Reeds(r, -1, 3, 1, 26); }
        if (place == kBrook) { p.Rect(o + 40, surf - 3, 14, 5, dark); p.Rect(o + 41, surf - 4, 11, 1, top); }
        if (a.dark > 0.3f) { p.Rect(o + 4, surf - 11 - 4, 1, 5, dark); p.Rect(o + 2, surf - 20, 5, 5, kWarm); p.Rect(o + 3, surf - 19, 3, 3, 0xfffbe8); p.Rect(o + 2, surf - 21, 5, 1, dark); }
    }
}
void Tower(Pen& p, int x, int y, const Air& a, bool lamp, fl t) {      // 31 high; the lamp turns
    auto c = [&](uint32_t v) { return Tint(v, a.back, 0.2f + 0.2f * a.dark); }; const fl turn = std::fmod(t * 0.35f, 1.0f) * 6.283f, look = std::cos(turn);
    if (lamp && a.dark > 0.25f) for (int s = 0; s < 2; ++s) { const fl dir = s ? -look : look; if (std::fabs(dir) < 0.12f) continue; const int n = R(std::fabs(dir) * 74); for (int i = 4; i < n; ++i) { const int w = 1 + i / 11, u = x + (dir > 0 ? i : -i); if (u < 0 || u >= p.w) continue; for (int v = -w; v <= w; ++v) { const int q = y - 27 + v; if (q < 0 || q >= p.h || ((u + q) & 1)) continue; uint32_t& d = p.data[q * p.w + u]; d = Tint(d & 0xffffff, kWarm, 0.34f * a.dark * (1 - i / static_cast<fl>(n + 6))) | kInk; } } }
    for (int j = 0; j < 23; ++j) { const int w = 3 + j / 9; const uint32_t v = j / 5 & 1 ? 0x8d5a6a : 0xf1e8d8; p.Rect(x - w, y - 23 + j, 2 * w + 1, 1, c(v)); p.Rect(x + w - 1, y - 23 + j, 2, 1, Tint(c(v), 0x17151d, 0.2f)); }
    p.Rect(x - 5, y - 24, 11, 1, c(0x3a3642)); p.Rect(x - 3, y - 30, 7, 6, lamp ? (std::fabs(look) > 0.8f ? 0xfffbe8 : kWarm) : c(0x5a5560)); p.Rect(x - 3, y - 30, 1, 6, c(0x3a3642)); p.Rect(x + 3, y - 30, 1, 6, c(0x3a3642)); p.Rect(x - 4, y - 31, 9, 1, c(0x3a3642)); p.Rect(x - 2, y - 33, 5, 2, c(0x3a3642)); p.Rect(x, y - 35, 1, 2, c(0x3a3642));
    p.Rect(x - 1, y - 5, 3, 5, c(0x5a3f36)); p.Rect(x - 1, y - 15, 2, 3, a.dark > 0.3f ? 0xf6c98a : c(0x4d4654));
}
}  // namespace games::tide
