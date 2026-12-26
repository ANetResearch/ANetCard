// The log book: a sheet for each water with all that lives there, a plate for each kind, the found things, and the postmarks.
#include <cstdio>

#include "app.h"

namespace games::tide {
namespace {
constexpr int kCols = 7, kRows = 3, kCellW = 21, kCellH = 19, kX = 7, kY = 17;
const int kThings = kWaterCount, kSheets = kWaterCount + 2;      // the waters one has been to, the found things, the postmarks
class Book final : public Page {
public:
    explicit Book(App& a) : Page(a), sheet_(kCols * kCellW, kRows * kCellH) {}
    void Enter() override {
        t_ = 0; dirty_ = true; if (g.arg == -1) { g.Sound("page"); return; } back_ = g.before; plate_ = false; page_ = std::clamp((g.arg - 2) / 4, 0, kThings - 1); if (g.arg == 1) page_ = g.w.s.place; if (g.arg == 2 && g.before == pgHarbour) page_ = g.w.s.base ? g.w.s.base : last_; at_ = 0; List(); g.Sound("page"); g.Feel(fPage);
        for (int i = 0; i < n_; ++i) if (g.w.s.first[list_[i]] == g.w.s.day + 1) at_ = i;
    }
    void Step(const Keys& k) override {
        t_ += kDt; turn_ *= 0.8f; const int size = Size();
        if (plate_) {
            const int was = at_; if (k.right || k.down || k.wheel > 0) at_ = (at_ + 1) % size; if (k.left || k.up || k.wheel < 0) at_ = (at_ + size - 1) % size; if (was != at_) g.Sound("page"), t_ = 0, from_ = 0; if (k.b || k.select) { plate_ = false; dirty_ = true; g.Sound("page"); return; }
            if (k.a && t_ > 0.15f) { if (page_ < kThings && g.w.s.count[list_[at_]]) { const int f = list_[at_]; int minute = 10 * 60; const Species& s = kFish[f]; if (!(s.hours & hDay)) minute = s.hours & hDusk ? 18 * 60 : s.hours & hDawn ? 6 * 60 : 22 * 60; int sky = 0; while (sky < kSkies - 1 && !(s.skies >> sky & 1)) ++sky; g.card = {f, g.w.s.best[f], -1, minute, sky, page_, true}; g.Go(pgCard); } else if (page_ == kThings && from_ + 2 < lines_) ++from_; }
            return;
        }
        const int was = at_, sheet = page_; if (k.select) page_ = page_ == kThings + 1 ? last_ : kThings + 1; else if (k.right || k.wheel > 0) { if (at_ % Cols() == Cols() - 1 || at_ + 1 >= size) Leaf(1); else ++at_; } else if (k.left || k.wheel < 0) { if (at_ % Cols() == 0) Leaf(-1); else --at_; } else if (k.down) at_ = at_ + Cols() < size ? at_ + Cols() : at_ / Cols() < (size - 1) / Cols() ? size - 1 : at_; else if (k.up) at_ = std::max(at_ - Cols(), at_ % Cols());
        if (page_ != sheet) { turn_ = page_ > sheet || (sheet == kSheets - 1 && !page_) ? 1 : -1; at_ = 0; top_ = 0; dirty_ = true; List(); if (page_ < kThings) last_ = page_; g.Sound("page"); g.Feel(fPage); t_ = 0; } else if (at_ != was) g.Sound("tick");
        const int row = at_ / Cols(); if (row < top_) top_ = row, dirty_ = true; if (row >= top_ + Rows()) top_ = row - Rows() + 1, dirty_ = true;
        if (k.a && page_ <= kThings && t_ > 0.15f) { plate_ = true; from_ = 0; t_ = 0; g.Sound("page"); } if (k.b) { g.Sound("page"); g.Go(back_ == pgCard ? pgHarbour : back_); }
    }
    void Draw(Pen& p) override { p.Rect(0, 0, 160, 86, kPaper); p.Rect(0, 0, 3, 86, 0xd9cbb4); p.Rect(3, 0, 1, 86, 0xc9b9a0); if (plate_) { if (page_ < kThings) Plate(p); else Thing(p); } else if (page_ == kThings + 1) Marks(p); else Sheet_(p); }
    Keys Play() override { Keys k; if (t_ > 0.5f) { t_ = 0.2f; if (plate_) k.b = true, ++seen_; else if (seen_ > 1) k.b = true, seen_ = 0; else if (g.Pick(3)) k.right = true; else if (page_ <= kThings) k.a = true; else k.b = true; } return k; }

private:
    void Leaf(int way) { do page_ = (page_ + kSheets + way) % kSheets; while (page_ >= kPlaces && page_ < kThings && !(g.w.s.visited >> page_ & 1)); }
    int Cols() const { return page_ == kThings + 1 ? 10 : kCols; }
    int Rows() const { return kRows; }
    int Size() const { return page_ < kThings ? n_ : page_ == kThings ? kFindCount : kMarkCount; }
    void List() { n_ = 0; if (page_ >= kThings) return; for (int i = 0; i < kFishCount && n_ < kMost; ++i) if (g.w.Lives(i, page_)) list_[n_++] = static_cast<uint16_t>(i); }
    void Head(Pen& p, const char* what, int n, int of) { char b[16]; Say(p, what, 8, 13, kPaperInk); std::snprintf(b, sizeof b, "%d/%d", n, of); const int w = TinyWidth(b); Tiny(p, b, 154 - w, 5, kFaint); p.Rect(8, 15, 146, 1, kPaper2); }
    void Sheet_(Pen& p) {
        const World& w = g.w; const bool zh = g.zh, finds = page_ == kThings; int have = 0, of = kFindCount; if (finds) { for (int i = 0; i < kFindCount; ++i) have += w.s.finds[i] > 0; } else have = w.Known(page_, &of);
        Head(p, finds ? g.T("Found things", "捡到的东西") : WaterName(page_, zh), have, of); if (!finds && w.s.lights >> page_ & 1) { const int x = 14 + LettersWidth(WaterName(page_, zh)); p.Rect(x, 5, 5, 6, kHoneyC); p.Rect(x + 1, 6, 3, 4, 0xfffbe8); p.Rect(x - 1, 11, 7, 1, kPaperInk); }
        if (dirty_) { dirty_ = false; next_ = 0; sheet_.Rect(0, 0, sheet_.w, sheet_.h, kPaper); }
        for (int k = 0; k < 2 && next_ < kCols * kRows; ++next_) {      // printed a few at a time
            const int i = top_ * kCols + next_; if (i >= Size()) { next_ = kCols * kRows; break; } const int cx = next_ % kCols * kCellW + kCellW / 2, cy = next_ / kCols * kCellH + kCellH / 2 - 1;
            if (finds) { const bool is = w.s.finds[i]; if (is) DrawFind(sheet_, i, cx, cy, 0, 0, false); else Say(sheet_, "?", cx - 2, cy + 5, 0xc9b9a0); continue; }
            const int f = list_[i]; Dress d; d.swim = 0; d.t = 0.4f; d.plate = true; int n = 18; while (n > 9 && FishHeight(f, n) > 14) --n; if (!w.s.count[f]) { if (kFish[f].rare == kLegend) { Say(sheet_, "?", cx - 2, cy + 5, 0xb98a96); continue; } d.shade = true; d.veil = 0xd9cdb8; d.edge = false; } else if (w.Rank(f, w.s.best[f]) == 3) sheet_.Rect(cx + 7, cy + 7, 2, 2, kHoneyC); DrawFish(sheet_, f, cx, cy, n, d); ++k;
        }
        const int dx = R(turn_ * 40); for (int y = 0; y < sheet_.h; ++y) for (int x = std::max(0, -dx); x < std::min(sheet_.w, sheet_.w - dx); ++x) p.data[(kY + y) * 160 + kX + x] = sheet_.data[y * sheet_.w + x + dx];
        const int rows = (Size() + kCols - 1) / kCols; if (rows > kRows) { p.Rect(156, kY + 2, 1, kRows * kCellH - 4, kPaper2); p.Rect(155, kY + 2 + top_ * (kRows * kCellH - 4) / rows, 3, std::max(4, kRows * (kRows * kCellH - 4) / rows), 0xb5a68c); }
        const int row = at_ / kCols - top_, x = kX + at_ % kCols * kCellW, y = kY + row * kCellH; if (row >= 0 && row < kRows) p.Box(x, y, kCellW, kCellH - 1, kBerryC);
        const int i = at_; const char* name = finds ? (w.s.finds[i] ? (zh ? kFinds[i].zh : kFinds[i].en) : g.T("Not found yet", "还没捡到")) : w.s.count[list_[i]] ? (FishName(list_[i], zh)) : kFish[list_[i]].rare == kLegend ? g.T("One of the old ones", "一条老家伙") : g.T("Not met yet", "还没见过"); p.Rect(4, 74, 156, 12, kPaper); p.Rect(8, 73, 146, 1, kPaper2); Say(p, name, 8, 83, finds ? (w.s.finds[i] ? kPaperInk : kFaint) : w.s.count[list_[i]] ? kPaperInk : kFaint); if (!finds && w.s.count[list_[i]]) Medal(p, w.Rank(list_[i], w.s.best[list_[i]]), 147, 77);
    }
    void Clocks(Pen& p, const Species& s, int x, int y) {      // when, in which weather, in which season
        static constexpr uint32_t hour[4] = {0xe8b48c, 0xf0dca8, 0xb4606c, 0x3c3654}; for (int i = 0; i < 4; ++i) { p.Rect(x + i * 7, y, 6, 6, s.hours >> i & 1 ? hour[i] : kPaper2); if (!(s.hours >> i & 1)) p.Rect(x + i * 7 + 2, y + 2, 2, 2, 0xc9b9a0); }
        static constexpr uint32_t season[4] = {0x9cb07c, 0x5f9c9a, 0xc9843c, 0x9fb6c8}; for (int i = 0; i < 4; ++i) { const uint32_t c = s.seasons >> i & 1 ? season[i] : kPaper2; p.Rect(x + 34 + i * 7 + 1, y, 4, 6, c); p.Rect(x + 34 + i * 7, y + 1, 6, 4, c); }
    }
    void Plate(Pen& p) {
        const World& w = g.w; const bool zh = g.zh; const int f = list_[at_]; const Species& s = kFish[f]; const bool known = w.s.count[f], old = s.rare == kLegend; char b[80];
        if (known) {
            int n = std::clamp(PixelsFor(w.s.best[f] * 0.1f, 200) * 6 / 5, 44, 112); while (n > 26 && FishHeight(f, n) > 34) n -= 3; Dress d; d.plate = true; d.t = g.t; d.swim = 0.4f; if (key_ != f) { key_ = f; fish_t_ = -9; } if (g.t - fish_t_ > 0.12f) { fish_t_ = g.t; big().Rect(0, 0, 128, 38, kPaper); DrawFish(big(), f, 64, 19, n, d); } p.Lay(big(), 16, 1);
            const char* name = FishName(f, zh); Say(p, name, 8, 50, kPaperInk); Medal(p, w.Rank(f, w.s.best[f]), 13 + LettersWidth(name), 42); const int mm = w.s.best[f]; if (mm >= 1000) std::snprintf(b, sizeof b, "%d.%02d m", mm / 1000 / 10 * 10 + mm / 1000 % 10, mm / 10 % 100); else std::snprintf(b, sizeof b, "%d.%d cm", mm / 10, mm % 10); if (LettersWidth(name) + LettersWidth(b) < 125) Say(p, b, 154, 50, kFaint, Align::kRight);
            const char* line = FishLine(f, zh); lines_ = SayWrap(p, line, 8, 62, 146, 2, kFaint, 0, 12); Clocks(p, s, 8, 78); BaitSign(p, s.bait, 76, 76, true); std::snprintf(b, sizeof b, "x%d", w.s.count[f]); Tiny(p, b, 90, 78, kFaint); if (lines_ < 3) DrawSign(p, Mark::kA, 146, 74, 0); LittleCard(p, 132, 77);
        } else {
            Dress d; d.shade = true; d.veil = 0xd9cdb8; d.edge = false; d.t = g.t; int n = 84; while (n > 26 && FishHeight(f, n) > 32) n -= 3; if (old) { Postmark(p, 80, 21, 15, 0xc9b9a0, static_cast<int>(g.t * 3)); Say(p, "?", 78, 26, 0xb5a68c); } else DrawFish(p, f, 80, 20, n, d);
            Say(p, old ? g.T("One of the old ones", "一条老家伙") : g.T("Not met yet", "还没见过"), 8, 50, kFaint);
            if (old && !(w.s.lights >> page_ & 1)) { std::snprintf(b, sizeof b, zh ? "点亮这里的灯，它才会来，还差 %d 种" : "Comes when the lamp here burns. %d more kinds", std::max(0, w.LightAt(page_) - w.Known(page_, nullptr))); SayWrap(p, b, 8, 62, 146, 2, kFaint, 0, 12); return; }
            static constexpr const char* deep[2][3] = {{"near the surface", "in the middle", "near the ground"}, {"靠近水面", "在中间", "靠近水底"}}; int layer = 0; for (int i = 0; i < 7; ++i) if (s.layers >> i & 1) layer = i; const int most = kWaters[page_].layers - 1; const int z = layer == 0 ? 0 : layer >= most ? 2 : 1; int sky = -1, skies = 0; for (int i = 0; i < kSkies; ++i) if (s.skies >> i & 1) sky = i, ++skies;
            if (zh) std::snprintf(b, sizeof b, skies < 3 ? "%s，天气：%s" : "%s", deep[1][z], SkyName(sky, true)); else std::snprintf(b, sizeof b, skies < 3 ? "Lives %s, in %s" : "Lives %s", deep[0][z], sky == kClear ? "clear weather" : sky == kCloud ? "cloudy weather" : sky == kRainy ? "rain" : sky == kFoggy ? "fog" : sky == kStormy ? "a storm" : "snow"); SayWrap(p, b, 8, 62, 146, 2, kFaint, 0, 12); Clocks(p, s, 8, 78); if (!old) BaitSign(p, s.bait, 76, 76, true);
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
    void LittleCard(Pen& p, int x, int y) { p.Rect(x, y, 10, 7, kPaper2); p.Box(x, y, 10, 7, kFaint); p.Rect(x + 6, y + 2, 2, 2, kBerryC); }
    static Pen& big() { static Pen b(128, 38); return b; }
    static constexpr int kMost = 176;
    Pen sheet_; uint16_t list_[kMost] = {}; int n_ = 0, page_ = 0, last_ = 0, at_ = 0, top_ = 0, next_ = 0, lines_ = 0, from_ = 0, key_ = -1, seen_ = 0; fl t_ = 0, turn_ = 0, fish_t_ = -9; bool dirty_ = true, plate_ = false; PageId back_ = pgHarbour;
};
}  // namespace
Page* NewBook(App& a) { return new Book(a); }
}  // namespace games::tide
