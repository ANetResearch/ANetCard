#include "fight.h"

namespace games::tide {
const FightRules kFight;
namespace { const FightRules& F = kFight; constexpr Bout::Say Soon_(Bout1 b) { return static_cast<Bout::Say>(static_cast<int>(Bout::sSoonRhythm) + static_cast<int>(b)); } }

void Bout::Begin(const Temper& t, fl force, fl strength, fl line, fl hook, const Tackle& gear, uint32_t seed, int only, bool quick) {
    *this = Bout(); t_is_ = t; force_ = force; ratio_ = Sat(force / std::max(0.5f, strength), 0.15f, 1.5f); line_ = line0_ = std::max(6.0f, line); hook_ = hook; gear_ = gear; seed_ = seed * 2654435761u | 1; only_ = only; quick_ = quick;
    hard_ = Sat((force - 2) / 15) * 0.75f + 0.25f * Sat((ratio_ - 0.6f) * 1.6f); tough_ = 2.0f + 0.8f * std::min(16.0f, force); gain_ = std::max(1.0f, line_ / 20) / (0.85f + 0.095f * std::min(16.0f, force)); pull_ = F.calm; events_ = force > 2.5f ? force > 8 ? 2 : 1 : 0; if (only >= 0) events_ = 0; event_at_ = events_ ? Rnd(3, 9) : 1e9f;
    show_ = Rnd(1.0f, 1.3f) + 0.04f * std::min(16.0f, force); Tell(sShow, std::min(3, static_cast<int>(force / 4))); Plan(); Choose(); now_ = next_; warn_ = warn_all_ = F.warn * gear_.wait; part_t_ = part_ = 0;
}
// By its temper; never the same twice, but where only one is asked for. Whoever only runs is brought in between, with what the first fish has taught.
void Bout::Plan() {
    const fl w[kBouts] = {3.0f + t_is_.steady * 0.5f, 0.6f + t_is_.dash, 0.6f + t_is_.weave, 0.6f + t_is_.dive};
    for (int k = 0; k < 12; ++k) {
        const int was = k ? plan_[k - 1] : -1; if (only_ >= 0) { plan_[k] = only_ == boGive && was == boGive ? boRhythm : static_cast<Bout1>(only_); continue; }
        fl all = 0; for (int i = 0; i < kBouts; ++i) all += i == was ? 0 : w[i]; fl v = Rnd() * all; plan_[k] = was == boRhythm ? boHold : boRhythm; for (int i = 0; i < kBouts; ++i) { if (i == was) continue; if ((v -= w[i]) <= 0) { plan_[k] = static_cast<Bout1>(i); break; } }
    }
}
void Bout::Choose() { next_ = plan_[parts_ % 12]; if (only_ < 0 && ((parts_ && next_ == now_) || (next_ == boGive && Late() > 0.3f) || (next_ == boGive && line_ > gear_.spool * 0.75f))) next_ = now_ == boRhythm ? boHold : boRhythm; }
void Bout::Start() {
    now_ = next_; ++parts_; part_t_ = 0; row_ = 0; heat_ *= 0.5f; loose_ = 0; tick_ = 0; pressed_ = false; turned_ = false; const fl big = 0.8f + 0.06f * std::min(10.0f, force_);
    switch (now_) {
        case boRhythm: beat_ = Lerp(F.beat0, F.beat1, Sat(t_is_.dash / 9.0f)) * Rnd(0.92f, 1.08f); beat_t_ = beat_ * 0.35f; part_ = beat_ * (4 + static_cast<int>(Rnd() * 3 + big * 1.5f)); slack_ = 0; near_ = F.early - 0.4f * F.sharp * hard_; far_ = F.late - F.sharp * hard_; break;
        case boHammer: slack_ = 0.9f; surge_ = 1; surge_t_ = 0.8f; comes_ = 1.2f + 0.02f * t_is_.dash + 0.03f * hard_ + Rnd(-0.1f, 0.1f); part_ = Rnd(2.2f, 3.2f) * big; since_ = 9; hot_ = false; break;
        case boHold: slack_ = 0; rod_ = 0.35f; rod_v_ = 0; mark_ = mark_to_ = 0.5f; mark_v_ = 0; mark_t_ = 0.5f; out_ = 0; width_ = F.width - F.narrow * hard_ - 0.003f * t_is_.weave; part_ = Rnd(3.2f, 4.6f) * big; break;
        default: slack_ = 0; spool_ = 1.4f + 0.045f * std::min(16.0f, force_); hot_ = false; surge_ = 1; surge_t_ = 0.6f; part_ = Rnd(2.0f, 2.8f) * (0.8f + 0.2f * hard_) * (0.85f + 0.05f * t_is_.dive) * big; break;
    }
}
void Bout::Step(const Press& p, fl dt) {
    if (end_) return; t_ += dt; hum_ = 0; since_ += dt; held_ = p.ha ? held_ + dt : 0; const fl settle = std::min(1.0f, F.settle * dt * 1.6f);
    if (show_ > 0) { show_ -= dt; limit_ = Lerp(F.most, F.most_hard, Sat(hard_ * 1.4f)); line_ += dt * (0.4f + 0.11f * force_ + 0.12f * t_is_.dash); hum_ = Sat(0.16f + 0.045f * force_); if (show_ <= 0) Tell(Soon_(next_)); return; }
    if (Event(p, dt)) { if (!end_ && pull_ > 1) Lose(eCut); return; }
    if (warn_ > 0) {      // it changes its mind: the hands may still be at what was before
        warn_ -= dt; pull_ += (F.calm - pull_) * settle * 1.4f; heat_ = std::max(0.0f, heat_ - F.cool * dt); slack_ = std::max(0.0f, slack_ - dt * 2); if (p.a && parts_) pull_ += next_ == boGive && warn_ < 0.2f ? F.tight : F.on; if (held_ > 0.5f && next_ == boGive) pull_ += dt;
        if (warn_ <= 0) Start();
    } else {
        part_t_ += dt; switch (now_) { case boRhythm: Rhythm(p, dt); break; case boHammer: Hammer(p, dt); break; case boHold: Hold(p, dt); break; default: Give(p, dt); break; }
        if (part_t_ >= part_ && !end_) { Choose(); warn_ = warn_all_ = std::max(F.warn_least, (quick_ ? 0.42f : F.warn) * gear_.wait - (now_ == boHammer ? 0.022f * t_is_.dash : 0)); turned_ = now_ == boHammer && next_ == boGive; if (turned_) Tell(sTurn); Tell(Soon_(next_)); }
    }
    if (t_ > 0.9f * limit_) line_ -= std::max(4.0f, (line_ - 2) / std::max(0.2f, limit_ - t_)) * dt, stam_ = 0;
    pull_ = Sat(pull_, 0, 1.3f); over_ = pull_ > 1 ? over_ + dt : std::max(0.0f, over_ - 2 * dt); if (end_) return;
    if (over_ > F.burst) Lose(eCut); else if (heat_ >= 1) Lose(eHeat); else if (loose_ > F.slip * (0.6f + 0.4f * hook_)) Lose(eSlack); else if (line_ > gear_.spool) Lose(eEmpty); else if (line_ < 3) end_ = eLanded;
}
void Bout::Rhythm(const Press& p, fl dt) {
    beat_t_ += dt; pull_ += (F.calm + 0.06f * ratio_ - pull_) * std::min(1.0f, F.settle * 1.5f * dt); if (held_ > 0.4f) pull_ += 0.9f * dt; const fl left = beat_ - beat_t_;
    if (p.a) {
        const bool before = left < near_, after = beat_t_ < far_; if ((before || after) && !pressed_) { pressed_ = true; ++row_; pull_ += F.on; Take(1.0f * gear_.metres * (1 + 0.08f * std::min(6, row_))); Tire(0.34f + 0.03f * std::min(6, row_)); Tell(sOn, std::min(row_, 7)); if (before) side_ = 2; }
        else { row_ = 0; pull_ += F.off; stam_ = std::min(1.0f, stam_ + 0.01f); Tell(sOff); Wrong(0.55f); }
    }
    if (beat_t_ > far_ && beat_t_ - dt <= far_) { if (!pressed_ && part_t_ > beat_) row_ = 0, line_ += 0.35f * ratio_, stam_ = std::min(1.0f, stam_ + 0.03f), Tell(sMiss), Wrong(0.5f); pressed_ = false; }
    if (beat_t_ >= beat_) { beat_t_ -= beat_; if (side_ != 2) pressed_ = false; side_ = 1; const fl drift = (0.01f + (9 - t_is_.steady) * 0.009f) * (1 + 1.2f * hard_); beat_ = Sat(beat_ * (1 + Rnd(-drift, drift)), 0.55f, 1.05f); Tell(sNod); }
}
void Bout::Hammer(const Press& p, fl dt) {
    if ((surge_t_ -= dt) <= 0) surge_t_ = Rnd(0.6f, 1.3f), surge_ = Rnd() < 0.5f ? Rnd(0.3f, 0.75f) : Rnd(1.08f, 1.3f + 0.012f * t_is_.dash); slack_ += comes_ * surge_ * dt; line_ = std::max(2.9f, line_ - comes_ * 0.25f * gain_ * dt); pull_ += (0.05f - pull_) * std::min(1.0f, 3 * dt); heat_ = std::max(0.0f, heat_ - F.cool * dt);
    if (p.a) {
        const fl rate = 1 / std::max(0.05f, since_); since_ = 0; if (rate > gear_.heat) heat_ += F.heat * (1 + (rate - gear_.heat) * 0.35f); if (heat_ > 0.35f) Tell(sHot, std::min(7, static_cast<int>(heat_ * 8)));
        if (slack_ > 0) { slack_ -= F.press * gear_.metres; Take(F.press * 0.85f); Tire(0.07f); Tell(sWind, std::min(7, static_cast<int>(heat_ * 8))); if (slack_ < 0) slack_ = -0.01f; } else { pull_ += F.tight * 1.6f; heat_ += 0.05f; Tell(sKnock); }
    }
    if (heat_ > 0.6f && !hot_) hot_ = true, Wrong(0.7f); else if (heat_ < 0.3f) hot_ = false;
    if (slack_ > F.loose) { if (loose_ <= 0) Wrong(0.75f); loose_ += dt; if ((tick_ += dt) > 0.16f) tick_ = 0, Tell(sFlutter); } else { loose_ = std::max(0.0f, loose_ - dt); if (slack_ > F.loose * 0.62f && (tick_ += dt) > 0.3f) tick_ = 0, Tell(sFlutter); }
    hum_ = heat_ > 0.25f ? 0.25f + 0.7f * heat_ : 0;
}
void Bout::Hold(const Press& p, fl dt) {
    const fl heavy = 0.62f + 0.4f * hard_, a = heavy * (p.ha ? F.up * gear_.light : -F.down); rod_v_ = (rod_v_ + a * dt) * (1 - 4.2f * dt); rod_ += rod_v_ * dt; if (rod_ < 0) rod_ = 0, rod_v_ = std::max(0.0f, rod_v_); if (rod_ > 1) rod_ = 1, rod_v_ = std::min(0.0f, rod_v_);
    const fl lively = 0.14f + 0.03f * t_is_.weave + 0.26f * hard_; if ((mark_t_ -= dt) <= 0) { mark_t_ = Rnd(0.7f, 1.5f) / (0.7f + 0.05f * t_is_.weave); mark_to_ = Sat(mark_ + (Rnd() < 0.5f ? -1 : 1) * Rnd(0.15f, 0.55f) * (0.5f + 0.06f * t_is_.weave), 0.14f, 0.86f); } const fl to = Sat((mark_to_ - mark_) * 3, -lively, lively); mark_v_ += (to - mark_v_) * std::min(1.0f, 5 * dt); mark_ += mark_v_ * dt;
    const fl off = rod_ - mark_; tick_ += dt; if (std::fabs(off) > width_) { if (part_t_ > 0.9f && (out_ += dt) > 0.55f) out_ = 0, Wrong(1.1f); if (end_) return; } else out_ = std::max(0.0f, out_ - 0.8f * dt);
    if (std::fabs(off) <= width_) { Take(1.15f * gear_.metres * dt); Tire(0.55f * dt); pull_ += (0.45f - pull_) * std::min(1.0f, 4 * dt); loose_ = std::max(0.0f, loose_ - 2 * dt); if (std::fabs(off) > 0.5f * width_ && tick_ > (off > 0 ? 0.13f : 0.24f)) tick_ = 0, Tell(off > 0 ? sHigh : sLow, 0); }
    else if (off > 0) { pull_ += dt * (0.42f + 1.1f * (off - width_)) * (0.7f + 0.4f * ratio_); hum_ = 0.35f + 0.5f * Sat(off); if (tick_ > 0.09f) tick_ = 0, Tell(sHigh, 1); }
    else { line_ += dt * (0.8f + 0.1f * force_); pull_ += (0.12f - pull_) * std::min(1.0f, 2 * dt); loose_ += dt * 0.5f * Sat((-off - width_) * 4); if (tick_ > 0.42f) tick_ = 0, Tell(sLow, 1); }
}
void Bout::Give(const Press& p, fl dt) {
    if ((surge_t_ -= dt) <= 0) surge_t_ = Rnd(0.5f, 1.1f), surge_ = Rnd() < 0.45f ? Rnd(0.4f, 0.8f) : Rnd(1.15f, 1.7f); spool_ += surge_ * (1.7f + 0.06f * t_is_.dive + 0.25f * hard_) * dt; spool_ = std::min(spool_, 7.5f); line_ += spool_ * dt * (0.3f + 0.4f * hard_); if (spool_ > 3.1f + 0.9f * hard_ && !hot_) hot_ = true, Wrong(); else if (spool_ < 2.4f) hot_ = false; if (end_) return; pull_ += (0.4f - pull_) * std::min(1.0f, F.settle * 1.5f * dt);
    if (p.a) { pull_ += (F.tap + 0.022f * spool_) / (0.8f + 0.2f * gear_.give); if (pull_ > 0.92f) Wrong(0.7f); spool_ *= F.brake / (0.85f + 0.15f * gear_.metres); Tire(0.22f); Tell(sBrake); } if (held_ > 0.16f) pull_ += F.grip * (1 + 0.6f * gear_.jar) * dt, spool_ *= 1 - 1.2f * dt;
    if ((tick_ += dt * spool_ * 2.2f) > 1) tick_ -= 1, Tell(sTick, std::min(7, static_cast<int>(spool_)));
}
// What comes in between stops the fight, but not the clock.
bool Bout::Event(const Press& p, fl dt) {
    if (event_ == evNone) {
        if (events_ <= 0 || t_ < event_at_ || warn_ > 0 || !parts_) { if (events_ > 0 && line_ < 6.5f && line_ > 4 && parts_ && event_at_ < 1e8f && Rnd() < dt * 0.03f * t_is_.nerve) event_ = evBird; else return false; }
        else { --events_; event_at_ = t_ + Rnd(6, 14); if (Rnd() * 9 > t_is_.nerve + 1.5f) return false; event_ = Rnd() < 0.3f + 0.05f * t_is_.nerve - 0.04f * t_is_.dive ? evJump : evSnag; }
        event_t_ = 0; count_ = shaken_ = 0; side_ = Rnd() < 0.5f ? -1 : 1; Tell(event_ == evJump ? sJump : event_ == evSnag ? sSnag : sBird);
    }
    const fl was = event_t_; event_t_ += dt; pull_ += (F.calm - pull_) * std::min(1.0f, 2 * dt); loose_ = 0; const auto done = [&](Say s) { event_ = evNone; Tell(s); };
    if (event_ == evJump) {      // announced for half a second, then half a second in the air
        const bool low = p.down || !p.ha; if (event_t_ > 0.55f && was <= 0.55f) Tell(sJumped); if (event_t_ > 0.6f && event_t_ < 1.05f && !low) hook_ -= dt * 1.1f * gear_.leap; if (p.a && event_t_ > 0.6f) hook_ -= 0.15f * gear_.leap; if (p.down && event_t_ > 0.2f) count_ = 1; if (hook_ <= 0) { Lose(eOff); return true; } if (event_t_ > 1.1f) { if (count_) Tire(0.5f); done(sSlap); }
    } else if (event_ == evSnag) {      // one side is warmer; or all the arm shakes it free
        const int d = p.right - p.left; if (d) { if (d == side_) { ++count_; Tell(sWarmer, count_); if (count_ >= 3) { done(sFree); return true; } } else count_ = std::max(0, count_ - 1), pull_ += 0.24f, Tell(sColder); } shaken_ += p.nods; if (shaken_ >= 9) { done(sFree); return true; } if (p.a) pull_ += 0.3f; if (event_t_ > 4.5f) { hook_ -= 0.35f; stam_ = std::min(1.0f, stam_ + 0.15f); if (hook_ <= 0) Lose(eOff); else done(sFree); }
    } else {
        count_ += p.b + p.nods; if (count_ >= 3) { done(sBirdGone); return true; } if (!p.ha && event_t_ > 0.4f) line_ += 0.6f * dt; if (event_t_ > 2.6f) { if (line_ > 6.6f) done(sBirdGone); else Lose(eTaken); }
    }
    return true;
}
}  // namespace games::tide
