#include "swing.h"

namespace games::tide {
const SwingRules kSwing;

void Swing::Reset() { phase_ = 0; back_ = angle_ = peak_ = pull_ = rest_ = slow_ = over_ = 0; fired_ = let_ = false; }
fl Swing::Power() const {
    const SwingRules& k = kSwing;
    return Sat(0.1f + 0.44f * Sat((peak_ - k.weak) / (k.strong - k.weak)) + 0.2f * Sat(angle_ / k.full_angle) + 0.26f * Sat(pull_ / k.full_pull));
}
void Swing::Read(const Motion* m, int n, bool armed, bool held) {
    const SwingRules& k = kSwing;
    fl time = 0;
    for (int i = 0; i < n; ++i) {
        const Motion& s = m[i]; const fl dt = Sat(s.dt, 0.001f, 0.05f), w = std::sqrt(s.gx * s.gx + s.gy * s.gy + s.gz * s.gz), a = std::sqrt(s.ax * s.ax + s.ay * s.ay + s.az * s.az), pull = std::fabs(a - 1);
        time += dt; if (!seen_) gx_ = s.ax, gy_ = s.ay, gz_ = s.az, nx_ = gx_, ny_ = gy_, nz_ = gz_;
        seen_ = 1;
        // where down is, and how the card leans against how it was held
        const fl g = Sat(dt * (pull < 0.25f ? 7 : 1.5f)); gx_ += (s.ax - gx_) * g; gy_ += (s.ay - gy_) * g; gz_ += (s.az - gz_) * g;
        if (settle_) { const fl q = Sat(dt * 2.5f); nx_ += (gx_ - nx_) * q; ny_ += (gy_ - ny_) * q; nz_ += (gz_ - nz_) * q; }
        const fl q = Sat(dt * 14); lean_x_ += (Sat(-(gx_ - nx_) / k.lean, -1, 1) - lean_x_) * q; fl up = std::atan2(gy_, gz_) - std::atan2(ny_, nz_); if (up > kPiF) up -= 2 * kPiF; else if (up < -kPiF) up += 2 * kPiF;      // an angle, so that a card held upright can be raised as well
        lean_y_ += (Sat(up / k.lean, -1, 1) - lean_y_) * q;
        // where it points: turned about what is upright, and about what lies level and to the right
        const fl l = 1 / std::max(0.2f, std::sqrt(gx_ * gx_ + gy_ * gy_ + gz_ * gz_)), ux = gx_ * l, uy = gy_ * l, uz = gz_ * l, yaw = s.gx * ux + s.gy * uy + s.gz * uz; fl rx = 1 - ux * ux, ry = -ux * uy, rz = -ux * uz; const fl rl = std::sqrt(rx * rx + ry * ry + rz * rz); if (rl > 0.2f) rx /= rl, ry /= rl, rz /= rl; else rx = 1, ry = rz = 0;
        const fl pitch = s.gx * rx + s.gy * ry + s.gz * rz; if (w > 6) aim_x_ -= yaw * dt, aim_y_ -= pitch * dt; if (pitch > k.nod && nod_ != 1) nod_ = 1, ++nods_; else if (pitch < -k.nod && nod_ != -1) nod_ = -1, ++nods_;
        busy_ += ((w > 25 ? 1.0f : 0.0f) - busy_) * Sat(dt * (w > 25 ? 6 : 0.35f));
        // a jerk: from quiet to fast at once
        if (w > k.jerk && pull > k.jerk_pull && calm_ > 0.12f) jerk_ = std::max(jerk_, w);
        if (w < k.jerk * 0.6f) calm_ += dt; else if (w > k.jerk) calm_ -= dt * 3;
        calm_ = Sat(calm_, 0, 0.3f);
        if (s.a >= 0) { if (armed && down_ == 1 && !s.a && phase_ >= 2 && !let_) let_ = true, made_ = Made(); down_ = s.a; }
        if (!armed) phase_ = 0, let_ = false; if (!armed || let_) continue;
        const bool moving = w > k.stroke; const fl along = phase_ ? s.gx * ux_ + s.gy * uy_ + s.gz * uz_ : 0;
        switch (phase_) {
            case 0: if (moving) { phase_ = 1; ux_ = s.gx / w; uy_ = s.gy / w; uz_ = s.gz / w; back_ = w * dt; rest_ = 0; peak_ = 0; } break;
            case 1: {      // back; a slow turn of the axis is followed
                if (along > k.stroke * 0.5f) { back_ += along * dt; rest_ = 0; const fl f = 0.12f; fl x = Lerp(ux_, s.gx / w, f), y = Lerp(uy_, s.gy / w, f), z = Lerp(uz_, s.gz / w, f); const fl l = 1 / std::sqrt(x * x + y * y + z * z + 1e-6f); ux_ = x * l; uy_ = y * l; uz_ = z * l; }
                else if (moving && along < -0.5f * w) {
                    if (back_ >= (held ? k.back_angle : k.free_back)) { phase_ = 2; ux_ = s.gx / w; uy_ = s.gy / w; uz_ = s.gz / w; angle_ = w * dt; peak_ = w; now_ = w; pull_ = pull; slow_ = 0; side_ = std::fabs(ux_) < 0.6f; }
                    else { ux_ = s.gx / w; uy_ = s.gy / w; uz_ = s.gz / w; back_ = w * dt; rest_ = 0; }
                } else { rest_ += dt; if (rest_ > (held ? k.between : k.free_between)) phase_ = 0; }
                break;
            }
            default: {
                now_ = w; angle_ += std::max(0.0f, along) * dt; pull_ = std::max(pull_, pull);
                if (w >= peak_) { peak_ = w; slow_ = 0; phase_ = 2; } else slow_ += dt;
                if (w < peak_ * 0.55f || along < 0) {      // it stops
                    if (held) { if (angle_ < k.held_angle || peak_ < k.held_peak) { phase_ = 1; back_ = angle_; ux_ = s.gx / std::max(1.0f, w); uy_ = s.gy / std::max(1.0f, w); uz_ = s.gz / std::max(1.0f, w); rest_ = 0; } else phase_ = 3; }
                    else {
                        if (angle_ >= k.free_angle && peak_ >= k.free_peak && pull_ >= k.free_pull) { cast_ = {Power() * 0.96f, slow_ < k.crisp, slow_ < k.crisp ? 0 : 1, side_}; fired_ = true; phase_ = 0; }
                        else { back_ = angle_; phase_ = 1; const fl l = 1 / std::max(1.0f, w); ux_ = s.gx * l; uy_ = s.gy * l; uz_ = s.gz * l; rest_ = 0; if (back_ < k.free_back) phase_ = 0; }
                    }
                }
                break;
            }
        }
    }
    if (phase_ == 3) over_ += time; else over_ = 0;
}
Cast Swing::Made() const {
    const SwingRules& k = kSwing; Cast c; const fl part = now_ / std::max(1.0f, peak_);
    c.side = side_; c.power = Power(); c.timing = angle_ < k.held_angle || peak_ < k.held_peak ? -1 : part < 0.5f ? 1 : 0;
    if (c.timing < 0) c.power = std::max(0.16f, c.power * 0.7f); else if (c.timing > 0) c.power *= 0.84f;
    c.perfect = !c.timing && part >= k.perfect && peak_ > k.weak + 60; return c;
}
Cast Swing::Let() { const Cast c = let_ ? made_ : Made(); Reset(); return c; }
bool Swing::Late() const { return phase_ == 3 && !let_ && over_ > 0.16f; }
}  // namespace games::tide
