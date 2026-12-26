// The earth on the desk: a shaded ball with the real coasts, day and night by the hour, and the lamps that burn.
#pragma once
#include "app.h"

namespace games::tide {
struct Earth {
    fl lon = 0, lat = 0;               // what lies in the middle, degrees
    fl sun = 0;                        // where it is noon, degrees of longitude
    fl tilt = 0;                       // of the sun, degrees north: the season
    fl light = 1;                      // how much of it is lit at all: 0 leaves a rim only
    fl rim = 0; uint32_t rim_c = 0x7ca0c0;      // the light from behind
    bool lamps = false;                // the lights of cities are not shown, only ours
};
void DrawEarth(Pen& p, fl cx, fl cy, fl r, const Earth& e, int half = -1);      // half: 0 only the upper one, 1 only the lower one
// where a place stands on it; false: on the far side
bool OnEarth(const Earth& e, fl lat, fl lon, fl cx, fl cy, fl r, int* x, int* y);
fl Between(fl lat1, fl lon1, fl lat2, fl lon2);      // kilometres
inline fl Around(fl a) { while (a > 180) a -= 360; while (a < -180) a += 360; return a; }
}  // namespace games::tide
