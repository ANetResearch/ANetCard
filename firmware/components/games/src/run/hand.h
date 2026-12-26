// The one who plays when nobody touches the card (player.js). It sees what the picture shows and nothing else, needs a quarter of a second to
// take it in, thinks ahead with the physics of the game itself, and then presses a little too early or too late, as a thumb does.
#pragma once
#include "games/game.h"
#include "race.h"

namespace games::run_ {

constexpr int kHolds[4] = {4, 7, 10, 14};

// A place on the ground: where one is after a step without a press, and where the jumps lead that begin there.
struct Spot {
    struct Leads { Spot* to; int end; };       // the next place, or null and the step at which it ends; end 0: nobody has looked yet
    num h; int n, key, seen;
    Leads run, jump[4];
    Spot *next, *back;                         // in the list of its step; on the way that Hand::Safe goes
    bool land, ok;
};
// The course does not change, so every place is looked at once: a step costs no more than a few jumps.
class Ways {
public:
    explicit Ways(Course& c);
    Body b;
    Spot* At(int n, num h);
    Spot* Run(Spot* p) { if (!p->run.end) p->run = Go(p, 0); return p->run.to; }
    const Spot::Leads& Leap(Spot* p, int i) { auto& j = p->jump[i]; if (!j.end) j = Go(p, kHolds[i]); if (j.to) j.to->land = true; return j; }
    void Forget(int n);
private:
    static constexpr int kSpots = 512;
    Spot::Leads Go(Spot* p, int hold);
    Course& c_; int old_ = 0;
    Spot* list_[256] = {}; Spot* free_ = nullptr; Spot spots_[kSpots];
};

// react: steps until something seen is understood, and its spread; off: how far a press misses its moment (steps); like: how long it presses
// when it does not matter, longs: how far that misses (a share); slip: how often it goes really wrong; greed: how often it jumps for something in
// the air; deep: jumps it thinks ahead; feel: how often it notices in the air that it has to hold on longer
struct Grade { num react, spread, off, like, longs, slip, greed; int deep; num feel; };
extern const Grade kFirst, kPractised, kGood;

class Hand : public Player {
public:
    Hand(Race& w, uint32_t seed, const Grade& g);
    Hands Step() override;
private:
    struct Plan { bool on, aimed, open; int at, hold, aim, i, more; };
    num Bell();
    void Miss();
    bool Longer() { return Ends(1) && !Ends(6); }
    bool Ends(int hold);
    num Seen();
    void Glide();
    bool Safe(Spot* p, num seen, int deep);
    bool Ok(Spot* p, num seen, int deep);
    bool Fine(Spot* p, int i, num seen, int deep) { const auto& j = ways_.Leap(p, i); return j.to ? Safe(j.to, seen, deep - 1) : w_.c.X(j.end) > seen; }
    void Think();
    bool Gets(const Spot* p, int i, const Gift& t);

    Race& w_; Random r_; const Grade& g_; Hands k_; Ways ways_; Plan plan_{};
    num wait_ = 4, off_ = 0, long_ = 1, late_ = 0; bool swap_ = false; int stamp_ = 0;
};

}  // namespace games::run_
