// The log book: a sheet for each water with all that lives there, a plate for each kind, the found things, and the postmarks.
#include <cstdio>

#include "app.h"
#include "sea.h"
#include "craft.h"
#include "piece.h"
#include "label.h"
#include "cert.h"
#include "tale.h"

namespace games::tide {
namespace {
constexpr int kCols = 7, kRows = 3, kCellW = 21, kCellH = 19, kX = 7, kY = 17;
const int kThings = kWaterCount, kSigns_ = kWaterCount + 2, kHands = kWaterCount + 3, kParts = kWaterCount + 4, kBoxes = kWaterCount + 5, kLetters = kWaterCount + 6, kPapers = kWaterCount + 7, kSheets = kWaterCount + (kPocket ? 7 : 8);      // the waters one has been to, the found things, the postmarks, the signs on the water, the techniques, what is in pieces, the matchbox labels, the letters, the certificates
class Book final : public Page {
public:
    explicit Book(App& a) : Page(a), sheet_(kPocket ? 1 : kCols * kCellW, kPocket ? 1 : kRows * kCellH) {}
    void Enter() override {
        t_ = 0; dirty_ = true; if (letters_ < 0) { letters_ = 0; for (int i = 0; i < TaleCount() && letters_ < kMostLetters; ++i) if (TaleAt(i).moment == mPost || TaleAt(i).moment == mBottle) letter_[letters_++] = static_cast<uint16_t>(i); } if (g.arg == -1) { g.Sound("page"); List(); return; } back_ = g.before; plate_ = false; box_ = g.w.s.place; box_at_ = -1; page_ = std::clamp((g.arg - 2) / 4, 0, kSheets - 1); if (g.arg == 1) page_ = g.w.s.place; if (g.arg == 2 && g.before == pgHarbour) page_ = g.w.s.base ? g.w.s.base : last_; at_ = 0; List(); g.Sound("page"); g.Feel(fPage);
        for (int i = 0; i < n_; ++i) if (g.w.s.first[list_[i]] == g.w.s.day + 1) at_ = i;
    }
    void Step(const Keys& k) override {
        t_ += kDt; turn_ *= 0.8f; const int size = Size();
        if (plate_) {
            if (page_ == kHands) { if (k.a || k.b || k.select) plate_ = false, dirty_ = true, g.Sound("page"); return; }
            const int was = at_; if (k.right || k.down || k.wheel > 0) at_ = (at_ + 1) % size; if (k.left || k.up || k.wheel < 0) at_ = (at_ + size - 1) % size; if (was != at_) g.Sound("page"), t_ = 0, from_ = 0; if (k.b || k.select) { plate_ = false; dirty_ = true; g.Sound("page"); return; }
            if (page_ == kLetters) { if (was != at_) { const int way = k.right || k.down || k.wheel > 0 ? 1 : size - 1; for (int i = 0; i < size && !Read(at_); ++i) at_ = (at_ + way) % size; } if (k.a && t_ > 0.15f && Read(at_)) { if (from_ + 3 < lines_) from_ = std::min(from_ + 3, lines_ - 3), g.Sound("page"); else if (Asks(g.w, letter_[at_])) { g.tale = {letter_[at_], pgBook, -1, -1, -1, true}; g.Go(pgTale); } else plate_ = false, dirty_ = true, g.Sound("page"); } return; }
            if (k.a && t_ > 0.15f) { if (page_ < kThings && g.w.s.count[list_[at_]]) { const int f = list_[at_]; int minute = 10 * 60; const Species& s = kFish[f]; if (!(s.hours & hDay)) minute = s.hours & hDusk ? 18 * 60 : s.hours & hDawn ? 6 * 60 : 22 * 60; int sky = 0; while (sky < kSkies - 1 && !(s.skies >> sky & 1)) ++sky; if (kPocket) return; g.card = {f, g.w.s.best[f], -1, minute, sky, page_, true}; g.Go(pgCard); } else if (page_ == kThings && from_ + 2 < lines_) ++from_; }
            return;
        }
        if (page_ == kBoxes && (k.up || k.down)) { const int way = k.down ? 1 : kWaterCount - 1; do box_ = (box_ + way) % kWaterCount; while (!Been(box_)); g.Sound("page"); return; }
        const int was = at_, sheet = page_; if (k.select) page_ = page_ == kThings + 1 ? last_ : kThings + 1; else if (k.right || k.wheel > 0) { if (at_ % Cols() == Cols() - 1 || at_ + 1 >= size) Leaf(1); else ++at_; } else if (k.left || k.wheel < 0) { if (at_ % Cols() == 0) Leaf(-1); else --at_; } else if (k.down) at_ = at_ + Cols() < size ? at_ + Cols() : at_ / Cols() < (size - 1) / Cols() ? size - 1 : at_; else if (k.up) at_ = std::max(at_ - Cols(), at_ % Cols());
        if (page_ != sheet) { turn_ = page_ > sheet || (sheet == kSheets - 1 && !page_) ? 1 : -1; at_ = 0; top_ = 0; dirty_ = true; List(); if (page_ < kThings) last_ = page_; g.Sound("page"); g.Feel(fPage); t_ = 0; } else if (at_ != was) g.Sound("tick");
        const int row = at_ / Cols(); if (row < top_) top_ = row, dirty_ = true; if (row >= top_ + Rows()) top_ = row - Rows() + 1, dirty_ = true;
        if (!kPocket && k.a && page_ == kPapers && at_ < earned_ && t_ > 0.15f) { g.Go(pgCert, at_); return; }
        if (k.a && (page_ <= kThings || (page_ == kHands && g.w.s.hand_n) || (page_ == kLetters && Read(at_))) && t_ > 0.15f) { plate_ = true; from_ = 0; t_ = 0; g.Sound("page"); } if (k.b) { g.Sound("page"); g.Go(back_ == pgCard ? pgHarbour : back_); }
    }
    void Draw(Pen& p) override { p.Rect(0, 0, 160, 86, kPaper); p.Rect(0, 0, 3, 86, 0xd9cbb4); p.Rect(3, 0, 1, 86, 0xc9b9a0); if (plate_) { if (page_ < kThings) Plate(p); else if (page_ == kHands) Hundreds(p); else if (page_ == kLetters) { p.Rect(0, 0, 160, 86, 0x4a3a36); lines_ = DrawLetter(p, g, letter_[at_], -1, 6, from_, t_); if (from_ + 3 >= lines_ && Asks(g.w, letter_[at_])) Tag(p, Mark::kA, g.T("Answer", "回信"), 143, 66, static_cast<int>(g.t * 2) & 1, true, kPaperInk, 0); } else Thing(p); } else if (page_ == kLetters) Album(p); else if (!kPocket && page_ == kPapers) Papers(p); else if (page_ == kThings + 1) Marks(p); else if (page_ == kSigns_) Notebook(p); else if (page_ == kHands) Techniques(p); else if (page_ == kParts) Parts(p); else if (page_ == kBoxes) Boxes(p); else Sheet_(p); }
    Keys Play() override { Keys k; if (t_ > 0.5f) { t_ = 0.2f; if (plate_) k.b = true, ++seen_; else if (seen_ > 1) k.b = true, seen_ = 0; else if (g.Pick(3)) k.right = true; else if (page_ <= kThings || page_ >= kLetters) k.a = true; else k.b = true; } return k; }

private:
    bool Been(int water) const { return water == 0 || (water < kPlaces ? g.w.Open(water) : g.w.s.visited >> water & 1); }
    void Boxes(Pen& p) {      // the matchbox labels of one water, spring to winter; up and down turn to the next water
        const World& w = g.w; const bool zh = g.zh; Head(p, WaterName(box_, zh), LabelsOf(w.s), kWaterCount * 4); for (int q = 0; q < 4; ++q) { DrawLabel(p, w, box_, q, 9 + q * 36, 18); if (q == at_) p.Box(7 + q * 36, 16, 36, 44, kBerryC); }
        if (box_ * 4 + at_ != box_at_) box_at_ = box_ * 4 + at_, box_is_ = LabelAt(w, box_, at_); const Label l = box_is_; if (l.fish < 0) return; const int i = box_ * 4 + at_; const bool has = HasLabel(w.s, i), gilt = HasLabel(w.s, i, true); char a[80], c[24]; Say(p, FishName(l.fish, zh), 8, 72, has ? kPaperInk : kFaint);
        const int mm = has ? l.gilt : l.mm10; Centi(c, sizeof c, mm, zh); const char* q = SeasonName(at_, zh);
        if (gilt) std::snprintf(a, sizeof a, "%s%s", q, zh ? "  金边" : ". Gilt edge"); else if (!mm) std::snprintf(a, sizeof a, "%s%s", q, zh ? "  大小不限" : ", of any size"); else if (zh) std::snprintf(a, sizeof a, "%s  %s 以上%s", q, c, has ? "可得金边" : ""); else std::snprintf(a, sizeof a, "%s%s %s", q, has ? ". Gilt from" : ", from", c);
        Say(p, a, 8, 84, at_ == w.SeasonAt(box_) && !gilt ? kBerryC : kFaint);
    }
    void Leaf(int way) { do page_ = (page_ + kSheets + way) % kSheets; while (page_ >= kPlaces && page_ < kThings && !(g.w.s.visited >> page_ & 1)); }
    int Cols() const { return page_ == kPapers ? 6 : page_ == kLetters ? 11 : page_ == kThings + 1 ? 10 : page_ == kSigns_ ? 6 : page_ == kHands || page_ == kBoxes ? 4 : page_ == kParts ? static_cast<int>(kPieceSets) : kCols; }
    int Rows() const { return page_ == kLetters ? 4 : kRows; }
    bool Read(int i) const { return g.w.Told_(TaleAt(letter_[i]).slot); }
    int Size() const { return page_ < kThings ? n_ : page_ == kThings ? kFindCount : page_ == kSigns_ ? static_cast<int>(kSigns) : page_ == kHands ? static_cast<int>(kCrafts) : page_ == kParts ? static_cast<int>(kPieceSets) : page_ == kBoxes ? 4 : page_ == kLetters ? letters_ : page_ == kPapers ? earned_ + open_ : kMarkCount; }
    // What one has, and then what one could still have: those without a family, a water or an animal of their own.
    void Count_() { Cert* all = CertDesk(); earned_ = all ? CertsOf(g.w, all, kMostCerts) : 0; open_ = 0; for (int i = 0; i < earned_; ++i) paper_[i] = static_cast<uint8_t>(all[i].row); for (int r = 0; r < CertRows() && earned_ + open_ < kMostCerts; ++r) { const int k = CertAt(r).key; bool has = k == ckFamily || k == ckWater || k == ckOld; for (int i = 0; i < earned_ && !has; ++i) has = paper_[i] == r; if (!has) paper_[earned_ + open_++] = static_cast<uint8_t>(r); } }
    void Papers(Pen& p) {
        const bool zh = g.zh; static constexpr uint32_t k[kCertGrades] = {0xc9b594, 0x41586a, 0xb06a44, 0x97a0ae, 0xd0a040, 0x23264a}; char b[16]; Say(p, g.T("Certificates", "证书"), 8, 13, kPaperInk); std::snprintf(b, sizeof b, "%d", earned_); Tiny(p, b, 154 - TinyWidth(b), 5, kFaint); p.Rect(8, 15, 146, 1, kPaper2);
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 6; ++c) {
            const int i = (top_ + r) * 6 + c; if (i >= earned_ + open_) break; const int x = 8 + c * 24 + R(turn_ * 40), y = 18 + r * 18; const uint32_t q = k[CertAt(paper_[i]).grade];
            if (i < earned_) { const bool night = CertAt(paper_[i]).grade == cgLamp; p.Rect(x + 1, y + 1, 21, 15, 0xc9b9a0); p.Rect(x, y, 21, 15, night ? 0x1b1d33 : 0xfaf3e2); p.Box(x + 1, y + 1, 19, 13, night ? 0xdda54c : q); p.Rect(x + 5, y + 4, 11, 1, q == 0x23264a ? 0xf6e6c0 : 0x6b5a4c); p.Rect(x + 4, y + 7, 9, 1, 0xb9ab98); p.Rect(x + 4, y + 9, 7, 1, 0xb9ab98); p.Rect(x + 15, y + 9, 3, 3, night ? 0xffe2a0 : q); } else { p.Box(x, y, 21, 15, kPaper2); p.Rect(x + 9, y + 6, 3, 3, kPaper2); }
            if (i == at_) p.Box(x - 2, y - 2, 25, 19, kBerryC);
        }
        const int rows = (earned_ + open_ + 5) / 6; if (rows > 3) { p.Rect(156, 19, 1, 50, kPaper2); p.Rect(155, 19 + top_ * 50 / rows, 3, std::max(4, 150 / rows), 0xb5a68c); } p.Rect(4, 73, 156, 13, kPaper); p.Rect(8, 73, 146, 1, kPaper2); Say(p, CertTitle(paper_[at_], zh), 8, 83, at_ < earned_ ? kPaperInk : kFaint);
    }
    void List() { n_ = 0; if (!kPocket && page_ == kPapers) { Count_(); return; } if (page_ >= kThings) return; for (int i = 0; i < kFishCount && n_ < kMost; ++i) if (g.w.Lives(i, page_)) list_[n_++] = static_cast<uint16_t>(i); for (int i = kFirstUnknown; i < kMostFish && n_ < kMost; ++i) if (g.w.s.count[i] && g.w.Lives(i, page_)) list_[n_++] = static_cast<uint16_t>(i); }      // the unknown stand at the end, once one has met them
    void Head(Pen& p, const char* what, int n, int of) { char b[16]; Say(p, what, 8, 13, kPaperInk); std::snprintf(b, sizeof b, "%d/%d", n, of); const int w = TinyWidth(b); if (LettersWidth(what) + w < 143) Tiny(p, b, 154 - w, 5, kFaint); p.Rect(8, 15, 146, 1, kPaper2); }
    void Sheet_(Pen& p) {
        const World& w = g.w; const bool zh = g.zh, finds = page_ == kThings; int have = 0, of = kFindCount; if (finds) { for (int i = 0; i < kFindCount; ++i) have += w.s.finds[i] > 0; } else have = w.Known(page_, &of);
        Head(p, finds ? g.T("Found things", "捡到的东西") : WaterName(page_, zh), have, of); if (!finds && w.s.lights >> page_ & 1) { const int x = 14 + LettersWidth(WaterName(page_, zh)); p.Rect(x, 5, 5, 6, kHoneyC); p.Rect(x + 1, 6, 3, 4, 0xfffbe8); p.Rect(x - 1, 11, 7, 1, kPaperInk); }
        // In the pocket it is printed on the page itself, and the rows of the page are kept.
        Pen& to = kPocket ? p : sheet_; const int ox = kPocket ? kX : 0, oy = kPocket ? kY : 0; if (wiped_ != Wiped()) wiped_ = Wiped(), dirty_ = true; if (kPocket && !dirty_) TakeRows(p, kY, kY + kRows * kCellH);
        if (dirty_) { dirty_ = false; next_ = 0; to.Rect(ox, oy, kCols * kCellW, kRows * kCellH, kPaper); }
        for (int k = 0; k < 2 && next_ < kCols * kRows; ++next_) {      // printed a few at a time
            const int i = top_ * kCols + next_; if (i >= Size()) { next_ = kCols * kRows; break; } const int cx = ox + next_ % kCols * kCellW + kCellW / 2, cy = oy + next_ / kCols * kCellH + kCellH / 2 - 1;
            if (finds) { const bool is = w.s.finds[i]; if (is) DrawFind(to, i, cx, cy, 0, 0, false); else Say(to, "?", cx - 2, cy + 5, 0xc9b9a0); continue; }
            const int f = list_[i]; Dress d; d.swim = 0; d.t = 0.4f; d.plate = true; int n = 18; while (n > 9 && FishHeight(f, n) > 14) --n; if (!w.s.count[f]) { if (kFish[f].rare == kLegend) { Say(to, "?", cx - 2, cy + 5, 0xb98a96); continue; } d.shade = true; d.veil = 0xd9cdb8; d.edge = false; } else if (w.Rank(f, w.s.best[f]) == 3) to.Rect(cx + 7, cy + 7, 2, 2, kHoneyC); DrawFish(to, f, cx, cy, n, d); ++k;
        }
        if (kPocket) KeepRows(p, kY, kY + kRows * kCellH), key_ = -1;      // the plate has its animal on the same sheet
        const int dx = R(turn_ * 40); if (!kPocket) for (int y = 0; y < sheet_.h; ++y) for (int x = std::max(0, -dx); x < std::min(sheet_.w, sheet_.w - dx); ++x) p.data[(kY + y) * 160 + kX + x] = sheet_.data[y * sheet_.w + x + dx];
        const int rows = (Size() + kCols - 1) / kCols; if (rows > kRows) { p.Rect(156, kY + 2, 1, kRows * kCellH - 4, kPaper2); p.Rect(155, kY + 2 + top_ * (kRows * kCellH - 4) / rows, 3, std::max(4, kRows * (kRows * kCellH - 4) / rows), 0xb5a68c); }
        const int row = at_ / kCols - top_, x = kX + at_ % kCols * kCellW, y = kY + row * kCellH; if (row >= 0 && row < kRows) p.Box(x, y, kCellW, kCellH - 1, kBerryC);
        const int i = at_; const char* name = finds ? (w.s.finds[i] ? (zh ? kFinds[i].zh : kFinds[i].en) : g.T("Not found yet", "还没捡到")) : w.s.count[list_[i]] ? (FishName(list_[i], zh)) : kFish[list_[i]].rare == kLegend ? g.T("One of the old ones", "一条老家伙") : g.T("Not met yet", "还没见过"); p.Rect(4, 74, 156, 12, kPaper); p.Rect(8, 73, 146, 1, kPaper2); Say(p, name, 8, 83, finds ? (w.s.finds[i] ? kPaperInk : kFaint) : w.s.count[list_[i]] ? kPaperInk : kFaint); if (!finds && w.s.count[list_[i]]) Medal(p, w.Rank(list_[i], w.s.best[list_[i]]), 147, 77);
    }
    void Clocks(Pen& p, const Species& s, int x, int y) {      // when, in which weather, in which season
        static constexpr uint32_t hour[4] = {0xe8b48c, 0xf0dca8, 0xb4606c, 0x3c3654}; for (int i = 0; i < 4; ++i) { p.Rect(x + i * 7, y, 6, 6, s.hours >> i & 1 ? hour[i] : kPaper2); if (!(s.hours >> i & 1)) p.Rect(x + i * 7 + 2, y + 2, 2, 2, 0xc9b9a0); }
        static constexpr uint32_t season[4] = {0x9cb07c, 0x5f9c9a, 0xc9843c, 0x9fb6c8}; for (int i = 0; i < 4; ++i) { const uint32_t c = s.seasons >> i & 1 ? season[i] : kPaper2; p.Rect(x + 34 + i * 7 + 1, y, 4, 6, c); p.Rect(x + 34 + i * 7, y + 1, 6, 4, c); }
    }
    // How it fights, in words: the one or two of its five numbers (sea.cc, TemperOf) that stand out. Who has had it three times knows; it takes turns with the sentence about it.
    static void Nature(int fish, bool zh, char* out, int size) {
        static constexpr const char *en[] = {"Pulls evenly.", "Comes at you suddenly.", "Never swims straight.", "Goes down deep.", "Nervous, may leap."}, *z[] = {"拉得很稳。", "常常忽然冲过来。", "左右游个不停。", "爱往深处钻。", "很容易受惊，会跳。"};
        const Temper t = sea::TemperOf(fish); const int v[] = {t.steady, t.dash, t.weave, t.dive, t.nerve}; int a = 1, b = -1; for (int i = 0; i < 5; ++i) if (v[i] > v[a]) a = i; for (int i = 0; i < 5; ++i) if (i != a && v[i] >= 7 && (b < 0 || v[i] > v[b])) b = i; std::snprintf(out, size, zh ? "%s%s" : "%s %s", (zh ? z : en)[a], b < 0 ? "" : (zh ? z : en)[b]);
    }
    void Plate(Pen& p) {
        const World& w = g.w; const bool zh = g.zh; const int f = list_[at_]; const Species& s = kFish[f]; const bool known = w.s.count[f], old = s.rare == kLegend; char b[80];
        if (known) {
            int n = std::clamp(PixelsFor(w.s.best[f] * 0.1f, 200) * 6 / 5, 44, 112); while (n > 26 && FishHeight(f, n) > 34) n -= 3; Dress d; d.plate = true; d.t = g.t; d.swim = 0.4f; if (key_ != f || wiped_ != Wiped()) { key_ = f; wiped_ = Wiped(); fish_t_ = -9; } if (g.t - fish_t_ > 0.12f) { fish_t_ = g.t; big().Rect(0, 0, 128, 38, kPaper); DrawFish(big(), f, 64, 19, n, d); } p.Lay(big(), 16, 1);
            const char* name = FishName(f, zh); Say(p, name, 8, 50, kPaperInk); Medal(p, w.Rank(f, w.s.best[f]), 13 + LettersWidth(name), 42); const int mm = w.s.best[f]; if (mm >= 1000) std::snprintf(b, sizeof b, "%d.%02d m", mm / 1000 / 10 * 10 + mm / 1000 % 10, mm / 10 % 100); else std::snprintf(b, sizeof b, "%d.%d cm", mm / 10, mm % 10); if (LettersWidth(name) + LettersWidth(b) < 125) Say(p, b, 154, 50, kFaint, Align::kRight);
            char how[96]; const bool knows = w.s.count[f] >= 3, now = knows && static_cast<int>(g.t / 5) & 1; if (now) Nature(f, zh, how, sizeof how); const char* line = now ? how : FishLine(f, zh); lines_ = SayWrap(p, line, 8, 62, 146, 2, now ? kBerryC : kFaint, 0, 12); Clocks(p, s, 8, 78); BaitSign(p, s.bait, 76, 76, true); std::snprintf(b, sizeof b, "x%d", w.s.count[f]); Tiny(p, b, 90, 78, kFaint); if (lines_ < 3) DrawSign(p, Mark::kA, 146, 74, 0); if (!kPocket) LittleCard(p, 132, 77);
        } else {
            Dress d; d.shade = true; d.veil = 0xd9cdb8; d.edge = false; d.t = g.t; int n = 84; while (n > 26 && FishHeight(f, n) > 32) n -= 3; if (old) { Postmark(p, 80, 21, 15, 0xc9b9a0, static_cast<int>(g.t * 3)); Say(p, "?", 78, 26, 0xb5a68c); } else DrawFish(p, f, 80, 20, n, d);
            Say(p, old ? g.T("One of the old ones", "一条老家伙") : g.T("Not met yet", "还没见过"), 8, 50, kFaint);
            if (old && !(w.s.lights >> page_ & 1)) { std::snprintf(b, sizeof b, zh ? "点亮这里的灯，它才会来，还差 %d 种" : "Comes when the lamp here burns. %d more kinds", std::max(0, w.LightAt(page_) - w.Known(page_, nullptr))); SayWrap(p, b, 8, 62, 146, 2, kFaint, 0, 12); return; }
            const int trail = old ? w.Trail(page_) : 3; for (int i = 0; old && i < 3; ++i) { p.Rect(136 + i * 7, 44, 5, 4, i < trail ? 0xf1e7d2 : kPaper); p.Box(136 + i * 7, 44, 5, 4, i < trail ? kBerryC : 0xc9b9a0); }
            if (old && trail < 3) { SayWrap(p, trail == 0 ? g.T("Its lamp burns. Somebody will write about it", "这里的灯亮着，会有人写信说起它") : trail == 1 ? g.T("One letter so far. Two are missing", "来过一封信，还差两封") : g.T("Two letters so far. One is missing", "来过两封信，还差一封"), 8, 62, 146, 2, kFaint, 0, 12); if (trail == 2) Clocks(p, s, 8, 78); return; }
            static constexpr const char* deep[2][3] = {{"near the surface", "in the middle", "near the ground"}, {"靠近水面", "在中间", "靠近水底"}}; int layer = 0; for (int i = 0; i < 7; ++i) if (s.layers >> i & 1) layer = i; const int most = kWaters[page_].layers - 1; const int z = layer == 0 ? 0 : layer >= most ? 2 : 1; int sky = -1, skies = 0; for (int i = 0; i < kSkies; ++i) if (s.skies >> i & 1) sky = i, ++skies;
            if (zh) std::snprintf(b, sizeof b, skies < 3 ? "%s，天气：%s" : "%s", deep[1][z], SkyName(sky, true)); else std::snprintf(b, sizeof b, skies < 3 ? "Lives %s, in %s" : "Lives %s", deep[0][z], sky == kClear ? "clear weather" : sky == kCloud ? "cloudy weather" : sky == kRainy ? "rain" : sky == kFoggy ? "fog" : sky == kStormy ? "a storm" : "snow"); SayWrap(p, b, 8, 62, 146, 2, kFaint, 0, 12); Clocks(p, s, 8, 78); BaitSign(p, s.bait, 76, 76, true);
        }
    }
    void Thing(Pen& p) {
        const World& w = g.w; const bool zh = g.zh, is = w.s.finds[at_]; if (is) DrawFind(p, at_, 80, 21); else Say(p, "?", 78, 26, 0xc9b9a0); Say(p, is ? (zh ? kFinds[at_].zh : kFinds[at_].en) : g.T("Not found yet", "还没捡到"), 80, 48, is ? kPaperInk : kFaint, Align::kCenter); lines_ = 0; if (is) { char b[12]; lines_ = SayWrap(p, zh ? kFinds[at_].line_zh : kFinds[at_].line_en, 12, 62, 138, 2, kFaint, from_, 12); std::snprintf(b, sizeof b, "x%d", w.s.finds[at_]); Tiny(p, b, 146, 5, kFaint); } else Say(p, g.T("It lies on the ground somewhere", "它躺在某处的水底"), 80, 62, kFaint, Align::kCenter);
    }
    void Marks(Pen& p) {
        const World& w = g.w; const bool zh = g.zh; int have = 0; for (int i = 0; i < kMarkCount; ++i) have += w.s.marks[i >> 5] >> (i & 31) & 1; Head(p, g.T("Postmarks", "邮戳"), have, kMarkCount);
        for (int r = 0; r < kRows; ++r) for (int c = 0; c < 10; ++c) { const int i = (top_ + r) * 10 + c; if (i >= kMarkCount) break; const bool is = w.s.marks[i >> 5] >> (i & 31) & 1; const int x = 15 + c * 14 + R(turn_ * 40), y = 24 + r * 13; if (is) { const uint32_t k = i % 3 == 0 ? kBerryC : i % 3 == 1 ? 0x5f757a : 0x7a6a50; Postmark(p, x, y, 5, k, i); p.Rect(x - 2, y, 5, 1, k); p.Rect(x - 1 + i % 2, y - 2, 2, 1, k); p.Rect(x - 1, y + 2, 3 - i % 2, 1, k); } else { p.Rect(x - 1, y - 1, 2, 2, 0xd2c4ac); } if (i == at_) p.Box(x - 7, y - 6, 14, 13, kBerryC); }
        const MarkRow& m = kMarks[at_]; const bool is = w.s.marks[at_ >> 5] >> (at_ & 31) & 1; p.Rect(8, 60, 146, 1, kPaper2); Say(p, zh ? m.zh : m.en, 8, 71, is ? kPaperInk : kFaint); Say(p, zh ? m.say_zh : m.say_en, 8, 83, kFaint);
    }
    void Album(Pen& p) {      // every letter one has had, by its stamp; the gaps say that somebody has more to tell
        const bool zh = g.zh; int have = 0; for (int i = 0; i < letters_; ++i) have += Read(i); Head(p, g.T("Letters", "信"), have, letters_);
        for (int r = 0; r < 4; ++r) for (int c = 0; c < 11; ++c) { const int i = (top_ + r) * 11 + c; if (i >= letters_) break; const int x = 6 + c * 13 + R(turn_ * 40), y = 18 + r * 13; if (Read(i)) { DrawStamp(p, TaleAt(letter_[i]).slot, x, y, 12); if (Asks(g.w, letter_[i])) p.Rect(x + 9, y, 3, 3, kBerryC); } else p.Rect(x + 5, y + 5, 2, 2, 0xd2c4ac); if (i == at_) p.Box(x - 1, y - 1, 14, 14, kBerryC); }
        const int rows = (letters_ + 10) / 11; if (rows > 4) { p.Rect(156, 19, 1, 48, kPaper2); p.Rect(155, 19 + top_ * 48 / rows, 3, std::max(4, 4 * 48 / rows), 0xb5a68c); } p.Rect(8, 73, 146, 1, kPaper2); if (Read(at_)) Say(p, SenderOf(TaleAt(letter_[at_]), zh), 8, 83, kPaperInk); else Say(p, g.T("Still on its way", "还在路上"), 8, 83, kFaint); if (Read(at_) && Asks(g.w, letter_[at_])) Say(p, g.T("waits for an answer", "等你回信"), 154, 83, kBerryC, Align::kRight);
    }
    void Notebook(Pen& p) {      // what the signs mean: first nothing, then what one has seen for oneself
        const World& w = g.w; const bool zh = g.zh; int have = 0; for (int i = 0; i < kSigns; ++i) have += w.s.signs[i] > 0; Head(p, g.T("Signs on the water", "水面的记号"), have, kSigns);
        for (int i = 0; i < kSigns; ++i) { const int x = 8 + i % 6 * 24 + R(turn_ * 40), y = 17 + i / 6 * 17; const bool is = w.s.signs[i]; p.Rect(x, y, 22, 15, is ? 0x41586a : kPaper2); if (is) { p.Rect(x, y, 22, 6, 0xb9b4bc); Little(p, i, x, y); } else Say(p, "?", x + 9, y + 12, 0xc9b9a0); if (i == at_) p.Box(x - 1, y - 1, 24, 17, kBerryC); for (int k = 0; k < 3; ++k) if (is && w.s.signs[i] >= (k == 0 ? 1 : k == 1 ? 6 : 25)) p.Rect(x + 2 + k * 3, y + 13, 2, 1, kWarm); }
        const SignRow& q = kSignRows[at_]; const int n = w.s.signs[at_]; Say(p, n ? (zh ? q.zh : q.en) : g.T("Not understood yet", "还没看懂"), 8, 62, n ? kPaperInk : kFaint); if (n) SayWrap(p, n >= 6 && static_cast<int>(g.t / 5) & 1 ? (zh ? q.more_zh : q.more_en) : zh ? q.say_zh : q.say_en, 8, 73, 148, 2, kFaint, 0, 11);
    }
    void Techniques(Pen& p) {      // what the hand has learned, and how well: four marks, as in kMasters
        const auto& s = g.w.s; const bool zh = g.zh; int have = 0; for (int i = 0; i < kCrafts; ++i) have += s.craft[i] > 0; Head(p, g.T("What the hand knows", "手上的功夫"), have, kCrafts); if (s.hand_n) DrawSign(p, Mark::kA, 124, 3, 0);
        for (int i = 0; i < kCrafts; ++i) { const int x = 10 + i % 4 * 36 + R(turn_ * 40), y = 18 + i / 4 * 18, n = CraftLevel(s.craft[i]); if (s.crafts >> i & 1) DrawCraftSign(p, i, x, y); else p.Rect(x, y, 22, 15, kPaper2), Say(p, "?", x + 9, y + 12, 0xc9b9a0); if (i == at_) p.Box(x - 1, y - 1, 24, 17, kBerryC); for (int k = 0; k < 4; ++k) p.Rect(x + 25, y + 11 - k * 3, 3, 2, k < n ? kHoneyC : kPaper2); }
        if (!(s.crafts >> at_ & 1)) { Say(p, g.T("Somebody will tell of it", "会有人来讲的"), 8, 68, kFaint); return; }
        char b[24]; std::snprintf(b, sizeof b, zh ? "%d 次" : s.craft[at_] == 1 ? "once" : "%d times", s.craft[at_]); Say(p, CraftName(at_, zh), 8, 67, kPaperInk); if (s.craft[at_]) Say(p, b, 154, 67, kFaint, Align::kRight); const bool motion = static_cast<int>(g.t / 4) & 1; SayWrap(p, CraftHow(at_, motion, zh), 8, 79, 148, 1, kFaint, 0, 11);
    }
    // The first hundred fights beside the last hundred: what the hand did, in numbers, and not a word about it.
    void Hundreds(Pen& p) {
        const Saved& s = g.w.s; const bool zh = g.zh, two = s.hundreds > 0, full = s.hundreds > 1; const HandRow &a = two ? s.hand_first : s.hand_now, &b = full ? s.hand_last : s.hand_now; char c[24];
        Say(p, g.T("The hand, in fights", "手的记录，按搏斗计"), 8, 13, kPaperInk); p.Rect(8, 15, 146, 1, kPaper2);
        auto head = [&](int from, int to, int x) { std::snprintf(c, sizeof c, "%d-%d", from, to); Tiny(p, c, x - TinyWidth(c), 24, kFaint); }; if (two) head(1, 100, 106); if (two) full ? head(s.hundreds * 100 - 99, s.hundreds * 100, 154) : head(101, 100 + s.hand_n, 154); else head(1, s.hand_n, 154);
        const char* what[3] = {g.T("Answered", "应对预兆"), g.T("Strike", "提竿用时"), g.T("Perfect casts", "完美抛竿")};
        for (int i = 0; i < 3; ++i) { const int y = 46 + i * 15; Say(p, what[i], 8, y, kPaperInk); p.Rect(8, y + 3, 146, 1, kPaper2); auto cell = [&](const HandRow& h, int x) { const int n = i == 0 ? h.asked : i == 1 ? h.strikes : h.casts, v = i == 0 ? h.answered : i == 1 ? h.slow : h.perfect; if (!n) std::snprintf(c, sizeof c, "-"); else if (i == 1) std::snprintf(c, sizeof c, zh ? "%d.%02d 秒" : "%d.%02d s", v / n / 100, v / n % 100); else std::snprintf(c, sizeof c, "%d%%", (100 * v + n / 2) / n); Say(p, c, x, y, kPaperInk, Align::kRight); }; if (two) cell(a, 106); cell(b, 154); }
    }
    void Parts(Pen& p) {      // one large sheet for each: the ferry, the instruments, the charts
        const Saved& s = g.w.s; const bool zh = g.zh, wide = at_ == psFerry, whole = Whole(s, at_); const PieceRow& r = PieceAt(at_); const int n = PiecesOf(s, at_), w = r.across * r.tile, h = r.parts / r.across * r.tile, x = (wide ? 32 : 10) + R(turn_ * 40), y = wide ? 19 : 19 + (51 - h) / 2, tx = wide ? 8 : 18 + w;
        const bool known = n || at_ < psHole || (at_ == psHole ? s.base || PiecesAll(s) > 4 : Whole(s, at_ - 1)); Head(p, known ? zh ? r.zh : r.en : g.T("Another chart", "另一张海图"), n, r.parts); DrawSet(p, at_, s, x, y); if (known) SayWrap(p, whole ? (zh ? r.whole_zh : r.whole_en) : zh ? r.say_zh : r.say_en, tx, wide ? 67 : 32, 154 - tx, wide ? 1 : 4, whole ? kBerryC : kFaint, 0, 12);
        for (int i = 0; i < kPieceSets; ++i) p.Rect(55 + i * 5, 82, i == at_ ? 3 : 2, 2, i == at_ ? kBerryC : PiecesOf(s, i) ? 0xb5a68c : kPaper2);
    }
    static void Little(Pen& p, int i, int x, int y) {
        const uint32_t f = 0xdfe6ea, d = 0x24323e; switch (i) {
            case gsShadow: p.Rect(x + 6, y + 10, 9, 2, d); p.Rect(x + 8, y + 9, 5, 4, d); p.Rect(x + 4, y + 9, 2, 1, d); p.Rect(x + 4, y + 12, 2, 1, d); break; case gsRings: p.Rect(x + 7, y + 5, 8, 1, f); p.Rect(x + 4, y + 6, 3, 1, f); p.Rect(x + 15, y + 6, 3, 1, f); p.Rect(x + 7, y + 7, 8, 1, f); p.Rect(x + 11, y + 2, 1, 2, f); break;
            case gsSwirl: p.Rect(x + 4, y + 6, 14, 1, f); p.Rect(x + 7, y + 5, 8, 1, f); p.Rect(x + 9, y + 4, 4, 1, f); p.Rect(x + 7, y + 9, 9, 2, d); break; case gsBubbles: p.Rect(x + 10, y + 5, 2, 2, f); p.Rect(x + 12, y + 8, 1, 1, f); p.Rect(x + 9, y + 10, 2, 2, f); p.Dot(x + 11, y + 14, f); break;
            case gsFlash: p.Rect(x + 8, y + 11, 3, 1, 0xffffff); p.Rect(x + 11, y + 10, 4, 1, 0xffffff); break; case gsFry: for (int k = 0; k < 6; ++k) p.Dot(x + 5 + k * 2 + k % 2, y + 8 + k * 5 % 6, k & 1 ? f : d); break;
            case gsBirds: for (int k = 0; k < 3; ++k) { const int a = x + 4 + k * 6, b = y + 2 + k % 2; p.Dot(a, b, d); p.Dot(a + 1, b + 1, d); p.Dot(a + 2, b, d); } break; case gsFin: for (int k = 0; k < 4; ++k) p.Rect(x + 9 + k / 2, y + 2 + k, 1 + k, 1, d); p.Rect(x + 4, y + 6, 4, 1, f); break;
            case gsWeed: for (int k = 0; k < 4; ++k) p.Line(x + 6 + k * 3, y + 15, x + 9 + k * 3, y + 8 + k % 2, 0x8fa060); break; case gsGlow: Blob(p, x + 11, y + 11, 2.6f, 0x5fa8a0); p.Dot(x + 11, y + 11, 0xe6fff6); break;
            default: p.Rect(x + 4, y + 6, 5, 1, 0xb48aa8); p.Rect(x + 9, y + 7, 5, 1, 0xc9a86c); p.Rect(x + 13, y + 6, 4, 1, 0x7fb0a6); break;
        }
    }
    void LittleCard(Pen& p, int x, int y) { p.Rect(x, y, 10, 7, kPaper2); p.Box(x, y, 10, 7, kFaint); p.Rect(x + 6, y + 2, 2, 2, kBerryC); }
    static Pen& big() { return Spare<2>(128, 38); }
    uint8_t paper_[kMostCerts] = {}; int earned_ = 0, open_ = 0;
    static constexpr int kMost = 176, kMostLetters = 480; uint16_t letter_[kMostLetters] = {}; int letters_ = -1;
    unsigned wiped_ = 0; int box_at_ = -1; Label box_is_;      // the chosen matchbox: looking it up means looking at all animals
    Pen sheet_; uint16_t list_[kMost] = {}; int n_ = 0, page_ = 0, last_ = 0, at_ = 0, top_ = 0, box_ = 0, next_ = 0, lines_ = 0, from_ = 0, key_ = -1, seen_ = 0; fl t_ = 0, turn_ = 0, fish_t_ = -9; bool dirty_ = true, plate_ = false; PageId back_ = pgHarbour;
};
}  // namespace
Page* NewBook(App& a) { return new Book(a); }
}  // namespace games::tide
