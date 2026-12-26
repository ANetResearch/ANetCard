// "Quiet": dodge what wants something. The little face lies in its chair on the roof; then the first letter comes. rules.h is the game in numbers,
// waves.cc what comes and when, view.h the picture, scene.h what stands behind it, art.h the drawings, player.h the one who plays when nobody is
// there. Here: time, input, sounds and lamps, as the shelf wants them (index.js of the page).
#include <new>

#include "player.h"
#include "view.h"

namespace games {
namespace quiet_ {
namespace {
constexpr int kLater = 21;                                  // steps from the last hit to the sound of the end
// what comes sounds its own note: low at the left, high at the right; from the side: high above, low below
int Note(const Thing& q) { return std::max(0, std::min(9, Round(q.dx && !q.dy ? 9 - q.y / 9 : (q.x - 8) / 16))); }

class QuietGame : public Game {
public:
    QuietGame(uint32_t seed, int best) : world_(seed), view_(world_), best_(best) {}
    void Run(num dt, HandSource& hands, Sink& out) override {
        rest_ = std::min(rest_ + (dt > 0 ? dt : 0), 0.16);
        while (rest_ >= kStep - 1e-9) {
            rest_ -= kStep;
            const bool was = world_.over;
            world_.Step(hands.Next());
            view_.Update(kStep);
            for (int i = 0; i < world_.out_n; ++i) Tell(world_.out[i], out);
            if (!was) continue;
            if (++after_ == kLater) out.Sound(world_.score > best_ ? "best" : "over");
            if (after_ == Round(kStrikes * 60)) out.Sound("cat", 1);
            if (after_ == kLies * 60) out.Sound("cat", 0);      // and then it is quiet
        }
        std::copy(view_.lamps, view_.lamps + 6, lamps);
    }
    Pen& Draw() override { return view_.Draw(); }
    int Score() const override { return world_.score; }
    bool Over() const override { return world_.over; }
    // the card plays on from where the face is
    Player* Auto() override { if (!player_) player_.reset(new (std::nothrow) Thumb(world_, world_.seed + world_.n)); return player_.get(); }

private:
    void Tell(const Event& e, Sink& out) const {
        const World& w = world_; const What kind = e.q ? e.q->kind : What::kNone;
        switch (e.type) {
            case Told::kBeat: if (!w.Night() && w.b > w.still) out.Sound("pulse", e.n); break;
            case Told::kCome:
                if (e.q->mute || kind == What::kRing || kind == What::kPhone || kind == What::kWindow) break;
                if (kind == What::kDay || kind == What::kBox) out.Sound("page"); else out.Sound("ping", Note(*e.q));
                break;
            case Told::kGo: if (e.q->way == Way::kRing) out.Sound("ring", e.q->n); break;
            case Told::kOpen: out.Sound("window", 0); break;
            case Told::kClosed: out.Sound("window", 1); break;
            case Told::kNear: out.Sound("near", std::min(5, e.n - 1)); break;
            case Told::kTake: out.Sound("take", e.n); if (kind == What::kCat) out.Sound("cat", 0); else if (kind == What::kLeaf) out.Sound("wind"); break;
            case Told::kPaw: out.Sound("cat", 1); break;
            case Told::kFriends: out.Sound("touch"); break;
            case Told::kSplit: out.Sound("words"); break;
            case Told::kLand: if (kind == What::kClock) out.Sound("alarm"); else out.Sound("land", kind == What::kBig ? 1 : 0); break;
            case Told::kWords: out.Sound("words"); break;
            case Told::kFull: out.Sound("full"); break;
            case Told::kHush: out.Sound("hush"); break;
            case Told::kHit: out.Sound("hit"); break;
            case Told::kNight: out.Sound("place"); break;
            default: break;
        }
    }

    World world_; View view_; std::unique_ptr<Thumb> player_;
    const int best_; num rest_ = 0; int after_ = 0;
};
}  // namespace
}  // namespace quiet_

const Meta kQuietMeta = {"quiet", "Quiet", "静一静", "{n}", "{n}", 0.86f, Meta::kCross};      // the score is points: they have no unit on the page
Game* BeginQuiet(uint32_t seed, int best) { return new quiet_::QuietGame(seed, best); }

}  // namespace games
