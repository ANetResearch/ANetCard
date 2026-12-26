// Small pictures set by hand: things of the diary, the cat, a flower, the thought; and the inks of the palace (art.js).
#pragma once
#include "games/parts.h"

namespace games::palace_ {

// Every number of a drawing is one sign, 0-9 a-z A-Z = 0 to 61; a colour is three of them, one each for red, green and blue
constexpr int Sign62(char c) { return c <= '9' ? c - '0' : c >= 'a' ? c - 'a' + 10 : c - 'A' + 36; }
constexpr uint32_t Colour(const char* s) { uint32_t c = 0; for (int i = 0; i < 3; ++i) c = c << 8 | static_cast<uint32_t>(Sign62(s[i]) * 4181 / 1000); return c; }

// the inks that all rooms share; the tones of a room come on top of them (walls.h)
constexpr Inks MakeInks() {
    Inks o;
    for (const char* s = "aydjbHlrcQEudErjeqidfYVSgmuChUKBiXVUjfdjka89lZSGmuyqnnskoQripXGtqTIKrUb9sthntebcuxnhvGwnwZZZxLIKyMExzhnuCwpxFqmoHmglIECMJywEOWQIZmkwYjhrX223Gbbf"; *s; s += 4) o.Set(*s, Colour(s + 1));
    return o;
}
inline constexpr Inks kPaint = MakeInks();
constexpr uint32_t kLamp = kPaint['l'], kFlame = 0xffefcf, kWhite = kPaint['w'];

// A pen whose whole drawing can be moved by whole pixels
class Hand {
public:
    Pen& pen; int x = 0, y = 0;
    explicit Hand(Pen& p) : pen(p) {}
    template <class X, class Y> void Dot(X u, Y v, uint32_t c) { pen.Dot(u + x, v + y, c); }
    template <class X, class Y, class W, class H> void Rect(X u, Y v, W w, H h, uint32_t c) { pen.Rect(u + x, v + y, w, h, c); }
    void Box(int u, int v, int w, int h, uint32_t c) { pen.Box(u + x, v + y, w, h, c); }
    void Line(num a, num b, num u, num v, uint32_t c, int t = 1) { pen.Line(Round(a) + x, Round(b) + y, Round(u) + x, Round(v) + y, c, t); }
    void Veil(int u, int v, int w, int h, uint32_t c) { for (int j = 0; j < h; ++j) for (int i = (u + v + j + 1) & 1; i < w; i += 2) Dot(u + i, v + j, c); }
    void Disc(int u, int v, num r, uint32_t c) { pen.Disc(u + x, v + y, r, c); }
    void Ring(int u, int v, num r, uint32_t c, num a = 0, num b = 6.3) { pen.Ring(u + x, v + y, r, c, a, b); }
    void Draw(const Art& a, int u, int v, const Inks& k, bool flip = false) { pen.Draw(a, u + x, v + y, k, flip); }
    void Face(num u, num v, const games::Face& o) { Smiley(pen, Round(u) + x, Round(v) + y, o); }
};

// Drawings made of boxes: a letter for the ink, then four signs for each box: x, y, width, height; groups are parted by a space.
// flip: the width of the picture, when it is wanted the other way round. warm: how far all inks go towards the lamp
void Boxes(Hand& p, const char* s, const Inks& ink, int x = 0, int y = 0, int flip = 0, num warm = 0);

// k: the coat of the cat, y: her eyes, m: what light there is on her back
extern const Art kSleep, kSit, kWalk, kFlower, kSky;
void ThingOf(Hand& p, int kind, int x, int y);      // a thing by its place in the list of rooms.h

// A thought: a cloud of paper and the small clouds that lead to it from the head (hx, hy); k: how far it has come. True when it is there
bool Thought(Hand& p, int x, int y, int w, int h, int hx, int hy, num k);

}  // namespace games::palace_
