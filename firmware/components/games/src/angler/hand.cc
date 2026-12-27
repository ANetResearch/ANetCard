#include "hand.h"

namespace games::tide {
Press BoutHand::Step(const Bout& b, fl dt) {
    Press p; t_ += dt; const fl t = t_; Eye& w = seen_[at_++ % kSeen]; w = {b.Slack(), b.Rod(), b.Mark(), b.Speed(), b.Heat(), t, b.Now(), b.Between(), b.Warned() > 0};
    if (who_ == hHammer) { if (t >= next_) p.a = true, next_ = t + 1 / 7.0f + 0.012f * N(); p.ha = t < next_ - 0.07f; return p; }
    if (who_ == hHold) { p.a = !hold_; hold_ = p.ha = true; return p; } if (who_ == hIdle) return p; if (who_ == hBeat) { if (t >= next_) p.a = true, next_ = t + 0.75f; return p; }
    const Eye* e = &w; for (int i = 1; i <= std::min(at_, kSeen); ++i) { const Eye& q = seen_[(at_ - i) % kSeen]; e = &q; if (q.t <= t - late_) break; }
    // what has arrived at the hand
    while (out_ != in_ && heard_[out_ % kHeard].at <= t) {
        const Got g = heard_[out_++ % kHeard]; switch (g.say) {
            case Bout::sNod: if (last_nod_ > 0) { const fl d = t - last_nod_; if (d < 1.4f) beat_ = beat_ > 0 ? beat_ * 0.4f + d * 0.6f : d; } last_nod_ = t; next_ = beat_ > 0 ? t - 0.17f + beat_ + 0.045f * N() : t; pressed_ = false; break;      // the next one is met by the pace of the last
            case Bout::sFlutter: rate_ = std::min(6.6f, rate_ + 0.7f); break; case Bout::sKnock: rate_ = std::max(2.0f, rate_ - 1.6f); break; case Bout::sHot: rate_ = std::max(3.0f, rate_ - 0.4f); break;
            case Bout::sTick: speed_ = speed_ * 0.6f + 0.4f / std::max(0.03f, t - last_tick_) / 2.2f; last_tick_ = t; break;
            case Bout::sLow: case Bout::sHigh: feel_ = g.say == Bout::sLow ? -1 : 1; feel_t_ = t; far_ = g.n; break; case Bout::sColder: side_ = -side_; break; default: break;
        }
    }
    const bool blind = who_ == hFeel; if ((e->now != as_ || e->warned != warned_) && change_ < 0) change_ = t + 0.13f + 0.04f * N();
    if (change_ >= 0 && t >= change_) { change_ = -1; if (e->now != as_) beat_ = 0, last_nod_ = 0, rate_ = 4.2f, speed_ = 1, feel_ = 0, hold_ = false, off_ = -0.12f, v_ = 0; as_ = e->now; warned_ = e->warned; wrong_ = R0() < (blind ? 0.09f : 0.05f) ? t + 0.5f : 0; }
    if (e->event != evNone) {
        if (e->event == evJump) p.down = wrong_ <= t; else if (t > next_) { if (e->event == evSnag) next_ = t + 0.42f + 0.05f * N(), (side_ > 0 ? p.right : p.left) = true; else next_ = t + 0.25f, p.b = true; }
        return p;
    }
    if (warned_ || b.Showing() || as_ == kBouts) return p;
    switch (wrong_ > t ? static_cast<Bout1>((as_ + 1) % kBouts) : as_) {
        case boRhythm: if (last_nod_ > 0 && t >= next_ && !pressed_) p.a = p.ha = pressed_ = true; break;
        case boHammer:
            if (!blind) rate_ = Sat(3.4f + (e->slack - 1.1f) * 2.6f, 0, 6.9f); if (e->heat > 0.5f) rate_ = std::min(rate_, 4.5f); if (rate_ > 0.8f && t >= next_) p.a = true, next_ = t + (1 / rate_) * (1 + 0.14f * N());
            if (next_ - t > 0.6f) next_ = t + 0.3f; p.ha = t < next_ - 0.6f / std::max(1.0f, rate_); break;
        case boHold:
            if (!blind) { const fl v = (e->mark - mark_was_) / dt; mark_was_ = e->mark; mv_ += (v - mv_) * 0.12f; const fl to = e->mark + Sat(mv_, -1.2f, 1.2f) * 0.2f + 0.02f * N(), rv = (e->rod - rod_was_) / dt; rod_was_ = e->rod; hold_ = e->rod + rv * 0.34f + (hold_ ? 0.02f : -0.02f) < to; }
            else {      // the last thing felt, and what the hand itself has done since
                if (feel_ && t - feel_t_ < dt * 1.5f) off_ += (feel_ * (far_ ? 0.27f : 0.14f) - off_) * 0.6f; else if (t - feel_t_ > 0.32f) off_ = Sat(off_, -0.1f, 0.1f); v_ = (v_ + 0.72f * (hold_ ? 3.6f : -2.7f) * dt) * (1 - 4.2f * dt); off_ += v_ * dt; hold_ = off_ + v_ * 0.12f < 0;
            } p.ha = hold_; break;
        default: { const fl s = blind ? (t - last_tick_ > 0.6f ? 0 : speed_) : e->speed; if (s > 2 && t >= next_) p.a = p.ha = true, next_ = t + 0.33f + 0.05f * N(); break; }
    }
    return p;
}
}  // namespace games::tide
