// "Memory palace": a room shows itself for a moment, then it is dark, and one walks by heart to the small thing that lies there. Each thing
// opens a door, and the palace grows. The same game as launch/site/src/js/os/games/palace of the page, step by step.
//   rooms   the seven kinds of rooms, their floors, the plan      visit   the rules, in fixed steps      player   who plays by itself
//   view    the picture and its light                             walls, plan, art   what is drawn
#include "games/game.h"
#include "plan.h"
#include "player.h"
#include "view.h"

namespace games {
namespace {

class Palace final : public Game {
public:
    Palace(uint32_t seed, int best) : visit_(seed, best), view_(visit_), seed_(seed) {}
    void Run(num dt, HandSource& hands, Sink& out) override {
        rest_ = std::min(rest_ + dt, 0.16);
        while (rest_ >= kStep - 1e-6) {
            rest_ -= kStep;
            visit_.Step(hands.Next());
            view_.Update();
            for (int i = 0; i < visit_.outs; ++i) out.Sound(visit_.out[i].name, visit_.out[i].n);
        }
        std::copy(visit_.lamps, visit_.lamps + 6, lamps);
    }
    Pen& Draw() override { Pen& p = view_.Draw(); shake_x = view_.ShakeX(); shake_y = view_.ShakeY(); return p; }
    int Score() const override { return visit_.score; }
    bool Over() const override { return visit_.over; }
    Player* Auto() override { if (!player_) player_ = std::make_unique<palace_::Walker>(visit_, seed_ + visit_.t); return player_.get(); }
private:
    palace_::Visit visit_; palace_::View view_; std::unique_ptr<palace_::Walker> player_; uint32_t seed_; num rest_ = 0;
};

}  // namespace

const Meta kPalaceMeta{.id = "palace", .name_en = "Memory palace", .name_zh = "记忆宫殿", .unit_en = "{n}", .unit_zh = "{n}", .hour = 1.0f, .hands = Meta::kCross};
Game* BeginPalace(uint32_t seed, int best) { return new Palace(seed, best); }
void CoverPalace(Pen& p, num t) { palace_::DrawLabel(p, t); }

}  // namespace games
