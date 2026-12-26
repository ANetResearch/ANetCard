#include "tones.h"

#include "sprites.h"

namespace games::run_ {

static num Lum(uint32_t c) { return ((c >> 16) * 0.3 + (c >> 8 & 255) * 0.59 + (c & 255) * 0.11) / 255; }

void Look::Make(num day) {
    const int k = Round(day * 400);
    if (k == key) return;
    key = k;
    Tones& o = *this;
    o = Light(std::min(1.0, k / 400.0));
    if (k > 400) {
        const Tones m = Light(0); const num t = std::min(1.0, (k - 400) / 60.0);
        for (auto c : {&Tones::top, &Tones::mid, &Tones::low, &Tones::far, &Tones::back, &Tones::ground, &Tones::back2, &Tones::back3, &Tones::near, &Tones::near2, &Tones::edge, &Tones::ground2, &Tones::ground3, &Tones::lamp, &Tones::shine}) o.*c = Mix(o.*c, m.*c, t);
        warm = warm + (m.warm - warm) * t;
    }
    constexpr uint32_t kWhite = 0xffffff, kBerry = 0x8d3751, kCream = 0xfbf3e6;
    dark = std::min(1.0, std::max(0.0, (0.44 - Lum(top)) / 0.3));
    for (int i = 0; i < 9; ++i) { const num t = i / 8.0; sky[i] = t < 0.55 ? Mix(top, mid, t / 0.55) : Mix(mid, low, (t - 0.55) / 0.45); }
    far2 = Mix(far, low, 0.38);
    sun = Mix(shine, kWhite, 0.35); halo = Mix(low, sun, 0.3);
    moon = Mix(mid, kCream, std::min(1.0, dark * 1.3)); star = Mix(top, kWhite, 0.8); star2 = Mix(top, kWhite, 0.4);
    white = Mix(low, kWhite, 0.55);
    rose = Mix(far, kBerry, 0.42); berry = Mix(back, kBerry, 0.6); cream = Mix(back, kCream, 0.5);
    // the blossom of the park, three tones; snow, three tones
    bloom = Mix(Mix(back, low, 0.35), 0xd98a9c, 0.55); bloom2 = Mix(bloom, low, 0.4); bloom3 = Mix(bloom, back3, 0.35);
    snow = Mix(edge, kWhite, 0.45); snow2 = Mix(snow, back, 0.28); snow3 = Mix(snow, back, 0.6);
    water = Mix(Mix(mid, 0x5d7f9e, 0.62), 0x1c1b1f, 0.12 * dark); water2 = Mix(water, kWhite, 0.62);
    tile = Mix(ground, kBerry, 0.28); tile2 = Mix(tile, 0, 0.3); wall = Mix(back, ground, 0.55); glow = Mix(Mix(top, mid, 0.4), 0xffe2b0, 0.38); pane = Mix(lamp, wall, 0.45);
    cloud[0] = Mix(low, kWhite, 0.3); cloud[1] = Mix(Mix(low, mid, 0.5), kWhite, 0.16); cloud[2] = Mix(mid, low, 0.3);
    a = back; b = back2; c = cream; d = back3; e = Mix(back, back3, 0.45); f = far; g = Mix(back, lamp, 0.55); h = far2; l = lamp; n = near2; r = berry; v = snow3; w = snow2;
    tone = {{'a', a}, {'b', b}, {'c', c}, {'d', d}, {'e', e}, {'f', f}, {'g', g}, {'h', h}, {'l', l}, {'n', n}, {'r', r}, {'v', v}, {'w', w}};
    g2 = Mix(sky[4], b, 0.4); whale = Mix(back, d, 0.35); sea2 = Mix(far, back, 0.45); hedge = Mix(back, far, 0.45);
    sea = town = Mix(back, far, 0.4);
    bits[0] = Mix(shine, back, 0.3); bits[1] = water2; bits[2] = kWhite; bits[3] = 0xb4576f;
    ink = kArtInks.Faded(mid, 0.2 * dark); ink.Set('k', kArtInks['k']);
}

}  // namespace games::run_
