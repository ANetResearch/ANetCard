// The fight on the line (docs/fight.md): four ways in turn, each asking something else of the same key, and what comes in between.
//
//   rhythm   the fish stands against one: a press at each nod of the tip
//   hammer   it swims at one: fast presses take in the slack; on a tight line each of them pulls, and too fast they heat the line until it is cut
//   hold     it swims to and fro: a heavy rod is raised (A down) and sinks (A up); the line has to stay over the head of the fish
//   give     it runs or dives: hands off, and short taps brake the spool
//
// This part knows nothing of pages, pictures or the card: it is given keys and says what is to be felt and heard. So hands with human times can be put to it by the
// thousand (host/fights.cc).
#pragma once
#include "../extra/base.h"

namespace games::tide {
using namespace extra;

struct Temper { uint8_t steady = 5, dash = 5, weave = 5, dive = 5, nerve = 3; };      // 0..9: how steady its beat is; how often and how suddenly it comes at one; how far it swims to and fro; how often and how long it goes down; jumps, snags and false bites
enum Bout1 : uint8_t { boRhythm, boHammer, boHold, boGive, kBouts };
enum Event1 : uint8_t { evNone, evJump, evSnag, evBird, kEvents };

struct FightRules {
    fl most = 24, most_hard = 86;                  // seconds: no fight is longer, with an early fish and with the hardest
    fl warn = 0.6f, warn_least = 0.35f;            // so long before it changes one feels what comes
    fl burst = 0.22f, slip = 1.1f;                 // seconds of too much pull until the line is cut; of loose line until the hook falls out
    fl calm = 0.32f, settle = 1.1f;                // the pull of a quiet line, and how fast it goes back to that
    fl beat0 = 0.95f, beat1 = 0.6f;                // seconds between two nods, of a slow and of a quick fish
    fl early = 0.15f, late = 0.34f, sharp = 0.1f;  // a press so long before or after the nod is on it; for the hardest fish so much less
    fl off = 0.34f, on = 0.1f;                     // what a press beside the beat, and one on it, adds to the pull
    fl press = 0.36f, loose = 1.75f;               // hammer: metres for one press; so much slack is too much
    fl tight = 0.26f;                              // what a press on a tight line adds
    fl heat = 0.13f, cool = 0.45f;                 // what each press beyond the limit adds to the heat, and what a second takes away
    fl up = 3.6f, down = 2.7f;                     // hold: how fast the rod gains speed, raised and sinking (heights of the rod, a second squared)
    fl width = 0.2f, narrow = 0.045f;                // so far off is still right; for the hardest so much less
    fl wrong = 0.285f, wrong_hard = 0.038f;          // what one mistake takes from the hook, with an early fish and with the hardest, whose fights are long
    fl brake = 0.65f, tap = 0.15f, grip = 2.6f;     // give: what is left of the speed after a tap; what it adds to the pull; what holding on adds in a second
};
extern const FightRules kFight;

// Every mistake works the hook loose, and nothing makes it fast again: so a fight is lost by many small ones, or by one that cuts the line.
struct Tackle { fl wait = 1, heat = 5.8f, light = 1, metres = 1, spool = 60, tire = 1, leap = 1, give = 1, jar = 0; };      // warnings longer; presses a second that the line bears; how light the rod is; metres for a turn; line there is; how soon an animal tires; what a leap costs; how easily the spool gives; a line that does not stretch
struct Press { bool a = false, ha = false, left = false, right = false, down = false, b = false; int nods = 0; };

// The orders of the last fights: none of one species begins like one of its last twenty.
class Orders {
public:
    bool Fresh(int species, uint8_t order) const { int left = 20; for (int i = 1; i <= kKept && left; ++i) { const Kept& k = was_[(at_ + kKept - i) % kKept]; if (k.species != species) continue; if (k.order == order) return false; --left; } return true; }
    void Keep(int species, uint8_t order) { was_[at_] = {static_cast<int16_t>(species), order}; at_ = (at_ + 1) % kKept; }
private:
    static constexpr int kKept = 64; struct Kept { int16_t species = -1; uint8_t order = 0; }; Kept was_[kKept]; int at_ = 0;
};

class Bout {
public:
    // What is to be felt and heard: Say, one after the other, until none is left.
    enum Say : uint8_t { sNone, sShow, sSoonRhythm, sSoonHammer, sSoonHold, sSoonGive, sNod, sOn, sOff, sMiss, sWind, sKnock, sFlutter, sLow, sHigh, sTick, sBrake, sJump, sJumped, sSlap, sSnag, sWarmer, sColder, sFree, sBird, sBirdGone, sTurn, sHot, sLoose, sSays };
    enum End : uint8_t { eNone, eLanded, eCut, eHeat, eSlack, eEmpty, eOff, eTaken };

    void Begin(const Temper& t, fl force, fl strength, fl line, fl hook, const Tackle& gear, uint32_t seed, int only = -1, bool quick = false);      // only: this one alone, for the first fish; quick: whoever has fought often is warned later
    void Step(const Press& p, fl dt);
    bool Next(Say* s, int* n) { if (said_ == heard_) return false; *s = what_[heard_ & 15]; *n = many_[heard_ & 15]; ++heard_; return true; }

    uint8_t Order() const { return static_cast<uint8_t>(plan_[0] | plan_[1] << 2 | plan_[2] << 4); }      // how it begins: the first three parts
    void Begin(const Temper& t, fl force, fl strength, fl line, fl hook, const Tackle& gear, uint32_t seed, int only, bool quick, Orders* past, int species) { for (int i = 0; i < 250; ++i) { Begin(t, force, strength, line, hook, gear, seed + static_cast<uint32_t>(i) * 7919, only, quick); if (only >= 0 || past->Fresh(species, Order())) break; } if (only < 0) past->Keep(species, Order()); }
    End Over() const { return end_; }
    Bout1 Now() const { return now_; }
    Bout1 Soon() const { return next_; }
    Event1 Between() const { return event_; }
    bool Showing() const { return show_ > 0; }                                // the first second or two: how heavy it is and how fast it runs; nothing has to be done
    fl Hard() const { return hard_; }                                         // 0..1
    fl Warned() const { return warn_ > 0 ? warn_ / warn_all_ : 0; }          // 1..0 while the change is announced
    fl Line() const { return line_; }
    fl Pull() const { return pull_; }
    fl Fresh() const { return stam_; }
    fl Heat() const { return heat_; }
    fl Slack() const { return slack_; }                                       // metres
    fl Slackest() const { return kFight.loose; }
    fl Phase() const { return beat_t_ / beat_; }                              // of the beat: 0 the nod
    fl BeatLeft() const { return beat_ - beat_t_; }
    int Row() const { return row_; }
    fl Rod() const { return rod_; }
    fl Mark() const { return mark_; }                                         // where the rod has to be
    fl Width() const { return width_; }
    fl Speed() const { return spool_; }                                       // of the spool, metres a second
    fl Hum() const { return hum_; }                                           // what goes on in the hand, 0..1
    fl Time() const { return t_; }
    fl Hook() const { return hook_; }                                         // how fast it still sits, 0..1
    int Wrongs() const { return wrongs_; }
    int Parts() const { return parts_; }
    int Left() const { return side_; }                                        // snag: -1 the left is right, 1 the right
    Bout1 Fault() const { return fault_; }                                    // in which of them it was lost
    void Set(fl line) { line_ = line; }
    void Shift(fl fresh, fl hook) { stam_ = Sat(stam_ + fresh, 0, 1); hook_ = Sat(hook_ + hook * hook_, 0.05f, 1); }      // what else has happened to it
    void Force(Bout1 b) { show_ = 0; next_ = b; warn_ = warn_all_ = 0.6f; }                 // for pictures and tests
    void Force(Event1 e) { show_ = 0; warn_ = 0; if (!parts_) Start(); event_ = e; event_t_ = 0; side_ = 1; count_ = 0; }

private:
    fl Rnd() { seed_ ^= seed_ << 13; seed_ ^= seed_ >> 17; seed_ ^= seed_ << 5; return (seed_ & 0xffffff) / 16777216.0f; }
    fl Rnd(fl a, fl b) { return a + (b - a) * Rnd(); }
    void Tell(Say s, int n = 0) { what_[said_ & 15] = s; many_[said_ & 15] = static_cast<int8_t>(n); ++said_; if (said_ - heard_ > 16) heard_ = said_ - 16; }
    void Choose(); void Plan();
    void Start();
    void Lose(End e) { end_ = e; fault_ = now_; }
    void Wrong(fl k = 1) { const int was = static_cast<int>(hook_ * 3.99f); hook_ -= k * Lerp(kFight.wrong, kFight.wrong_hard, hard_); ++wrongs_; if (hook_ <= 0) Lose(eOff); else if (static_cast<int>(hook_ * 3.99f) < was) Tell(sLoose, was); }
    void Take(fl metres) { line_ -= metres * gain_ * (1 + 0.9f * (1 - stam_)) * (1 + 3 * Late()); }
    fl Late() const { return Sat((t_ - 0.55f * limit_) / (0.35f * limit_)); }      // nothing fights for ever: it tires for good, and at the end it is simply brought in
    void Tire(fl part) { stam_ = std::max(0.0f, stam_ - part * gear_.tire / tough_); }
    void Rhythm(const Press& p, fl dt); void Hammer(const Press& p, fl dt); void Hold(const Press& p, fl dt); void Give(const Press& p, fl dt); bool Event(const Press& p, fl dt);

    Temper t_is_; Tackle gear_; uint32_t seed_ = 1; End end_ = eNone; Bout1 now_ = boRhythm, next_ = boRhythm, fault_ = boRhythm; Event1 event_ = evNone; fl show_ = 0, hard_ = 0; int wrongs_ = 0, only_ = -1, parts_ = 0, row_ = 0, side_ = 1, count_ = 0, shaken_ = 0, events_ = 0; bool hot_ = false, quick_ = false, pressed_ = false, turned_ = false;
    Bout1 plan_[12] = {}; uint8_t said_ = 0, heard_ = 0; Say what_[16] = {}; int8_t many_[16] = {};
    fl limit_ = 25, t_ = 0, line_ = 20, line0_ = 20, pull_ = 0.3f, stam_ = 1, force_ = 1, ratio_ = 1, tough_ = 3, gain_ = 1, hook_ = 1, over_ = 0, loose_ = 0, warn_ = 0, warn_all_ = 1, part_t_ = 0, part_ = 3, hum_ = 0;
    fl beat_ = 0.8f, beat_t_ = 0, held_ = 0, heat_ = 0, slack_ = 0, since_ = 9, comes_ = 1.5f, surge_ = 1, surge_t_ = 0, rod_ = 0.4f, rod_v_ = 0, mark_ = 0.5f, mark_v_ = 0, mark_to_ = 0.5f, mark_t_ = 0, width_ = 0.19f, near_ = 0.13f, far_ = 0.31f, tick_ = 0, out_ = 0, spool_ = 0, event_t_ = 0, event_at_ = 99;
};
}  // namespace games::tide
