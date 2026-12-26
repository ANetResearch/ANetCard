// "Run": the smiley runs by itself, through a year in one day, and one key jumps (index.js). course.cc the way, written like music; race.cc the
// rules; hand.cc the one who plays when nobody does; view.cc and places.cc the picture.
#include "games/game.h"
#include "hand.h"
#include "view.h"

namespace games {
namespace run_ {
namespace {

// a round begins in a place that this visitor has reached before
int From(uint32_t seed, int best) { int open[5] = {0}, n = 1; for (int k : {1, 3, 5, 8}) if (k * 100 <= best) open[n++] = k; return open[seed % n]; }

class RunGame final : public Game {
public:
    RunGame(uint32_t seed, int best) : w_(seed, From(seed, best), best < 300 ? 0 : 1, best < 100, best), view_(w_), hand_(w_, seed, seed & 1 ? kFirst : kPractised) {}
    void Run(num dt, HandSource& hands, Sink& out) override {
        rest_ = std::min(0.16, rest_ + dt);
        while (rest_ >= kStep) { rest_ -= kStep; Step(hands.Next(), out); }
        Shine();
    }
    Pen& Draw() override { return view_.Draw(); }
    int Score() const override { return w_.score(); }
    bool Over() const override { return w_.over; }
    Player* Auto() override { return &hand_; }

private:
    void Step(const Hands& k, Sink& out);
    void Shine();
    Race w_; View view_; Hand hand_; num rest_ = 0; bool last_ = false;
};

void RunGame::Step(const Hands& k, Sink& out) {
    const int was = Floor(w_.beat() * 4); const Events& events = w_.Step(k.a || k.up, k.down); const int beat = Floor(w_.beat() * 4);
    view_.Update(kStep, events);
    if (beat > was && w_.b.ground && w_.mode == Race::kRun) out.Sound("step", beat);
    for (const Event& e : events) switch (e.type) {
        case eSaved: out.Sound("friend", 1); out.Sound("jump", 1); break;
        case eHit: {
            const What h = e.hit->kind; const Place p = h == oFallen ? w_.place() : pStreet;
            out.Sound(h == oPuddle ? "splash" : p == pHarbour ? "dip" : p == pRoofs ? "wind" : "hit");
            if (h == oCat || h == oCats || h == oComes) out.Sound("cat");
            break;
        }
        case eFly: out.Sound("wind"); break;
        case eOff: break;
        case eJump: out.Sound("jump"); break;
        case eLand: out.Sound("land", e.v > 170); break;
        case eNear: out.Sound("near", e.n); break;
        case eTake: out.Sound("take", e.n); break;
        case eFriend: out.Sound("friend"); break;
        case eRecord: out.Sound("hundred", 8); break;
        case eBeat: out.Sound("pulse", e.n % 4); break;
        case eHundred: out.Sound("hundred", e.n); break;
        case ePlace: out.Sound("place"); break;
        case eBell: out.Sound("bell"); break;
    }
    // a little later, when the shelf writes the number: further than ever, or home
    if (w_.over && !last_ && w_.mode_t > 0.35) { last_ = true; out.Sound(w_.best && w_.score() > w_.best ? "best" : "over"); }
}

// the five lamps of the card are the five small things; with a friend beside one they beat with the steps; every hundred they run once
void RunGame::Shine() {
    const num p = view_.pop / 0.12, m = w_.over ? w_.mode_t : 0, b = 1 - Mod(w_.beat(), 1); const int n = w_.with_friend ? 5 : w_.lamps;
    for (int i = 0; i < 5; ++i) {
        const num on = i < n ? w_.with_friend ? 0.5 + 0.4 * b * b : 0.7 : 0, runs = p < 8 ? 1 - std::abs(p - i) : 0;
        lamps[i] = std::max(m > 2.2 && i == 2 ? 0.16 + 0.1 * std::sin(m * 1.6) : 0, std::max(on, runs) - m * 2.5);
    }
    lamps[5] = m ? std::max(0.0, 1 - m * 2.5) : 0;
}

// The label: a window on a round that goes on behind it, played by a good hand, from the park in blossom to the harbour and the roofs; when
// it is over, the next one begins.
struct Label {
    explicit Label(num t) : t(t) {}
    num t; Race w{12, 2, 1, false}; View view{w}; Hand hand{w, 12, kGood};
};
Label* label;

}  // namespace
}  // namespace run_

const Meta kRunMeta{"run", "Run", "快跑", "{n} m", "{n} 米", 0.42f, Meta::kA};
Game* BeginRun(uint32_t seed, int best) { return new run_::RunGame(seed, best); }

void CoverRun(Pen& p, num t) {
    using namespace run_;
    const bool again = label && t > label->t - kStep;
    if (!again || (label->w.over && label->w.mode_t > 6)) { const num from = again ? label->t : 0; delete label; label = new Label(from); }
    Race& w = label->w;
    w.c.arches.clear();
    for (; label->t < t; label->t += kStep) label->view.Update(kStep, w.Step(label->hand.Step().a, false));
    const Pen& q = label->view.Draw(); const int y0 = Round(std::max(0.0, w.b.h - 8) * 0.55) - 27, wide = std::min(p.w, q.w - 10);
    for (int y = std::max(0, y0); y < std::min(p.h, y0 + q.h); ++y) std::memcpy(p.data + y * p.w, q.data + (y - y0) * q.w + 10, static_cast<size_t>(wide) * 4);
}

}  // namespace games
