// The card as a rod. Reads the motion sensor sample by sample and says when it was swung, how hard and how cleanly; when it was jerked up to set the hook;
// and how it leans during a fight. Works for either hand and any way of holding: it looks at the turning itself, not at one axis.
//
// A cast is two strokes, back and then forward. With A held (the thumb on the spool) the line leaves when A is let go, and the best moment is the
// fastest one. Without A the line leaves by itself when the forward stroke stops; that asks for a clearer swing, so that a walk, a turn in the hand or the
// card put on a table are never taken for one.
#pragma once
#include "../extra/base.h"

namespace games::tide {
using namespace extra;

// What can be tuned on the real card (docs/angler.rst). Degrees, degrees a second, seconds, g.
struct SwingRules {
    fl stroke = 70;            // a turn this fast belongs to a stroke
    fl back_angle = 18;        // the least wind-up, and with A held
    fl free_back = 24, free_angle = 38, free_peak = 320, free_pull = 0.9f;       // without A: wind-up, forward turn, its speed, and the pull of the arm
    fl held_angle = 16, held_peak = 150;                                          // with A
    fl between = 0.55f, free_between = 0.38f;      // the longest rest between back and forward, with A and without
    fl weak = 170, strong = 500;                                                  // the speeds of no and of full power; the sensor ends at 512 on each axis
    fl full_angle = 85, full_pull = 3.6f;
    fl perfect = 0.93f;        // let go at this part of the highest speed, or faster
    fl crisp = 0.045f;         // without A: the stroke has to stop within this time to be perfect
    fl jerk = 190, jerk_pull = 0.3f, wild = 300;                                  // the hook is set; the same while there is no bite (an honest mistake)
    fl nod = 45;               // a small turn up or down that counts
    fl lean = 0.42f;           // a full lean of the card: g to the side, radians up and down (about 24 degrees)
};
extern const SwingRules kSwing;

struct Cast { fl power = 0; bool perfect = false; int timing = 0; bool side = false; };      // power 0..1; timing -1 early 0 good 1 late; side: a low cast from the side

class Swing {
public:
    void Reset();
    void Read(const Motion* m, int n, bool armed, bool held);      // armed: a cast is wanted now; held: A is down
    bool Free(Cast* c) { if (!fired_) return false; fired_ = false; *c = cast_; return true; }      // a cast without A has just been made
    bool Moving() const { return phase_ >= 2; }                    // the forward stroke runs: letting go of A now is a cast by swing
    bool Winding() const { return phase_ == 1; }
    fl Back() const { return back_; }                              // the angle of the wind-up, for the picture
    // A was let go during the forward stroke. Where the readings say when that was (Motion::a), the speed of that very moment counts, not that of the picture after it: at 26
    // pictures a second the hand is past its fastest by then.
    Cast Let();
    bool Late() const;                                                // the stroke is over and A is still down: the line goes, late
    fl Jerk() { const fl j = jerk_; jerk_ = 0; return j; }         // the hardest jerk since the last question, degrees a second; 0: none
    void Settle(bool now) { settle_ = now; }                       // how the card is held now is how it is held; false: from here on a lean counts
    fl LeanX() const { return lean_x_; }                           // -1..1, right side down is 1
    fl LeanY() const { return lean_y_; }                           // -1..1, lower edge down (the card held up) is 1
    // How far the card has pointed aside since the last question, in degrees: x to the right, y down, whichever way it is held (it knows where up is).
    void Aim(fl* x, fl* y) { *x = aim_x_; *y = aim_y_; aim_x_ = aim_y_ = 0; }
    int Nods() { const int n = nods_; nods_ = 0; return n; }       // small turns up and down that changed their direction since the last question
    bool Quiet() const { return busy_ < 0.25f; }                   // nobody has moved the card for a while: whoever plays, plays with the keys
    bool Alive() const { return seen_ > 0; }                       // there is a sensor and it speaks

private:
    fl Power() const;
    Cast Made() const;                                             // the line goes now
    int phase_ = 0;                                                // 0 rest 1 back 2 forward 3 forward, past its fastest
    fl ux_ = 0, uy_ = 0, uz_ = 0, back_ = 0, angle_ = 0, peak_ = 0, now_ = 0, pull_ = 0, rest_ = 0, slow_ = 0, calm_ = 0, jerk_ = 0, over_ = 0;
    fl gx_ = 0, gy_ = 0, gz_ = 0, nx_ = 0, ny_ = 0, nz_ = 1, lean_x_ = 0, lean_y_ = 0; fl aim_x_ = 0, aim_y_ = 0, busy_ = 0; int nods_ = 0, nod_ = 0; int down_ = -1; bool settle_ = true, let_ = false, fired_ = false, side_ = false; int seen_ = 0; Cast cast_, made_;
};
}  // namespace games::tide
