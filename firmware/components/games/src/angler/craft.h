// The techniques after the first five (cast, strike, reel, lean, depth): eight things a hand can learn, one after the other. Somebody tells of each (content/tidings/tales_craft.txt),
// the next bite is for practising it and cannot go wrong, and from then on some animals ask for it. Every one can be done with the card in the air or with keys alone.
//
// While one is being asked for, the fight stands still: there is only this to do. It lasts a few seconds, says by the motor and the lamps how it goes, and is never the end of a
// catch: done well, the animal tires at once; missed, it gains some line.
#pragma once
#include "../extra/base.h"

namespace games { class Pen; }
namespace games::tide {
using namespace extra;
class App; class World; struct Keys;

enum Craft : uint8_t { cfPluck, cfJig, cfPump, cfGive, cfRush, cfTwice, cfShake, cfTrace, kCrafts };
const char* CraftName(int craft, bool zh);
const char* CraftHow(int craft, bool motion, bool zh);                    // in one line, for the card in the air or for the keys
void DrawCraftSign(Pen& p, int craft, int x, int y);                     // 22 x 15, for the log book
int CraftKinds(int craft);                                               // from so many kinds in the log on somebody tells of it
uint32_t CraftsOf(int fish, int mm10, int water);                        // which of them this animal can ask for (bits)
constexpr int kMasters[4] = {1, 30, 250, 1500};                          // done so often: knows it, is used to it, is good at it, is a master
int CraftLevel(int times);                                               // 0..4

// What can be tuned on the real card.
struct CraftRules {
    fl beat = 0.66f, near = 0.15f;             // pluck: seconds between two beats, and how far beside one a tap may be
    fl nod_low = 2.4f, nod_high = 7.5f;        // jig: so many turns up and down in a second are right (SwingRules::nod: what counts as one)
    fl lift = 0.4f, drop = 0.12f;              // pump: how far the card has to be raised (of a full lean) and lowered again
    fl give = -0.35f;                          // give: how far it has to be lowered
    fl twice_from = 0.42f, twice = 0.36f;      // twice: when the second strike is due, and how long
    fl shake = 170;                            // shake: turning this fast (on average, degrees a second) frees the line in the shortest time
    fl reach = 2.1f, radius = 9;               // trace: pixels for a degree, and how close to a mark one has to come
};
extern const CraftRules kCraft;

class Trial {
public:
    void Begin(int craft, bool learning, int level, fl force, uint32_t seed);
    void Stop() { craft_ = -1; }
    bool On() const { return craft_ >= 0; }
    int What() const { return craft_; }
    bool Step(const Keys& k, App& g);                                    // true: it is over now
    bool Well() const { return well_; }
    bool Up() const { return up_; }                                      // pump: it has been raised, and is to come down
    void Aim(num* dx, num* dy) const { *dx = mark_[at_ < marks_ ? at_ : 0].x - x_; *dy = mark_[at_ < marks_ ? at_ : 0].y - y_; }      // trace: where to, for tests
    fl Pull() const { return pull_; }                                    // how tight the line is meanwhile, for rod and line
    fl Gives() const { return gives_; }                                  // the line that goes out (> 0) or comes in, metres a second
    void Draw(Pen& p, App& g, int x, int y) const;                       // x, y: the float, or where the line enters the water
    void Play(Keys* k, App& g) const;                                    // for the one who plays when nobody does

private:
    void Path(uint32_t seed);
    struct Spot { fl x, y; };
    Spot At(fl q) const;                                                 // the line to draw, q from 0 to 1
    fl Beat() const { return std::fmod(t_, beat_); }
    int craft_ = -1, hits_ = 0, need_ = 3, side_ = 0, shape_ = 0, at_ = 0; bool learning_ = false, well_ = false, up_ = false, open_ = false, hit_ = false;
    fl t_ = 0, most_ = 5, leeway_ = 1, beat_ = 0.66f, fill_ = 0, pace_ = 0, pull_ = 0.5f, gives_ = 0, last_ = 9, glow_ = 0, x_ = 0, y_ = 0, idle_ = 0, force_ = 1;
    static constexpr int kMarks = 13; Spot mark_[kMarks] = {}; int marks_ = 0; fl turn_ = 0, flip_ = 1;
};
}  // namespace games::tide
