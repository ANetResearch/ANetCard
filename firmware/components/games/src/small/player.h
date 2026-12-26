// The one who plays when nobody touches the card: two thumbs with human speed. It looks ahead by walking a copy of the smiley into the future,
// chooses when to jump and how long to hold A, and does it a little too early, too late or too short, as people do; now and then clearly so.
// A thought takes time: 36 ways to jump are tried, four in a step. (game/player.js)
#pragma once
#include "small/walk.h"

namespace games::small_ {

class Thumbs : public Player {
public:
    explicit Thumbs(const Walk& walk) : w_(walk), from_(walk) {}
    void Begin(uint32_t seed) { r_ = Random(seed ^ 0x5bd1e995u); last_place_ = w_.place; }      // it takes over
    Hands Step() override;

private:
    struct Way { num score; int taken; bool wet; num way; };
    num Bell() { const num a = r_(), b = r_(), c = r_(), d = r_(); return a + b + c + d - 2; }      // about normal, sigma 0.58
    static Way Run(Walk& c, int dir, int n, int hold);
    void Look(int dir);
    void Ponder();
    Keys Want();
    void Forget() { plan_ = idea_ = false; }

    const Walk& w_;
    Random r_;
    Keys keys_;
    int moved_left_ = -99, moved_right_ = -99, moved_a_ = -99, n_ = 0;
    num rest_ = 36;                                // steps before the next move: it looks first
    int think_ = 0, last_place_ = 0;
    uint32_t known_ = 0, sees_ = 0, seen_ = 0;     // what hangs in the air is sometimes overlooked; what it has thought of going back for
    int back_ = -1, patience_ = 0;                 // the thing it returns for
    bool plan_ = false, idea_ = false;
    int plan_at_ = 0, plan_hold_ = 0;
    // a thought in the making
    int dir_ = 1, i_ = 0, step_ = 0, tried_ = 0, best_hold_ = 0, best_at_ = 0;
    num best_ = 0;
    Walk from_;
};

}  // namespace games::small_
