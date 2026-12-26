// The picture of "Run" (view.js): 160 x 86 pixels, drawn twice as large. The smiley keeps its place and the world comes; the only red is the
// smiley. What may be taken has a white edge, what must be jumped over a dark one, what is only there has none.
#pragma once
#include "places.h"
#include "race.h"
#include "sprites.h"

namespace games::run_ {

class View : public Scene {
public:
    explicit View(Race& w) : w(w), r_(w.c.seed ^ 0x2f6e2b1u) {}
    void Update(num dt, const Events& out);      // one step of 1/60 s: what has happened becomes dust, drops and light
    Pen& Draw();
    num pop = 9;                                 // seconds since the last hundred

private:
    struct Bit { num x, y, vx, vy, g, t = 9, life = 0; int s, c; };
    struct Taken { num t = 9, x, y; int kind, to; };      // on its way to its lamp
    void Spark(num x, num y, num vx, num vy, num g, num life, int s, int c) { bits_[nb_ = (nb_ + 1) & 63] = {x, y, vx, vy, g, 0, life, s, c}; }
    void Dust(int n, num x, num h, num k = 1);
    void Drops(int n, num x, num h);
    void Sparks(num x, num y, int n = 6, num k = 34, int c = 2, num life = 0.22, num g = 0);
    void Hit(const Item& q);

    int X(num x) const { return Round(x) - cam; }
    static bool Seen(int x) { return x > -40 && x < VW + 40; }
    const Stretch& Under(num x);
    void Ground();
    int Depth(int u);
    void Gap(int a, int b, bool water, bool wide);
    void Flight();
    void Post(int x, const Stretch& f);
    void Birds(num x);
    void Gate(int x, const Arch& a);
    void Flag(int x);
    void Shadow(num x, num h);
    void Put(Sprite a, num x, num y) { if (a < sNone) p.Draw(kArt[a], x, y - kArt[a].h, L.ink); }      // its feet stand at y
    void Thing(const Item& q, int x);
    void Bike(int x, int y, bool comes);

    Face Who(uint32_t line) const;
    void Show(num x, num h, const Face& o) { Smiley(p, x, GY - Round(h), o); }
    void Runs(num x, num h, bool air, num fast, num beat, Face& o, num land = 9);      // fast: how fast upwards, when it is in the air
    void Sits(num x, num h, num beat, Face& o);
    void Rests(num x, int y, Face& o);
    void Waves(num x, num h, num beat, Face& o);
    void Figure();
    void Friends();
    void Ends(Face& o);
    void Weather();
    void Board();

    Race& w; int cam = 0;                        // how far the picture has moved
    struct Drift { int u = INT32_MIN, depth; } drifts_[256];
    Random r_; Bit bits_[64]; int nb_ = 0; Taken fly_[5]; Part places_[8]; int np_ = 0;
    num day_ = 0, land_ = 9, fell_ = 0, joy_ = 9, blink_ = 2, shake_ = 0, friend_x_ = -30, lead_ = 24, paper_ = 9, away_ = 0, hole_ = 0, sat_ = 0;
    bool gone_ = false; num gone_x_ = 0, gone_h_ = 0;      // the friend who has taken one's place
};

}  // namespace games::run_
