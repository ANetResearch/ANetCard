// The ANet smiley, very near: the mark of the house as it is published (dark face), from its exact measures, at any size, at the full fineness of the display (games/fine.h).
// From about 40 pixels of the display upwards; smaller than that the smiley of parts.h is the right one. It can act: eyes, mouth, tilt, squash, light from one side; and in
// the dark its nodes light up one after the other, along the lines.
#pragma once
#include "games/fine.h"
#include "world.h"

namespace games::tide {
struct Near {
    int who = 254;                                                       // 254 the hero; else a neighbour or a guest (16 ..): the same face in a colour of its own
    fl eyes = 1, look = 0, frown = 0, smile = 1, open = 0;               // eyes: how far open, above 1 wide; smile: 1 the arc of the mark, 0 a flat line, below 0 worried; open: a mouth that says "oh"
    fl body = 1, line = 1, net = -1;                                     // how bright: eyes and hats, outline and nodes; net: how far the light has run along the lines, 0..1 (-1: all of them)
    fl below = 0, side = 0;                                              // light from below; from the right (> 0) or the left, 0..1
    fl tilt = 0, squash = 0;                                             // tilt in radians; squash > 0: flatter and wider
    fl lift = 0;
};
void DrawNear(Pen& p, fl x, fl y, fl s, const Near& f);                  // x, y: the middle, s: the width of the face, in pixels of the picture
void DrawArm(Pen& p, fl x0, fl y0, fl x1, fl y1, fl w, fl light, fl line);      // from the shoulder to the tip of the finger; line: how thick its outline is, that of the face it belongs to (LineOf)
void DrawEyes(Pen& p, fl x, fl y, fl s, fl open, uint32_t c);            // eyes that are nobody's yet
void FineStroke(Pen& p, fl x0, fl y0, fl x1, fl y1, fl w, uint32_t c);   // a smooth line and a smooth dot, in pixels of the picture
void FineDot(Pen& p, fl x, fl y, fl r, uint32_t c);
constexpr fl LineOf(fl s) { return s * 37 / 1114; }
}  // namespace games::tide
