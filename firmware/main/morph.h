// Icons that change shape instead of being swapped, after morphicons
// (github.com/guillermolg00/morphicons): both icons' strokes are resampled to
// the same number of points (tools/lucide.py, at build time), paired
// subpath by subpath, aligned (start point and direction), and interpolated;
// the progress follows morphicons' "snappy" spring (k 420, c 30). Strokes are
// drawn with round caps by an integer distance test (the C6 has no FPU).
#pragma once

#include "assets/icons.h"
#include "gfx.h"

namespace morph {

// Draws an outline, size x size pixels, stroke in grid units (needs 2.3 KB
// for the moment; prebuilt masks are cheaper for icons at rest).
void Draw(const anet_outline_t& icon, int x, int y, int size, float stroke, gfx::Color color);

// One icon turning into another.
class Morph {
public:
    // Starts from what is on screen (mid-flight: keeps the velocity).
    void To(const anet_outline_t* icon);
    // Jumps to an icon without animating.
    void Set(const anet_outline_t* icon);
    // Advances; true while moving.
    bool Step(float dt);
    // Draws the shape in between; nothing at rest (draw the icon's mask then).
    void Draw(int x, int y, int size, float stroke, gfx::Color color) const;
    bool Moving() const { return from_ != nullptr; }

private:
    void Plan();
    const anet_outline_t* from_ = nullptr;
    const anet_outline_t* to_ = nullptr;
    float x_ = 1.0f;   // spring position, 0 -> 1
    float v_ = 0.0f;
    // Per pair: start offset into the target subpath and its direction.
    uint8_t offset_[8] = {};
    bool reverse_[8] = {};
};

}  // namespace morph
