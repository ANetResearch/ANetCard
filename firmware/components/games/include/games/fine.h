// What stands on a picture at the full fineness of the display. A picture is 160 x 86 and every pixel of it is shown two by two; a mark that lives from thin lines and round
// corners cannot be drawn that way. So it is kept as shapes (convex, with their colours) and painted only while the rows go out to the display, with smooth edges.
//
// The picture knows where such shapes stand: these pixels carry kFineTag instead of kInk, and what was behind them. Whatever is drawn over them later is drawn as ever and
// covers them. No second picture is needed, and a picture without the tag costs nothing.
#pragma once
#include <cstdint>

#include "pen.h"

namespace games {
constexpr uint32_t kFineTag = 0xFE000000u;
inline bool IsFine(uint32_t v) { return (v & 0xFF000000u) == kFineTag; }

class Fine {
public:
    static constexpr int kShapes = 220, kPoints = 2600;
    // Light on a shape: from `dim` at the first place to 1 at the second, downwards and sideways. The colour only gets darker, its hue stays.
    struct Light { float y0 = 0, y1 = 0, dim_y = 1, x0 = 0, x1 = 0, dim_x = 1; };

    int unit = 2;                                                        // so many pixels of the display to one of the picture; the page of the certificates has more of them
    void Clear() { shapes_ = points_ = 0; }
    bool Any() const { return shapes_ > 0; }
    // A convex shape; its corners in pixels of the display, either way round. tag: it is not hidden inside one that has been added before. rim: the next ones hide all of it
    // but such a border (and its first and last rows, deep): then the rest need not be painted.
    void Add(Pen& p, const float* xy, int n, uint32_t c, const Light& l, bool tag, float rim = 0, float deep = 0);
    // For what is done to the whole picture afterwards: all that is there so far goes towards a colour, or aside (pixels of the display).
    void Wash(uint32_t c, float k);
    void Shift(int dx, int dy);
    // Row y of the display, w pixels: what is behind stands in it already.
    void Row(int y, uint32_t* row, int w, int dx = 0) const;

private:
    struct Flank { int i = -1; float to = 0, x = 0, y = 0, k = 0; };      // the edge that is being followed downwards: until where, from where, how it leans
    struct Shape { uint32_t c, add; float mul, top, bottom; Light light; int16_t y0, y1, rim, deep; uint16_t at, n, first; mutable Flank l, r; };
    struct Point { float x, y; };
    void Follow(const Shape& s, Flank* f, int way, float y) const;
    bool Flanks(const Shape& s, float y, float* left, float* right) const;
    Shape shape_[kShapes]; Point point_[kPoints]; int shapes_ = 0, points_ = 0; mutable int last_ = 1 << 20;
};
// Row y of the display of a picture, each pixel two by two (Fine::unit), with the fine shapes on it. to: 2w pixels.
void DisplayRow(const Pen& p, int y, uint32_t* to);
}  // namespace games
