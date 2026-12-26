#include "scene.h"

namespace games::quiet_ {
namespace {
// The day of "Small things" has a long pale noon, on which paper is hard to see, and a grey hour in which it rains. Here the noon is short and a
// little deeper, and the golden afternoon goes over into the red evening without the rain.
constexpr num kHours[][2] = {{0, 0.02}, {0.14, 0.09}, {0.34, 0.2}, {0.5, 0.56}, {0.78, 0.81}, {0.93, 0.9}, {1, 1}};
Tones Between(const Tones& a, const Tones& b, num t) {
    Tones o;
    for (auto m : {&Tones::top, &Tones::mid, &Tones::low, &Tones::far, &Tones::back, &Tones::ground, &Tones::back2, &Tones::back3, &Tones::near, &Tones::near2, &Tones::edge, &Tones::ground2, &Tones::ground3, &Tones::lamp, &Tones::shine}) o.*m = Mix(a.*m, b.*m, t);
    o.warm = a.warm + (b.warm - a.warm) * t;
    return o;
}
// d: 0 first light, 1 night, and on from there to 2, which is first light again
Tones Hour(num d) {
    if (d > 1) return Between(Light(1), Light(0.02), d - 1);
    int i = 0; while (i < 5 && d > kHours[i + 1][0]) i++;
    const auto &a = kHours[i], &b = kHours[i + 1]; const num t = std::min(1.0, std::max(0.0, (d - a[0]) / (b[0] - a[0])));
    return i == 3 ? Between(Light(0.56), Light(0.81), t) : Light(a[1] + (b[1] - a[1]) * t);
}
num At(int n) { const num s = std::sin(n * 127.1 + 311.7) * 43758.5453; return s - std::floor(s); }      // chance that is always the same
// clouds: rows of {from, length}
constexpr struct { int n; uint8_t rows[5][2]; } kClouds[] = {{5, {{9, 9}, {5, 19}, {1, 30}, {0, 35}, {6, 24}}}, {4, {{6, 7}, {2, 17}, {0, 23}, {4, 14}}}, {5, {{12, 8}, {8, 15}, {3, 26}, {0, 31}, {0, 27}}}};
// the town, from left to right; roof: 0 flat, 1 gable, 2 a tower with a point
constexpr struct { int x, w, h, roof; } kTown[] = {{-6, 22, 12, 1}, {16, 15, 8, 0}, {31, 24, 14, 1}, {55, 13, 9, 0}, {68, 9, 20, 2}, {77, 22, 10, 1}, {99, 17, 7, 0}, {116, 25, 13, 1}, {141, 12, 9, 0}, {153, 20, 15, 1}};
constexpr int kBricks[][2] = {{5, 9}, {9, 6}, {6, 3}, {10, 11}}, kGreen[][2] = {{45, 8}, {47, 10}, {49, 9}, {51, 7}, {48, 7}, {46, 6}, {50, 6}};      // the chimney, the pot: x, height above the roof
}  // namespace

const Pen& Scene::Draw(num day, num t, int side, num asleep) {
    const int drift = Floor(t * 1.4), key = Round(day * 480);
    Pen& p = pen_; Tones& L = tones;
    if (k_ == key && drift_ == drift && side_ == side && asleep_ == asleep) return p;
    k_ = key; drift_ = drift; side_ = side; asleep_ = asleep;
    L = Hour(day);
    // the sky, in bands
    for (int i = 0; i < 10; ++i) {
        const num q = i / 9.0; const uint32_t c = Mix(q < 0.55 ? Mix(L.top, L.mid, q / 0.55) : Mix(L.mid, L.low, (q - 0.55) / 0.45), L.far, 0.3 * (1 - L.warm));
        p.Rect(0, i * 8, p.w, i == 9 ? 14 : 8, c); if (i) p.Veil(0, i * 8 - 1, p.w, 1, c);
    }
    // the sun goes from left to right, large and low behind the town; at night there are stars
    const num rise = std::max(0.0, day - 1), s = rise ? 0.0215 : (day + 0.02) / 0.93;
    if (s < 1.02) {
        const int x = Round(26 + s * 108), y = Round(66 - std::sin(std::min(1.0, s) * kPi) * 14 + (rise ? (1 - rise) * 24 : 0));
        p.Disc(x, y, 18.5, Mix(Mix(L.mid, L.low, 0.7), 0xf08a6a, 0.36));
    }
    const num n = std::min(1.0, std::max(0.0, rise ? 1 - rise * 1.6 : (day - 0.84) / 0.12));
    if (n) for (int i = 0; i < 26; ++i) { const num on = n * 1.6 - At(i + 3); if (on > 0) p.Dot(3 + At(i + 40) * 154, 2 + At(i + 80) * 50, Mix(L.top, 0xffffff, std::min(i % 4 ? 0.5 : 0.95, on))); }
    // clouds, flat and slow
    for (int i = 0; i < 3; ++i) {
        const auto& cloud = kClouds[i]; const int x = Cut(Mod(30 + i * 71 + drift * (i == 1 ? 1.4 : 1.0), 210) - 42), y = 12 + i * 11 - (i == 1 ? 4 : 0);
        const uint32_t c = Mix(L.mid, L.shine, 0.42 - 0.3 * n), d = Mix(L.mid, L.shine, 0.2 - 0.12 * n);
        for (int j = 0; j < cloud.n; ++j) p.Rect(x + cloud.rows[j][0], y + j, cloud.rows[j][1], 1, j == cloud.n - 1 ? d : c);
    }
    // hills and roofs, far away
    const int o = Round(side * 0.4); const uint32_t c2 = Mix(L.far, L.low, 0.4);
    for (int x = 0; x < p.w; ++x) {
        const int u = x + 60 - o;
        p.Rect(x, kRoof - 15 - Round(4 * std::sin(u * 0.041) + 3 * std::sin(u * 0.083 + 1)), 1, 30, c2);
        p.Rect(x, kRoof - 10 - Round(3 * std::sin(u * 0.063 + 2) + 2 * std::sin(u * 0.13)), 1, 20, L.far);
    }
    // the town
    const uint32_t b = Mix(L.back, L.far, 0.38), b3 = Mix(L.back, L.far, 0.1);
    for (int i = 0; i < 10; ++i) {
        const auto [x0, w, h, roof] = kTown[i]; const int x = x0 + side, y = kRoof - h;
        p.Rect(x, y, w, h, b);
        if (roof == 1) { for (int q = 0; q <= w / 2; ++q) p.Rect(x + q - 1, y - 1 - q / 2, w + 2 - 2 * q, 1, b3); p.Rect(x + w - 6, y - w / 5 - 3, 3, 6, b3); }
        else if (roof == 2) { for (int q = 0; q < 9; ++q) p.Rect(x + q / 2, y - 1 - q, w - 2 * (q / 2), 1, b3); p.Disc(x + 4, y + 4, 2, L.edge); p.Rect(x + 4, y + 3, 1, 2, b3); p.Rect(x + 4, y + 4, 2, 1, b3); }
        else { p.Rect(x - 1, y - 1, w + 2, 2, b3); if (i % 2) { p.Rect(x + 3, y - 6, 1, 5, b3); p.Rect(x + 1, y - 6, 5, 1, b3); p.Rect(x + 2, y - 4, 3, 1, b3); } }
        for (int q = 0; q < (w - 3) / 5; ++q) { const bool on = L.warm > At(i * 7 + q) * 0.9 + 0.08 && At(i * 11 + q + 5) > asleep; p.Rect(x + 3 + q * 5, roof == 2 ? y + 9 : y + 3, 2, 3, on ? L.lamp : b3); }
    }
    Roof();
    return p;
}
// the roof of the house: a chimney at each side, a chair to lie in, a table, pots with something green
void Scene::Roof() {
    Pen& p = pen_; const Tones& L = tones; constexpr int G = kRoof;
    const uint32_t d = L.near, c = Mix(L.near2, L.back, 0.35), e = L.edge, z = Mix(0x8d3751, L.back, 0.5);
    p.Rect(0, G, p.w, 5, L.ground); p.Rect(0, G, p.w, 1, e); p.Rect(0, G + 1, p.w, 1, Mix(e, L.ground, 0.55));
    for (int x = 5; x < p.w; x += 13) p.Dot(x, G + 3, L.ground3);
    p.Rect(4, G - 14, 9, 14, c); p.Rect(3, G - 15, 11, 2, d); p.Rect(6, G - 18, 2, 3, d); p.Rect(10, G - 18, 2, 3, d); for (auto& k : kBricks) p.Rect(k[0], G - k[1], 3, 1, L.near2);
    // the chair, and a small table beside it
    p.Line(98, G - 1, 108, G - 9, d); p.Line(99, G - 1, 109, G - 9, d); p.Line(100, G - 6, 110, G - 1, d); p.Line(101, G - 4, 95, G - 11, z, 2); p.Line(101, G - 4, 111, G - 4, z, 2); p.Dot(94, G - 12, d);
    p.Rect(114, G - 6, 8, 1, d); p.Rect(117, G - 5, 2, 5, d); p.Rect(116, G - 9, 4, 3, e); p.Dot(120, G - 8, e); p.Dot(117, G - 11, Mix(L.mid, e, 0.5));
    // pots
    p.Rect(46, G - 4, 5, 4, d); p.Rect(45, G - 5, 7, 1, d); for (auto& k : kGreen) p.Rect(k[0], G - k[1], 2, 2, c);
    p.Rect(55, G - 3, 4, 3, d); p.Line(57, G - 3, 57, G - 9, c); p.Rect(55, G - 8, 2, 2, c); p.Rect(58, G - 7, 2, 2, c);
    // an antenna
    p.Rect(151, G - 17, 1, 17, d); p.Rect(147, G - 16, 9, 1, d); p.Rect(148, G - 13, 7, 1, d); p.Rect(149, G - 10, 5, 1, d);
}

void Moon(Pen& p, num x, num y, num r, num full, uint32_t dark, uint32_t lit, uint32_t halo) {
    if (halo) p.Disc(x, y, r + 2.5, halo);
    p.Disc(x, y, r, dark);
    if (full <= 0.01) return;
    const num c = std::cos(kPi * full);
    for (int j = -Floor(r); j <= r; ++j) { const int w = Floor(std::sqrt(std::max(0.0, r * r - j * j)) + 0.35), a = Round(w * c); if (w - a >= 0) p.Rect(x + a, y + j, w - a + 1, 1, lit); }
}

}  // namespace games::quiet_
