// Out on the water: the cast, the float, the strike, the fight. This page is what the hand feels, so all its numbers stand together at the top.
//
// Nobody sees the animals: they swim about, but only the signs they give are drawn (Sign), fewer the less clear the water is (World::ClearAt). What is on the hook is
// known when it leaves the water. All bodies have one scale, that of the hero: 24 pixels are 1.2 metres.
//
// Distances: 4 pixels are a metre, the hero stands at x = 30, the line leaves the rod at x = 54 and falls on the water from x = 58 on. A layer of water has 24 rows.
//
// The page is in two parts: SeaRules (sea.cc) is what happens, Sea (sea_draw.cc) is how it looks. Both cards play by the same rules, so that the same fish is as hard to
// catch on either; the rules draw nothing and know nothing of the memory a picture takes.
#pragma once
#include "app.h"
#include "craft.h"

namespace games::tide::sea {
constexpr int kHeroX = 30, kFirst = 58, kPx = 4, kWide = 440, kSurf = 40, kMany = 7;
struct Rules {
    fl minutes = 4;                        // of the day in one second while one waits
    fl keys = 0.68f, perfect = 1.08f;      // keys alone reach this part of what the rod can; a perfect cast adds this
    fl meter = 1.35f, top = 0.93f;         // the meter of the keys: seconds up and down, and where perfect begins
    fl fast = 0.24f;                       // a strike within this time is clean
    fl near_x = 40, near_y = 17;           // how close the hook must hang to be noticed
    fl liked = 1.3f, other = 0.38f;        // how soon a fish takes notice, per second, with the bait it likes and with any other
    fl reel = 0.36f, ease = 0.12f;         // what A adds to the pull of the line, and what letting go takes away
    fl up = 3.4f, down = 4.6f;             // how fast the line tightens and loosens
    fl low = 0.42f, high = 0.86f;          // between these the fish tires best
    fl burst = 0.5f, slip = 1.6f;          // seconds above 1 until it breaks, seconds without any pull until the hook falls out
    fl warn = 0.62f;                       // so long before it moves one feels and hears what it is about to do
    fl grade[3] = {0.24f, 0.48f, 0.75f};   // the strike: clean, good (seconds), late (part of the time there is), and what comes after
    fl bite[4] = {1, 0.8f, 0.6f, 0.45f};   // how deep the hook sits then; a leap that is not answered takes `leap` away
    fl leap = 0.32f;
    fl large = 13, huge = 17, tired = 0.42f, close = 8, breath = 0.8f, off = 5.5f;      // so strong an animal gets its breath back once, or twice: when it is so tired, or so close, it dives, lies on the ground, and runs again, so many metres a second
    fl swallow = 3.4f, shark = 5.6f, loose = 2.4f;      // seconds: until the large one has swallowed the small one; until the shark is there; of loose line until it loses interest
};
constexpr Rules K;
enum Do : uint8_t { dReady, dMeter, dFly, dWait, dBite, dFight, dLand, dLost, dHome };
// What it does on the line for a second or two. The last six belong to those that are no fishes: a shrimp flicks its tail, a crab holds on to the ground, a squid pulls in
// beats with a pause between them, an octopus sucks itself fast, a shell is only heavy, and a jellyfish is nearly nothing and tears if one is rough.
enum Way : uint8_t { wRest, wSwim, wRun, wDive, wJump, wShake, wSulk, wSpin, wFlick, wCling, wJet, wSuck, wDead, wSoft, wNear, wWays };      // wNear: it comes towards the one who fishes, and the line hangs
constexpr fl kPull[wWays] = {0.12f, 0.38f, 1.0f, 0.86f, 0.55f, 0.75f, 0.66f, 0.7f, 0.95f, 0.72f, 1.05f, 0.8f, 0.34f, 0.1f, 0.03f};
// What answers it: 1 hold the rod to the left, against its pull; 2 raise it; 3 lower it; 4 reel. 0: nothing.
constexpr int kNeed[wWays] = {0, 0, 1, 2, 3, 0, 2, 0, 0, 2, 1, 2, 0, 0, 4};
struct Sign { uint8_t kind = 0, shape = 0; bool wide = false; fl x = 0, y = 0, v = 0, t = 0, life = 0; int n = 0; };      // what the water shows of somebody: SignId, for `life` seconds
struct Fishy { uint8_t rounds = 0; fl sign = 3; int form = 0; int fish = -2, find = -1, mm10 = 0, n = 0; fl x = 0, y = 0, v = 0, shy = 0, face = 1; bool keen = false, old = false; };
struct Drop { fl x, y, vx, vy, life; uint32_t c; };
inline int To(fl v) { return R(v); }
inline int Scale(int mm10) { return std::clamp(R(mm10 * 0.02f), 2, 120); }      // pixels of a body so long

class SeaRules : public Page {
public:
    explicit SeaRules(App& a) : Page(a) {}
    void Enter() override;
    void Step(const Keys& k) override;
    Keys Play() override;

protected:
    fl Eye() const { const fl to = bx_ - 96; return to <= 0 ? 0 : to < 54 ? std::min(to, 16.0f) : std::min(to, kWide - 160.0f); }
    int Deep() const { return g.w.Layers(place_) * kLayer; }
    void Set(Do d);
    void Mood();
    void Spray(fl x, fl y, int n, fl hard, uint32_t c = 0);
    void Leave();
    void Sounds();
    void Spawn(int i, bool anywhere);
    const Species& kFish_(int i) const { return kFish[std::max(0, all_[i].fish)]; }
    void Swim(int i);
    static int Shape(int fish) { return Has(fish, qLong) ? 2 : Has(fish, qFlat) ? 3 : Has(fish, qRound) ? 1 : 0; }      // slim, high, long, flat: a group, never a kind
    void Put(int kind, fl x, fl y, fl life, fl v, int n, int shape = 0);
    void Emit(const Fishy& f);
    void Ready(const Keys& k);
    void Meter(const Keys& k);
    void Throw(fl power, bool perfect, bool swing, bool side);
    void Fly();
    void Gather();
    void Scrap();
    void Old();
    void Wait(const Keys& k);
    void Notice(int i);
    void Pull_in();
    void Bite(const Keys& k);
    void Wants(int i);
    void Ask(int c);
    void Learn(bool well);
    int Due() const;
    bool Trying(const Keys& k);
    void Hooked(fl);
    void Weigh();
    void Next();
    void Met();
    bool Answers(int need, bool left, bool up, bool down, bool reel) const { return need == 1 ? left : need == 2 ? up : need == 3 ? down || !reel : need == 4 && reel; }
    bool Eaten();
    bool Swallows(bool reel);
    bool Hunted(bool reel);
    Way Choose();
    void Start(Way w);
    fl FishX() const { return 62 + 88 * (1 - std::exp(-line_ / 30)); }
    fl FishY() const { if (jump_ >= 0 && way_ == wJump) return -std::sin(Sat(jump_ / 0.95f) * kPiF) * (12 + std::min(16.0f, force_)); return 7 + 34 * (1 - std::exp(-depth_px_ / 44)); }
    void Fight(const Keys& k);
    void Gone(const char* what, const char* why, Call c);
    void Land();
    void Tell(const char* s, fl secs);
    void Best(Keys* k) const;

    bool calm_ = false;                                                  // in the calm nothing is to be seen: neither signs nor what the float does; one feels it
    Trial trial_; uint32_t wants_ = 0, asked_ = 0; int lesson_ = -1;
    int look_ = -99, place_ = 0, scene_ = 0, minute_ = -1, sky_ = 0, on_ = -1, tells_ = 0, need_ = 0, frame_ = 0, timing_ = 0, trip_ = 0, cast_ = 0; uint32_t drop_ = 0; Do do_ = dReady; Way way_ = wRest; Air air_; Fishy all_[kMany]; Drop drops_[36] = {}; Sign signs_[12]; fl clear_ = 0.5f, sign_x_ = 0, sign_y_ = 0, sign_t_ = 99; int sign_ = 0, sign_kind_ = -1, sweep_ = 1; char said_[44] = "";
    // the fight: what comes next and for how long it is announced, whether it was answered, how many in a row; how deep the hook sits; the one that eats, the one that hunts
    int winds_ = 0, chain_ = 0; fl away_ = 0; Way soon_ = wRest; fl soon_t_ = 0, well_ = 0, turned_head_ = 0, hooked_ = 1, swallow_ = 0, hasty_ = 0, shark_ = 0, loose_ = 0, hunt_at_ = 0; bool answered_ = false, ate_ = false, hunted_ = false, half_ = false; int row_ = 0, grade_ = 1, inner_ = -1, last_fish_ = -1, again_ = 0; char why_[44] = "";
    int box_ = -1; fl sea_at_ = 0; bool broke_ = false, stay_ = false, fished_ = false, run_ = false, bloom_ = false; bool held_a_ = false, swung_ = false, perfect_ = false, swing_ = false, low_ = false, farther_ = false, clean_ = false, last_ = false, slap_ = false, top_ = false, met_ = false, first_ = false, told_dusk_ = false;
    fl do_t_ = 0, power_ = 0, dist_ = 20, cast_far_ = 0.2f, fly_ = 1, bx_ = 0, by_ = 0, hook_ = 0, depth_ = 22, dip_ = 0, lift_ = 0, nudge_ = 0, tell_ = 0, next_ = 0, window_ = 1, cam_ = 0, cam_to_ = 0, cam_y_ = 0, cam_y_to_ = 0, bait_t_ = 0, said_t_ = 0, flash_ = 0, thunder_ = 0, trail_ = 0, hush_ = 0;
    fl line_ = 0, depth_px_ = 0, pull_ = 0, stam_ = 1, over_ = 0, slack_ = 0, way_t_ = 0, way_end_ = 0, force_ = 1, tough_ = 4, ratio_ = 1, jump_ = -1, good_ = 0, low_at_ = K.low, high_at_ = K.high, clicks_ = 0, turned_ = 0, hand_t_ = 0, to_ = 0.8f;
};
}  // namespace games::tide::sea
