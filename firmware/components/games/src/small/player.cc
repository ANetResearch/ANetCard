#include "small/player.h"

namespace games::small_ {
namespace {

constexpr int kFar = 46;                                    // steps it looks ahead
constexpr int kWhen[] = {11, 14, 17, 20, 23, 26, 29, 32, 35}, kLong[] = {4, 9, 15, 24}, kWays = 9 * 4;      // steps until the jump; steps A is held
constexpr int kThumb = 6, kPress = 5;                       // a thumb does not change its mind faster than this; no press is shorter
constexpr num kSlip = 0.06, kDream = 0.28;

}  // namespace

// walks on with the copy c: what is found, what gets wet, how far it comes
Thumbs::Way Thumbs::Run(Walk& c, int dir, int n, int hold) {
    const num x0 = c.x; const int s0 = c.splashes;
    Keys keys{dir < 0, dir > 0, false};
    int taken = 0, down = -1;
    for (int i = 0; i < n; ++i) {
        keys.a = i < hold;
        c.Step(keys);
        for (auto& e : c.out) { if (e.type == Event::kTake) taken++; else if (e.type == Event::kLand && i > 3) down = i; }
        if (c.splashes > s0) return {taken * 8 - (down < 0 ? 60 : 26) + i * 0.05, taken, true, 0};      // wet at once, or soon after
        if (hold && down >= 0 && i > down + 18) break;
    }
    const num way = (c.x - x0) * dir;
    return {taken * 12 + way * 0.12 + c.h * 0.16 - (hold ? 1.6 + hold * 0.03 : 0), taken, false, way};      // higher is on the way, too
}

// is there something ahead that asks for a jump? then a thought begins
void Thumbs::Look(int dir) {
    const Walk& w = w_;
    uint32_t near = w.Near();
    bool air = false;
    for (int i = 0; i < w.day->things.n; ++i) {
        const uint32_t bit = 1u << i; const Item& q = w.day->things[i];
        if (!(near & bit)) continue;
        if (!(known_ & bit)) { known_ |= bit; if (q.h < 24 || r_() >= kDream) sees_ |= bit; }
        if (!(sees_ & bit)) { near &= ~bit; continue; }
        const num d = (q.x - w.x) * dir;
        if (d > 0 && d < 38 && q.h > w.h + 24) air = true;
    }
    from_ = w.Ahead(near);
    const Way on = Run(from_, dir, kFar, 0);
    if (!on.wet && !air && on.way > 24) return;
    idea_ = true; dir_ = dir; from_ = w.Ahead(near); i_ = step_ = tried_ = 0;
    best_ = on.score + 0.5; best_hold_ = best_at_ = 0;
}
// four more ways to jump
void Thumbs::Ponder() {
    step_++;
    for (int k = 0; k < 4 && tried_ < kWays; ++k, ++tried_) {
        const int at = kWhen[tried_ / 4], hold = kLong[tried_ % 4];
        while (i_ < at) { from_.Step({dir_ < 0, dir_ > 0, false}); i_++; }
        if (from_.splashes > w_.splashes) { tried_ = 99; break; }           // too late for a jump from here on
        Walk c = from_;
        num score = Run(c, dir_, 72, hold).score;
        score += from_.found * 12 + (from_.x - w_.x) * dir_ * 0.12;
        if (score > best_) { best_ = score; best_at_ = at; best_hold_ = hold; }
    }
    if (tried_ < kWays) return;
    idea_ = false;
    think_ = 5;
    if (!best_hold_) return;
    const bool miss = r_() < kSlip;
    const num late = Bell() * 1.9, more = miss ? 5 + r_() * 6 : 0;
    plan_ = true;
    plan_at_ = std::max(0, Round(best_at_ - step_ + late + more));
    plan_hold_ = std::max(4, Round(best_hold_ * (1 + Bell() * 0.18) * (miss ? 0.55 : 1)));
}

Hands Thumbs::Step() {
    n_++;
    const Keys want = Want();
    Keys& k = keys_;
    if (want.left != k.left && n_ - moved_left_ >= kThumb) { k.left = want.left; moved_left_ = n_; }
    if (want.right != k.right && n_ - moved_right_ >= kThumb) { k.right = want.right; moved_right_ = n_; }
    if (k.left && k.right) (want.right ? k.left : k.right) = false;
    // a press lasts, even when the jump has already ended in the water
    const bool a = want.a || (k.a && n_ - moved_a_ < kPress);
    if (a != k.a) { k.a = a; moved_a_ = n_; }
    Hands h;
    h.left = k.left; h.right = k.right; h.a = k.a;
    return h;
}
Keys Thumbs::Want() {
    const Walk& w = w_;
    if (w.mode == Mode::kHome || w.mode == Mode::kSit || w.over) return {};
    if (w.mode == Mode::kWet || w.mode == Mode::kUnder || w.mode == Mode::kHop) { Forget(); rest_ = 10 + r_() * 16; return {}; }
    // a new place: it stands still for a moment and looks
    const bool calm = w.ground && w.h == 0 && !plan_ && !idea_;
    if (w.place != last_place_ && calm) { last_place_ = w.place; if (r_() < 0.75) rest_ = 36 + r_() * 50; }
    if (rest_ > 0 && !plan_) { idea_ = false; if (w.ground) rest_--; return {}; }
    int dir = 1;
    // something left behind: sometimes it turns round for it
    if (back_ >= 0) {
        if (w.Taken(back_) || --patience_ < 0 || w.x < w.day->things[back_].x - 30) { back_ = -1; Forget(); } else dir = -1;
    } else if (calm) {
        for (int i = 0; i < w.day->things.n; ++i) {
            const uint32_t bit = 1u << i; const int x = w.day->things[i].x;
            if (w.Taken(i) || !(x < w.x - 12 && x > w.x - 44) || seen_ & bit || (known_ & bit && !(sees_ & bit))) continue;
            seen_ |= bit;
            if (r_() < 0.4) { back_ = i; patience_ = 200; rest_ = 9; return {}; }
            break;
        }
    }
    Keys go{dir < 0, dir > 0, false};
    if (plan_) {
        if (plan_at_ > 0) plan_at_--;
        else if (plan_hold_ > 0) { go.a = true; plan_hold_--; }
        else if (w.ground) { plan_ = false; think_ = 2; }
        return go;
    }
    if (idea_) { if (dir_ != dir || !w.ground) idea_ = false; else Ponder(); }
    else if (w.ground && --think_ <= 0) { think_ = 5; Look(dir); }
    return go;
}

}  // namespace games::small_
