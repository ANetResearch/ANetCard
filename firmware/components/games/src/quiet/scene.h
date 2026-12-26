// What stands still behind it all: the sky with the light of the day, the town, and the roof with the chair of the little face (scene.js).
#pragma once
#include "games/parts.h"

namespace games::quiet_ {

constexpr int kRoof = 81;                                   // the edge of the roof

class Scene {
public:
    // day: 0 first light, 1 night, 2 first light again; t: seconds; side: how far the town has moved, by where the face is; asleep: 0..1 how many
    // windows are dark. Draws only when something has changed.
    const Pen& Draw(num day, num t, int side, num asleep);
    Tones tones;
private:
    void Roof();
    Pen pen_{kViewW, kViewH};
    int k_ = -1, drift_ = 0, side_ = 0; num asleep_ = 0;
};
// The moon: it fills as the face finds its rest. full: 0..1; halo 0: none
void Moon(Pen& p, num x, num y, num r, num full, uint32_t dark, uint32_t lit, uint32_t halo);

}  // namespace games::quiet_
