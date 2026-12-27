// What happens out on the water: how the line flies, who comes to the bait, what the float says, how a fight goes and how it ends. See sea.h.
#include "sea.h"

#include <cstdio>

#include "label.h"
#include "piece.h"
#include "tale.h"

namespace games::tide::sea {
void SeaRules::Enter() {
    World& w = g.w; if (stay_) { stay_ = false; minute_ = -1; g.swing.Reset(); g.swing.Settle(true); if (do_ == dReady) Mood(); return; }      // back from a film: all is as it was
    place_ = w.s.place; scene_ = kWaters[place_].scene; do_ = dReady; do_t_ = 0; on_ = -1; cam_ = cam_to_ = 0; cam_y_ = 0; calm_ = DeepOf(place_) == 3; w.s.been |= 1ull << place_; if (w.Hint(5)) first_ = true;
    if (g.before != pgCatch && g.before != pgBook && g.before != pgTale && !(g.before == pgFilm && fished_)) { trip_ = 0; met_ = false; for (Fishy& f : all_) f = Fishy{}; for (int i = 0; i < kMany; ++i) Spawn(i, true); depth_ = std::min(26, Deep() - 8); }
    fished_ = false; for (int i = 0; i < kMany; ++i) if (all_[i].fish == -2) Spawn(i, false);
    g.swing.Reset(); g.swing.Settle(true); minute_ = -1; Mood();
    if (g.before == pgCatch && g.got.fish >= 0 && w.s.landed > 8) { again_ = g.got.fish == last_fish_ ? again_ + 1 : 0; last_fish_ = g.got.fish; if (g.got.entry.record && w.s.count[last_fish_] > 1) g.Voice(rcRecord, 0.6f); else if (again_ >= 2) again_ = 0, g.Voice(rcAgain); else if (g.got.mm10 >= 700) g.Voice(rcFine, 0.45f); else if (g.got.mm10 < 130) g.Voice(rcSmall, 0.12f); }
    else if (g.before != pgCatch && w.s.minute >= kNightFall && w.s.landed > 8) g.Voice(rcNight, 0.4f);
    if (w.Kinds() >= kLabelKinds && LabelOpen(w, place_) && box_ != w.s.day * 64 + place_) { box_ = w.s.day * 64 + place_; const Label l = LabelNow(w); if (l.fish >= 0) { char b[96], c[24]; const int mm = LabelOpen(w, place_) == 2 ? l.mm10 : l.gilt; Centi(c, sizeof c, mm, g.zh); std::snprintf(b, sizeof b, mm ? "%s, %s" : "%s", FishName(l.fish, g.zh), c); if (LettersWidth(b) > 130) std::snprintf(b, sizeof b, "%s", FishName(l.fish, g.zh)); g.Toast(LabelOpen(w, place_) == 2 ? g.T("On the matchbox here", "这里的火花上画着") : g.T("For the gilt edge", "想要金边"), b); } }
}

void SeaRules::Step(const Keys& k) {
    World& w = g.w; if (minute_ != w.s.minute / 2) { minute_ = w.s.minute / 2; sky_ = w.SkyNow(); air_ = AirAt(w.s.minute, sky_, place_); clear_ = w.ClearAt(place_); run_ = w.Here(place_, pRun); bloom_ = w.Here(place_, pBloom); }
    g.swing.Read(k.motion, k.motions, do_ == dReady || do_ == dMeter, k.ha);
    g.busy = (do_ >= dBite && do_ <= dLost) || do_ == dPond || trial_.On(); if (g.Stopped()) return;
    do_t_ += kDt; for (Drop& d : drops_) if (d.life > 0) { d.x += d.vx * kDt; d.y += d.vy * kDt; d.vy += 130 * kDt; d.life -= kDt; }
    if (do_ <= dWait) { g.Clock(K.minutes * (Whole(w.s, psClock) ? 0.9f : 1) * kDt * (do_ == dWait ? 1 : 0.6f)); g.Dirty(); }
    Sounds();
    for (int i = 0; i < kMany; ++i) if (i != on_ || do_ == dWait) Swim(i);
    if (g.sign_test >= 0) { const int i = g.sign_test; g.sign_test = -1; const bool top = i == gsRings || i == gsSwirl || i == gsBirds || i == gsFin || i == gsSheen; Put(i, 112, top ? 0.0f : i == gsWeed ? 44.0f : 24, i == gsBirds ? 9 : i == gsFlash ? 0.34f : 2.6f, i == gsBubbles ? 4 : 9, i == gsShadow ? 22 : i == gsSwirl ? 26 : i == gsBirds ? 3 : i == gsFin ? 6 : i == gsRings ? 3 : i == gsFlash ? 6 : i == gsWeed ? 15 : i == gsBubbles ? 5 : 7); }
    if (g.trial_test >= 0) { const int c = g.trial_test; g.trial_test = -1; on_ = 0; for (int i = 0; i < 40 && all_[0].fish < 0; ++i) Spawn(0, true); bx_ = 118; clean_ = false; if (c <= cfJig) { Set(dWait); hook_ = 22; on_ = 0; tell_ = 0.1f; force_ = 6; } else { Hooked(1); do_t_ = 1; } wants_ = 0; lesson_ = c; Ask(c); }
    if (g.fight_test >= 0) {      // 0..3 one of the four ways, 5 a leap, 6 a snag, 7 a gull, 20 it is eaten, 21 a shark, 22 any large one, from 1000 on this animal
        const int c = g.fight_test; g.fight_test = -1; for (int i = 0; i < 60 && (all_[0].fish < 0 || (c >= 20 && c != 22 && all_[0].mm10 < 600)); ++i) Spawn(0, true); if (c >= 1000) all_[0].fish = c - 1000, all_[0].find = -1, all_[0].mm10 = g.w.SizeOf(c - 1000, 0.5f); on_ = 0; bx_ = 138; grade_ = 1; Hooked(1);
        if (c < 4) bout_.Force(static_cast<Bout1>(c)); else if (c < 8) bout_.Force(static_cast<Event1>(c - 4)); else if (c == 20) inner_ = all_[0].fish, swallow_ = K.swallow, hasty_ = 0, ate_ = true; else if (c == 21) hunted_ = true, shark_ = K.shark, loose_ = 0, g.Voice(rcShark);
    }
    for (Sign& q : signs_) if (q.life > 0) { q.t += kDt; q.life -= kDt; q.x += q.v * kDt; } sign_t_ += kDt;
    switch (do_) {
        case dReady: Ready(k); break; case dMeter: Meter(k); break; case dFly: Fly(); break; case dWait: Wait(k); break; case dBite: Bite(k); break; case dFight: Fight(k); break; case dLand: Land(); break;
        case dPond: Pond(k); break;
        case dLost: if (felt_ != fTick && do_t_ > 0.9f) g.Feel(felt_), felt_ = fTick; if (practice_ >= 0) { if (do_t_ > 2.2f || (k.a && do_t_ > 0.5f)) Set(dPond); break; } if (do_t_ > (broke_ ? 1.5f : 2.4f) || (k.a && do_t_ > 0.5f)) { if (broke_ && g.Reel(fiSnap, 0, pgSea, 0, force_ > 7 ? 0.8f : 0.3f)) stay_ = true; broke_ = false; Set(dReady); } break;
        case dHome: if (k.a) Leave(); else if (k.b) Set(dReady); break;
    }
    const fl cq = do_ == dFight || do_ == dLand ? 9 : do_ == dFly ? 7 : 4.5f; cam_ += (cam_to_ - cam_) * std::min(1.0f, cq * kDt); cam_y_ += (cam_y_to_ - cam_y_) * std::min(1.0f, 3.2f * kDt);
    ++frame_;
    if (do_ == dReady && do_t_ > 0.4f && w.s.minute >= (w.s.lantern ? kDayEnd - 10 : kNightFall)) { g.Toast(w.s.lantern ? g.T("Late. Time to sleep.", "很晚了，该睡了。") : g.T("Too dark without a lantern.", "没有船灯，太暗了。")); Leave(); }
    if (w.s.minute >= kNightFall && w.s.minute < kNightFall + 8 && w.s.lantern && !told_dusk_ && !w.s.opened) { told_dusk_ = true; g.Toast(g.T("Visitors at the tower tonight.", "今晚塔里会有客人。")); }
}

Keys SeaRules::Play() {
    Keys k; hand_t_ -= kDt;
    switch (do_) {
        case dReady: if (do_t_ < 0.5f) { to_ = g.Rnd(0.4f, 0.97f); break; } if (g.w.s.hold_n >= g.w.HoldRoom() || (g.w.s.minute > kOpenFrom + 90 && g.w.s.minute < kNightFall + 60 && !g.w.s.opened) || trip_ > 13) { k.b = true; break; } if (const int old = g.w.LegendOf(place_); old >= 0 && g.w.Trail(place_) == 3 && !g.w.s.count[old] && g.w.LegendReady(place_)) { const int want = kFish[old].bait; if (g.w.s.bait != want && g.w.s.baits >> want & 1 && do_t_ < 3) { if (bait_t_ <= 1.4f) k.right = true; break; } } else if (do_t_ > 0.6f && g.Pick(3) == 0) { Best(&k); } if (do_t_ > 1.1f) k.a = k.ha = true; break;
        case dMeter: k.ha = !(power_ > to_ || do_t_ > 2.2f); k.a_up = !k.ha; break;
        case dWait: { if (trial_.On()) { trial_.Play(&k, g); break; } if (g.deep_test && on_ < 0) { k.hdown = true; break; } const Fishy& o = all_[0]; const bool old = o.old && o.fish >= 0 && g.w.Trail(place_) == 3; if (on_ < 0 && old) { k.hup = depth_ > o.y - 1; k.hdown = depth_ < o.y - 5; } else if (const Fishy& z = all_[kMany - 1]; on_ < 0 && z.fish == -1 && z.find >= kPieceFind) { k.hdown = depth_ < z.y - 5; k.hup = depth_ > z.y; const fl d = z.x - bx_; if (std::fmod(g.t, 0.2f) < kDt) k.right = d > 6, k.left = d < -6; } else if (on_ < 0) { if (sign_t_ < 6 && sign_y_ > 0) { k.hup = depth_ > sign_y_ + 3; k.hdown = depth_ < sign_y_ - 3; } else { if (depth_ > Deep() - 9) sweep_ = -1; if (depth_ < 9) sweep_ = 1; if (std::fmod(do_t_, 3) < 0.35f) (sweep_ > 0 ? k.hdown : k.hup) = true; } } if (fooled_ > 0 && (fooled_ -= kDt) <= 0) k.a = on_ >= 0; if (do_t_ > 26 && on_ < 0 && !(old && do_t_ < 70)) k.b = true; break; }
        case dBite: if (do_t_ < 0.03f) hand_t_ = 0.18f + 0.16f * (g.Rnd() + g.Rnd()); k.a = hand_t_ <= 0; break;
        case dFight: {
            if (trial_.On() && !g.clumsy) { trial_.Play(&k, g); break; } const Press p = hand_.Step(bout_, kDt); if (swallow_ > 0 || shark_ > 0) { k.ha = k.a = g.clumsy == hHold || g.clumsy == hHammer; break; }
            k.a = p.a; k.ha = p.ha || p.a; k.left = p.left; k.right = p.right; k.hdown = p.down; k.b = p.b; break;
        }
        case dHome: k.a = do_t_ > 0.4f; break;
        default: break;
    }
    return k;
}
void SeaRules::Set(Do d) { do_ = d; do_t_ = 0; swallow_ = shark_ = 0; if (d != dLost) why_[0] = 0; if (d != dFight) trial_.Stop(); if (d == dPond && practice_ >= 0) all_[0] = Fishy{}, all_[0].shy = 2, practice_ = -1, broke_ = false; if (d == dReady || d == dPond) { cam_to_ = cam_y_to_ = 0; on_ = -1; g.swing.Reset(); g.swing.Settle(true); Mood(); } }
void SeaRules::Mood() { const int m = g.w.s.minute; g.Tune(scene_ == kTrench ? 5 : m < 8 * 60 ? 0 : m < 16 * 60 ? 1 : m < kNightFall + 30 ? 2 : 3); }
void SeaRules::Spray(fl x, fl y, int n, fl hard, uint32_t c) { for (int i = 0; i < n; ++i) { Drop& d = drops_[drop_++ % 36]; const fl a = g.Rnd(-2.6f, -0.5f); d = {x + g.Rnd(-2, 2), y, std::cos(a) * hard * g.Rnd(0.4f, 1), std::sin(a) * hard * g.Rnd(0.5f, 1.1f), g.Rnd(0.35f, 0.8f), c ? c : i % 3 ? air_.foam : 0xf1f4f4}; } }
void SeaRules::Leave() { World& w = g.w; w.s.minute = static_cast<uint16_t>(std::min<int>(kDayEnd, w.s.minute + w.Trip(place_) / 2)); w.s.place = w.s.base; g.Save(); if (!w.s.day_catch && w.s.day_cast && g.Reel(w.s.empties > 1 && g.Rnd() < 0.5f ? fiEmpty2 : fiEmpty, 0, pgHarbour, 0, 0.8f)) return; if (w.s.hold_n >= w.HoldRoom() && g.Reel(fiFull, 0, pgHarbour, 0, 0.25f)) return; if ((g.Rnd() > (w.s.day_catch ? 0.3f : 0.85f) && !Pressing(w, mHome)) || !g.Tale(mHome, pgHarbour)) g.Go(pgHarbour); }

// what the sea sounds like: it breathes; wind and rain lie over it; under tension the line sings
void SeaRules::Sounds() {
    const fl t = g.t; fl level = 0.010f + 0.009f * (0.5f + 0.5f * std::sin(t * 0.8f)) * (0.6f + 0.4f * std::sin(t * 0.23f)); if (sky_ == kRainy) level += 0.016f; if (sky_ == kStormy) level += 0.034f + 0.02f * std::sin(t * 0.5f); if (scene_ == kReed || scene_ == kTrench) level *= 0.5f; if (scene_ == kBrook) level += 0.018f;
    if (do_ == dFight && pull_ > 0.5f) g.Hiss(180 + 520 * pull_ + 14 * std::sin(t * 31), 0.012f + 0.05f * (pull_ - 0.5f), 0.55f - 0.35f * Sat(pull_ - 0.5f)); else g.Hiss(300, level, 1);
    if (sky_ == kStormy && g.Rnd() < kDt * 0.09f) { flash_ = 0.22f; thunder_ = g.Rnd(0.4f, 1.6f); } if (thunder_ > 0 && (thunder_ -= kDt) <= 0) { g.Sound("thunder", g.Rnd() < 0.4f); g.Feel(fThud); }
    if ((sky_ == kFoggy || scene_ == kFarLight || scene_ == kIceEdge) && g.Rnd() < kDt * 0.028f) g.Sound("foghorn"); else if (air_.dark < 0.4f && (scene_ == kPier || scene_ == kKelp || scene_ == kFerry || scene_ == kFarLight) && g.Rnd() < kDt * 0.05f) g.Sound("gull", g.Pick(3));
    if (scene_ == kFerry && g.Rnd() < kDt * 0.035f) g.Sound("creak"); if (scene_ == kReed && air_.dark > 0.4f && g.Rnd() < kDt * 0.14f) g.Sound("frog", g.Pick(2));
}

// ---- the fish that pass ----
void SeaRules::Spawn(int i, bool anywhere) {
    Fishy& f = all_[i]; const int layers = kWaters[place_].layers; const fl far = Sat((cam_ + 60) / (80 * kPx)); f = Fishy{};
    for (int k = 0; k < 6; ++k) {
        const int near = std::clamp(To(depth_) / kLayer, 0, layers - 1), layer = g.Rnd() < 0.55f ? std::clamp(near + g.Pick(3) - 1, 0, layers - 1) : g.Pick(layers); const int s = g.w.Choose(place_, layer, std::max(far, cast_far_), g.w.s.bait); if (s == -2) continue;
        f.fish = s; if (s == -1) { f.find = g.Pick(kFindCount); for (int t = 0; t < 3 && g.w.s.finds[f.find]; ++t) f.find = g.Pick(kFindCount); f.n = 14; f.y = layers * kLayer - 5; f.v = 0; f.x = g.Rnd(70, kWide - 20); f.face = 1; return; }
        f.mm10 = g.w.SizeOf(s, std::max(far, cast_far_)); f.form = g.w.FormOf(); if (const Saved& q = g.w.s; q.fled.fish != kNoFish && q.fled_at == place_ && q.day > q.fled_day && g.Rnd() < 0.05f && kFish[q.fled.fish].layers >> layer & 1) f.fish = q.fled.fish, f.mm10 = std::min(30000, q.fled.mm10 + q.fled.mm10 / 40), f.form = oAgain;      // it has grown since
        f.n = Scale(f.mm10); f.sign = g.Rnd(0.4f, 5); f.y = layer * kLayer + g.Rnd(7, 21); f.y = std::max<fl>(f.y, FishHeight(f.fish, f.n) / 2 + 3); break;
    }
    if (g.w.s.landed < 4 && !g.w.Abroad()) { static constexpr uint8_t first[] = {1, 0, 13, 9}; if (const int k = first[g.w.s.landed]; g.w.Lives(k, place_)) f = Fishy{}, f.fish = k, f.mm10 = g.w.SizeOf(k, 0), f.n = Scale(f.mm10), f.sign = g.Rnd(0.4f, 5), f.y = g.Rnd(12, 30); }      // anchovy, mackerel, puffer, flounder: each teaches one of the four ways
    if (f.fish == -2) { f.shy = 3; return; }
    const bool right = g.Rnd() < 0.5f; f.v = (right ? 1 : -1) * (6 + 11 * g.Rnd()) * (kFish_(i).fight == gRun ? 1.4f : kFish_(i).fight == gDrift ? 0.55f : 1); f.face = right ? 1 : -1; f.x = anywhere ? g.Rnd(64, kWide) : right ? std::max<fl>(56, cam_ - f.n) : cam_ + 170 + f.n * 0.5f;
}
void SeaRules::Swim(int i) {
    Fishy& f = all_[i]; if (f.fish == -2) { if ((f.shy -= kDt) < 0) Spawn(i, false); return; }
    f.shy = std::max(0.0f, f.shy - kDt); if (f.find >= 0 && (f.sign -= kDt) <= 0) { f.sign = g.Rnd(7, 15); if (clear_ > 0.12f && do_ <= dWait) Put(gsSheen, f.x, 0, 5, 0, 12); } if (i == on_ || f.find >= 0) return;
    const fl fast = f.shy > 2 ? 4.2f : 1; f.x += f.v * fast * kDt; f.y += std::sin(g.t * 0.9f + i * 2) * 1.6f * kDt; if (f.v) f.face = f.v > 0 ? 1 : -1;
    if (f.x < 58 && f.v < 0) f.v = -f.v; if (f.old && f.rounds > 0 && f.shy <= 0 && (f.x - bx_) * f.v > 0 && std::fabs(f.x - bx_) > 58) f.v = -f.v, --f.rounds;      // it goes round the bait: as often as one knows something about it
    if (f.old ? f.x > bx_ + 260 || f.x < bx_ - 200 : f.x > cam_ + 200 + f.n || f.x < cam_ - 60 - f.n || f.x > kWide + 40) { if (!f.old) Spawn(i, false); else f.fish = -2, f.shy = 4; }
    if ((f.sign -= kDt) <= 0) { f.sign = g.Rnd(2.6f, 7.5f); if (!calm_ && i != on_ && f.x > cam_ - 6 && f.x < cam_ + 166) Emit(f); }
}
void SeaRules::Put(int kind, fl x, fl y, fl life, fl v, int n, int shape) { Sign& q = signs_[sign_++ % 12]; if (Whole(g.w.s, psSpyglass)) life *= 1.4f; q = Sign{static_cast<uint8_t>(kind), static_cast<uint8_t>(shape), false, x, y, v, 0, life, n}; sign_x_ = x; sign_y_ = y; sign_t_ = 0; sign_kind_ = kind; }
// mud: nothing is to be seen through the water, but it moves, and bubbles rise
void SeaRules::Emit(const Fishy& f) {
    if (do_ > dWait) return; const bool mud = clear_ < 0.12f; const Species& s = kFish[f.fish]; const fl cm = f.mm10 * 0.1f, floor = static_cast<fl>(kWaters[place_].layers * kLayer); const bool low = f.y > floor * 0.62f || s.fight == gCling || s.fight == gSuck || s.fight == gDead, top = f.y < 28, night = air_.dark > 0.5f, sea = scene_ != kReed && scene_ != kBrook && scene_ != kRain && scene_ != kMangrove, plants = scene_ == kKelp || scene_ == kReed || scene_ == kMangrove || scene_ == kBrook || scene_ == kFerry;
    const fl k[kSigns] = {top && clear_ > 0.5f && !night ? 4.0f : 0, (top || (mud && f.y < 50)) && cm < 60 ? 4.0f : 0, (top || (mud && f.y < 50)) && cm >= 60 ? 4.0f : 0, low ? 3.0f : 0, !night && !low && f.y < 80 && clear_ > 0.3f && cm < 110 ? 3.0f : 0, clear_ > 0.3f && f.y < 70 && cm > 45 && s.bait == bSpoon ? 2.5f : 0, !night && sea && run_ ? 5.0f : !night && sea && f.y < 60 && s.fight == gRun ? 1.2f : 0, f.y < 44 && Has(f.fish, qShark) && cm > 90 ? 1.5f : 0, plants && low && clear_ > 0.3f ? 2.5f : 0, (night || scene_ == kTrench) && !mud && (bloom_ || Has(f.fish, qGlow)) ? 6.0f : 0, 0};
    fl sum = 0; for (fl v : k) sum += v; if (sum <= 0) return; fl v = g.Rnd() * sum; int i = 0; while (i < kSigns - 1 && (v -= k[i]) >= 0) ++i;
    switch (i) {
        case gsShadow: Put(i, f.x, f.y, 1.5f, f.v, f.n, Shape(f.fish)); break; case gsRings: Put(i, f.x, 0, 2.2f, 0, s.bite == iNibble ? 3 : 1); if (g.Rnd() < 0.3f && do_ != dBite) g.Sound("drip"); break;
        case gsSwirl: Put(i, f.x, 0, 1.6f, f.v * 0.3f, std::min(f.n, 40)); g.Sound("dip-small"); break; case gsBubbles: Put(i, f.x, mud ? 12.0f : std::min(f.y, floor - 4), 3.4f, s.fight == gCling || s.fight == gSuck || s.fight == gDead ? 0 : f.v * 0.5f, 5); break;
        case gsFlash: Put(i, f.x, f.y, 0.42f, f.v * 2, std::max(2, f.n / 3)); break; case gsFry: Put(i, f.x + f.face * 10, std::max(5.0f, f.y - 6), 1.7f, f.face * 14.0f, 7); break; case gsBirds: Put(i, f.x, 0, 9, f.v * 0.5f, 3); break;
        case gsFin: Put(i, f.x, 0, 2.6f, f.v * 1.2f, std::clamp(f.n / 6, 3, 7)); break; case gsWeed: Put(i, f.x, std::min(floor, 43.0f + 12 * g.Rnd()), 2.2f, 0, 15); break; default: Put(i, f.x, f.y, 1.8f, f.v * 0.4f, 1); break;
    }
}

// ---- the cast ----
void SeaRules::Ready(const Keys& k) {
    World& w = g.w; if (k.b) { Set(dHome); g.Sound("tick"); return; } if (k.select) { g.Go(pgBook, 1); return; }
    if (k.left || k.right || k.wheel) { const int d = k.left || k.wheel < 0 ? kBaits - 1 : 1; do w.s.bait = static_cast<uint8_t>((w.s.bait + d) % kBaits); while (!(w.s.baits >> w.s.bait & 1)); g.Sound("wheel", 6); bait_t_ = 1.6f; g.Dirty(); }
    if (k.down && place_ == 0) { Set(dPond); g.Sound("page"); return; }
    bait_t_ = std::max(0.0f, bait_t_ - kDt); Cast c; if (g.swing.Free(&c)) { Throw(c.power, c.perfect, true, c.side); return; }
    if (k.a) { Set(dMeter); swung_ = false; power_ = 0; g.Sound("creak-rod"); g.Feel(fTick); }
}
void SeaRules::Meter(const Keys& k) {
    if (g.swing.Winding() || g.swing.Moving()) swung_ = true;
    if (!swung_) { const fl u = std::fmod(do_t_, 2 * K.meter) / K.meter; power_ = u < 1 ? u * u * (3 - 2 * u) : 1 - (u - 1) * (u - 1) * (5 - 2 * u); for (int i = 0; i < 5; ++i) g.Light(i, power_ * 5 > i ? 0.75f : 0.05f); if (power_ > K.top) { g.Light(5, 1); if (!top_) g.Feel(fTick), g.Sound("tick", 1); top_ = true; } else top_ = false; }
    else for (int i = 0; i < 5; ++i) g.Light(i, 0.12f + 0.6f * Sat(g.swing.Back() / 60) * (i == 0));
    if (Cast c; g.swing.Free(&c)) { Throw(c.power, c.perfect, true, c.side); return; }      // let go and stopped within one picture
    if (g.swing.Late()) { const Cast c = g.swing.Let(); Throw(c.power, false, true, c.side); return; }
    if (k.a_up || !k.ha) { if (g.swing.Moving()) { const Cast c = g.swing.Let(); Throw(c.power, c.perfect, true, c.side); timing_ = c.timing; } else if (swung_ && do_t_ < 0.25f) Set(dReady); else Throw(swung_ ? 0.3f : 0.2f + 0.8f * power_, !swung_ && power_ > K.top, false, false); }
}
void SeaRules::Throw(fl power, bool perfect, bool swing, bool side) {
    World& w = g.w; dist_ = w.Range() * (swing ? 0.28f + 0.72f * power : K.keys * (0.22f + 0.78f * power)) * (perfect ? K.perfect : 1); dist_ = std::min(dist_, (kWide - kFirst - 30.0f) / kPx); cast_far_ = Sat(dist_ / 80 + (perfect ? 0.08f : 0)); perfect_ = perfect; swing_ = swing; low_ = side; timing_ = 0; trail_ = 0;
    Set(dFly); fly_ = 0.45f + dist_ * 0.0135f; ++w.s.casts; w.s.day_cast = 1; if (w.s.hand_now.casts < 1000) ++w.s.hand_now.casts, w.s.hand_now.perfect = static_cast<uint16_t>(w.s.hand_now.perfect + perfect); if (swing) ++w.s.swings; if (perfect) ++w.s.perfect; const int dm = R(dist_ * 10); if (dm > w.s.farthest) { farther_ = w.s.farthest > 0; w.s.farthest = static_cast<uint16_t>(dm); } else farther_ = false;
    g.Sound("whoosh", std::min(4, static_cast<int>(power * 5))); if (perfect) g.Sound("perfect"); g.Feel(swing ? fStrike : fPull); w.Check(); first_ = false; cast_++;
}
void SeaRules::Fly() {
    const fl q = Sat(do_t_ / fly_), high = (low_ ? 5 : 13) + dist_ * (low_ ? 0.16f : 0.42f); bx_ = Lerp(54, kFirst + dist_ * kPx, q); by_ = Lerp(-27, 0, q) - std::sin(q * kPiF) * high; cam_to_ = Eye();
    for (int i = 0; i < 5; ++i) g.Light(i, Sat(1 - std::fabs(q * 5 - i) * 0.8f)); g.Hum(0.12f * (1 - q)); if (static_cast<int>(do_t_ * 60) % 3 == 0) g.Sound("wheel", 2 + static_cast<int>(12 * (1 - q)));
    if (perfect_ && (trail_ += kDt) > 0.03f) { trail_ = 0; Drop& d = drops_[drop_++ % 36]; d = {bx_, by_, g.Rnd(-6, 6), -14, 0.6f, kWarm}; }
    if (q >= 1) { Set(dWait); by_ = 0; hook_ = 0; dip_ = low_ ? 2 : 4; tell_ = 0; nudge_ = 0; g.Sound(low_ ? "dip" : "splash", low_); g.Feel(fPeck); Spray(bx_, 0, low_ ? 5 : 10, low_ ? 24 : 42); if (!low_) for (Fishy& f : all_) if (std::fabs(f.x - bx_) < 22 && f.y < 22) f.shy = std::max(f.shy, 3.0f), f.v = f.x > bx_ ? 12.0f : -12.0f; Gather(); Old(); Scrap(); sea_at_ = trip_ > 0 && g.Rnd() < 0.09f ? g.Rnd(4, 9) : 0; }
}
// Those that swim somewhere else come to the edge of the picture: nobody waits for a fish that is sixty metres away.
void SeaRules::Gather() { for (Fishy& f : all_) { const fl eye = Eye(); if (f.fish < 0 || f.old || (f.x > eye - 50 && f.x < eye + 210)) continue; const bool right = g.Rnd() < 0.5f; f.x = right ? eye - f.n * 0.6f - g.Rnd(0, 40) : eye + 160 + f.n * 0.6f + g.Rnd(0, 40); f.x = std::max<fl>(f.x, 60); f.v = std::fabs(f.v) * (right ? 1 : -1); f.face = right ? 1 : -1; } }
// A piece of something larger lies on the ground near the hook. It glints until it is taken or the boat goes home.
void SeaRules::Scrap() {
    Saved& s = g.w.s; Fishy& f = all_[kMany - 1]; if (f.fish == -1 && f.find >= kPieceFind) { f.x = Sat(f.x, bx_ - 60, bx_ + 60); return; } if (g.Rnd() > PieceChance(s)) return;
    const int n = PieceIn(s, place_, Dice(s.casts, s.seed)); if (n < 0) return; f = Fishy{}; f.fish = -1; f.find = kPieceFind + n; f.n = 14; f.y = std::min<fl>(kWaters[place_].layers * kLayer - 5, Deep() - 8); f.x = Sat(bx_ + g.Rnd(-26, 30), 70, kWide - 24); f.sign = 0.6f; Tell(g.T("Something glints below", "底下有东西在闪"), 2.2f); g.Sound("coin"); g.Feel(fLift);
}
// the one that is in no book: it comes when the lamp of the place burns and the hour is right
void SeaRules::Old() {
    World& w = g.w; if (met_ || !w.LegendReady(place_) || g.Rnd() > (w.s.count[w.LegendOf(place_)] ? 0.02f : w.Trail(place_) == 3 ? 0.16f : 0.003f) * (1 + 0.3f * w.s.luck)) return; met_ = true; const int i = w.LegendOf(place_); Fishy& f = all_[0]; f = Fishy{}; f.fish = i; f.old = true; f.rounds = static_cast<uint8_t>(1 + w.Trail(place_)); f.mm10 = w.SizeOf(i, 1); f.n = Scale(f.mm10); const int l = kFish[i].layers; int layer = 0; for (int k = 0; k < 7; ++k) if (l >> k & 1) layer = k;
    f.y = std::min<fl>(layer * kLayer + 12, Deep() - 16); f.y = std::max(f.y, 26.0f); f.x = bx_ + 150; f.v = -11; f.face = -1; for (int k = 1; k < kMany; ++k) all_[k].shy = 6, all_[k].v = all_[k].x > bx_ ? 14.0f : -14.0f; g.Tune(-1); g.Sound("old"); g.Feel(fOld); hush_ = 5; Put(gsShadow, bx_ + 90, std::min(f.y, 26.0f), 4, -16, std::max(46, f.n), Shape(i)); if (g.w.Hint(6)) g.Toast(g.T("It goes very quiet.", "周围忽然很安静。")); if (g.Reel(fiOld, w.s.boat, pgSea, 0, 0.8f)) stay_ = true;
}

// ---- waiting ----
void SeaRules::Wait(const Keys& k) {
    World& w = g.w; const fl most = Deep() - 6.0f; if (k.hup) depth_ -= 30 * kDt; if (k.hdown) depth_ += 30 * kDt; if (k.wheel) depth_ += k.wheel * 3; depth_ = Sat(depth_, 6, most);
    hook_ += Sat(depth_ - hook_, -40 * kDt, 34 * kDt); dip_ *= 0.9f; nudge_ = std::max(0.0f, nudge_ - kDt); hush_ = std::max(0.0f, hush_ - kDt);
    if (k.left || k.right) { bx_ = Sat(bx_ + (k.right ? 2 : -3), 60, kWide - 20.0f); nudge_ = 1.2f; dip_ = 1.4f; g.Sound("dip-small"); }      // a small pull makes the bait look alive
    cam_to_ = Eye(); const fl bottom = kWaters[place_].layers * kLayer + (DeepOf(place_) == 1 || DeepOf(place_) == 2 ? 34 : 8) - 46.0f; cam_y_to_ = Sat(hook_ - 30, 0, std::max(0.0f, bottom));
    g.Light(2, 0.10f + 0.08f * std::sin(g.t * 2.2f));
    if (k.b) { Pull_in(); return; }
    if (sea_at_ > 0 && do_t_ > sea_at_ && on_ < 0 && !(all_[0].old && all_[0].fish >= 0)) { sea_at_ = 0; if (g.Tale(mSea, pgSea)) { stay_ = true; return; } }      // while nothing bites, something else happens
    const fl jerk = g.swing.Jerk(); if (k.a || jerk > 0) { if (on_ >= 0 && tell_ > 0 && (k.a || jerk > kSwing.wild)) { Fishy& f = all_[on_]; f.shy = 5; f.v = f.x > bx_ ? 14.0f : -14.0f; f.y += 2; on_ = -1; tell_ = 0; Tell(g.T("Too soon", "太早了"), 1.2f); g.Sound("flee"); ++w.s.lost; } else if (k.a && on_ < 0 && do_t_ > 0.6f) Pull_in(); return; }
    if (on_ < 0) {
        if (do_t_ > 16 && w.s.landed > 8 && g.Rnd() < kDt * 0.05f) g.Voice(rcIdle);
        for (int i = 0; i < kMany; ++i) {
            Fishy& f = all_[i]; if (f.fish == -2 || f.shy > 0) continue; const fl dx = bx_ - f.x, dy = hook_ + 3 - f.y, reach = K.near_x + f.n * 0.4f; if (std::fabs(dx) > reach || std::fabs(dy) > K.near_y + f.n * 0.1f || hook_ < 4) continue;
            if (f.find >= 0) { if (std::fabs(dx) < 9 && std::fabs(dy) < 9) { Notice(i); break; } continue; }
            const Species& s = kFish[f.fish]; if (dx * f.v < 0 && std::fabs(dx) > 14) continue; const fl keen = (s.bait == w.s.bait ? K.liked * (1 + (w.Line().bite - 1) * (0.3f + 0.7f * clear_)) : f.old ? (w.Trail(place_) == 3 ? 0.1f : 0.04f) : K.other) * (nudge_ > 0 ? 1.9f : 1) * (sky_ == kRainy ? 1.25f : 1); if (g.Rnd() < keen * kDt) { Notice(i); break; }
        }
        return;
    }
    if (trial_.On()) { cam_to_ = Eye(); nudge_ = 1; if (trial_.Step(k, g)) { Learn(trial_.What(), trial_.Well()); if (!trial_.Well()) { all_[on_].shy = 3; on_ = -1; tell_ = 0; Tell(g.T("It turns away", "它游开了"), 1.1f); g.Sound("flee"); } trial_.Stop(); g.swing.Jerk(); } return; }
    Fishy& f = all_[on_]; const Species& s = kFish_(on_); const fl nose = f.find >= 0 ? 0 : f.n * 0.46f; const fl to = bx_ - f.face * nose, dx = to - f.x, dy = hook_ + 3 - f.y, d = std::sqrt(dx * dx + dy * dy);
    if (f.find >= 0) { tell_ += kDt; if (tell_ > 0.7f) { Hooked(0.9f); } return; }
    if (tell_ == 0) {      // it comes nearer, slower and slower
        const fl v = (s.bite == iTake ? 46 : 20) * Sat(0.25f + d / 26); if (d > 1.5f) f.x += dx / d * v * kDt, f.y += dy / d * v * kDt; else { tell_ = 0.01f; tells_ = s.bite == iNibble ? 2 + g.Pick(4) : s.bite == iTake ? 0 : s.bite == iSide ? 1 : 1 + g.Pick(3); false_ = w.s.landed < 4 ? 0 : g.Rnd() * 9 < TemperOf(f.fish).nerve ? 1 + (g.Rnd() * 14 < TemperOf(f.fish).nerve) : 0; next_ = s.bite == iTake ? g.Rnd(0.05f, 0.4f) : g.Rnd(0.4f, 1.0f); } if (std::fabs(dx) > 2 && std::fabs(bx_ - f.x) > nose * 0.7f) f.face = bx_ > f.x ? 1 : -1;
        if (std::fabs(depth_ - hook_) > 6 && g.Rnd() < kDt * 0.8f) { f.shy = 2.5f; on_ = -1; } return;      // the bait runs away from it
    }
    if (wants_ >> cfJig & 1) { wants_ &= ~(1u << cfJig); Ask(cfJig); return; }      // it looks at the bait, and waits for something
    tell_ += kDt; f.x += dx * 0.12f; f.y += dy * 0.12f; if ((next_ -= kDt) > 0) { if (s.bite == iSide && tells_ == 0) bx_ += f.face * 7 * kDt; if (s.bite == iLift && tells_ == 0) lift_ = std::min(4.0f, lift_ + 6 * kDt); return; }
    if (false_ > 0 && g.Pick(tells_ + 1) < false_) {      // it only tastes: under goes the float, once and shortly, and up again. The real one pulls twice, and stays
        --false_; dip_ = 6; g.Feel(fPull); g.Sound("dip-small"); g.Light(2, 0.7f); if (hook_ < 60 && !calm_) Spray(bx_, 0, 4, 22); next_ = g.Rnd(0.55f, 1.3f); if (g.automatic && g.clumsy != hHold && g.Rnd() < 0.12f) fooled_ = 0.24f; return;
    }
    if (tells_-- > 0) {      // what the float says before
        switch (s.bite) { case iNibble: dip_ = 2.4f; g.Feel(fPeck); g.Sound("bob"); break; case iLift: dip_ = -1.6f; g.Feel(fLift); g.Sound("bob", 1); break; case iSide: dip_ = 1; bx_ += f.face * 2; g.Feel(fLift); g.Sound("bob"); break; default: dip_ = 3.2f; g.Feel(fSlow); g.Sound("bob", 1); break; }
        for (int i = 1; i < 4; ++i) g.Light(i, 0.45f); if (hook_ < 60 && !calm_) Spray(bx_, 0, 2, 14); next_ = s.bite == iSide || s.bite == iLift ? g.Rnd(0.5f, 0.9f) : g.Rnd(0.28f, 0.95f); return;
    }
    static constexpr fl kOpen[] = {0.66f, 0.52f, 0.86f, 0.74f, 0.95f}; window_ = std::max(0.36f, kOpen[s.bite] - 0.02f * TemperOf(f.fish).nerve) + (w.s.landed < 6 ? 0.45f : w.s.landed < 40 ? 0.15f : 0) + (f.old ? 0.25f : 0); Set(dBite); g.swing.Jerk(); g.Sound("gulp"); g.Feel(fBite); if (hook_ < 60 && !calm_) Spray(bx_, 0, 8, 36);
}
void SeaRules::Notice(int i) { Wants(i); if (sign_kind_ >= 0 && sign_t_ < 9 && std::fabs(sign_x_ - bx_) < 46 && g.w.s.signs[sign_kind_] < 250) ++g.w.s.signs[sign_kind_], sign_kind_ = -1; on_ = i; tell_ = 0; lift_ = 0; all_[i].keen = true; g.Sound("notice"); }
void SeaRules::Pull_in() { on_ = -1; g.Sound("reel-in"); Set(dReady); lift_ = 0; }
void SeaRules::Bite(const Keys& k) {
    Fishy& f = all_[on_]; const Species& s = kFish_(on_); dip_ = s.bite == iLift ? -3.5f : 7 + std::sin(do_t_ * 34) * 1.6f; for (int i = 0; i < 6; ++i) g.Light(i, std::fmod(do_t_, 0.16f) < 0.1f ? 1 : 0.2f); g.Hum(0.75f); if (s.bite == iSide) bx_ += f.face * 16 * kDt; f.x = bx_ - f.face * f.n * 0.46f;
    if (k.a || g.swing.Jerk() > 0) { const fl quick = g.w.Rod().quick; HandRow& hand = g.w.s.hand_now; if (hand.strikes < 1000) ++hand.strikes, hand.slow = static_cast<uint16_t>(hand.slow + std::min(60, R(do_t_ * 100))); grade_ = do_t_ < K.grade[0] * quick ? 0 : do_t_ < K.grade[1] * quick ? 1 : do_t_ < window_ * K.grade[2] ? 2 : 3; clean_ = grade_ == 0; static constexpr const char *en[] = {"Clean", "Good", "A little late", "Just caught it"}, *zh[] = {"干净", "稳", "慢了些", "勉强挂住"}; Tell(g.zh ? zh[grade_] : en[grade_], 0.8f); if (clean_) ++g.w.s.clean, g.Sound("perfect"); Hooked(1); return; }
    if (do_t_ > window_) { f.shy = 6; f.v = f.x > bx_ ? 15.0f : -15.0f; on_ = -1; ++g.w.s.lost; Tell(g.T("Too late", "太晚了"), 1.2f); g.Sound("flee"); do_ = dWait; do_t_ = 1; tell_ = 0; lift_ = 0; dip_ = 3; if (f.old) f.fish = -2; Mood(); }
}

// ---- the techniques ----
// Five of the eight are part of every fight now (Part): plucking is the beat, the net the hammering, pumping the heavy rod, giving line the dive, shaking free the snag. The other
// three stand beside it: jigging before the bite, the second strike right after it, and the drawn line, which only the old ones ask for.
void SeaRules::Wants(int i) {
    const World& w = g.w; const Fishy& f = all_[i]; wants_ = 0; asked_ = 0; lesson_ = -1; if (f.find >= 0 || !w.s.crafts) return; for (int c = 0; c < kCrafts; ++c) if (w.s.crafts >> c & 1 && !w.s.craft[c]) { lesson_ = c; wants_ = 1u << c; return; }
    const uint32_t can = (CraftsOf(f.fish, f.mm10, place_) | (f.old ? 1u << cfTrace : 0)) & w.s.crafts & (1u << cfJig | 1u << cfTwice | (f.old ? 1u << cfTrace : 0)); for (int c = 0; c < kCrafts; ++c) if (can >> c & 1 && g.Rnd() < (c == cfTrace ? 0.9f : 0.45f)) wants_ |= 1u << c;
}
void SeaRules::Ask(int c) { said_t_ = 0; const int level = CraftLevel(g.w.s.craft[c]); trial_.Begin(c, lesson_ == c, level, do_ == dFight ? force_ : kFish_(on_).force, Dice(static_cast<uint32_t>(g.w.s.casts), static_cast<uint32_t>(c + 97))); asked_ |= 1u << c; g.swing.Jerk(); g.swing.Nods(); fl x, y; g.swing.Aim(&x, &y); g.Sound("notice"); g.Feel(fPeck); }
void SeaRules::Learn(int c, bool well) {
    World& w = g.w; if (!well || !(w.s.crafts >> c & 1)) return; const int was = CraftLevel(w.s.craft[c]); if (w.s.craft[c] < 65000) ++w.s.craft[c]; lesson_ = lesson_ == c ? -1 : lesson_; if (const int now = CraftLevel(w.s.craft[c]); now > was) { static constexpr const char *en[] = {"", "Learned", "Well used to it", "A good hand", "Master"}, *zh[] = {"", "学会了", "熟练了", "很有手感", "大师"}; char b[60]; std::snprintf(b, sizeof b, g.zh ? "%s：%s" : "%s: %s", CraftName(c, g.zh), g.zh ? zh[now] : en[now]); g.Toast(b); g.Sound("fanfare"); if (do_ != dFight || trial_.On()) g.Feel(fNew); } else if (trial_.On()) g.Sound("perfect"); g.Dirty();
}
// The moment for one of the two that belong to a fight. While it lasts nothing else happens.
int SeaRules::Due() const { if (wants_ >> cfTwice & 1 && do_t_ < 0.1f) return cfTwice; return wants_ >> cfTrace & 1 && !bout_.Showing() && stam_ < 0.55f ? cfTrace : -1; }
bool SeaRules::Trying(const Keys& k) {
    if (!trial_.On()) { if (jump_ >= 0 || swallow_ > 0 || shark_ > 0 || bout_.Between()) return false; const int c = Due(); if (c < 0) return false; wants_ &= ~(1u << c); Ask(c); }
    const bool over = trial_.Step(k, g); pull_ += (trial_.Pull() - pull_) * std::min(1.0f, kDt * 12); if (!over) return true;
    const int c = trial_.What(); const bool well = trial_.Well(); Learn(c, well); trial_.Stop(); g.swing.Jerk(); bout_.Shift(well ? c == cfTrace ? -0.45f : -0.16f : 0.1f, well ? 0.1f : c == cfTwice ? -0.25f : -0.1f); g.Feel(well ? fThud : fPull);
    if (!well && c == cfTwice) Tell(g.T("The hook sits loosely", "钩子挂得不牢"), 1.2f); return true;
}

// ---- the fight ----
// How it is, in five numbers from 0 to 9: steady, dash, weave, dive, nerve (Temper). First by its way of fighting, then by its family, then each kind a little by itself.
Temper TemperOf(int fish) {
    static constexpr int8_t way[gSoft + 1][5] = {{8, 3, 3, 3, 2}, {4, 8, 4, 4, 4}, {5, 3, 3, 8, 3}, {4, 6, 5, 3, 8}, {3, 5, 7, 3, 5}, {7, 1, 3, 7, 4}, {5, 3, 8, 4, 3}, {8, 3, 6, 2, 1}, {4, 7, 6, 1, 5}, {7, 1, 2, 8, 6}, {3, 4, 3, 7, 2}, {6, 1, 4, 8, 5}, {9, 0, 1, 2, 2}, {7, 2, 8, 1, 0}};
    if (!IsAnimal(fish)) return {9, 0, 3, 1, 0};
    // The well-known ones have a temper of their own: Atlantic mackerel, European anchovy, Spotted sea bass, Garfish, European flounder, Starry puffer ... (docs/fight.md).
    struct Own { uint16_t fish; uint8_t t[5]; }; static constexpr Own own[] = {{0, {4, 9, 4, 4, 3}}, {1, {9, 2, 2, 1, 1}}, {5, {4, 6, 5, 3, 7}}, {7, {3, 7, 6, 0, 8}}, {9, {7, 0, 2, 8, 1}}, {13, {8, 1, 7, 1, 0}}, {18, {7, 5, 3, 6, 4}}, {21, {2, 8, 5, 2, 7}}, {30, {8, 1, 3, 9, 4}}, {40, {4, 6, 5, 4, 6}}, {41, {3, 7, 4, 1, 9}}, {44, {4, 8, 4, 5, 9}}, {55, {3, 0, 9, 6, 6}}, {65, {3, 7, 4, 3, 9}}, {78, {8, 1, 3, 7, 1}}, {83, {6, 2, 2, 9, 6}}, {84, {9, 1, 5, 2, 0}}, {85, {9, 0, 2, 3, 3}}, {91, {7, 0, 1, 9, 9}}, {98, {2, 9, 5, 2, 6}}, {115, {5, 1, 8, 9, 6}}, {145, {5, 4, 3, 6, 9}}, {146, {1, 8, 9, 2, 3}}, {149, {2, 2, 9, 5, 4}}, {168, {7, 2, 2, 9, 3}}, {171, {9, 0, 1, 7, 0}}, {187, {5, 7, 3, 9, 2}}, {188, {6, 8, 3, 9, 3}}, {189, {2, 8, 7, 1, 8}}, {190, {3, 9, 4, 6, 9}}, {191, {2, 9, 6, 2, 9}}, {192, {4, 7, 4, 9, 6}}, {194, {9, 1, 8, 4, 1}}, {195, {3, 9, 5, 5, 9}}, {196, {6, 4, 9, 5, 2}}, {197, {3, 9, 3, 4, 3}}, {205, {2, 6, 4, 8, 5}}, {213, {7, 0, 9, 6, 0}}, {214, {8, 0, 4, 8, 1}}, {235, {3, 9, 7, 3, 5}}, {236, {5, 7, 3, 8, 8}}, {240, {4, 8, 5, 7, 7}}, {477, {8, 2, 3, 9, 6}}, {495, {6, 6, 5, 6, 4}}};
    for (const Own& o : own) if (o.fish == fish) return {o.t[0], o.t[1], o.t[2], o.t[3], o.t[4]};
    const Species& s = kFish[fish]; int v[5]; for (int i = 0; i < 5; ++i) v[i] = way[std::min<int>(s.fight, gSoft)][i]; const auto add = [&](int a, int b, int c, int d, int e) { v[0] += a; v[1] += b; v[2] += c; v[3] += d; v[4] += e; };
    switch (s.kin) { case famShark: add(0, 2, 1, 1, 0); break; case famBillfish: add(-1, 2, 0, 0, 4); break; case famEel: add(0, -1, 3, 1, 2); break; case famFlat: case famRay: add(1, -1, 0, 2, 0); break; case famSalmon: add(-1, 1, 0, 0, 3); break; case famMackerel: case famJack: add(0, 2, 0, 1, 0); break; case famGrouper: add(1, 0, -1, 2, 2); break; case famPuffer: add(1, -1, 2, 0, 0); break; default: break; }
    for (int i = 0; i < 5; ++i) v[i] += static_cast<int>(Dice(static_cast<uint32_t>(fish), static_cast<uint32_t>(i + 41)) % 3) - 1; const auto q = [&](int i) { return static_cast<uint8_t>(std::clamp(v[i], 0, 9)); }; return {q(0), q(1), q(2), q(3), q(4)};
}
void SeaRules::Hooked(fl) {
    Fishy& f = all_[on_]; const Species& s = kFish_(on_); lift_ = 0; line_ = std::max(6.0f, (bx_ - kFirst) / kPx + 4); depth_px_ = f.y; pull_ = 0.4f; way_ = wSwim; way_t_ = 0; look_ = -99; jump_ = -1;
    ++g.tally[0]; g.w.Fight(); Weigh(); hooked_ = f.find >= 0 ? 1 : K.bite[grade_]; ate_ = false; hunted_ = false; { const World& w = g.w; const bool sea = scene_ != kReed && scene_ != kBrook && scene_ != kRain && scene_ != kIceEdge && DeepOf(place_) != 1, may = sea && f.find < 0 && !f.old && f.mm10 >= 600 && s.fight < gFlick && w.s.landed >= 20; hunt_at_ = may && g.Rnd() < (!(w.s.told >> 4 & 1) && w.s.landed > 60 ? 0.5f : 0.035f) ? g.Rnd(3.5f, 6.5f) : 0; } half_ = false; inner_ = -1;
    Set(dFight); Begin(); if (force_ > 7 && f.find < 0) g.Voice(rcBig, 0.6f); cam_to_ = 0; cam_y_to_ = 0; g.swing.Settle(false); g.swing.Nods(); g.Stop(0.085f); g.Shake(0.22f, 1.6f); g.Sound("strike"); g.Feel(fStrike); if (force_ > 5) g.Tune(6); else g.Tune(-1);
}
// The fight with this one, with what one has in the hands. The first four teach one way each.
void SeaRules::Begin() {
    const World& w = g.w; const Fishy& f = all_[on_]; const RodRow& rod = w.Rod(); const LineRow& line = w.Line(); const ReelRow& reel = w.Reel(); const bool thing = f.find >= 0; const uint32_t seed = Dice(static_cast<uint32_t>(g.w.s.casts * 7 + g.tally[0]), g.w.s.seed + 5);
    Tackle t; t.wait = line.warn * (w.s.landed < 12 ? 1.25f : 1); t.heat = 4.9f + 0.16f * line.strength; t.light = 0.86f + 0.14f * rod.quick; t.metres = 0.55f + 0.095f * reel.speed; t.spool = std::max<fl>(reel.spool, line_ + 24); t.tire = 0.55f + 0.32f * rod.press; t.leap = rod.leap * line.leap; t.give = reel.give; t.jar = line.jar;
    bout_.Begin(TemperOf(thing ? -1 : f.fish), (w.s.landed < 4 || practice_ >= 0) && !thing ? std::min(force_, 1.3f) : force_, w.Strength(), std::min(line_, w.s.landed < 4 ? 15.0f : 99.0f), w.s.landed < 4 ? 1 : hooked_, t, seed, practice_ >= 0 ? practice_ : thing ? static_cast<int>(boRhythm) : w.s.landed < 4 ? static_cast<int>(w.s.landed) : -1, w.s.landed >= 60, &orders_, thing ? kFishCount : f.fish); hand_.Begin(g.clumsy, seed ^ 0x55aa); parts_ = wrongs_ = 0; warned_ = false; loud_ = nod_ = hit_ = 0;
}
// The pond at the pier: one of the four is chosen, and felt while it is; then a small fish that knows only this. No time passes, and nothing is counted.
void SeaRules::Pond(const Keys& k) {
    const int was = pond_; if (k.left || k.right) pond_ ^= 1; if (k.up || k.down) pond_ ^= 2; if (k.wheel) pond_ = (pond_ + (k.wheel > 0 ? 1 : 3)) & 3; if (pond_ != was) g.Sound("tick"), g.Feel(static_cast<Beat>(fSoonBeat + pond_)); if (k.b) { g.Sound("tick"); Set(dReady); return; } if (k.a && do_t_ > 0.2f) Practise(pond_);
}
void SeaRules::Practise(int kind) {
    static constexpr uint8_t with[kBouts] = {1, 0, 13, 9}; Fishy& f = all_[0]; f = Fishy{}; f.fish = with[kind]; f.mm10 = g.w.SizeOf(f.fish, 0); f.n = Scale(f.mm10); f.y = 18; on_ = 0; bx_ = 106; line_ = 14; depth_px_ = 18; pull_ = 0.4f; hooked_ = 1; way_ = wSwim; way_t_ = 0; look_ = -99; jump_ = -1; ate_ = hunted_ = true; hunt_at_ = 0; half_ = true; inner_ = -1; wants_ = 0; grade_ = 1; practice_ = kind;
    Weigh(); Set(dFight); Begin(); g.swing.Settle(false); g.swing.Nods(); g.Sound("strike"); g.Feel(fStrike); g.Tune(-1);
}
void SeaRules::Weigh() {      // how hard it pulls
    const Fishy& f = all_[on_]; const Species& s = kFish_(on_); if (f.find >= 0) force_ = f.find >= kPieceFind ? 3 : 1.5f; else force_ = s.force * (0.72f + 0.5f * Sat((f.mm10 * 0.1f - s.from) / std::max(1, s.to - s.from))) * (f.old ? 1.15f : 1); ratio_ = force_ / g.w.Strength(); g.force_test = force_; g.fish_test = f.find >= 0 ? -1 : f.fish;
}
// One part of a fight begins, or is over: without a mistake it counts for the hand, and for the technique that it is made of.
void SeaRules::Part(bool begins) {
    if (begins) { wrongs_ = bout_.Wrongs(); return; } if (practice_ >= 0) return; ++g.tally[1]; if (g.w.s.hand_now.asked < 60000) ++g.w.s.hand_now.asked; if (bout_.Wrongs() != wrongs_) return; ++g.tally[2]; if (g.w.s.hand_now.answered < 60000) ++g.w.s.hand_now.answered; static constexpr uint8_t craft[kBouts] = {cfPluck, cfRush, cfPump, cfGive}; Learn(craft[bout_.Now()], true);
}
// Something large takes the small one off the hook. One must let it swallow; whoever reels has nothing in the end.
bool SeaRules::Eaten() {
    const World& w = g.w; const Fishy& f = all_[on_]; if (ate_ || f.find >= 0 || f.old || force_ > 4.5f || do_t_ < 3 || line_ < 5 || w.s.landed < 12 || bout_.Between()) return false; const bool first = !(w.s.told >> 7 & 1) && w.s.landed > 30; if (g.Rnd() > kDt * (first ? 0.05f : 0.009f)) return false; ate_ = true;
    int best = -1, mm = f.mm10 * 5 / 2; for (int i = 0; i < 24; ++i) { const int k = g.w.Choose(place_, std::clamp(To(f.y) / kLayer, 0, kWaters[place_].layers - 1), 1, w.s.bait); if (k < 0 || kFish[k].fight >= gFlick || kFish[k].force < force_ * 1.5f || kFish[k].force > w.Strength() * 1.3f) continue; const int n = g.w.SizeOf(k, 1); if (n > mm) best = k, mm = n; }
    if (best < 0) return false; inner_ = f.fish; Fishy& a = all_[on_]; a.fish = best; a.mm10 = mm; a.form = 0; a.n = Scale(mm); swallow_ = K.swallow; ++g.tally[3]; hasty_ = 0; way_ = wRest; pull_ = 0; g.w.Hint(7); g.Tune(-1); g.Hum(0); g.Shake(0.12f, 1); g.Sound("gulp"); return true;
}
bool SeaRules::Swallows(bool reel) {
    if (swallow_ <= 0 && !Eaten()) return false; const fl was = swallow_; swallow_ -= kDt; pull_ += ((reel ? 0.5f : 0.08f) - pull_) * kDt * 6; if (was > K.swallow - 0.7f && swallow_ <= K.swallow - 0.7f) g.Feel(fSlow), g.Sound("old"), g.Voice(rcEaten), Tell(g.T("Your fish was eaten", "钩上的鱼被吃掉了"), 1.6f);
    if (swallow_ < K.swallow - 1.2f) { if (reel) hasty_ += kDt; if (std::fmod(swallow_, 0.7f) < kDt) g.Feel(fPeck); } if (hasty_ > 0.4f) { ++g.w.s.lost; g.Sound("flee"); Gone(g.T("Both are gone", "两条都没了"), g.T("It had not swallowed yet", "收得太早，它还没咽下去"), rcEatenOff); return true; }
    if (swallow_ <= 0) { swallow_ = 0; Weigh(); hooked_ = 0.8f; line_ = std::min(g.w.Spool() - 24, line_ + 4); way_ = wRun; Begin(); g.Stop(0.1f); g.Shake(0.3f, 2); g.Sound("strike"); g.Sound("run"); g.Feel(fStrike); g.Tune(6); Spray(FishX(), 0, 14, 50); Tell(g.T("Now it is on", "它咽下去了"), 1.0f); } return true;
}
// A shark follows a large one. Only a loose line lets the fish swim for its life; whoever is nearly done may also be quicker.
bool SeaRules::Hunted(bool reel) {
    if (shark_ <= 0) {
        if (hunted_ || hunt_at_ <= 0 || do_t_ < hunt_at_ || line_ < 6 || bout_.Between()) return false;
        hunted_ = true; ++g.tally[5]; shark_ = K.shark; loose_ = 0; way_ = wRun; g.w.Hint(4); g.Tune(-1); g.Sound("old"); g.Feel(fOld); g.Voice(rcShark); Tell(g.T("A shark. Let go", "有鲨鱼。松开线，让鱼跑"), 2.4f); hush_ = 3; return true;
    }
    const fl was = shark_; shark_ -= kDt; line_ += (reel ? -1.6f : 1.4f) * kDt; pull_ += ((reel ? 0.7f : 0.1f) - pull_) * kDt * 6; bout_.Set(line_); if (!reel) loose_ += kDt; else loose_ = std::max(0.0f, loose_ - kDt * 0.5f); if (was > 3.8f && shark_ <= 3.8f) g.Voice(line_ < 8 ? rcSharkNear : rcSharkLet); if (std::fmod(shark_, 0.9f) < kDt) g.Feel(fSlow);
    if (loose_ > K.loose) { shark_ = 0; g.Voice(rcSharkGone); Tell(g.T("It swims away", "它游走了"), 1.4f); g.Sound("friend"); g.Feel(fHeart); if (force_ > 5) g.Tune(6); return true; }
    if (line_ < 3) { shark_ = 0; return false; }
    if (shark_ <= 0) { shark_ = 0; ++g.tally[6]; ++g.w.s.lost; g.Sound("strike"); g.Feel(fSnap); g.Shake(0.35f, 2.4f); Spray(FishX(), 0, 24, 70); Gone(g.T("The shark took it", "被鲨鱼吃了"), g.T("A loose line lets it flee", "松开线，鱼才逃得掉"), rcSharkTook); } return true;
}
// What the fight says, for hand and ear. The four warnings differ in both; what is right is quiet.
void SeaRules::Feels(Bout::Say s, int n) {
    const fl heavy = Sat(0.25f + force_ * 0.05f); switch (s) {
        case Bout::sShow: g.Sound("run"); g.Feel(n ? fPull : fPeck); if (all_[on_].find < 0) { static constexpr const char *en[] = {"A light one", "It has some weight", "A heavy one", "Something very large"}, *zh[] = {"个头不大", "有点分量", "很沉", "是个大家伙"}; Tell(g.zh ? zh[n] : en[n], 1.4f); } break;
        case Bout::sSoonRhythm: g.Feel(fSoonBeat); g.Sound("pluck", 7); break; case Bout::sSoonHammer: g.Feel(fSoonNear); g.Sound("pluck", 12); break; case Bout::sSoonHold: g.Feel(fSoonSway); g.Sound("pluck", 9); break; case Bout::sSoonGive: g.Feel(fSoonDive); g.Sound("pluck-low", 3); break;
        case Bout::sNod: g.Feel(fNod); g.Sound("tick"); nod_ = 1; break; case Bout::sOn: hit_ = 1; g.Sound("pluck", 5 + n); if (n > 4) g.Feel(fPeck); Spray(FishX(), 0, 2, 20); break; case Bout::sOff: g.Sound("strain"); g.Feel(fPull); hit_ = -1; break; case Bout::sMiss: g.Sound("drag"); break;
        case Bout::sWind: g.Sound("wheel", 3 + n); break; case Bout::sKnock: g.Sound("strain"); g.Feel(fPeck); break; case Bout::sFlutter: g.Sound("bob"); g.Feel(fTick); break; case Bout::sHot: g.Sound("wheel", 5 + n); break;
        case Bout::sLow: g.Feel(fLow); if (n) g.Sound("bob", 1); break; case Bout::sHigh: g.Feel(fHigh); if (n) g.Sound("strain"); break; case Bout::sTick: g.Sound("wheel", 2 + n); g.Feel(fTick); break; case Bout::sBrake: g.Sound("drag"); g.Feel(fPeck); break;
        case Bout::sJump: g.Feel(fSoonJump); g.Sound("pluck", 14); Spray(FishX(), 0, 3, 16); g.Voice(rcJump, 0.35f); Tell(g.T("It leaps. Lower the rod", "它要跳，放低竿子"), 1.2f); break; case Bout::sJumped: jump_ = 0; g.Sound("splash", 0); g.Feel(fPull); Spray(FishX(), 0, 12, 60); break; case Bout::sSlap: jump_ = -1; g.Sound("slap"); g.Feel(fThud); g.Stop(0.05f); g.Shake(0.2f, 1.8f); Spray(FishX(), 0, 16, 66); break;
        case Bout::sSnag: g.Sound("drag"); g.Feel(fThud); Tell(g.T("Snagged. Try left, right", "挂住了，左右试试"), 1.6f); break; case Bout::sWarmer: g.Sound("pluck", 7 + 3 * n); g.Feel(fTick); break; case Bout::sColder: g.Sound("pluck-low", 0); g.Feel(fPull); break; case Bout::sFree: g.Sound("lift"); g.Feel(fThud); Learn(cfShake, bout_.Wrongs() == wrongs_); break;
        case Bout::sBird: g.Sound("gull", 1); g.Feel(fSlow); Tell(g.T("A gull. Press B, fast", "海鸥来抢，快按 B"), 1.6f); break; case Bout::sBirdGone: g.Sound("gull", 2); g.Feel(fPeck); break; case Bout::sTurn: Spray(FishX(), 0, 5, 34); break; case Bout::sLoose: g.Feel(fLoose); g.Sound("creak-rod"); if (n < 2) Tell(g.T("The hook hardly holds", "钩子快挂不住了"), 1.1f); break;
        default: break;
    } (void)heavy;
}
void SeaRules::Fight(const Keys& k) {
    if (Trying(k)) return; const bool reeling = k.ha || k.wheel < 0; if (Swallows(reeling)) return; if (Hunted(reeling)) return;
    World& w = g.w; const Fishy& f = all_[on_]; way_t_ += kDt; nod_ = std::max(0.0f, nod_ - 5 * kDt); hit_ = hit_ > 0 ? std::max(0.0f, hit_ - 4 * kDt) : std::min(0.0f, hit_ + 4 * kDt); if (jump_ >= 0) jump_ += kDt;
    if (practice_ >= 0 && k.b) { g.Sound("tick"); Set(dPond); return; }
    if (bout_.Showing() && k.b && f.find < 0) { g.Sound("flee"); Gone(g.T("You let it go", "你放了它"), "", rcOff); return; }      // whoever feels what it is may leave it be
    const bool alive = g.swing.Alive(); const fl lx = alive ? g.swing.LeanX() : k.tilt_x, ly = alive ? g.swing.LeanY() : k.tilt_y; Press p; p.a = k.a || k.wheel < 0; p.ha = k.ha; p.left = k.left || (lx < -0.4f && !(shown_ & 1)); p.right = k.right || (lx > 0.4f && !(shown_ & 2)); p.down = k.hdown || ly < -0.4f; p.b = k.b; p.nods = g.swing.Nods(); shown_ = static_cast<uint8_t>((lx < -0.4f) | (lx > 0.4f) << 1);
    const fl was = line_; const Bout1 before = bout_.Now(); bout_.Step(p, kDt); Bout::Say s; int n; while (bout_.Next(&s, &n)) Feels(s, n), hand_.Hear(s, n);
    if (bout_.Parts() != parts_) parts_ = bout_.Parts(), warned_ = false, Part(true), way_t_ = 0; if (bout_.Warned() > 0 && parts_ && !warned_) warned_ = true, Part(false);
    line_ = bout_.Line(); pull_ = bout_.Pull(); stam_ = bout_.Fresh(); hooked_ = bout_.Hook(); const Bout1 now = bout_.Now(); way_ = jump_ >= 0 ? wJump : bout_.Showing() ? wRun : now == boHammer ? wNear : now == boGive ? kFish_(on_).fight == gRun || Dice(static_cast<uint32_t>(parts_), g.w.s.casts) & 1 ? wRun : wDive : wSwim; (void)before;
    depth_px_ += (way_ == wDive ? 20 : now == boHammer ? -14 : -3) * kDt; depth_px_ = Sat(depth_px_, 6, static_cast<fl>(kWaters[place_].layers * kLayer - 8)); if (!half_ && stam_ < 0.45f && force_ > 5) half_ = true, g.Voice(rcHalf, 0.5f);
    g.Hum(bout_.Hum()); clicks_ += std::fabs(line_ - was); if (clicks_ > 0.5f) { clicks_ = 0; if (now == boHold && line_ < was) g.Sound("wheel", 4); }
    const fl hot = std::max(pull_, bout_.Heat()); const bool alarm = hot > 0.88f; for (int i = 0; i < 5; ++i) g.Light(i, now == boRhythm && !alarm ? nod_ * 0.7f : hot * 5 > i ? (alarm && std::fmod(g.t, 0.14f) < 0.07f ? 0.15f : 0.8f) : 0.03f); g.Light(5, alarm ? 1 : 0); if (alarm && std::fmod(g.t, 0.22f) < kDt) g.Sound("strain");
    if (static_cast<int>(g.t * 60) % 7 == 0 && way_ == wRun && depth_px_ < 40) Spray(FishX(), 0, 2, 26);
    if (bout_.Over() == Bout::eNone) return; if (bout_.Over() != Bout::eLanded) { Lost(); return; }
    if (practice_ >= 0) { on_ = -1; Set(dLost); felt_ = fTick; Tell(g.T("That is how it goes", "就是这样"), 2.2f); g.Sound("perfect"); g.Feel(fNew); return; }
    if (inner_ >= 0) ++g.tally[4], g.Voice(rcEatenGot), g.Toast(g.T("Inside it", "它肚子里有"), FishName(inner_, g.zh)); if (ratio_ > 0.95f && f.find < 0 && inner_ < 0) g.Voice(rcThin, 0.5f); Set(dLand); g.Tune(-1); g.Sound("lift"); g.Stop(0.06f); g.Feel(fPull); Spray(64, 0, 16, 60); slap_ = false; w.Check();
}
// It is gone, and why: in the hand (a cut line burns, and then there is nothing), and in one short sentence.
void SeaRules::Lost() {
    World& w = g.w; const bool counts = practice_ < 0; w.s.lost += counts; const Bout1 in = bout_.Fault(); const char *what, *why = ""; Call call = rcOff; const auto cut = [&] { w.s.snapped += counts; g.Sound("snap"); g.Feel(fBurn); g.Shake(0.25f, 2); broke_ = true; call = rcBroke; };
    switch (bout_.Over()) {
        case Bout::eCut: cut(); what = g.T("The line broke", "线断了"); why = in == boGive ? g.T("It dived, and A was held", "它往下钻，A 还按着") : in == boHold ? g.T("The rod was too high for too long", "竿子抬得太高，太久") : in == boHammer ? g.T("The line was tight already", "线已经绷紧，还在收") : g.T("Pressed between the nods", "没按在竿尖点头的时候"); break;
        case Bout::eHeat: cut(); what = g.T("The line burnt through", "线磨断了"); why = g.T("Too fast. Slower when it hums", "收得太快。手里发麻就要慢"); break;
        case Bout::eEmpty: cut(); what = g.T("No line left", "线放完了"); why = g.T("Short taps on A brake it", "短短地点按 A，它才停得住"); break;
        case Bout::eTaken: g.Sound("gull", 0); g.Feel(fPull); what = g.T("The gull has it", "被海鸥叼走了"); why = g.T("B three times drives it off", "连按三下 B 能赶走它"); break;
        case Bout::eSlack: g.Sound("flee"); g.Feel(fPeck); what = g.T("It let go", "脱钩了"); why = in == boHold ? g.T("The rod was too low", "竿子放得太低") : g.T("It came closer. Press faster", "它朝你游来，要按得更快"); break;
        default: {
            g.Sound("flee"); g.Feel(fPeck); what = g.T("The hook came loose", "钩子松脱了"); if (bout_.Between() == evJump) why = g.T("Lower the rod when it leaps", "它跳时，竿要放低"); else if (bout_.Between() == evSnag) why = g.T("Feel which side gives", "试试哪一边会松"); else if (grade_ > 2) why = g.T("A late strike sits shallow", "提竿迟了，钩得浅");
            else why = in == boRhythm ? g.T("Too often beside the beat", "好几次没跟上节奏") : in == boHammer ? g.T("The line hung loose too often", "线松了好几次") : in == boHold ? g.T("The rod did not follow it", "竿子没跟上它") : g.T("The spool ran too fast", "线轮转得太快"); break;
        }
    }
    // First how it was lost, then nothing, then in which of them: the same beat that announces it. So the hand knows it without a look.
    const Event1 e = bout_.Between(); const Beat told = e == evJump ? fSoonJump : e == evSnag ? fThud : e == evBird ? fSlow : static_cast<Beat>(static_cast<int>(fSoonBeat) + static_cast<int>(in)); if (counts) Gone(what, why, call); else { on_ = -1; Set(dLost); Tell(what, 2.2f); std::snprintf(why_, sizeof why_, "%s", why); } felt_ = told;
}
void SeaRules::Gone(const char* what, const char* why, Call c) { Fishy& f = all_[on_]; if (f.find < 0 && (f.mm10 >= 700 || g.w.GradeOf(f.fish, place_) >= rRare)) g.w.Fled(f.fish, f.mm10); f.x = 150; f.shy = 7; f.v = 16; if (f.old) f.fish = -2, f.shy = 5; on_ = -1; Set(dLost); g.Tune(-1); Tell(what, 2.4f); std::snprintf(why_, sizeof why_, "%s", why); g.Voice(c, c >= rcEaten ? 1 : 0.4f); g.w.Check(); g.Dirty(); }
void SeaRules::Land() {      // out of the water, slowly, into the arms
    const fl q = Sat(do_t_ / 0.72f); if (q > 0.5f && !slap_) { slap_ = true; g.Sound("drip"); g.Stop(0.07f); } if (static_cast<int>(do_t_ * 60) % 4 == 0) Spray(Lerp(66, 36, q), -std::sin(q * kPiF) * 26, 1, 12); for (int i = 0; i < 5; ++i) g.Light(i, q);
    if (q < 1) return;
    const Fishy f = all_[on_]; if (g.w.s.piece_dry < 60000) ++g.w.s.piece_dry; g.got.fish = f.fish; g.got.find = f.find; g.got.mm10 = f.mm10; g.got.legend = f.old; g.got.form = f.form; g.got.metres = dist_; g.got.far = swing_ && perfect_; all_[on_] = Fishy{}; on_ = -1; ++trip_; fished_ = true; g.Dirty(); if (f.find == 0 && g.Reel(fiBoot, 0, pgCatch, 0, 0.9f)) return; if (f.find < 0 || f.find >= kPieceFind || g.Rnd() > 0.72f || !(g.Tale(g.Rnd() < 0.5f ? mBottle : mBite, pgSea) || g.Tale(mBite, pgSea))) g.Go(pgCatch);
}

void SeaRules::Tell(const char* s, fl secs) { std::snprintf(said_, sizeof said_, "%s", s); said_t_ = secs; }
void SeaRules::Best(Keys* k) const { if (g.w.s.baits & (g.w.s.baits - 1) && bait_t_ <= 0) k->right = true; }
}  // namespace games::tide::sea
