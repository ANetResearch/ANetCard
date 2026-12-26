// The drawings of "Quiet" (art.js of the page). Three families: the face is ink and red; whatever wants something is paper with a line of berry, its
// number red; what is quiet has the light of honey.
#pragma once
#include <array>

#include "games/parts.h"

namespace games::quiet_ {

using Colors = std::array<uint32_t, 11>;                    // 0 clear, 1 W, 2 b, 3 red, 4 g, 5 k, 6 f, 7 c, 8 d, 9 pale berry, 10 l
constexpr Colors kPlain = {0, kThingInks['W'], kThingInks['b'], kRed, kThingInks['g'], kThingInks['k'], kThingInks['f'], kThingInks['c'], kThingInks['d'], 0xb4576f, kThingInks['l']};
constexpr uint32_t kHoney = 0xffe2b0, kPaper = kPlain[1], kBerry = kPlain[2], kBlack = kPlain[5];

struct Sprite { uint8_t w, h; const uint8_t* px; };         // places in a list of colours
namespace pic {
extern const Sprite letter[3], bell[3], day[3];             // leaning to the left, upright, to the right
extern const Sprite talk, word, hand, phone, box, clock, mouse;
extern const Sprite sit, walk[2], loaf;                     // the cat
}

// s: rows of w signs one after the other, '#' is drawn
void Dots(Pen& p, const char* s, int w, num x, num y, uint32_t c);
void Figures(Pen& p, int n, int x, int y, uint32_t c);      // 0..99, three wide
void Large(Pen& p, int n, int x, int y, uint32_t c);        // 9 or 3, five wide
void Badge(Pen& p, int n, int x, int y, num r, const Colors& c);      // a disc with a white edge and a number: what every telephone shows
// x, y: the upper left corner; a: 0..1 how much of it stands
void Stamp(Pen& p, const Sprite& s, num x, num y, const Colors& c, bool flip = false, num a = 1);
inline void Put(Pen& p, const Sprite& s, num x, num y, const Colors& c, bool flip = false, num a = 1) { Stamp(p, s, x - (s.w >> 1), y - (s.h >> 1), c, flip, a); }

// The little face, 13 x 11 at rest. w, h: its shape now; lx, ly: where it looks; tail -2..2: where the point of the bubble swings; line: its edge
enum class Look : uint8_t { kOpen, kShut, kTight, kWide, kHalf };
enum class Lips : uint8_t { kSmile, kOpen, kFlat, kO, kWave };
void Little(Pen& p, int x, int y, int w, int h, int lx, int ly, Look eyes, Lips mouth, num tail, uint32_t line = kRed);

}  // namespace games::quiet_
