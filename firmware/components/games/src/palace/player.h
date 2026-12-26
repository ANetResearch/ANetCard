// The one who plays when nobody touches the card. It sees what a person sees (Shows), keeps as much of it in mind as a person can, and walks
// by that; it never looks at the true floor in the dark (player.js).
#pragma once
#include "visit.h"

namespace games::palace_ {

class Walker : public Player {
public:
    Walker(const Visit& v, uint32_t seed) : v_(v), r_(seed ^ 0x2545f491u) {}
    Hands Step() override;
private:
    int Any(int n) { return Floor(r_() * n); }
    num Bell() { num s = r_(); s += r_(); s += r_(); s += r_(); return s - 2; }
    void Tap(bool Hands::* k) { keys_.*k = true; held_ = k; press_ = 5 + Any(4); }
    void Turn(int d) { Tap(d == 1 ? &Hands::right : d == -1 ? &Hands::left : d > 0 ? &Hands::down : &Hands::up); }
    void Changed(State st); void Learn(num less = 0); int Next(); void Walk(); void Choose();

    const Visit& v_; Random r_; Hands keys_;
    int8_t mind_[32] = {}; bool seen_[32] = {};      // mind: 1 floor, -1 a bad place, 0 not known
    bool Hands::* held_ = nullptr;
    num wait_ = 20, go_ = 0;
    int press_ = 0, goal_ = -1, from_ = -1, dir_ = 0, learned_ = -1, pick_ = 0, tries_ = 0;
    State was_ = State::kNone;
    bool stood_ = false, fell_ = false, care_ = false;
};

}  // namespace games::palace_
