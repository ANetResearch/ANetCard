// A hand with human times that fights by itself (class Bout): for the card that plays alone, and for the thousands of fights by which the fight is measured (host/fights.cc).
// It sees or feels what was a while ago (220 ms, give or take 40), needs another while to change from one way to the next, now and then takes one thing for another, presses at
// most seven times a second, and is never exact.
#pragma once
#include "fight.h"

namespace games::tide {
enum HandKind : uint8_t { hHuman, hHold, hFeel, hHammer, hIdle, hBeat, kHands };      // as App::clumsy: a human; only holds on; a human who does not look; only hammers; does nothing; presses at one pace
class BoutHand {
public:
    explicit BoutHand(int who = hHuman, uint32_t seed = 1) { Begin(who, seed); }
    void Begin(int who, uint32_t seed) { *this = BoutHand(Blank{}); who_ = who; s_ = seed * 747796405u | 1; late_ = 0.22f + 0.04f * N(); }
    void Hear(Bout::Say s, int n) { if (in_ - out_ < kHeard) heard_[in_++ % kHeard] = {s, static_cast<int8_t>(n), t_ + std::max(0.12f, 0.22f + 0.04f * N())}; }      // what was said in the step before
    Press Step(const Bout& b, fl dt);

private:
    struct Blank {}; explicit BoutHand(Blank) {}
    fl R0() { s_ ^= s_ << 13; s_ ^= s_ >> 17; s_ ^= s_ << 5; return (s_ & 0xffffff) / 16777216.0f; }
    fl N() { fl a = 0; for (int i = 0; i < 6; ++i) a += R0(); return (a - 3) * 1.41f; }
    struct Eye { fl slack = 0, rod = 0, mark = 0, speed = 0, heat = 0, t = 0; Bout1 now = boRhythm; Event1 event = evNone; bool warned = false; };
    struct Got { Bout::Say say = Bout::sNone; int8_t n = 0; fl at = 0; };
    static constexpr int kSeen = 20, kHeard = 12;
    Eye seen_[kSeen]; Got heard_[kHeard]; int at_ = 0, who_ = 0; uint32_t in_ = 0, out_ = 0, s_ = 1; Bout1 as_ = kBouts; bool warned_ = false, pressed_ = false, hold_ = false, far_ = false; int feel_ = 0, side_ = 1;
    fl t_ = 0, late_ = 0.22f, change_ = -1, wrong_ = 0, next_ = 0, last_nod_ = 0, beat_ = 0, rate_ = 4, speed_ = 1, last_tick_ = 0, feel_t_ = -9, mark_was_ = 0.5f, mv_ = 0, rod_was_ = 0.35f, off_ = 0, v_ = 0;
};
}  // namespace games::tide
