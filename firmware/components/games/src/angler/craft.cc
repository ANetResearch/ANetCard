#include "craft.h"

#include <cstdio>

#include "app.h"
#include "mark.h"

namespace games::tide {
const CraftRules kCraft;
namespace {
struct Row { const char *en, *zh; int kinds; const char *do_en, *do_zh, *key_en, *key_zh; };      // what to do with the card, and with the keys
constexpr Row kRows[kCrafts] = {
    {"Plucking", "拨线", 20, "Left or right, with the ring", "和着水圈，轻点左或右", "Left or right, with the ring", "和着水圈，轻点左或右"},
    {"Jigging", "抖竿", 50, "Shake the tip, lightly", "轻轻上下抖动卡片", "Left, right, left, right", "左右交替轻点"},
    {"Pumping", "抬竿", 85, "Raise the card. Then lower it", "抬起卡片，再放低", "Hold B. Let go, and press A", "按住 B，松开，再按 A"},
    {"Giving line", "送线", 125, "Lower the card while it runs", "它冲的时候，把卡片放低", "Hold B while it runs", "它冲的时候，按住 B"},
    {"Into the net", "连打", 170, "A, fast", "快速连按 A", "A, fast", "快速连按 A"},
    {"The second strike", "二段扬竿", 220, "Strike once more", "再提一次", "A once more", "再按一次 A"},
    {"Shaking free", "合力摇", 280, "Hold A and B, and shake", "按住 A 和 B，一起摇", "Hold A and B: left, right", "按住 A 和 B，左右交替"},
    {"The drawn line", "画线", 340, "Down and A, and draw it", "按住下和 A，在空中画出这条线", "Hold A, draw with the cross", "按住 A，用十字键跟着画"},
};
constexpr uint64_t Fam(int k) { return 1ull << k; }
}  // namespace
const char* CraftName(int c, bool zh) { return zh ? kRows[c].zh : kRows[c].en; }
const char* CraftHow(int c, bool motion, bool zh) { return motion ? zh ? kRows[c].do_zh : kRows[c].do_en : zh ? kRows[c].key_zh : kRows[c].key_en; }
int CraftKinds(int c) { return kRows[c].kinds; }
int CraftLevel(int times) { int n = 0; while (n < 4 && times >= kMasters[n]) ++n; return n; }

uint32_t CraftsOf(int fish, int mm10, int water) {
    if (!IsAnimal(fish)) return 0; const Species& s = kFish[fish]; const uint64_t f = Fam(s.kin); uint32_t o = 0; auto add = [&](int c, bool is) { if (is) o |= 1u << c; };
    const int scene = kWaters[water].scene; const bool cover = scene == kReef || scene == kKelp || scene == kReed || scene == kMangrove || scene == kFerry;      // where there is something to hide in
    add(cfPluck, f & (Fam(famFlat) | Fam(famHorse) | Fam(famBream) | Fam(famCatfish) | Fam(famGoby)));      // those that listen
    add(cfJig, f & (Fam(famSquid) | Fam(famPerch) | Fam(famPike) | Fam(famScorpion)));                      // those that cannot leave a thing alone that twitches
    add(cfPump, s.force >= 4 && (s.fight == gSulk || s.fight == gCling || s.fight == gDead || (f & (Fam(famGrouper) | Fam(famFlat) | Fam(famRay)))));      // those that sit on the ground
    add(cfGive, s.force >= 5 && (s.fight == gRun || (f & (Fam(famMackerel) | Fam(famJack) | Fam(famSalmon)))));
    add(cfRush, s.force >= 9 || (f & Fam(famOctopus)) || mm10 >= 1200);
    add(cfTwice, f & (Fam(famBillfish) | Fam(famShark) | Fam(famAncient) | Fam(famPuffer) | Fam(famWrasse)));      // hard mouths
    add(cfShake, cover && (f & (Fam(famGrouper) | Fam(famEel) | Fam(famWrasse) | Fam(famLobster) | Fam(famOctopus) | Fam(famCrab) | Fam(famCarp) | Fam(famPike) | Fam(famButterfly))));
    add(cfTrace, s.rare >= kPrized || IsUnknown(fish)); return o;
}

void Trial::Begin(int craft, bool learning, int level, fl force, uint32_t seed) {
    *this = Trial{}; craft_ = craft; learning_ = learning; leeway_ = 1 + 0.13f * level + (learning ? 0.5f : 0); force_ = force; beat_ = kCraft.beat; pull_ = 0.5f; side_ = static_cast<int>(seed >> 3 & 1);
    switch (craft) { case cfPluck: need_ = 3; most_ = 6.2f; break; case cfJig: most_ = 6; break; case cfPump: need_ = 2; most_ = 6.5f; break; case cfGive: most_ = 2.1f + Sat(force * 0.05f); break; case cfRush: need_ = std::clamp(7 + R(force * 0.3f), 8, 14); most_ = 2.6f * leeway_; break; case cfTwice: most_ = kCraft.twice_from + kCraft.twice * leeway_; break; case cfShake: most_ = 6; break; default: most_ = 11; Path(seed); break; }
    if (learning) most_ *= craft == cfTwice ? 1.6f : 3;
}
// The line to draw: a bow, a ring, an eight, and the shadow of a lamp on the water, which is another each time. In pixels of the picture.
Trial::Spot Trial::At(fl q) const {
    const fl a = q * 2 * kPiF; fl x, y; switch (shape_) { case 0: x = -44 + 88 * q; y = 14 - std::sin(q * kPiF) * 30; break; case 1: x = std::sin(a) * 30; y = -std::cos(a) * 22; break; case 2: x = std::sin(a) * 44; y = -std::sin(2 * a) * 19; break; default: x = -48 + 96 * q; y = std::sin(q * 7 + turn_) * 13 + std::sin(q * 13 + turn_ * 3) * 6; break; } return {80 + x * flip_, 39 + y};
}
void Trial::Path(uint32_t seed) {
    shape_ = learning_ ? 0 : static_cast<int>(seed % (force_ > 11 ? 4 : force_ > 6 ? 3 : 2)); marks_ = shape_ == 0 ? 7 : shape_ == 1 ? 9 : shape_ == 2 ? 13 : 10; turn_ = (seed >> 8 & 7) * 0.7f; flip_ = seed >> 5 & 1 ? 1 : -1;
    for (int i = 0; i < marks_; ++i) mark_[i] = At(i / static_cast<fl>(marks_ - 1)); x_ = mark_[0].x; y_ = mark_[0].y; at_ = 1;
}

bool Trial::Step(const Keys& k, App& g) {
    if (craft_ < 0) return false; const fl was = t_; t_ += kDt; last_ += kDt; glow_ = std::max(0.0f, glow_ - kDt * 3); gives_ = 0; bool over = false; const bool side = k.left || k.right; fl ax = 0, ay = 0; g.swing.Aim(&ax, &ay); const int nods = g.swing.Nods();
    const bool alive = g.swing.Alive(); const fl lean = alive ? g.swing.LeanY() : 0; auto done = [&](bool well) { well_ = well; over = true; };
    switch (craft_) {
        case cfPluck: {      // rings close on the float; a tap at the moment when they meet it
            const fl b = Beat(), off = std::min(b, beat_ - b); if (b < kDt && was > 0) { g.Feel(fTick); hit_ = false; open_ = true; } g.Light(2, std::max(0.05f, 1 - off * 5));
            if (side) { if (off < kCraft.near * leeway_ && t_ > beat_ * 0.6f) { if (last_ > beat_ * 0.5f) { ++hits_; last_ = 0; glow_ = 1; g.Sound("pluck", 4 + hits_ * 2); g.Feel(fPeck); } } else { hits_ = learning_ ? hits_ : std::max(0, hits_ - 1); g.Sound("dip-small"); } }
            pull_ = 0.3f + 0.2f * glow_; if (hits_ >= need_) done(true); break;
        }
        case cfJig: {      // neither asleep nor wild
            if (side) ++hits_, last_ = 0; const int n = nods + (side ? 1 : 0); pace_ += (0 - pace_) * kDt * 2.2f; if (n) pace_ += n * 2.2f / (alive && nods ? 1.35f : 1.0f), glow_ = 1; const bool right = pace_ > kCraft.nod_low / std::sqrt(leeway_) && pace_ < kCraft.nod_high * std::sqrt(leeway_);
            fill_ = Sat(fill_ + (right ? 0.62f : -0.16f) * kDt); if (right && std::fmod(t_, 0.2f) < kDt) g.Feel(fTick), g.Sound("tick"); for (int i = 0; i < 5; ++i) g.Light(i, fill_ * 5 > i ? 0.7f : 0.04f); pull_ = 0.3f + 0.12f * std::sin(t_ * 20) * Sat(pace_ / 4); if (fill_ >= 1) done(true); break;
        }
        case cfPump: {      // up: it comes off the ground; down: take in what has been won
            const bool raised = k.hb || lean > kCraft.lift, lowered = !k.hb && (!alive || lean < kCraft.drop || k.ha); if (!up_) { if (raised) { fill_ = Sat(fill_ + kDt * 1.9f * leeway_); g.Hum(0.35f + 0.4f * fill_); pull_ = 0.55f + 0.3f * fill_; if (fill_ >= 1) up_ = true, glow_ = 1, g.Sound("creak-rod"), g.Feel(fLift); } else fill_ = Sat(fill_ - kDt); }
            else { pull_ = 0.5f; if (lowered && (k.ha || k.wheel || (alive && lean < kCraft.drop && !k.hb))) { fill_ = Sat(fill_ - kDt * 1.9f); gives_ = -3.4f; if (std::fmod(t_, 0.09f) < kDt) g.Sound("wheel", 6); if (fill_ <= 0) { up_ = false; g.Feel(fPeck); if (++hits_ >= need_) done(true); } } }
            for (int i = 0; i < 5; ++i) g.Light(i, fill_ * 5 > i ? 0.7f : 0.04f); break;
        }
        case cfGive: {      // it runs: do not stop it, go with it
            const bool with = k.hb || (alive && lean < kCraft.give); fill_ += with ? kDt : 0; gives_ = with ? 4.2f : 1.6f; pull_ += ((with ? 0.46f : 1.02f) - pull_) * kDt * 3.5f; g.Hum(with ? 0.3f : 0.9f); if (std::fmod(t_, with ? 0.06f : 0.12f) < kDt) g.Sound("drag"); if (with && !up_) up_ = true, g.Feel(fPeck); if (!with && t_ > 0.6f && std::fmod(t_, 0.22f) < kDt) g.Sound("strain");
            for (int i = 0; i < 5; ++i) g.Light(i, with ? (static_cast<int>(t_ * 14) % 5 == i ? 0.8f : 0.05f) : 0.9f); if (learning_ ? fill_ > 1.3f : t_ > most_) done(learning_ || fill_ > most_ * 0.5f / leeway_); break;
        }
        case cfRush: {
            if (k.a) ++hits_, glow_ = 1, g.Sound("wheel", 3 + hits_), g.Feel(fTick); fill_ = Sat(hits_ / static_cast<fl>(need_)); pull_ = 0.6f + 0.3f * glow_; gives_ = -glow_; for (int i = 0; i < 5; ++i) g.Light(i, fill_ * 5 > i ? 0.9f : 0.05f); if (hits_ >= need_) done(true); break;
        }
        case cfTwice: {      // the first strike has only turned it round
            pull_ = 0.2f; const fl from = kCraft.twice_from; if (t_ >= from && was < from) { g.Feel(fBite); g.Sound("bob"); g.Light(5, 1); } const bool again = k.a || g.swing.Jerk() > 0; if (again && t_ > from - 0.06f) { done(true); g.Sound("strike"); g.Feel(fStrike); } else if (again && t_ > 0.12f && !learning_) done(false); for (int i = 0; i < 5; ++i) g.Light(i, t_ > from ? 1 : 0.05f); break;
        }
        case cfShake: {      // caught in weed or stone: both keys, and all the arm
            const bool both = k.ha && k.hb; pace_ += ((both ? std::sqrt(ax * ax + ay * ay) / kDt : 0) - pace_) * kDt * 6; if (both && side) pace_ = std::max(pace_, kCraft.shake * 0.95f), glow_ = 1; const fl v = both ? Sat(pace_ / kCraft.shake, 0, 1.2f) : 0; fill_ = Sat(fill_ + (v > 0.25f ? v * 0.6f * leeway_ : -0.12f) * kDt); pull_ = 0.72f + 0.2f * v * std::sin(t_ * 34);
            if (v > 0.25f) { g.Hum(0.4f + 0.5f * v); if (std::fmod(t_, 0.17f) < kDt) g.Sound("creak-rod"); } if (v > 0.6f) g.Shake(0.05f, 1); for (int i = 0; i < 5; ++i) g.Light(i, fill_ * 5 > i ? 0.9f : 0.05f); if (fill_ >= 1) { done(true); g.Sound("snap"); g.Feel(fThud); } break;
        }
        default: {      // the drawn line: the card moves a light over the picture
            const bool held = k.ha; if (held && !open_ && (k.hdown || k.a)) open_ = true, g.Sound("lamp-on"); if (!open_) { idle_ = 0; break; } if (!held) { open_ = learning_; idle_ += kDt; if (!open_) { x_ = mark_[at_ - 1].x; y_ = mark_[at_ - 1].y; } break; }
            const fl r = kCraft.reach; x_ += ax * r; y_ += ay * r; const bool first = at_ == 1 && t_ < 0.8f; if (k.hleft) x_ -= 46 * kDt; if (k.hright) x_ += 46 * kDt; if (k.hup) y_ -= 46 * kDt; if (k.hdown && !first && (!alive || k.hleft || k.hright || mark_[at_].y > y_ + 3)) y_ += (alive ? 20 : 46) * kDt; x_ = Sat(x_, 4, 156); y_ = Sat(y_, 4, 80);
            const fl dx = mark_[at_].x - x_, dy = mark_[at_].y - y_, d = std::sqrt(dx * dx + dy * dy), px = x_ - mark_[at_ - 1].x, py = y_ - mark_[at_ - 1].y, far = std::sqrt(px * px + py * py), leg = std::sqrt((mark_[at_].x - mark_[at_ - 1].x) * (mark_[at_].x - mark_[at_ - 1].x) + (mark_[at_].y - mark_[at_ - 1].y) * (mark_[at_].y - mark_[at_ - 1].y));
            if (d < kCraft.radius * leeway_ * 0.8f) { g.Sound("pluck", 2 + at_); g.Feel(fTick); glow_ = 1; if (++at_ >= marks_) { done(true); break; } } else if (far > leg + 26 * leeway_) { x_ = mark_[at_ - 1].x; y_ = mark_[at_ - 1].y; g.Feel(fSlow); g.Sound("dip-small"); }      // too far off: back to the last mark
            g.Hum(0.12f + 0.3f * Sat(1 - d / 30)); fill_ = (at_ - 1) / static_cast<fl>(marks_ - 1); pull_ = 0.6f; for (int i = 0; i < 5; ++i) g.Light(i, fill_ * 5 > i ? 0.8f : 0.05f); break;
        }
    }
    if (!over && t_ > most_ && craft_ != cfGive) { if (learning_) { Begin(craft_, true, 1, force_, 0); return false; } done(false); }      // whoever is learning it has as long as it takes
    return over;
}

// ---- what is seen of it ----
namespace {
void Arrow(Pen& p, int x, int y, int way, bool on) { for (int pass = 0; pass < 2; ++pass) for (int i = 0; i < 5; ++i) { const int w = i + (pass ? 0 : 1), o = pass ? 0 : 1; const uint32_t c = pass ? on ? kWarm : kPale : kCardInk; if (way == 0 || way == 2) p.Rect(x + (way ? 5 - i : i - 5) - o, y - w, 1 + 2 * o, 2 * w + 1, c); else p.Rect(x - w, y + (way == 3 ? 5 - i : i - 5) - o, 2 * w + 1, 1 + 2 * o, c); } }      // 0 left 1 up 2 right 3 down
void Bar(Pen& p, fl q, uint32_t c) { p.Rect(49, 5, 62, 6, kCardInk); p.Rect(50, 6, 60, 4, 0x35313b); p.Rect(50, 6, R(60 * Sat(q)), 4, c); }
}  // namespace
void Trial::Draw(Pen& p, App& g, int x, int y) const {
    if (craft_ < 0) return; const bool zh = g.zh, alive = g.swing.Alive(); const Row& r = kRows[craft_]; const fl blink = std::fmod(t_, 0.5f); y = std::clamp(y, 24, 62); x = std::clamp(x, 20, 140);
    switch (craft_) {
        case cfPluck: { const fl q = 1 - Beat() / beat_; for (int i = 0; i < 2; ++i) { const fl v = 4 + (q + i) * 13; if (v < 28) Hoop(p, x, y, v, Tint(kWarm, 0x35536a, Sat((q + i) * 0.55f)), 0, 6.3f); } Blob(p, x, y, 3.4f + 2 * glow_, glow_ > 0 ? 0xffffff : kWarm); for (int i = 0; i < need_; ++i) p.Rect(x - 9 + i * 7, y - 19, 5, 5, kCardInk), p.Rect(x - 8 + i * 7, y - 18, 3, 3, i < hits_ ? kWarm : 0x5c5560); Arrow(p, x - 26, y, 0, Beat() < 0.12f); Arrow(p, x + 26, y, 2, Beat() < 0.12f); break; }
        case cfJig: { Bar(p, fill_, kHoneyC); p.Rect(49, 13, 62, 5, kCardInk); p.Rect(50, 14, 60, 3, 0x35313b); const fl top = 11; p.Rect(50 + R(60 * kCraft.nod_low / top), 14, R(60 * (kCraft.nod_high - kCraft.nod_low) / top), 3, 0x5c4a3e); p.Rect(49 + R(60 * Sat(pace_ / top)), 12, 2, 7, kCardWhite); const int s = R(std::sin(t_ * 22) * 3); if (alive) Arrow(p, 26, 34 - 5 + s, 1, true), Arrow(p, 26, 34 + 5 + s, 3, true); else Arrow(p, 20, 34, 0, blink < 0.25f), Arrow(p, 32, 34, 2, blink >= 0.25f); break; }
        case cfPump: Bar(p, fill_, up_ ? 0x5f9c9a : kHoneyC); for (int i = 0; i < need_; ++i) p.Rect(114 + i * 7, 5, 5, 5, kCardInk), p.Rect(115 + i * 7, 6, 3, 3, i < hits_ ? kWarm : 0x5c5560); Arrow(p, 24, 38 + (up_ ? 1 : -1) * R(blink * 8), up_ ? 3 : 1, true); if (!alive || g.swing.Quiet()) DrawSign(p, up_ ? Mark::kA : Mark::kB, 36, 30, blink < 0.3f); break;
        case cfGive: Bar(p, Sat(fill_ / (learning_ ? 1.3f : most_ * 0.5f / leeway_)), pull_ > 0.8f ? kSignal : 0x5f9c9a); Arrow(p, 24, 36 + R(blink * 8), 3, true); if (!alive || g.swing.Quiet()) DrawSign(p, Mark::kB, 36, 30, blink < 0.3f); break;
        case cfRush: Bar(p, fill_, kHoneyC); DrawSign(p, Mark::kA, x - 6, y - 20 + (std::fmod(t_, 0.14f) < 0.07f), std::fmod(t_, 0.14f) < 0.07f); break;
        case cfTwice: if (t_ > kCraft.twice_from) { const int b = static_cast<int>(t_ * 14) & 1; for (int i : {-4, 3}) { p.Rect(x + i - 1, y - 23 + b, 5, 14, kCardInk); p.Rect(x + i, y - 22 + b, 3, 7, kWarm); p.Rect(x + i, y - 13 + b, 3, 3, kWarm); } } break;
        case cfShake: { Bar(p, fill_, kHoneyC); const int s = R(std::sin(t_ * 30) * 2); DrawSign(p, Mark::kA, 14 + s, 30, 1); DrawSign(p, Mark::kB, 28 + s, 30, 1); if (!alive || g.swing.Quiet()) Arrow(p, 16, 50, 0, blink < 0.25f), Arrow(p, 34, 50, 2, blink >= 0.25f); break; }
        default: {      // the sea grows dark, and there is only the line
            Dim(p, 104); constexpr int kFine = 40; const fl had = (at_ - 1) / static_cast<fl>(marks_ - 1); Spot was = At(0); for (int i = 1; i <= kFine; ++i) { const Spot now = At(i / static_cast<fl>(kFine)); const bool lit = i / static_cast<fl>(kFine) <= had + 0.001f; FineStroke(p, was.x, was.y, now.x, now.y, lit ? 1.6f : 0.8f, lit ? kWarm : 0x7b8296); was = now; }
            if (at_ < marks_) FineStroke(p, mark_[at_ - 1].x, mark_[at_ - 1].y, x_, y_, 1.0f, kSignal); for (int i = at_; i < marks_; ++i) FineDot(p, mark_[i].x, mark_[i].y, i == at_ ? 3.4f + std::sin(t_ * 9) * 0.7f : 1.7f, i == at_ ? 0xffffff : 0xa2a8ba);
            FineDot(p, x_, y_, 4.2f + glow_, kCardInk); FineDot(p, x_, y_, 3.2f + glow_, kSignal); FineDot(p, x_, y_, 1.1f, 0xffffff); Bar(p, 1 - t_ / most_, 0x7f8aa0); if (!open_) { Arrow(p, 12, 44, 3, blink < 0.3f); Say(p, "+", 23, 49, kCardWhite, Align::kCenter, 1); DrawSign(p, Mark::kA, 29, 38, blink < 0.3f); } break;
        }
    }
    if (learning_ || g.w.s.craft[craft_] < 3) {
        // first what it is called, then how it is done
        const bool name = t_ < 1.1f && craft_ != cfTwice; const char* s = name ? zh ? r.zh : r.en : alive && !g.swing.Quiet() ? zh ? r.do_zh : r.do_en : zh ? r.key_zh : r.key_en;
        const int w = LettersWidth(s) + 8; if (w <= 158) { p.Rect(80 - w / 2, 71, w, 14, kCardInk); Say(p, s, 80, 82, name ? kWarm : kCardWhite, Align::kCenter); } else { p.Rect(1, 60, 158, 26, kCardInk); SayWrap(p, s, 5, 71, 150, 2, kCardWhite, 0, 12); }
    }
}
void DrawCraftSign(Pen& p, int c, int x, int y) {
    const uint32_t f = 0xdfe6ea, w = kWarm, d = 0x24323e; p.Rect(x, y, 22, 15, 0x41586a); switch (c) {
        case cfPluck: Hoop(p, x + 11, y + 7, 5.5f, f, 0, 6.3f); p.Rect(x + 10, y + 6, 3, 3, w); p.Rect(x + 2, y + 7, 2, 1, w); p.Rect(x + 18, y + 7, 2, 1, w); break;
        case cfJig: for (int k = 0; k < 4; ++k) p.Line(x + 3 + k * 4, k & 1 ? y + 11 : y + 4, x + 7 + k * 4, k & 1 ? y + 4 : y + 11, w); break;
        case cfPump: p.Line(x + 4, y + 12, x + 16, y + 3, f); p.Rect(x + 16, y + 3, 1, 9, d); for (int k = 0; k < 3; ++k) p.Rect(x + 6 - k, y + 2 + k, 1 + 2 * k, 1, w); break;
        case cfGive: p.Line(x + 3, y + 3, x + 12, y + 8, f); p.Line(x + 12, y + 8, x + 19, y + 12, w); p.Rect(x + 17, y + 9, 1, 3, w); p.Rect(x + 15, y + 12, 5, 1, w); break;
        case cfRush: Blob(p, x + 11, y + 8, 4.2f, kBerryC); p.Rect(x + 4, y + 2, 1, 3, w); p.Rect(x + 11, y + 1, 1, 2, w); p.Rect(x + 18, y + 2, 1, 3, w); break;
        case cfTwice: for (int k : {7, 13}) p.Rect(x + k, y + 2, 2, 7, w), p.Rect(x + k, y + 11, 2, 2, w); break;
        case cfShake: Blob(p, x + 7, y + 8, 3.2f, kBerryC); Blob(p, x + 15, y + 8, 3.2f, kBerryC); p.Rect(x + 2, y + 4, 1, 8, w); p.Rect(x + 19, y + 4, 1, 8, w); break;
        default: { fl px = 0, py = 0; for (int k = 0; k <= 12; ++k) { const fl a = k * kPiF / 6, qx = x + 11 + std::sin(a) * 8, qy = y + 7 - std::sin(2 * a) * 4; if (k) p.Line(px, py, qx, qy, w); px = qx; py = qy; } p.Rect(x + 10, y + 6, 3, 3, kSignal); break; }
    }
}
void Trial::Play(Keys* k, App& g) const {
    if (craft_ < 0) return; const fl b = Beat(); const bool beat = static_cast<int>(g.t * 60) % 13 == 0;
    switch (craft_) { case cfPluck: k->right = t_ > beat_ * 0.7f && b < 0.05f && last_ > 0.3f; break; case cfJig: k->left = beat; break; case cfPump: k->hb = !up_; k->ha = up_; break; case cfGive: k->hb = t_ > 0.25f; break; case cfRush: k->a = static_cast<int>(g.t * 60) % 9 == 0; break; case cfTwice: k->a = t_ > kCraft.twice_from + 0.1f; break;
        case cfShake: k->ha = k->hb = true; k->left = beat; break; default: { k->ha = true; if (!open_) { k->hdown = k->a = true; break; } const fl dx = mark_[at_].x - x_, dy = mark_[at_].y - y_; k->hleft = dx < -2; k->hright = dx > 2; k->hup = dy < -2; k->hdown = dy > 2; break; } }
}
}  // namespace games::tide
