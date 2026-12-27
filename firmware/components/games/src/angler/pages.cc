// The pages between two casts: what was caught, the chart, a lamp that is lit, the postcard, the end of a day.
#include <cstdio>

#include "app.h"
#include "games/portrait.h"
#include "label.h"
#include "piece.h"
#include "cert.h"
#include "tale.h"
#include "globe.h"

namespace games::tide {
void Centi(char* b, int size, int mm, bool zh) { if (mm >= 10000) std::snprintf(b, size, zh ? "%d.%02d 米" : "%d.%02d m", mm / 1000, mm / 10 % 100); else if (mm >= 1000) std::snprintf(b, size, zh ? "%d 厘米" : "%d cm", mm / 10); else std::snprintf(b, size, zh ? "%d.%d 厘米" : "%d.%d cm", mm / 10, mm % 10); }
namespace {
int Fit(int fish, int n, int high) { while (n > 24 && FishHeight(fish, n) > high) n -= 4; return n; }

// ---- what was caught: measured, stamped, named; kept or let go ----
class CatchPage final : public Page {
public:
    explicit CatchPage(App& a) : Page(a) {}
    void Enter() override {
        World& w = g.w; t_ = 0; phase_ = 0; ticks_ = 0; air_ = AirAt(w.s.minute, w.SkyNow(), w.s.place); fish_ = g.got.fish; find_ = g.got.find; form_ = g.got.form; grade_ = find_ < 0 ? w.GradeOf(fish_, w.s.place) : 0; word_ = 0; if (grade_ >= rVeryRare && find_ < 0) t_ = -0.55f;      // a rare one: for a moment nothing happens
        if (find_ >= kPieceFind) { const int set = PieceSetOf(find_ - kPieceFind); fresh_ = GivePiece(&w.s, find_ - kPieceFind); whole_ = Whole(w.s, set); w.Earn(whole_ ? 200 : 20); w.Check(); g.Sound(whole_ ? "fanfare" : "new"); g.Feel(whole_ ? fRare : fNew); phase_ = 1; return; }
        if (find_ >= 0) { fresh_ = !w.s.finds[find_]; if (w.s.finds[find_] < 255) ++w.s.finds[find_]; if (fresh_) w.Earn(15); w.Check(); g.Sound(fresh_ ? "new" : "place"); g.Feel(fNew); phase_ = 1; return; }
        n_ = Fit(fish_, std::clamp(PixelsFor(g.got.mm10 * 0.1f, 200) * 6 / 5, 40, 118), 38); giant_ = g.got.mm10 >= 2500; guard_ = kFish[fish_].guard; flash_ = 0; fresh_ = false; g.Tune(-1); g.Sound("paper");
    }
    void Step(const Keys& k) override {
        World& w = g.w; t_ += kDt;
        if (find_ >= 0) { if (t_ > 0.5f && k.a) g.Go(pgSea); return; }
        if (phase_ == 0) {      // the tape runs along it
            const fl q = Sat((t_ - 0.25f) / 0.95f); const int tick = To(q * n_ / 5); if (tick > ticks_) { ticks_ = tick; g.Sound("count", std::min(9, tick * 9 / std::max(1, To(n_ / 5.0f)))); g.Feel(fTick); g.Light(tick % 5, 0.7f); }
            if (q >= 1 || (k.a && t_ > 0.3f)) { phase_ = 1; t_ = 0; entry_ = w.Note(fish_, g.got.mm10, form_); if (form_ == oTagged) w.Earn(15); fresh_ = entry_.fresh; g.got.entry = entry_; const int rare = kFish[fish_].rare == kLegend ? static_cast<int>(kLegend) : std::min<int>(grade_, kPrized); if (rare == kLegend) g.Sound("fanfare", 2), g.Feel(fOld); else if (fresh_) g.Sound(rare >= kRare ? "fanfare" : "new", rare >= kPrized), g.Feel(rare >= kRare ? fRare : fNew); else if (entry_.record || entry_.rank == 3) g.Sound("friend"), g.Feel(fHeart); else g.Sound("place"), g.Feel(fPeck); stamped_ = false; }
            return;
        }
        if (fresh_ && !stamped_ && t_ > 0.55f) { stamped_ = true; g.Sound("stamp"); g.Feel(fThud); g.Shake(0.16f, 1.6f); }
        if (fresh_ && t_ < 1.6f) for (int i = 0; i < 5; ++i) g.Light(i, 0.5f + 0.5f * std::sin(t_ * 14 - i));
        if (t_ < 0.35f) return;
        if (k.select) { g.card = {fish_, g.got.mm10, -1, w.s.minute, w.SkyNow(), w.s.place, true, form_}; g.Go(pgCard, 1); return; }
        if (phase_ == 3) { uint8_t* n = w.s.names[fish_ - kFirstUnknown]; if (k.left || k.right) word_ ^= 1, g.Sound("tick"); const int d = (k.down || k.wheel > 0) - (k.up || k.wheel < 0); if (d) { n[word_] = static_cast<uint8_t>(word_ ? (n[1] + d + 24) % 24 : (n[0] - 1 + d + 24) % 24 + 1); g.Sound("wheel", 6); } if (k.a || k.b) phase_ = 2, t_ = 0.3f, g.Sound("stamp"), g.Feel(fThud); return; }
        if (fresh_ && phase_ == 1 && IsUnknown(fish_) && !w.s.names[fish_ - kFirstUnknown][0]) { if (k.a || k.b) phase_ = 3, t_ = 0.3f, g.Sound("page"), w.s.names[fish_ - kFirstUnknown][0] = static_cast<uint8_t>(1 + Dice(w.s.seed, fish_) % 24), w.s.names[fish_ - kFirstUnknown][1] = static_cast<uint8_t>(Dice(w.s.seed, fish_ + 1) % 24); return; }
        if (fresh_ && phase_ == 1) { if (k.a || k.b) phase_ = 2, t_ = 0.3f, g.Sound("page"); return; }      // first its line in the log book
        if (flash_ > 0) { if ((flash_ -= kDt) <= 0) { w.Earn(w.Price(fish_, g.got.mm10) / 2 + 3); w.Free(fish_); g.Sound("splash", 0); g.Feel(fPull); Done(); } return; }
        if (guard_) { if (k.a || k.b) flash_ = 0.75f, g.Sound("stamp"), g.Feel(fTick); return; }      // a protected one: a photograph for the log, and back it goes
        if (giant_) { if (k.a || k.b) { w.Earn(w.Price(fish_, g.got.mm10)); w.Free(fish_); g.Sound("splash", 0); g.Feel(fPull); Done(); } return; }
        if (k.b) { if (w.s.landed > 8) g.Voice(rcFree, 0.4f); w.Free(fish_); g.Sound("splash", 0); g.Feel(fPeck); Done(); }
        else if (k.a) {
            if (!w.Store(fish_, g.got.mm10, form_)) { int low = 0; for (int i = 1; i < w.s.hold_n; ++i) if (w.Price(w.s.hold[i].fish, w.s.hold[i].mm10) < w.Price(w.s.hold[low].fish, w.s.hold[low].mm10)) low = i; const int f = w.s.hold[low].fish; w.Drop(low); w.Free(f); w.Store(fish_, g.got.mm10, form_); char b[60]; std::snprintf(b, sizeof b, g.zh ? "%s回海里了" : "%s went back", FishName(f, g.zh)); g.Toast(g.T("The crate is full", "箱子满了"), b); }
            g.Sound("drop"); g.Feel(fPeck); Done();
        }
    }
    void Draw(Pen& p) override {
        const World& w = g.w; char b[64]; const bool zh = g.zh;
        p.Rect(0, 0, 160, 86, kPaper); for (int x = 0; x < 160; x += 4) { p.Rect(x, 0, 2, 1, 0xd9cbb4); p.Rect(x, 85, 2, 1, 0xd9cbb4); }
        const int in = t_ < 0.14f && phase_ == 0 ? To((1 - t_ / 0.14f) * 40) : 0;
        if (find_ >= kPieceFind) {
            const int set = PieceSetOf(find_ - kPieceFind), n = PiecesOf(w.s, set); const PieceRow& r = PieceAt(set); const bool wide = set == psFerry; const int wd = r.across * r.tile, h = r.parts / r.across * r.tile, x = wide ? 32 : 10, y = wide ? 19 : 19 + (51 - h) / 2, tx = wide ? 8 : 18 + wd, width = 154 - tx; char b[16];
            Say(p, zh ? r.zh : r.en, 6, 13, kPaperInk); std::snprintf(b, sizeof b, "%d/%d", n, static_cast<int>(r.parts)); Tiny(p, b, 154 - TinyWidth(b), 5, kFaint); DrawSet(p, set, w.s, x, y, find_ - kPieceFind, Sat(t_ / 0.7f)); if (whole_ && t_ > 0.7f) { const fl v = std::fmod(t_, 2.4f) / 2.4f; p.Rect(x + R(v * wd), y, 1, h, kWarm); }
            SayWrap(p, whole_ ? (zh ? r.whole_zh : r.whole_en) : zh ? r.say_zh : r.say_en, tx, wide ? 67 : 32, width, wide ? 2 : 4, whole_ ? kBerryC : kFaint, 0, 12); return;
        }
        if (find_ >= 0) { const Find& f = kFinds[find_]; Say(p, g.T("Not a fish", "不是鱼"), 6, 13, kFaint); DrawFind(p, find_, 80, 30); Say(p, zh ? f.zh : f.en, 80, 51, kPaperInk, Align::kCenter); int lines[4][2]; (void)lines; Lines(p, zh ? f.line_zh : f.line_en, 63, 2); if (fresh_) Postmark(p, 143, 15, 10, kBerryC), StampSign(p, 140, 12); return; }
        if (grade_ >= rRare) { const uint32_t c = grade_ >= rLegendary ? kBerryC : 0xb5a68c; if (grade_ == rUnknown) for (int i = 0; i < 158; i += 6) { p.Rect(1 + i, 0, 4, 1, c); p.Rect(1 + i, 85, 4, 1, c); if (i < 80) p.Rect(0, 2 + i, 1, 4, c), p.Rect(159, 2 + i, 1, 4, c); } else { p.Box(0, 0, 160, 86, c); if (grade_ >= rVeryRare) for (int i : {0, 1}) for (int j : {0, 1}) if (i || !j) { p.Rect(i ? 147 : 2, j ? 83 : 2, 11, 1, c); p.Rect(i ? 157 : 2, j ? 73 : 2, 1, 11, c); } } }
        std::snprintf(b, sizeof b, "%s", WaterName(w.s.place, zh)); Say(p, b, 6, 14, kFaint);
        Dress d; d.form = form_; d.plate = true; d.t = 0.4f + (phase_ == 0 && t_ < 0.3f ? t_ * 3 : 0); d.swim = 0.35f; const int fy = phase_ == 2 ? 31 : 34; DrawFish(p, fish_, 80 + in, fy, n_, d);
        if (phase_ < 2) {
            const fl q = phase_ ? 1 : Sat((t_ - 0.25f) / 0.95f); const int x0 = 80 - n_ / 2, len = To(q * n_), y = 56; if (q > 0) { p.Rect(x0, y, len, 4, 0xe0c27c); p.Rect(x0, y + 3, len, 1, 0xb98238); for (int i = 0; i < len; i += 5) p.Rect(x0 + i, y, 1, i % 25 == 0 ? 3 : 2, kPaperInk); p.Rect(x0 + len - 1, y - 1, 2, 6, 0x8b7355); }
            if (phase_ == 0 && q > 0) { Centi(b, sizeof b, To(g.got.mm10 * q * (2 - q)), zh); Say(p, b, 80, 75, kPaperInk, Align::kCenter); }
        }
        if (!phase_) return;
        if (phase_ == 3) { const uint8_t* n = w.s.names[fish_ - kFirstUnknown]; Say(p, g.T("What shall it be called?", "叫它什么？"), 80, 62, kFaint, Align::kCenter); const char* a = (zh ? kWordZh[0][(n[0] - 1) % 24] : kWordEn[0][(n[0] - 1) % 24]); const char* c = (zh ? kWordZh[1][n[1] % 24] : kWordEn[1][n[1] % 24]); const int wa = LettersWidth(a), wc = LettersWidth(c), x = 80 - (wa + wc + 10) / 2; Say(p, a, x, 78, word_ ? kPaperInk : kBerryC); Say(p, c, x + wa + 10, 78, word_ ? kBerryC : kPaperInk); const int u = word_ ? x + wa + 10 + wc / 2 : x + wa / 2; for (int i = 0; i < 3; ++i) p.Rect(u - i, 64 + i, 2 * i + 1, 1, kBerryC), p.Rect(u - i, 83 - i, 2 * i + 1, 1, kBerryC); DrawSign(p, Mark::kA, 145, 70, 0); return; }
        const char* note = form_ ? FormName(form_, zh) : grade_ >= rRare ? GradeName(grade_, zh) : nullptr;
        if (phase_ == 1 && note) { if (fresh_) Say(p, note, 6, 83, form_ ? kBerryC : kFaint); else if (!entry_.record && !entry_.date) Say(p, note, 153, 14, form_ ? kBerryC : kFaint, Align::kRight); }
        const char* name = FishName(fish_, zh); const int wide = LettersWidth(name); Centi(b, sizeof b, g.got.mm10, zh);
        if (phase_ == 1) { const bool two = wide + LettersWidth(b) + 22 > 150; Say(p, name, two ? 80 : 6, 71, kPaperInk, two ? Align::kCenter : Align::kLeft); if (!two) { Say(p, b, 143, 71, kPaperInk, Align::kRight); Medal(p, entry_.rank, 147, 63); } if (fresh_) { if (two) Say(p, b, 143, 83, kPaperInk, Align::kRight); DrawSign(p, Mark::kA, 145, 74, static_cast<int>(t_ * 2) & 1 && t_ > 1.2f); } else { if (two) Say(p, b, 80, 13, kPaperInk, Align::kCenter), Medal(p, entry_.rank, 146, 5); Foot(p); } if (!fresh_ && (entry_.record || entry_.date) && !two) Say(p, entry_.record ? g.T("Longest so far", "目前最长") : g.T("Fish of the day", "今日之鱼"), 154, 13, kBerryC, Align::kRight); }
        else { Say(p, name, 80, 13 > 0 && LettersWidth(WaterName(w.s.place, false)) + wide < 140 ? 59 : 59, kPaperInk, Align::kCenter); Foot(p); int lines[6][2]; const char* line = FishLine(fish_, zh); const int n = LettersWrap(line, 150, 1, lines, 6); (void)n; }
        if (entry_.label && phase_ >= 1) DrawLabel(p, w, w.Now(), w.SeasonNow(), 4 - R(40 * std::max(0.0f, 1 - t_ * 3) * (phase_ == 1)), 4);
        if (fresh_ && stamped_) { const int x = 138, y = 17; Postmark(p, x, y, 13, kBerryC, 3); p.Rect(x - 14, y - 6, 29, 13, kPaper); p.Rect(x - 13, y - 6, 27, 1, kBerryC); p.Rect(x - 13, y + 6, 27, 1, kBerryC); Say(p, g.T("New", "新种"), x + 1, y + 5, kBerryC, Align::kCenter); }
    }
    Keys Play() override { Keys k; if (t_ > 0.8f) { const bool sell = find_ >= 0 || phase_ < 2; k.a = sell || !(g.w.s.freed < g.w.s.landed / 6); k.b = !k.a; if (phase_ == 1 && !fresh_ && g.w.s.freed < g.w.s.landed / 6 && find_ < 0) k.a = false, k.b = true; } return k; }

private:
    static int To(fl v) { return R(v); }
    void Lines(Pen& p, const char* text, int y, int most) { int l[5][2]; const int n = std::min(most, LettersWrap(text, 148, 1, l, 5)); for (int i = 0; i < n; ++i) { char b[120]; const int c = std::min<int>(sizeof b - 1, l[i][1] - l[i][0]); std::memcpy(b, text + l[i][0], c); b[c] = 0; Say(p, b, 80, y + i * 13, kFaint, Align::kCenter); } }
    void Foot(Pen& p) {
        if (flash_ > 0) { const fl q = Sat((flash_ - 0.45f) / 0.3f); for (int i = 0; i < p.w * p.h; ++i) p.data[i] = Tint(p.data[i] & 0xffffff, 0xffffff, q) | kInk; for (int i : {0, 1}) for (int j : {0, 1}) { p.Rect(i ? 140 : 12, j ? 54 : 6, 8, 1, kPaperInk); p.Rect(i ? 147 : 12, j ? 47 : 6, 1, 8, kPaperInk); } return; }
        const bool zh = g.zh; if (phase_ == 2) { const char* line = FishLine(fish_, zh); int l[5][2]; const int n = LettersWrap(line, 150, 1, l, 5); (void)n; Lines(p, line, 71, 1); if (n > 1) { p.Rect(1, 61, 158, 24, kPaper); Lines(p, line, 71, 2); } }
        const int y = 75; if (phase_ == 2) { const int ky = fresh_ ? 34 : 18; DrawSign(p, Mark::kA, 145, ky, 0); if (!giant_ && !guard_) { DrawSign(p, Mark::kB, 5, ky, 0); Say(p, g.T("Let go", "放走"), 5, ky + 22, kFaint); Say(p, g.T("Keep", "留下"), 156, ky + 22, kFaint, Align::kRight); } else Say(p, guard_ ? g.T("Picture", "拍照") : g.T("Thanks", "谢谢"), 156, ky + 22, kFaint, Align::kRight); return; }
        if (guard_) { Tag(p, Mark::kA, g.T("Photograph, let go", "拍张照，放它走"), 146, y, false, true, kPaperInk, 0); return; }
        if (giant_) { Tag(p, Mark::kA, g.T("Thank it, let it go", "道谢，放它走"), 146, y, false, true, kPaperInk, 0); return; }
        Tag(p, Mark::kB, g.T("Let go", "放走"), 5, y, false, false, kPaperInk, 0); Tag(p, Mark::kA, g.T("Keep", "留下"), 146, y, false, true, kPaperInk, 0);
    }
    // What has just been landed may deserve a film: the greatest first, then the first of its family, then small things.
    bool Reel_() {
        if (find_ >= 0) return false; const World& w = g.w; const int kin = kFish[fish_].kin; const auto show = [&](int id, fl k) { return g.Reel(id, fish_, pgSea, 0, k); };
        if (kFish[fish_].rare == kLegend) return show(fiLegend, 1); if (IsUnknown(fish_)) return show(fiUnknown, fresh_ ? 1 : 0.3f); if (grade_ >= rVeryRare && show(fiRare, fresh_ ? 0.9f : 0.3f)) return true;
        static constexpr struct { uint8_t kin; uint8_t film; } k[] = {{famTurtle, fiTurtle}, {famOctopus, fiOctopus}, {famShark, fiShark}, {famHorse, fiHorse}, {famJelly, fiJelly}, {famCrab, fiCrab}, {famPuffer, fiPuffer}, {famEel, fiEel}, {famSnail, fiSnail}, {famFlat, fiFlat}, {famDeep, fiDeepone}};
        for (const auto& q : k) if (q.kin == kin) { int met = 0; for (int i = 0; i < kFishCount; ++i) met += w.s.count[i] && kFish[i].kin == kin; if (fresh_ && show(q.film, met <= 1 ? 0.95f : 0.2f)) return true; }
        if (kFish[fish_].guard && show(fiFree, 0.4f)) return true; return entry_.rank == 3 && show(fiGolden, 0.3f);
    }
    void Done() { g.Dirty(); if (Reel_()) return; if (g.LampDue() >= 0) g.Go(pgLamp, 1); else if (find_ >= 0 || !(g.Rnd() < 0.1f ? g.Tale(mLand, pgSea, 0, fish_, g.got.mm10) : g.Rnd() < 0.08f && g.Tale(mSea, pgSea))) g.Go(pgSea); }
    fl t_ = 0; int form_ = 0, grade_ = 0, word_ = 0; int phase_ = 0, ticks_ = 0, fish_ = 0, find_ = -1, n_ = 60; bool whole_ = false, fresh_ = false, stamped_ = false, giant_ = false, guard_ = false; fl flash_ = 0; World::Entry entry_; Air air_;
};

// ---- the chart ----
void Land(Pen& p, uint32_t c, uint32_t edge) {      // the coast: the hill with the lake and the brook in the west, the river mouth in the south, the ice in the north
    for (int y = 0; y < 86; ++y) { const int w = 28 + R(std::sin(y * 0.11f) * 5 + std::sin(y * 0.31f + 2) * 3) - (y > 60 ? (y - 60) / 2 : 0) + (y < 12 ? (12 - y) : 0); p.Rect(0, y, w, 1, c); p.Rect(w, y, 1, 1, edge); }
    for (int x = 96; x < 160; ++x) { const int h = R(11 + std::sin(x * 0.13f) * 3 + (x - 96) * 0.12f + std::sin(x * 0.41f) * 1.4f); p.Rect(x, 86 - h, 1, h, c); p.Rect(x, 85 - h, 1, 1, edge); }
    for (int x = 52; x < 112; ++x) { const int h = R(6 + std::sin((x - 52) * 0.052f * 3.14f / 3.1f * 3.1f / 3) * 3 + std::sin(x * 0.5f) * 1.2f); p.Rect(x, 0, 1, std::max(0, h), edge); }
}
class ChartPage final : public Page {
public:
    explicit ChartPage(App& a) : Page(a) {}
    void Enter() override { visit_.Begin(g, fcYong); at_ = std::clamp<int>(last_, 0, kPlaces - 1); if (!g.w.Open(at_)) at_ = 0; t_ = 0; }
    void Step(const Keys& k) override {
        if (visit_.Step(g, k)) return; World& w = g.w; t_ += kDt; const int was = at_; if (k.right || k.down || k.wheel > 0) at_ = (at_ + 1) % kPlaces; if (k.left || k.up || k.wheel < 0) at_ = (at_ + kPlaces - 1) % kPlaces; if (at_ != was) { g.Sound("tick"); t_ = 0.2f; }
        if (k.b) { g.Sound("page"); g.Go(pgHarbour); return; } if (k.select) { g.Go(pgBook, 2 + at_ * 4); return; }
        if (k.a) { if (!w.Open(at_)) { g.Sound("nope"); g.Feel(fPeck); no_ = 0.4f; return; } last_ = at_; w.s.place = static_cast<uint8_t>(at_); w.s.minute = static_cast<uint16_t>(std::min<int>(kDayEnd, w.s.minute + kHomes[at_].trip / 2)); g.Sound(w.s.boat >= 3 && !kHomes[at_].shore ? "horn" : "set-out"); g.Feel(fPull); g.Dirty(); if (w.s.been >> at_ & 1 || !g.Arrive()) g.Go(pgSea); }
        no_ = std::max(0.0f, no_ - kDt);
    }
    void Draw(Pen& p) override {
        if (visit_.Draw(p, g)) return; const World& w = g.w; const bool zh = g.zh; char b[72]; Map(p, w, g.t, true); const Home& a = kHomes[at_]; const bool open = w.Open(at_);
        { const int x = a.x + (no_ > 0 ? R(std::sin(no_ * 60) * 2) : 0), y = a.y; const int o = 5 + (std::fmod(g.t, 0.8f) < 0.4f); for (int s : {-1, 1}) for (int q : {-1, 1}) { p.Rect(x + s * o - (s > 0 ? 2 : 0), y + q * o, 3, 1, kBerryC); p.Rect(x + s * o, y + q * o - (q > 0 ? 2 : 0), 1, 3, kBerryC); } }
        const int top = a.y > 44 ? 1 : 51; Sheet(p, 2, top, 155, 33); Say(p, WaterName(at_, zh), 7, top + 13, open ? kPaperInk : kFaint);
        if (open) { int of; const int n = w.Known(at_, &of); std::snprintf(b, sizeof b, "%d/%d", n, of); const int x = 152 - TinyWidth(b); Tiny(p, b, x, top + 6, kPaperInk); if (w.LegendOf(at_) >= 0 && w.s.count[w.LegendOf(at_)]) Medal(p, 3, x - 11, top + 5); const int sky = w.SkyAt(w.s.day, std::min<int>(kDayEnd, w.s.minute + a.trip / 2), at_); SkySign(p, sky, w.Moon(), w.s.minute > kNightFall, 126 - TinyWidth(b), top + 4); Fine(p, WaterSay(at_, zh), top + 26); }
        else { if (at_ == kFarLight && w.s.boat >= a.boat) std::snprintf(b, sizeof b, "%s", zh ? "先点亮九盏灯" : "Nine lamps must burn first"); else if (w.s.boat < a.boat) std::snprintf(b, sizeof b, zh ? "需要%s" : "Needs a %s", zh ? kBoats[a.boat].zh : Low(kBoats[a.boat].en)); else std::snprintf(b, sizeof b, zh ? "图鉴满 %d 种后开放" : "When the log has %d kinds", a.kinds); Say(p, b, 7, top + 27, kFaint); p.Box(146, top + 9, 6, 5, kFaint); p.Rect(147, top + 6, 4, 3, kFaint); p.Rect(148, top + 7, 2, 2, kPaper); }
    }
    Keys Play() override { Keys k; if (t_ > 0.5f) { if (want_ < 0) { int open[kPlaces], n = 0; for (int i = 0; i < kPlaces; ++i) if (g.w.Open(i)) open[n++] = i; want_ = open[std::max(g.Pick(n), g.Pick(n))]; if (g.w.Kinds() >= 300 && g.Pick(4)) for (int level = 2; level > 0; --level) { int m = 0, far[kPlaces]; for (int i = 0; i < n; ++i) if (LabelOpen(g.w, open[i]) == level) far[m++] = open[i]; if (m) { want_ = far[g.Pick(m)]; if (at_ == want_) k.a = true, want_ = -1; else k.right = true; t_ = 0.3f; return k; } } int old = -1; for (int i = 0; i < n; ++i) if (g.w.Trail(open[i]) == 3 && g.w.LegendReady(open[i]) && !g.w.s.count[g.w.LegendOf(open[i])]) old = open[i]; if (old >= 0 && g.Pick(3)) want_ = old; else for (int t = 0; t < 4; ++t) { const int o = open[g.Pick(n)]; int of = 1, of2 = 1; const int a = g.w.Known(want_, &of), b = g.w.Known(o, &of2); if (b * of < a * of2) want_ = o; } } if (at_ == want_) k.a = true, want_ = -1; else k.right = true; t_ = 0.3f; } return k; }

    static void Map(Pen& p, const World& w, fl t, bool day) {
        const uint32_t sea = day ? 0xd4d3c4 : 0x1b1c2a, land = day ? 0xe6d9be : 0x2a2632, edge = day ? 0xb5a68c : 0x3c3744, ink = day ? 0x9b8f80 : 0x34344a; p.Rect(0, 0, 160, 86, sea); for (int y = 6; y < 86; y += 9) for (int x = (y * 7) % 23; x < 160; x += 23) { p.Rect(x, y, 3, 1, ink); p.Rect(x + 3, y - 1, 2, 1, ink); } Land(p, land, edge);
        for (int i = 0; i < 3; ++i) { p.Rect(7 + i * 5, 26 + (i & 1) * 2, 1, 1, edge); p.Line(4 + i * 6, 30, 7 + i * 6, 24, edge); p.Line(7 + i * 6, 24, 10 + i * 6, 30, edge); }
        int from = -1; for (int i = 0; i < kPlaces; ++i) if (w.s.lights >> i & 1) { if (from >= 0) { const Home &a = kHomes[from], &b = kHomes[i]; const int n = std::max(std::abs(a.x - b.x), std::abs(a.y - b.y)); for (int k = 0; k < n; k += 3) p.Dot(Lerp(a.x, b.x, k / static_cast<fl>(n)), Lerp(a.y, b.y, k / static_cast<fl>(n)), day ? 0xc98a4c : Tint(0x6b5a4c, kWarm, 0.35f + 0.4f * std::max(0.0f, std::sin(t * 3 - k * 0.12f - i)))); } from = i; }      // from lamp to lamp
        for (int i = 0; i < kPlaces; ++i) { const Home& a = kHomes[i]; const bool lit = w.s.lights >> i & 1, open = w.Open(i); if (lit) { if (!day) { Blob(p, a.x, a.y, 5, Tint(sea, kWarm, 0.22f + 0.06f * std::sin(t * 2 + i))); Blob(p, a.x, a.y, 3, Tint(sea, kWarm, 0.5f)); } p.Rect(a.x - 1, a.y - 1, 3, 3, day ? 0xdda54c : 0xfffbe8); if (day) p.Box(a.x - 2, a.y - 2, 5, 5, 0x6b4c3a); } else { p.Rect(a.x - 1, a.y - 1, 3, 3, open ? (day ? 0x4a3f45 : 0x6a6474) : (day ? 0xb0a592 : 0x3c3a4a)); } }
    }
    static const char* Low(const char* s) { static char b[40]; std::snprintf(b, sizeof b, "%s", s); b[0] = static_cast<char>(b[0] | 32); return b; }

private:
    Visit visit_;
    void Fine(Pen& p, const char* text, int y) { const int w = LettersWidth(text); if (w <= 146) { Say(p, text, 7, y, kFaint); return; } const int over = w - 146; const fl q = std::fmod(t_, 9.0f); const int dx = R(over * Sat((q - 1.4f) / std::max(1.0f, over / 26.0f))); Pen& s = strip(); s.Clear(); Say(s, text, -dx, 12, kFaint); p.Lay(s, 7, y - 12); }      // what is too long for the line passes by
    static Pen& strip() { return Spare<1>(147, 16); }
    int at_ = 0, want_ = -1; fl t_ = 0, no_ = 0; static int last_;
};
int ChartPage::last_ = 0;

// ---- a lamp is lit ----
class LampPage final : public Page {
public:
    explicit LampPage(App& a) : Page(a) {}
    void Enter() override { t_ = 0; lamp_ = g.TakeLamp(); if (lamp_ < 0) lamp_ = 0; back_ = g.arg ? pgSea : pgHarbour; g.Tune(-1); step_ = 0; }
    void Step(const Keys& k) override {
        t_ += kDt; if (step_ == 0 && t_ > 0.7f) step_ = 1, g.Sound("lamp-on"), g.Feel(fTick); if (step_ == 1 && t_ > 1.2f) step_ = 2, g.Sound("lit"), g.Feel(fLamp); if (step_ == 2 && t_ > 2.6f) step_ = 3, g.Sound("foghorn"); 
        for (int i = 0; i < 5; ++i) g.Light(i, t_ > 1.2f ? Sat(1.6f - std::fabs(std::fmod((t_ - 1.2f) * 5, 9.0f) - i - 1)) : 0); g.Light(5, t_ > 1.2f);
        if (k.a && t_ > 2) { if (g.LampDue() >= 0) Enter(); else { int n = 0; for (uint64_t q = g.w.s.lights; q; q &= q - 1) ++n; if (!g.Reel(n > 2 && g.Rnd() < 0.5f ? fiTwolamps : fiLamplit, 0, back_)) g.Go(back_); } }
    }
    void Draw(Pen& p) override {
        World& w = g.w; const uint64_t all = w.s.lights; const bool on = t_ > 1.2f; if (!on) w.s.lights &= ~(1ull << lamp_); const bool far = !kPocket && lamp_ >= kPlaces; struct { int x, y; } a = {80, 43}; if (far) Globe(p, w); else ChartPage::Map(p, w, g.t, false), a = {kHomes[lamp_].x, kHomes[lamp_].y}; w.s.lights = all;
        if (on) { const fl q = t_ - 1.2f; if (q < 0.9f) for (int i = 0; i < 2; ++i) Hoop(p, a.x, a.y, q * 60 - i * 8 > 1 ? q * 60 - i * 8 : 1, Tint(0x1b1c2a, kWarm, 0.7f * (1 - q / 0.9f))); if (q < 0.12f) Blob(p, a.x, a.y, 12, 0xfffbe8); }
        const int y = far ? 16 : a.y > 44 ? 14 : 66; if (on) { Say(p, WaterName(lamp_, g.zh), 80, y, kWarm, Align::kCenter, 1, 0x14131c); int n = 0; for (int i = 0; i < kWaterCount; ++i) n += w.s.lights >> i & 1; char b[48]; std::snprintf(b, sizeof b, g.zh ? "这里的灯亮了，共 %d 盏" : n == 1 ? "The first lamp burns again" : "The lamp burns. %d by now", n); Say(p, b, 80, far ? 80 : y + 14, kPale, Align::kCenter, 1, 0x14131c); }
    }
    Keys Play() override { Keys k; k.a = t_ > 2.4f; return k; }
private:
    void Globe(Pen& p, const World& w) {      // a lamp far away: the night side of the earth, and all lamps on it
        p.Rect(0, 0, 160, 86, 0x0c0d16); Stars(p, 0x0c0d16, 86, 0.8f, g.t); Earth e; e.lon = kWaters[lamp_].lon; e.lat = kWaters[lamp_].lat; e.sun = e.lon + 178; e.rim = 0.5f; DrawEarth(p, 80, 43, 30, e);
        for (int i = 0; i < kWaterCount; ++i) { int x, y; if (w.s.lights >> i & 1 && OnEarth(e, kWaters[i].lat, kWaters[i].lon, 80, 43, 30, &x, &y)) { for (int d : {-1, 1}) p.Dot(x + d, y, 0xb98238), p.Dot(x, y + d, 0xb98238); p.Dot(x, y, 0xfffbe8); } }
    }
    fl t_ = 0; int lamp_ = 0, step_ = 0; PageId back_ = pgHarbour;
};

// ---- the postcard ----
class CardPage final : public Page {
public:
    explicit CardPage(App& a) : Page(a), print_(Scratch(0)) {}
    void Enter() override { t_ = 0; done_ = 0; back_ = g.arg ? pgCatch : g.before; drawn_ = false; g.Sound("paper"); }
    void Step(const Keys& k) override {
        t_ += kDt; if (k.b || (k.a && done_ == 2)) { g.Sound("page"); g.Go(back_ == pgCatch ? pgSea : back_, back_ == pgBook ? -1 : 0); return; }
        if (k.a && !done_ && t_ > 0.3f && g.card.tank < 0 && IsAnimal(g.card.fish)) {      // first the code for a telephone; from there, with A, a picture on the memory card
            char b[200]; const auto& c = g.card; CardAddress(g.w, c.fish, c.mm10, c.form, c.place, c.minute, c.sky, g.zh, b, sizeof b); if (MakeCode(b, &code_)) { done_ = 3; t_ = 0; g.Sound("stamp"); g.Feel(fThud); return; }
        }
        if (k.a && (!done_ || done_ == 3) && t_ > 0.3f) { done_ = 1; t_ = 0; World& w = g.w; ++w.s.sent; char name[24]; std::snprintf(name, sizeof name, "TIDE%04d", w.s.sent % 10000); if (!drawn_) DrawPostcard(print_, g), drawn_ = true; g.out->KeepPicture(name, print_); g.Sound("stamp"); g.Feel(fThud); g.Shake(0.15f, 1.5f); w.Check(); g.Dirty(); }
        if (done_ == 1 && t_ > 0.8f && g.out->PictureState() != Sink::Picture::kBusy) done_ = 2;
    }
    void Draw(Pen& p) override {
        if (done_ == 3) { DrawCodePage(p, g, code_, g.T("Keep", "存卡")); return; }
        if (!drawn_) DrawPostcard(print_, g), drawn_ = true; const int in = R((1 - EaseOut(t_ / 0.3f)) * 86) * (done_ ? 0 : 1); p.Rect(0, 0, 160, 86, 0x201c26); for (int y = in; y < 86; ++y) std::memcpy(p.data + y * 160, print_.data + (y - in) * 160, 640);
        if (in) return; const char* s = done_ == 0 ? g.T("Send", "寄出") : done_ == 1 ? "..." : g.out->PictureState() == Sink::Picture::kKept ? g.T("Kept on the memory card", "已存入存储卡") : g.T("No memory card", "没有存储卡");
        const int w = LettersWidth(s); if (done_ || t_ < 4) { p.Rect(154 - w - 16, 6, w + 16, 14, kGlass); Tag(p, Mark::kA, s, 142, 8, false, true, kCardWhite, 0); }
    }
    Keys Play() override { Keys k; k.a = t_ > 0.6f && done_ != 1; return k; }
private:
    Pen& print_; Code code_; fl t_ = 0; int done_ = 0; bool drawn_ = false; PageId back_ = pgBook;
};

// ---- the end of a day, and the next morning ----
class NightPage final : public Page {
public:
    explicit NightPage(App& a) : Page(a) {}
    void Enter() override { t_ = 0; phase_ = 0; shown_ = 0; if (told_ && g.before == pgTale) { Wake(); return; } told_ = false; const Saved& s = g.w.s; day_ = s.day; catch_ = s.day_catch; new_ = s.day_new; pay_ = static_cast<int>(s.day_pay); g.Tune(-1); g.Sound("home"); }
    void Step(const Keys& k) override {
        t_ += kDt; if (phase_ == 0) { const int n = std::min(3, static_cast<int>((t_ - 0.5f) / 0.4f)); if (n > shown_) shown_ = n, g.Sound("count", n * 2), g.Feel(fTick); if (k.a && t_ > 0.6f) { if (!told_ && (g.Rnd() < 0.3f || Pressing(g.w, mNight)) && g.Tale(mNight, pgNight, 1)) { told_ = true; return; } Wake(); } return; }
        if (phase_ == 1 && k.a && t_ > 0.7f) { bool any = false; for (int i = 0; i < 3; ++i) any |= g.w.Today(i).fish >= 0; if (any) { phase_ = 2; t_ = 0; g.Sound("page"); return; } }
        if (k.a && t_ > 0.7f) { if (g.LampDue() >= 0) g.Go(pgLamp); else if ((g.Rnd() > 0.45f && !Pressing(g.w, mDawn)) || !g.Tale(mDawn, pgHarbour)) { if (!g.Reel(fiMorning, 0, pgHarbour, 0, 0.12f)) g.Go(pgHarbour); } }
    }
    void Draw(Pen& p) override {
        const World& w = g.w; const bool zh = g.zh; char b[80];
        if (phase_ == 0) {
            const Air a = AirAt(23 * 60, kClear, kPier); Heaven(p, a, 60, g.t, w.Moon(), 23 * 60); for (int i = 0; i < 8; ++i) { const int h = 6 + i * 29 % 9; p.Rect(i * 22 - 4, 60 - h, 18, h, a.back3); if (i % 3 == 0) p.Rect(i * 22 + 2, 60 - h + 3, 2, 2, a.lamp); } p.Rect(0, 60, 160, 26, a.sea); for (int i = 0; i < 14; ++i) p.Rect((i * 37 + R(std::sin(g.t + i) * 2)) % 160, 63 + i * 5 % 22, 5, 1, a.foam);
            Sheet(p, 18, 8, 124, 70); std::snprintf(b, sizeof b, zh ? "%s，第 %d 天" : "%s, day %d", SeasonName((day_ / kSeasonDays + (kWaters[w.s.base].lat < 0 ? 2 : 0)) % 4, zh), day_ + 1); Say(p, b, 80, 22, kPaperInk, Align::kCenter); p.Rect(28, 26, 104, 1, kPaper2);
            const char* what[3] = {g.T("Caught", "钓上"), g.T("New kinds", "新种类"), g.T("Stamps", "邮票")}; const int n[3] = {catch_, new_, pay_}; for (int i = 0; i < shown_; ++i) { Say(p, what[i], 28, 40 + i * 13, kFaint); std::snprintf(b, sizeof b, "%d", n[i]); Say(p, b, 132, 40 + i * 13, kPaperInk, Align::kRight); } LittleMark(p, 121, 13); if (t_ > 1.8f) DrawSign(p, Mark::kA, 146, 74); return;
        }
        const Air a = AirAt(6 * 60, w.SkyAt(w.s.day, 360, w.s.base), kPier); Heaven(p, a, 86, g.t, w.Moon(), 6 * 60); if (phase_ == 2) { Special(p); return; } Sheet(p, 8, 5, 144, 76); std::snprintf(b, sizeof b, zh ? "%s，第 %d 天" : "%s, day %d", SeasonName(w.SeasonNow(), zh), w.s.day + 1); Say(p, b, 14, 18, kPaperInk);
        static constexpr int at[4] = {7 * 60, 12 * 60, 16 * 60, 21 * 60}; for (int i = 0; i < 4; ++i) { const int x = 16 + i * 34; p.Rect(x - 2, 22, 30, 20, 0x3a3546); SkySign(p, w.SkyAt(w.s.day, at[i], w.s.base), w.Moon(), i == 3, x + 7, 25); std::snprintf(b, sizeof b, "%d:00", at[i] / 60); Tiny(p, b, x + (i ? 2 : 4), 35, kPale); }
        const int f = w.DateFish(); if (f >= 0) { Say(p, g.T("Fish of the day", "今日之鱼"), 14, 54, kBerryC); Dress d; d.plate = true; d.shade = false; d.t = g.t; const bool known = w.s.count[f]; if (!known) d.shade = true, d.veil = 0xc9bba6, d.edge = false; DrawFish(p, f, 124, 58, Fit(f, 42, 26), d); Say(p, FishName(f, zh), 14, 67, kPaperInk); if (LettersWidth(FishName(f, false)) < 80 || zh) Say(p, known ? "" : g.T("not met yet", "还没见过"), 14, 79, kFaint); }
        if (t_ > 0.8f) DrawSign(p, Mark::kA, 146, 74);
    }
    Keys Play() override { Keys k; k.a = t_ > (phase_ ? 1.0f : 1.6f); return k; }
private:
    void Wake() { told_ = false; phase_ = 1; t_ = 0; g.w.NextDay(); g.Save(); g.Sound("morning"); }
    bool told_ = false;      // a thought before sleep has been thought
    void Special(Pen& p) {      // three lines from the harbour office
        const World& w = g.w; const bool zh = g.zh; char b[90]; Sheet(p, 8, 5, 144, 76); Say(p, g.T("At sea today", "今天的海"), 14, 18, kBerryC); int y = 32;
        for (int i = 0; i < 3; ++i) {
            const World::Special q = w.Today(i); if (q.fish < 0) continue; const bool known = w.s.count[q.fish]; Say(p, WaterName(q.water, zh), 14, y, kPaperInk); std::snprintf(b, sizeof b, "%d:%02d-%d:%02d", q.from / 60, q.from % 60, q.to / 60, q.to % 60); Tiny(p, b, 146 - TinyWidth(b), y - 7, kFaint);
            static constexpr const char *en[kSpecials] = {"a shoal passes", "something rare was seen", "glows after dark", "they are larger today"}, *z[kSpecials] = {"有鱼群经过", "有人看见少见的东西", "天黑以后水里发光", "今天的个头都不小"};
            if (q.kind == pRun && known) std::snprintf(b, sizeof b, zh ? "%s成群经过" : "%s in a shoal", FishName(q.fish, zh)); else std::snprintf(b, sizeof b, "%s", (zh ? z[q.kind] : en[q.kind])); Say(p, b, 14, y + 12, kFaint); y += 25;
        }
        if (t_ > 0.8f) DrawSign(p, Mark::kA, 146, 74);
    }
    fl t_ = 0; int phase_ = 0, shown_ = 0, day_ = 0, catch_ = 0, new_ = 0, pay_ = 0;
};
}  // namespace

void DrawPostcard(Pen& p, App& g) {
    const auto& c = g.card; const World& w = g.w; const bool zh = g.zh; char b[72]; p.Rect(0, 0, 160, 86, kPaper);
    const Air a = AirAt(c.minute, c.sky, c.place); Pen& pic = Scratch(1);
    if (c.tank >= 0) { DrawTank(p, g, c.tank, 6, 6, 148, 50, 7.5f, true); }
    else {      // a window onto the place, and the animal in front of it, larger than life
        const int surf = 25; Heaven(pic, a, surf, 5, w.Moon(), c.minute); Backdrop(pic, a, c.place, 20, surf, 5); UnderWater(pic, a, c.place, 20, surf, 3, 5); Skin(pic, a, c.place, 20, surf, 5); for (int y = 0; y < 52; ++y) std::memcpy(p.data + (6 + y) * 160 + 6, pic.data + y * 160 + 6, 148 * 4);
        int n = std::clamp(PixelsFor(c.mm10 * 0.1f, 200) * 6 / 5, 52, 116); n = Fit(c.fish, n, 44); Dress d; d.form = c.form; d.t = 0.5f; d.swim = 0.5f; d.face = 1; DrawFish(p, c.fish, 80, 34, n, d); p.Rect(0, 0, 160, 6, kPaper); p.Rect(0, 58, 160, 28, kPaper);
    }
    p.Box(5, 5, 150, 54, 0xd2c4ac);
    // below: what it was; the stamp and the postmark stand over the corner of the picture
    if (c.tank >= 0) { int n = 0; for (const Pet& q : w.s.pets) n += q.fish != kNoFish && q.tank == c.tank; std::snprintf(b, sizeof b, zh ? "%d 位住客" : n == 1 ? "%d resident" : "%d residents", n); Say(p, zh ? "塔里的水缸" : "A tank in the tower", 8, 71, kPaperInk); Say(p, b, 8, 83, kFaint); }
    else { char l[24]; Centi(l, sizeof l, c.mm10, zh); Say(p, FishName(c.fish, zh), 8, 71, kPaperInk); const char* place = WaterName(c.place, zh); std::snprintf(b, sizeof b, "%s, %s", l, place); if (zh) std::snprintf(b, sizeof b, "%s，%s", l, place); if (LettersWidth(b) > 118) std::snprintf(b, sizeof b, "%s", l); Say(p, b, 8, 83, kFaint); }
    Sheet(p, 132, 63, 21, 19, true); LittleMark(p, 137, 67); for (int i = 0; i < 3; ++i) for (int x = 0; x < 13; ++x) p.Dot(122 + x, 67 + i * 4 + R(std::sin(x * 0.8f)), 0xb98a96); std::snprintf(b, sizeof b, "%d", w.s.day + 1);
}
Page* NewCatch(App& a) { return new CatchPage(a); }
Page* NewChart(App& a) { return new ChartPage(a); }
Page* NewLamp(App& a) { return new LampPage(a); }
Page* NewCard(App& a) { return new CardPage(a); }
Page* NewNight(App& a) { return new NightPage(a); }
}  // namespace games::tide
