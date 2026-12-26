// "Quiet": everything wants something, and the little face wants its rest. The rules, in steps of 1/60 s and nothing but numbers: rules.js of the
// page. The world runs on a beat (b) with a swing: what comes moves fastest on the beat and nearly rests between two of them (Groove).
#pragma once
#include "games/game.h"
#include "games/parts.h"

namespace games::quiet_ {

constexpr num kTau = 2 * kPi, kCore = 2.5, kNear = 5;      // half of what can be hit of the face; so near is a near miss
constexpr struct { num x0, x1, y0, y1; } kField = {7, 153, 7, 74};      // where the middle of the face may be
constexpr int kDay = 7;                                     // waves to a day; after them the night
constexpr int kMaxThings = 80, kPool = 128, kList = 80;        // a wave has 68 things at most, and what is born of them comes when they are gone

inline num Groove(num b) { return b + 0.55 / kTau * std::sin(kTau * b); }
// Math.hypot as the engine of the page works it out, to the last bit: the automatic player decides by differences that small.
inline num Hypot(num a, num b) { a = std::abs(a); b = std::abs(b); const num m = std::max(a, b); if (!m) return 0; a /= m; b /= m; return std::sqrt(a * a + b * b) * m; }
inline num Within(num v, num a, num b) { return v < a ? a : v > b ? b : v; }

enum class What : uint8_t { kNone, kLetter, kLate, kBell, kDot, kDay, kTalk, kWord, kPhone, kBox, kBig, kMid, kClock, kRing, kWindow, kCup, kLeaf, kCat, kStar };
// go: along (dx, dy); belt: down, and round and round; hop: from beat to beat; ring: a circle that opens; window: stands open for a while;
// chase: after the face; still: stands there
enum class Way : uint8_t { kNone, kGo, kBelt, kHop, kRing, kWindow, kChase, kStill };
enum class Aim : uint8_t { kNone, kX, kY, kXY };

struct Thing {
    What kind = What::kNone; Way way = Way::kNone; Aim aim = Aim::kNone;
    num at = 0, go = 0, stay = 0;                           // beats: when it shows itself, when it moves, how long it stays
    num x = 0, y = 0, ox = 0, oy = 0, dx = 0, dy = 0, vx = 0, vy = 0, v = 0, w = 0, h = 0, s = 0, f = 0, p = 2, hx = 0, hy = 0, len = 0, r = 0, r0 = 0;
    num holes[2][2] = {};                                   // of a ring: the middle and half the width, in radians
    int n = 0, by = 0, look = 0, split = 0, hops = -1;
    bool dead = false, near = false, counted = false, off = false, open = false, asks = false, tray = false, mute = false, quiet = false, met = false;
    num gg = 0;                                             // Groove(go)
    uint32_t id = 0;                                        // no two have the same
    uint8_t slot = 0;
};
// Where q is at the beat b; gb: Groove(b)
void Place(Thing& q, num b, num gb);

// The things of a round live in one place, from the making of their wave until everybody has seen that they are gone.
class Pool {
public:
    Pool() { for (int i = 0; i < kPool; ++i) free_[i] = static_cast<uint8_t>(kPool - 1 - i); }
    Thing* New(const Thing& o);      // nullptr: full
    void Free(const Thing* q) { free_[n_++] = q->slot; }
private:
    Thing all_[kPool];
    uint8_t free_[kPool];
    int n_ = kPool;
    uint32_t id_ = 0;
};

// waves.cc: what comes, and when
enum class Name : uint8_t { kNone, kAlarm, kPost, kBells, kBelts, kPhone, kWindows, kDays, kTalk, kAll, kHops, kLate };
void Order(Random& r, Name (&plan)[kDay], bool first);      // the waves of a day; plan: those of the day before
num MakeWave(Name name, uint32_t seed, int no, num k, int day, Pool& pool, Thing** list, int& n);      // how many beats it lasts
void SortByTime(Thing** list, int n);

enum class Told : uint8_t { kBeat, kCome, kGo, kOpen, kClosed, kShut, kNear, kTake, kPaw, kFriends, kSplit, kLand, kWords, kFull, kHush, kHit, kShake, kNight, kWave, kOver, kClear, kNotYet };
enum class How : uint8_t { kNone, kStruck, kFall, kClosed, kShut, kFriends, kHush, kCup, kLeaf, kCat, kStar };      // the way something is over
struct Event {
    Told type; const Thing *q = nullptr, *o = nullptr; int n = 0; bool healed = false;
    How how = How::kNone; const Thing* const* things = nullptr; int count = 0;      // clear, shake: all that it touches
};

class World {
public:
    explicit World(uint32_t seed);
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    void Step(const Hands& keys);                           // what has happened is in out until the next step
    bool Night() const { return name == Name::kLate; }
    num LightNow() const;                                   // 0 first light, 1 night
    num Beat() const { static constexpr int kBeats[] = {36, 32, 30, 28, 27}; return kBeats[std::min(day, 4)]; }      // steps to a beat

    const uint32_t seed;
    int n = 0; num t = 0, b = 0; int day = 0, wave = -1; Name name = Name::kNone;
    num x = 103, y = 70, vx = 0, vy = 0;                    // it lies in its chair on the roof
    enum class Hand : uint8_t { kNone, kMouse, kFinger, kKeys } hand = Hand::kNone;
    int score = 0, badge = 0, freeze = 0, cat = 0; num safe = 0, moon = 0.7, hush_b = -1, still = -1;
    bool over = false;
    Thing* things[kMaxThings]; int things_n = 0;
    Thing* quiet[8]; int quiet_n = 0;
    Event out[64]; int out_n = 0;

private:
    void Say(const Event& e) { if (out_n < 64) out[out_n++] = e; }
    void Next();
    void Enter(Thing* q);
    bool Lead(const Hands& keys);
    bool Tapped() const { return t - down_at_ < 0.22 && far_ < 4; }
    void Move();
    void Chase(Thing& q, num moved);
    void Hop(Thing& q);
    Thing* Born(Thing&& o);
    void Meet();
    void Closed(const Thing& q);
    void Passed(const Thing& q);
    void TellFull() { if (moon >= 1 && !full_) { full_ = true; Say({Told::kFull}); } }
    void Take(const Thing& q);
    void Clear(How how, num beats);
    void DisturbNot();
    void Hit();
    void Sweep(Thing** a, int& n);

    Pool pool_; Random r_;
    Name plan_[kDay]; num from_ = 0, to_ = 1, gb_ = 0;      // gb: Groove(b)
    Thing* list_[kList]; int list_n_ = 0, head_ = 0;        // what is still to come of this wave
    Thing* gone_[kPool]; int gone_n_ = 0;                   // out of the game since the last step
    const Thing* told_[2 * kMaxThings]; int told_n_ = 0;       // the lists of the events
    int asleep_ = 0;                                        // the sender (Thing::by) that sleeps; a wave has one at most
    num tx_ = 103, ty_ = 70, px_ = 0, py_ = 0, kx_ = 0, ky_ = 0, down_at_ = -9, far_ = 0, early_ = 0, slow_ = 0, row_t_ = 0, rate_ = 1;
    int row_ = 0, calms_ = 0, was_badge_ = 0;
    bool was_a_ = true, was_down_ = true, hover_ = true, finger_ = false, asked_ = false, full_ = false;      // whoever still presses the key that began the game has not pressed A
    Thing* by_ = nullptr;
};

}  // namespace games::quiet_
