// The course of "Run" (course.js), written like music: sixteen beats are a hundred points, four bars of four, and every press that is wanted
// falls on a beat or between two. Lengths in pixels of the picture (160 x 86), heights upwards from the ground, times in steps of 1/60 s.
// The page keeps the whole way; here it is kept in rings that hold what is still in use: five seconds behind, some twenty ahead.
#pragma once
#include "games/game.h"
#include "games/parts.h"

namespace games::run_ {

enum Place : uint8_t { pStreet, pPark, pHarbour, pRoofs, pFlight, pSnow, pPlaces };
// what stands, lies, walks and flies in the way; oFallen: a hole, for whoever asks what one has run into
enum What : uint8_t { oParcel, oTower, oCat, oCats, oBike, oComes, oLog, oHedgehog, oHedgehogs, oBush, oCrate, oBollard, oBollards, oChimney, oChimneys, oSledge, oFir, oFirs, oSnowman, oSnowball, oHigh, oLow, oPuddle, oBald, oFallen, oNone };
// w: width of the drawing; top: one can stand on it; hit: from, to, bottom, top of what counts; by: pixels a step towards the smiley; from: the
// first hundred of a run in which it comes
struct Way { int16_t w, top, hit[4]; num by; int from; };
extern const Way kWays[oPuddle + 1];

// The jump. V: at the start; G: while it rises; F: while it falls; CUT: what is left when A is let go; MIN: no jump is shorter.
struct Jump { static constexpr num V = 212, G = 600, F = 1300, CUT = 84, MIN = 4, DOWN = 230; };
constexpr num kHalf = 5, kEdge = 3.6;      // half the width of the smiley that counts; so much too low, and the toes still catch the edge

struct Item { num x, n; int w, base, id; What kind; bool wide, rung, near; const Way& way() const { return kWays[kind]; } };
struct Gift { num x, h, at; int id; uint8_t kind; bool taken, given; int8_t want; };      // a small thing; given, want: what the hand thinks of it
struct Stretch { num x0, x1; int h; Place place; bool wide; };
struct Arch { num x; int n, k; };
struct Flight { num x0, x1, n0, n1; int k; };
struct Heights { int key = 0, n = 0; num h[56]; };                                         // a jump, step by step

// The first go, the last come; an entry keeps its address as long as it lives. N: a power of two.
template <class T, int N> class Line {
public:
    int size() const { return n_; }
    T& operator[](int i) { return v_[(head_ + i) & (N - 1)]; }
    T& back() { return (*this)[n_ - 1]; }
    void push(const T& v) { if (n_ == N) shift(); ++n_; back() = v; }
    void shift() { head_ = (head_ + 1) & (N - 1); --n_; }
    void clear() { n_ = 0; }
private:
    T v_[N]; int head_ = 0, n_ = 0;
};

class Course {
public:
    // from: where in the year the run begins (0..9); skip: 1 for those who know the way; guide: the very first run, with a friend who shows it
    Course(uint32_t seed, int from, int skip, bool guide);
    const uint32_t seed; const int from, skip; const bool guide;
    Line<Item, 128> items; Line<Gift, 64> gifts; Line<Stretch, 128> floors; Line<Arch, 16> arches; Line<Flight, 4> flights; Line<num, 32> posts, cues;

    Place place(int k) const;
    num X(int n) const { return xs_[n & (kSteps - 1)]; }           // where the smiley is after step n
    num Beat(int n) const;                                         // which beat it is
    int Tempo(int n) const { return Of(n).b; }                     // steps in a beat
    num Clock(int n) const { return Of(n).u; }                     // how fast the clock of the jump goes: 1 at 120 beats a minute
    num LastBeat() const { return paved_ * 16; }
    num At(num n) const { const int i = Floor(n); const num a = X(i), b = i < end_ ? X(i + 1) : a; return a + (b - a) * (n - i); }
    void Ahead(int n) { while (hundred_[k_ & 15].start < n + 260) Write(); }
    const Heights& Arc(int beat, int hold);                        // good until the next call
    static num Left(const Item& q, num n) { const num by = q.way().by; return by ? q.x + (q.n - n) * by : q.x; }

private:
    static constexpr int kSteps = 4096;
    struct Hundred { int start, b; num u; };
    struct Span { int from, to; };                                 // the first step above a height, the first below it again
    const Hundred& Of(int n) const { int k = paved_ - 1; while (k > 0 && hundred_[k & 15].start >= n) --k; return hundred_[k & 15]; }
    void Pave(int k);
    void Write();
    void Put(char c, num p, int b, Place place, num l, int k, const char* line, int e);
    void Fits(What kind, num n, int base);
    void Give(num x, num h, Place place);
    void Ground(num x, int h, Place place, num to);
    void Fly(int k, int b, int n0);
    int NextLevel();
    Span Above(int b, int hold, num y);
    num Window(What kind, int hold, num v, int b);

    Random r_; Hundred hundred_[16]; Heights arcs_[14];
    int k_ = 0, paved_ = 0, end_ = 0, level_ = 0, ids_ = 0, liked_ = 0;
    int want_ = 0, wants_[4] = {};                                 // something to take: 1 easy, 2 high
    const char* recent_ = ""; What before_ = oNone;
    num xs_[kSteps];
};

}  // namespace games::run_
