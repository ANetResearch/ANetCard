// The one who plays when nobody touches the card (player.js): a thumb on the cross key. It sees everything a quarter of a second late, sometimes
// overlooks something, thinks six times a second, and now and then presses the wrong key.
#pragma once
#include "rules.h"

namespace games::quiet_ {

class Thumb : public Player {
public:
    Thumb(const World& w, uint32_t seed) : g_(w), r_(seed ^ 0x5bd1e995u) {}
    Hands Step() override;

private:
    static constexpr int kKeep = 40, kEach = 4, kMost = 48, kAhead = 14;      // steps of memory; one look ahead each four steps; so many things and looks
    struct Known { uint32_t id = 0; int from, sees; bool dreams, knows; float x[kKeep], y[kKeep]; num ex, ey; };      // what it knows of a thing
    struct Seen { const Thing* q; float x[kAhead], y[kAhead]; bool on[kAhead]; };      // where it will be, look by look

    num Bell() { num s = r_(); s += r_(); s += r_(); s += r_(); return s - 2; }      // about normal, sigma 0.58
    void Watch();
    void Imagine();
    num Price(num x, num y, int s) const;
    void Goal();
    void Think();
    void Press(int key, bool& is, bool on) { if (is != on && n_ - moved_[key] >= 6) { is = on; moved_[key] = n_; } }

    const World& g_; Random r_; Hands keys_;
    int moved_[4] = {-99, -99, -99, -99}, n_ = 0, next_ = 20, want_ = 0, a_at_ = -99, full_at_ = -1, slip_to_ = 0;
    num fear_ = 0, tx_ = 0, ty_ = 0, pull_ = 0, haste_ = 0;
    Known known_[kPool];                                    // by the place of the thing in its pool
    Seen seen_[kMost]; int seen_n_ = 0;
};

}  // namespace games::quiet_
