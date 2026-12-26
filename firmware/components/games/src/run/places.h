// What passes behind the run (places.js): a year in one day. Five places in calm tones, the lighter the farther away: the street in the morning,
// the park in blossom, the harbour in the evening, the roofs by night, the snow at first light; and between the roofs and the snow the sky.
#pragma once
#include "course.h"
#include "tones.h"

namespace games::run_ {

constexpr int VW = 160, VH = 86, GY = 70, SX = 38;

// A pen that can be told where to stop: nothing is drawn right of `end`, so that each place keeps to its own ground. (Pen itself does not know
// the end; the smiley, the things and the figures are drawn when it is open.) Round things remember their shape: a sine or a root is dear here.
class Frame : public Pen {
public:
    int end;
    Frame() : Pen(VW, VH), end(VW) {}
    template <class X, class Y> void Dot(X x, Y y, uint32_t c) { if (x < end) Pen::Dot(x, y, c); }
    template <class X, class Y, class W, class H> void Rect(X x, Y y, W rw, H rh, uint32_t c) { using T = std::common_type_t<X, W>; Pen::Rect(x, y, std::min<T>(rw, T(end) - x), rh, c); }
    void Line(num x0, num y0, num x1, num y1, uint32_t c);
    void Disc(int x, int y, num r, uint32_t c);
    void Ring(int x, int y, int r, uint32_t c);
private:
    struct Shape { num r = 0; int8_t n = 0, half[13] = {}; } shapes_[64];      // half the width of each row from the middle
    struct Loop { int r = 0; int8_t at[141][2]; } loops_[3];                   // r 5, 17 and 20
};

// A drawing of rectangles, each with the letter of its colour (Look::tone), x, y, width and height; a capital letter is a line between two points
struct Bar { char c; int16_t x, y, w, h; };
struct Part { Place place; int s; };      // s: where its ground begins on the screen; seen from left to right

inline int Swing(num t, num a = 0.9) { return Round(std::sin(t * kPi / 2) * a); }      // to and fro in four beats

class Scene {
protected:
    Frame p; Look L; num t = 0;           // the pen, the colours, the time in beats

    num Own(num n);                       // a number of its own for every place in a pattern: at() on the page
    uint32_t On(num n, uint32_t off) { return L.warm > 0.12 + Own(n) * 0.95 ? L.lamp : off; }      // a window: lit when the lamps are needed
    uint32_t On(num n) { return On(n, L.back3); }
    template <int N> void Stamp(const Bar (&a)[N], int x) { Stamp(a, N, x, 0, L.tone); }
    void Stamp(const Bar* a, int n, int x, int y, const Inks& inks);
    void Smoke(int x, int y, num t, int wide, int high, uint32_t c);
    void Sky();
    void Lights(num day);
    void Far(const Part* a, int n);
    void Behind(const Part* a, int n);

private:
    struct Hill { int key = INT32_MIN; num high, low; };      // the line of the hills, and a lower one before it
    const Hill& Hills(Place q, int u);
    void FarStreet(int o, int end);
    void FarPark(int o, int end);
    void FarHarbour(int o, int end);
    void FarRoofs(int o, int end);
    void FarSnow(int o, int end);
    void House(int x, int w, int y, uint32_t c, int n, int m, int id, num gable = 0);
    void Tree(int x, int y, int r, uint32_t a, uint32_t b, uint32_t c, uint32_t d);
    void Boat(int x, int h, int s, num k, int id, int end);
    void Block(int x, int w, int y, uint32_t c, int id);
    void Fir(int x, int h, uint32_t c, uint32_t s, int end);
    void Street(int x, int q);
    void Park(int x, int q);
    void Harbour(int x, int end);
    void Roofs(int x);
    void Snow(int x, int end);
    void Seam(int x, Place to);
    struct Kept { uint64_t key = ~0ull; num v = 0; } own_[1024];
    Hill hills_[256];
};

}  // namespace games::run_
