// "Small things": one day, played by the visitor or by the card. The cross key walks, A jumps. Something that points leads the smiley; a finger
// that stays down leads, and each time it comes down is a jump. (game/index.js)
#include <cstdio>
#include <cstring>
#include <string>

#include "games/cards.h"
#include "games/game.h"
#include "small/evening.h"
#include "small/player.h"
#include "small/view.h"

namespace games {
namespace small_ {
namespace {

constexpr int kNear = 14, kFar = 24, kOn = 15;      // px of the display round the smiley where the pointer does not lead; steps it goes on when the finger is lifted

class Small : public Game {
public:
    explicit Small(uint32_t seed) : day_(seed), walk_(day_), view_(walk_), auto_(walk_) {}

    void Run(num dt, HandSource& hands, Sink& out) override {
        rest_ = std::min(rest_ + dt, 0.16);
        while (rest_ >= kStep && !walk_.over) {
            rest_ -= kStep;
            walk_.Step(Lead(hands.Next()));
            joy_ += kStep; view_.Update(kStep);
            for (auto& e : walk_.out) Heard(e, out);
        }
        Shine();
    }
    Pen& Draw() override { return view_.Draw(); }
    int Score() const override { return walk_.found; }
    bool Over() const override { return walk_.over; }
    // the evening: what the day has brought, and a line for the diary
    bool LastPage(Pen& p, num t, Sink& out, bool chinese) override {
        if (!evening_) {
            int at = 0; for (const auto& q : day_.things) finds_.push_back({q.kind, walk_.Taken(at++)});
            Line(chinese); int n = 0; for (const char* c = line_; *c; ++c) n += (*c & 0xc0) != 0x80; evening_ = std::make_unique<Evening>(n);
        }
        p.Rect(0, 0, p.w, p.h, 0x0c0b0e); evening_->Draw(p, finds_, t, out);
        const Word& w = evening_->line;
        if (w.text) {
            int lines[4][2], left = w.letters; const int n = LettersWrap(line_, 142, 1, lines, 4), y0 = w.y / 2 + 13;
            for (int i = 0; i < n && left > 0; ++i) { std::string s(line_ + lines[i][0], lines[i][1] - lines[i][0]); size_t k = 0; while (k < s.size() && left > 0) { do ++k; while (k < s.size() && (s[k] & 0xc0) == 0x80); --left; } s.resize(k); Script o; o.align = Align::kLeft; o.e = 0; Letters(p, s.c_str(), 9, y0 + i * 15, 1, o); }
        }
        return evening_->done;
    }
    // the card plays on from where the smiley stands
    Player* Auto() override {
        if (!plays_) { plays_ = true; auto_.Begin(day_.seed + static_cast<uint32_t>(Round(walk_.t * 60))); }
        return &auto_;
    }

private:
    void Line(bool zh) {
        static constexpr const char* en[] = {"No", "One", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight", "Nine", "Ten", "Eleven", "Twelve", "Thirteen", "Fourteen", "Fifteen", "Sixteen", "Seventeen", "Eighteen", "Nineteen", "Twenty"};
        static constexpr const char* cn[] = {"零", "一", "两", "三", "四", "五", "六", "七", "八", "九", "十"};
        const int n = walk_.found; const bool all = n == static_cast<int>(day_.things.size()); char w[24];
        if (zh) {
            if (n <= 10) std::snprintf(w, sizeof w, "%s", cn[n]); else { const char* one = n % 10 == 2 ? "二" : cn[n % 10]; std::snprintf(w, sizeof w, "%s十%s", n < 20 ? "" : n < 30 ? "二" : cn[n / 10], n % 10 ? one : ""); }
            if (!n) std::snprintf(line_, sizeof line_, "平静的一天，也算数。"); else std::snprintf(line_, sizeof line_, all ? "今天%s件小事，一件没落下。" : "今天有%s件小事。", w);
        } else {
            if (n <= 20) std::snprintf(w, sizeof w, "%s", en[n]); else if (n < 30) std::snprintf(w, sizeof w, "Twenty-%c%s", en[n - 20][0] | 32, en[n - 20] + 1); else std::snprintf(w, sizeof w, "%d", n);
            if (!n) std::snprintf(line_, sizeof line_, "A quiet day. That counts, too."); else if (n == 1) std::snprintf(line_, sizeof line_, "One small thing today."); else if (all) std::snprintf(line_, sizeof line_, "All %c%s small things of the day.", w[0] | 32, w + 1); else std::snprintf(line_, sizeof line_, "%s small things today.", w);
        }
    }
    Keys Lead(const Hands& i) {
        Keys k{i.left, i.right, i.a};
        if (i.point && (!i.touch || i.point_down)) {
            const num d = i.x - (walk_.x - view_.cam) * 2; const int q = dir_ * d > 0 ? kNear : kFar;
            dir_ = d > q ? 1 : d < -q ? -1 : 0; lifted_ = 0;
            if (i.touch) k.a = true;
        } else if (++lifted_ > kOn) dir_ = 0;
        if (dir_ && !i.left && !i.right) (dir_ > 0 ? k.right : k.left) = true;
        return k;
    }
    void Heard(const Event& e, Sink& out) {
        switch (e.type) {
        case Event::kTake: joy_ = 0; out.Sound("take", walk_.found - 1); break;
        case Event::kStep: out.Sound("step", walk_.steps); break;
        case Event::kLand: if (e.speed > 90) out.Sound("land"); break;
        case Event::kJump: case Event::kHop: out.Sound("jump"); break;
        case Event::kDip: out.Sound(walk_.gap && walk_.gap->place == kHarbour ? "dip" : "land"); break;
        case Event::kSplash: out.Sound("splash"); break;
        case Event::kPlace: out.Sound("place"); break;
        case Event::kHome: out.Sound("home"); break;
        case Event::kOver: break;      // Over() tells it
        }
    }
    // five lamps, five places: the day fills them; a find lets the present one flare up
    void Shine() {
        const int at = walk_.place; const Stretch& q = day_.places[at];
        for (int i = 0; i < 5; ++i) lamps[i] = i < at ? 0.42 : i == at ? 0.12 + 0.3 * Clamp((walk_.x - q.from) / (q.to - q.from)) : 0;
        lamps[at] += 0.75 * std::max(0.0, 1 - joy_ / 0.38);
    }

    const Day day_;
    Walk walk_;
    View view_;
    Thumbs auto_;
    num rest_ = 0, joy_ = 9;
    std::unique_ptr<Evening> evening_; std::vector<Find> finds_; char line_[80] = "";
    int dir_ = 0, lifted_ = 99;
    bool plays_ = false;
};

}  // namespace
}  // namespace small_

const Meta kSmallMeta{"small", "Small things", "小事", "{n}", "{n} 件", 0.2f, Meta::kBoth, false, false, true};
Game* BeginSmall(uint32_t seed, int) { return new small_::Small(seed); }

}  // namespace games
