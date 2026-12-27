// The common ground of the pages: keys with repeats, rhythms of the motor, music, news, saving.
#include "app.h"
#include "label.h"
#include "cert.h"

#include "tale.h"

#include <cstdio>

namespace games::tide {
App::App(uint32_t seed) : r(seed) { w.Fresh(seed); }

// ---- the motor: ms on, ms rest, ms on ... (a pulse is 120 ms at most; below 18 ms it hardly starts) ----
namespace {
struct Rhythm { uint8_t rank, n, ms[9]; };
constexpr Rhythm kRhythms[fBeats] = {
    /* tick   */ {1, 1, {14}}, /* peck  */ {3, 1, {22}}, /* pull */ {3, 1, {40}}, /* lift */ {3, 3, {16, 40, 16}}, /* slow */ {3, 3, {26, 90, 26}},
    /* bite   */ {6, 3, {110, 45, 110}}, /* strike */ {7, 1, {70}}, /* thud */ {5, 1, {100}}, /* snap */ {8, 3, {24, 30, 110}},
    /* new    */ {6, 5, {36, 70, 36, 70, 90}}, /* rare */ {7, 7, {30, 60, 30, 60, 60, 60, 110}}, /* old */ {8, 9, {110, 160, 110, 160, 110, 90, 40, 60, 110}},
    /* coin   */ {2, 1, {16}}, /* heart */ {2, 3, {22, 80, 34}}, /* page */ {1, 1, {12}}, /* lamp */ {6, 7, {30, 120, 50, 120, 80, 120, 110}},
    /* soon: beat (two even ones), near (quicker and quicker), sway (one long breath), dive (two long ones), jump (a breath, and a second one) */ {5, 3, {30, 170, 30}}, {5, 7, {22, 80, 22, 50, 22, 25, 22}}, {5, 1, {120}}, {5, 3, {60, 90, 60}}, {5, 3, {30, 130, 30}},
    /* nod    */ {2, 1, {20}}, /* low */ {2, 1, {46}}, /* high */ {2, 1, {19}}, /* loose */ {4, 5, {20, 35, 20, 35, 48}}, /* burn */ {8, 5, {110, 12, 110, 12, 120}}};
// music: a note of the scale (0..9, a..) on each beat, '.' rests; low notes behind the bar. One tune a mood, played once, then the sea alone for a while.
struct Tune_ { const char *high, *low; fl beat; };
constexpr Tune_ kTunes[] = {
    /* 0 morning */ {"5.7.8...7.5.3...5.3.2.0...........5.7.8.a.8.7.5...7...5.3.......", "0...3...2...3...0...3...2...0...0...3...2...3...4...2...0.......", 0.2f},
    /* 1 day     */ {"8..7.5.7....5.3..5..3.2.0.......8..7.5.7..8.a...8..7.5.3.5......", "0..3..2.....0.....3.....2.......0..3..2.....4.....2.....0.......", 0.18f},
    /* 2 dusk    */ {"7.....5.8.....7.5.....3.2.......3.....5.7.....8.5...............", "0.......3.......2.......0.......3.......4.......0...............", 0.25f},
    /* 3 night   */ {"a.........8.7...........5...7...3...............2.....3.5.......", "0...............3...............2...............0...............", 0.27f},
    /* 4 evening */ {"5.8.7.5.8.a.8.7.5.7.5.3.5...3...5.8.7.5.a.8.c.a.8.7.5.7.8.......", "0.3.0.3.2.4.2.4.3.5.3.5.0.3.0.3.0.3.0.3.2.4.2.4.3.5.3.5.0.3.0...", 0.155f},
    /* 5 deep    */ {"3.................2.........................5...........3.......", "0...............................1...............................", 0.3f},
    /* 6 fight   */ {"................................................................", "0.0.3.0.0.0.2.0.0.0.3.0.4.3.2.0.0.0.3.0.0.0.2.0.0.0.5.4.3.2.1.0.", 0.13f}};
int Digit(char c) { return c == '.' || !c ? -1 : c <= '9' ? c - '0' : c - 'a' + 10; }
}  // namespace

void App::Feel(Beat b) { const Rhythm& k = kRhythms[b]; if (feel_.n && feel_.rank > k.rank) return; std::memcpy(feel_.ms, k.ms, sizeof k.ms); feel_.n = k.n; feel_.at = 0; feel_.rank = k.rank; feel_.wait = 0; }

void App::Tick(const Hands& h, Keys* k) {
    zh = out->Chinese(); if (!loaded_ && !strange_ && (wait_ -= kDt) <= 0) Load();
    t += kDt; since_ += kDt; fed_t_ = std::max(0.0f, fed_t_ - kDt); stop_ = std::max(0.0f, stop_ - kDt); for (int i = 0; i < 6; ++i) lamps[i] *= 0.84;
    const bool is[7] = {h.left, h.right, h.up, h.down, h.a, h.b, h.select}; bool now[7];
    for (int i = 0; i < 7; ++i) { now[i] = is[i] && !was_[i]; if (i < 4) { held_[i] = is[i] ? held_[i] + kDt : 0; if (held_[i] > 0.38f) { now[i] = true; held_[i] -= 0.11f; } } }
    *k = Keys{}; k->left = now[0]; k->right = now[1]; k->up = now[2]; k->down = now[3]; k->a = now[4]; k->b = now[5]; k->select = now[6]; k->a_up = was_[4] && !is[4];
    k->hleft = is[0]; k->hright = is[1]; k->hup = is[2]; k->hdown = is[3]; k->ha = is[4]; k->hb = is[5]; k->wheel = h.wheel; k->motion = h.motion; k->motions = h.motions; k->tilt_x = h.tilt_x; k->tilt_y = h.tilt_y;
    std::memcpy(was_, is, sizeof is); hum_ = 0; air_ = 0; busy = false;
}
void App::After() {
    radio.Step(*this);
    if (words_ > 0 && (word_t_ -= kDt) <= 0) { static constexpr const char* k[kWhos] = {"say-xiaohong", "say-jules", "say-henrietta", "say-seven", "say-dou", "chat"}; const bool light = voice_ < 0 || voice_ >= kKeeper; Sound(k[light ? kKeeper : voice_], light ? 5 : Pick(7)); word_t_ += --words_ % 4 == 3 ? 0.24f : 0.11f + 0.05f * Rnd(); if (light) words_ = 0; }
    // the motor: the rhythm, or else the pull that goes on, in pulses whose length is its strength
    if (feel_.n) { feel_.wait -= kDt * 1000; if (feel_.wait <= 0) { if (feel_.at >= feel_.n) feel_.n = 0; else { out->Rumble(feel_.ms[feel_.at]); feel_.wait += feel_.ms[feel_.at] + (feel_.at + 1 < feel_.n ? feel_.ms[feel_.at + 1] : 60); feel_.at += 2; } } hum_t_ = 0.05f; }
    else if (hum_ > 0.02f) { hum_t_ -= kDt; if (hum_t_ <= 0) { out->Rumble(R(10 + 34 * hum_)); hum_t_ = 0.075f; } }
    out->Hold(air_hz_, air_, air_noise_);
    shake_x = shake_y = 0; if (shake_t_ > 0) { shake_t_ -= kDt; const fl k = shake_ * std::min(1.0f, shake_t_ * 5); shake_x = R(Rnd(-1, 1) * k); shake_y = R(Rnd(-1, 1) * k); }
    if (tune_ >= 0) {
        if (rest_ > 0) rest_ -= kDt;
        else if ((beat_t_ -= kDt) <= 0) { const Tune_& q = kTunes[tune_]; beat_t_ += q.beat; const int a = Digit(q.high[beat_]), b = Digit(q.low[beat_]); if (a >= 0) Sound("pluck", a + 5); if (b >= 0) Sound(tune_ == 6 ? "pulse-low" : "pluck-low", b); if (!q.high[++beat_]) beat_ = 0, rest_ = tune_ == 6 ? 0 : tune_ == 4 ? 1.5f : Rnd(9, 20); }
    }
    const bool hush = news_t_ == 0 && (busy || radio.On() || going_ || page == pgCatch || page == pgCard || page == pgLamp || page == pgNight || page == pgFilm || page == pgEvening);      // news waits while something else is being told
    if (news_n_ && !hush) { if (news_t_ == 0) { static constexpr const char* s[] = {"page", "letter", "postmark", "coin", "lamp-on"}; Sound(s[news_[0].icon]); if (news_[0].icon == 2) Feel(fHeart); } news_t_ += kDt; if (news_t_ > 2.7f) { for (int i = 1; i < news_n_; ++i) news_[i - 1] = news_[i]; --news_n_; news_t_ = 0; } }
    Told n; while (news_n_ < 5 && w.News(&n)) switch (n.what) {
        case Told::kMark: Toast(T("Postmark", "新邮戳"), zh ? kMarks[n.n].zh : kMarks[n.n].en, 2); break;
        case Told::kCert: Toast(T("A certificate", "新证书"), CertTitle(n.n, zh), 2); break;
        case Told::kLetter: Toast(T("A letter has come", "有一封信"), SenderOf(TaleAt(n.n), zh), 1); break;
        case Told::kOrderDone: Toast(T("Order filled", "订单完成"), zh ? kPeople[n.n].zh : kPeople[n.n].en, 3); break;
        case Told::kLabel: Toast(HasLabel(w.s, n.n, true) ? T("Label with a gilt edge", "金边火花") : T("A matchbox label", "一枚火花"), WaterName(n.n / 4, zh), 0); break;
        case Told::kLight: lamp_ = n.n; break;
        default: break;
    }
    saved_ += kDt;
}
void App::Toast(const char* a, const char* b, int icon) { if (news_n_ >= 6) return; News& n = news_[news_n_++]; std::snprintf(n.a, sizeof n.a, "%s", a); std::snprintf(n.b, sizeof n.b, "%s", b ? b : ""); n.icon = icon; }
void App::DrawToast(Pen& p) {
    if (!news_n_ || news_t_ <= 0) return; const News& n = news_[0]; const int w = std::min(156, 20 + std::max(LettersWidth(n.a), n.b[0] ? LettersWidth(n.b) : 0) + 6), h = n.b[0] ? 28 : 16; const fl k = news_t_ < 0.18f ? news_t_ / 0.18f : news_t_ > 2.5f ? Sat((2.7f - news_t_) / 0.2f) : 1; const int y = 2 - R((1 - k * (2 - k)) * (h + 4)), x = 80 - w / 2;
    Sheet(p, x, y, w, h); const int ix = x + 5, iy = y + h / 2 - 4;
    switch (n.icon) { case 1: p.Rect(ix, iy, 11, 8, kPaper2); p.Box(ix, iy, 11, 8, kPaperInk); p.Line(ix, iy, ix + 5, iy + 4, kPaperInk); p.Line(ix + 10, iy, ix + 5, iy + 4, kPaperInk); break; case 2: Postmark(p, ix + 5, iy + 4, 5, kBerryC); p.Rect(ix + 3, iy + 4, 5, 1, kBerryC); break; case 3: StampSign(p, ix + 2, iy + 1); break; case 4: p.Rect(ix + 3, iy, 5, 6, kHoneyC); p.Rect(ix + 4, iy + 1, 3, 4, 0xfffbe8); p.Rect(ix + 2, iy + 6, 7, 2, kPaperInk); break; default: LittleMark(p, ix, iy - 1); break; }
    Say(p, n.a, x + 20, y + 12, n.b[0] ? kFaint : kPaperInk); if (n.b[0]) Say(p, n.b, x + 20, y + 24, kPaperInk);
}
void App::Clock(fl minutes) { part += minutes; const int m = static_cast<int>(part); part -= m; w.s.minute = static_cast<uint16_t>(std::min<int>(kDayEnd, w.s.minute + m)); }
// The pocket has no 14 KB to give for the moment in which a record is read or written. It takes the small picture in the picture memory: no animal is painted meanwhile. One half is for the record with its head, the other for the one that was read.
void* App::Desk() { if (!kPocket) return nullptr; static_assert(kSmallW * kSmallH * 4 >= 2 * (static_cast<int>(sizeof(Saved)) + 64)); PocketSmall(); pocket_room.soiled = true; keep_.Desk(pocket_room.small); return pocket_room.small + kSmallW * kSmallH / 2; }
void App::Put(void* s) { if (!kPocket) std::free(s); }
void App::Load() {
    loaded_ = true; if (automatic) { w.FillOrders(); return; } const games::Clock c = out->Outside(); if (c.known) w.outside = c.day; uint16_t version = 0; auto* s = static_cast<Saved*>(kPocket ? Desk() : std::malloc(sizeof(Saved)));      // from the heap, which is the large memory: it is needed once
    const int n = s ? keep_.Read(*out, s, sizeof *s, &version) : -1;
    // Sound, but nothing this version knows: a later one has written it. No new game begins over it; nothing is played and nothing written (Strange).
    if (n == Keep::kNewer || (n > 0 && version > kSaveVersion)) { Put(s); strange_ = lost_ = true; return; }
    if (n < 0) { Put(s); loaded_ = false; if (++tries_ < 6) { wait_ = 0.5f; return; } loaded_ = lost_ = true; w.FillOrders(); Toast(T("The log is out of reach", "暂时读不到记录"), T("Nothing is kept today", "这次不会保存")); return; }
    if (n > 0 && version == kSaveVersion && (n == sizeof *s || n == kFirstSaved)) { std::memcpy(&w.s, s, n); w.Mend(); }
    else if (n > 0 && version == 1 && w.Take1(s, n)) {}
    else if (n > 0) { Put(s); strange_ = lost_ = true; return; }
    else if (w.s.day == 0) w.FillOrders();
    Put(s);
}
void App::DrawStrange(Pen& p) const { p.Rect(0, 0, p.w, p.h, kPaper); SayWrap(p, T("This log was written by a newer version. It has been left as it is. Please update the card first.", "这本图鉴由更新的版本写成，这一版读不了，已原样保留。请先更新卡片。"), 12, 30, 136, 5, kPaperInk, 0, 12); }
void App::Save() { dirty_ = false; saved_ = 0; if (!automatic && loaded_ && !lost_) Desk(), keep_.Write(*out, &w.s, sizeof w.s, kSaveVersion); }
}  // namespace games::tide
