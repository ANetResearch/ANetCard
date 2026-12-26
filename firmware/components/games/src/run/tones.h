// The colours of a moment (tones.js): the light of the day, and what this game needs besides.
#pragma once
#include "games/parts.h"

namespace games::run_ {

struct Look : Tones {
    int key = -1;                 // the four hundredth of a day it was made for
    num dark;
    uint32_t sky[9], cloud[3], bits[4];      // bits: dust, drops, sparks, and those for the best
    uint32_t far2, sun, halo, moon, star, star2, white, rose, berry, cream, bloom, bloom2, bloom3, snow, snow2, snow3, water, water2, tile, tile2, wall, glow, pane, g2, whale, sea, sea2, hedge, town;
    uint32_t a, b, c, d, e, f, g, h, l, n, r, v, w;      // one letter for each colour of the drawings in places.cc
    Inks tone, ink;               // the same for Stamp; and what stands in the way, a little quieter by night
    void Make(num day);           // 0 first light ... 1 night ... 1.15 the next first light
};

}  // namespace games::run_
