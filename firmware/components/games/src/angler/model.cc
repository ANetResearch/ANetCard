#include "model.h"

#include "app.h"
#include "cert.h"
#include "few.h"
#include "film.h"

namespace games::tide {
namespace {
struct Kind { const char *en, *zh; };
constexpr Kind kPoseRows[kPoses] = {{"Swimming", "游动"}, {"Leaping", "跃起"}, {"Turning", "转身"}}, kBaseRows[kBases] = {{"Oak plank", "橡木板"}, {"Driftwood", "漂流木"}, {"Brass foot", "黄铜座"}, {"Harbour stone", "码头石"}, {"Lamp below", "底灯座"}}, kStuffRows[kStuffs] = {{"Painted", "彩绘"}, {"Plaster", "石膏"}, {"Bronze", "青铜"}, {"Glass", "玻璃"}};
constexpr Kind kFlawRows[kFlaws] = {{"That'll do. Same as the real one.", "行了，跟真的一样。"}, {"Was that millimetres, boss?", "老板，你写的是毫米吧？"}, {"There was no arrow on the drawing.", "图纸上没标哪边朝上。"}, {"The front came out well. I did it twice.", "头这一半做得好，我就做了两遍。"}, {"Dou helped with the paint.", "上色的时候，豆豆帮了忙。"}, {"The rest wouldn't go through the door.", "剩下那半截，出不了门。"}, {"I measured it on a windy day.", "量尺寸那天，风有点大。"}};
constexpr uint16_t kBasePrice[kBases] = {0, 60, 220, 120, 600}; constexpr fl kStuffTimes[kStuffs] = {1, 0.7f, 1.7f, 3};
}  // namespace
const char* PoseName(int i, bool zh) { return zh ? kPoseRows[i].zh : kPoseRows[i].en; }
const char* BaseName(int i, bool zh) { return zh ? kBaseRows[i].zh : kBaseRows[i].en; }
const char* StuffName(int i, bool zh) { return zh ? kStuffRows[i].zh : kStuffRows[i].en; }
const char* FlawSay(int i, bool zh) { return zh ? kFlawRows[i].zh : kFlawRows[i].en; }
ModelLook LookOf(const Model& m) { ModelLook k; k.pose = static_cast<uint8_t>(std::min(kPoses - 1, m.look & 3)); k.base = static_cast<uint8_t>(std::min(kBases - 1, m.look >> 2 & 7)); k.stuff = m.look >> 5 & 3; k.flaw = static_cast<uint8_t>(std::min(kFlaws - 1, m.state & 7)); k.form = static_cast<uint8_t>(std::min(kForms1 - 1, m.state >> 5)); return k; }
void SetLook(Model* m, const ModelLook& k) { m->look = static_cast<uint8_t>(k.pose | k.base << 2 | k.stuff << 5); m->state = static_cast<uint8_t>((m->state & 0x18) | k.flaw | k.form << 5); }
void SetPhase(Model* m, int phase) { m->state = static_cast<uint8_t>((m->state & ~0x18) | phase << 3); }
int ModelPrice(int fish, int mm10, const ModelLook& k) { const int cm = mm10 / 10; const fl v = (120 + cm * 2.0f) * (1 + 0.45f * std::min<int>(3, kFish[fish].rare)) * kStuffTimes[k.stuff] + kBasePrice[k.base]; return std::max(60, R(v / 10) * 10); }
int ModelDays(int fish, int mm10, const ModelLook& k) { return std::clamp(1 + mm10 / 1500 + (k.stuff >= suBronze) + (kFish[fish].rare >= kRare), 1, 6); }
int ModelsStanding(const Saved& s) { int n = 0; for (const Model& m : s.models) n += PhaseOf(m) == mpStands; return n; }
bool FamilyStands(const Saved& s) {
    for (const Model& a : s.models) { if (PhaseOf(a) != mpStands || !IsAnimal(a.fish) || IsUnknown(a.fish)) continue; const int kin = kFish[a.fish].kin; int of = 0, have = 0; for (int i = 0; i < kFishCount; ++i) if (kFish[i].kin == kin && kFish[i].rare != kLegend) { ++of; for (const Model& m : s.models) if (PhaseOf(m) == mpStands && m.fish == i) { ++have; break; } } if (of >= 5 && have == of) return true; }
    return false;
}

int DrawModel(Pen& p, int fish, int n, const ModelLook& k, int x, int y, fl turn, fl t) {
    n = std::min(n, 112); if (k.flaw == flTiny) n = std::max(9, n / 3);
    // The painted animals are kept: a large one, and the small ones that stand on the shelf together, with a byte for each place, or each would be painted anew for every picture.
    constexpr int kSW = 30, kSH = 22; struct Small { Few at{kSW, kSH}; int key = -1; }; static Pen large(128, 76), one(kSW, kSH); static int was = -1, next = 0; static Small* const small = new Small[kMostModels + 2];      // from the heap, which is the large memory: 37 KB
    const int key = (fish << 4 | k.form) << 7 | n; const bool little = n <= 22; const Few* few = nullptr; const auto paint = [&](Pen& s) { Dress d; d.form = k.form; d.t = 0.6f; d.swim = 0.4f; s.Clear(); DrawFish(s, fish, s.w / 2, s.h / 2, n, d); };
    if (!little) { if (was != key) was = key, paint(large); }
    else { for (int i = 0; i < kMostModels + 2; ++i) if (small[i].key == key) few = &small[i].at; if (!few) { Small& a = small[next]; next = (next + 1) % (kMostModels + 2); a.key = key; paint(one); a.at.Take(one); few = &a.at; } }
    const int kPW = little ? kSW : large.w, kPH = little ? kSH : large.h;
    const int high = FishHeight(fish, n), foot = k.base == baPlank ? 4 : k.base == baLamp ? 7 : 6, wide = std::clamp(n * 2 / 3, 18, 64); const fl c = std::cos(turn), side = std::sin(turn), a = k.pose == moLeap ? -0.5f : 0, ca = std::cos(a), sa = std::sin(a);
    const fl reach = k.pose == moLeap ? n * 0.24f : k.pose == moTurn ? 4 : 0, half = high * 0.5f + reach; const int cy = y - foot - 5 - R(half) - (k.pose == moLeap ? 2 : 0);
    // what it stands on
    p.Rect(x - wide / 2 + 2, y, wide - 1, 1, Tint(p.data[std::clamp(y, 0, p.h - 1) * p.w + std::clamp(x, 0, p.w - 1)] & 0xffffff, 0x0b0a0f, 0.5f));
    switch (k.base) {
        case baPlank: p.Rect(x - wide / 2, y - 4, wide, 4, 0x8a6248); p.Rect(x - wide / 2, y - 4, wide, 1, 0xb98a66); p.Rect(x - wide / 2 + 4, y - 2, wide / 3, 1, 0x6b4c3a); break;
        case baDrift: for (int i = 0; i < wide; ++i) { const int h = 3 + R(1.6f * std::sin(i * 0.31f) + 1.2f * std::sin(i * 0.13f + 1)); p.Rect(x - wide / 2 + i, y - h, 1, h, i % 7 < 4 ? 0x9c8f82 : 0x877a6e); p.Dot(x - wide / 2 + i, y - h, 0xc2b6a6); } break;
        case baBrass: p.Rect(x - wide / 3, y - 2, wide * 2 / 3, 2, 0x8a5f2c); p.Rect(x - wide / 4, y - 4, wide / 2, 2, 0xb98238); p.Rect(x - wide / 6, y - 6, wide / 3, 2, 0xe0b468); break;
        case baStone: for (int j = 0; j < 6; ++j) { const int w = wide / 2 - (j < 5 ? j / 2 : 4); p.Rect(x - w, y - 1 - j, 2 * w, 1, j == 5 ? 0xa49daa : j & 1 ? 0x77707a : 0x6b6470); } p.Dot(x - wide / 4, y - 3, 0x55664c); p.Dot(x - wide / 4 + 1, y - 3, 0x55664c); break;
        default: p.Rect(x - wide / 2, y - 6, wide, 6, 0x2f2a34); p.Rect(x - wide / 2, y - 7, wide, 1, kWarm); p.Rect(x - wide / 2, y - 1, wide, 1, 0x17151d); for (int j = 0; j < half * 2 + 6; ++j) { const int w = wide / 2 - 1 + j / 5, Y = y - 8 - j; if (Y >= 0) for (int i = -w; i <= w; ++i) if (x + i >= 0 && x + i < p.w) { uint32_t& o = p.data[Y * p.w + x + i]; o = Tint(o & 0xffffff, kWarm, 0.2f * (1 - j / (half * 2 + 6))) | kInk; } } break;
    }
    p.Rect(x, cy, 1, y - foot - cy, 0xb98238); p.Rect(x - 1, y - foot - 1, 3, 1, 0xe0b468);
    // the body: turned about its stick, so it grows narrow and wide again; behind it, a little to the side, its other flank
    const fl squeeze = std::max(0.1f, std::fabs(c)), stretch = k.flaw == flLong ? 0.55f : 1; const bool back = c < 0; const int hw = std::min(80, R((n * 0.5f + 5) * squeeze / (k.flaw == flLong ? 0.8f : 1)) + 1), hh = R(half) + 6, thick = R(side * std::min(4.0f, high * 0.16f)); int first = y;
    // Column by column: what a place along the body asks for is reckoned once for all rows, in whole numbers of a 65536th, and most places that are looked at are empty.
    const auto at = [](fl a) { return static_cast<int32_t>(std::floor(a * 65536 + 0.5f)); }; const int32_t up = at(sa / stretch), across = at(ca / stretch) * (k.flaw == flUpside ? -1 : 1); const bool lit = k.stuff != suPaint || k.flaw == flPip;
    for (int pass = thick ? 0 : 1; pass < 2; ++pass) for (int u = -hw; u <= hw; ++u) {
        const int X = x + u + (pass ? 0 : thick); if (X < 0 || X >= p.w) continue; fl q = u / squeeze * (back ? -1 : 1); if (k.flaw == flLong) q *= 0.8f; const fl bend = k.pose == moTurn ? (q * q / (n * 0.5f) - n * 0.12f) * 0.42f : 0; const int32_t qx = at(q * ca + bend * sa), qy = at(-q * sa + bend * ca) * (k.flaw == flUpside ? -1 : 1), cut = at(-n * 0.02f);
        for (int v = std::max(-hh, -cy); v <= hh && cy + v < p.h; ++v) {
        const int Y = cy + v; int32_t sx = qx + up * v; const int32_t sy = qy + across * v; if (k.flaw == flTwice) sx = std::abs(sx); if (k.flaw == flHalf && sx < cut) continue;
        const int ix = kPW / 2 + ((sx + 32768) >> 16), iy = kPH / 2 + ((sy + 32768) >> 16); if (ix < 0 || iy < 0 || ix >= kPW || iy >= kPH) continue; uint32_t o; if (few) { const int c = few->at[iy * kPW + ix]; if (!c) continue; o = few->Shade(c); } else if (!(o = large.data[iy * kPW + ix])) continue; o &= 0xffffff; const fl l = lit ? ((o >> 16 & 255) * 3 + (o >> 8 & 255) * 6 + (o & 255)) / 2550.0f : 0;
        if (k.stuff == suPlaster) o = Tint(0x8f8a88, 0xfaf6ee, Sat(0.25f + l * 1.1f)); else if (k.stuff == suBronze) o = l < 0.45f ? Tint(0x33251c, 0x8a5f2c, l / 0.45f) : Tint(0x8a5f2c, 0xf0cc88, (l - 0.45f) / 0.5f); else if (k.stuff == suGlass) { const uint32_t under = p.data[Y * p.w + X] & 0xffffff; o = Tint(Tint(0x3f7f88, 0xd8f4ee, Sat(l * 1.1f)), under, 0.35f); if ((ix + iy + static_cast<int>(t * 7)) % 41 == 0) o = 0xffffff; }
        if (k.flaw == flPip && l > 0.2f) { static constexpr uint32_t pip[5] = {0xc46a5e, 0xdda54c, 0x8fa060, 0x5f9c9a, 0x8b7192}; o = Tint(o, pip[(ix / 6 + 40) % 5], 0.75f); }
        if (!pass) o = Tint(o, 0x17131a, 0.55f); else if (squeeze < 0.95f) o = Tint(o, side * (back ? -1 : 1) > 0 ? 0x17131a : 0xfff6e0, 0.18f * std::fabs(side)); p.data[Y * p.w + X] = o | kInk; first = std::min(first, Y);
        }
    }
    return first;
}

// ---- the page: the shelves, the order, the first look, and the thing itself, which turns ----
namespace {
class ModelPage final : public Page {
public:
    explicit ModelPage(App& a) : Page(a) {}
    void Enter() override { t_ = 0; mode_ = aShelf; g.Tune(1); if (g.before == pgFilm && show_ >= 0) { mode_ = aFirst; g.Sound("page"); return; } for (int i = 0; i < kMostModels; ++i) if (PhaseOf(g.w.s.models[i]) == mpShow) { at_ = i; break; } }
    void Step(const Keys& k) override {
        World& w = g.w; t_ += kDt; no_ = std::max(0.0f, no_ - kDt); turn_ += (std::fabs(k.tilt_x) > 0.15f ? k.tilt_x * 4.5f : 0.7f) * kDt; const int dx = (k.right || k.wheel > 0) - (k.left || k.wheel < 0), dy = k.down - k.up; auto page = [&](Mode m) { mode_ = m; t_ = 0; g.Sound("page"); };
        switch (mode_) {
            case aShelf: {
                const int was = at_; at_ = (at_ + dx + dy * kCols + kMostModels) % kMostModels; if (at_ != was) g.Sound("tick"); if (k.b) { g.Sound("door"); g.Go(pgHarbour); return; } if (!k.a || t_ < 0.2f) return; Model& m = w.s.models[at_];
                switch (PhaseOf(m)) { case mpFree: if (Pick(0)) page(aPick); else g.Sound("nope"); break; case mpWork: g.Sound("nope"); no_ = 1.5f; break; case mpShow: show_ = at_; if (!g.Reel(fiAtelier, m.fish, pgModel)) page(aFirst); break; default: turn_ = 0; page(aLook); break; } break;
            }
            case aPick: { if (k.b) { page(aShelf); return; } if (dx || dy) { if (!Pick(dy ? dy * 12 : dx)) g.Sound("nope"); else g.Sound("tick"); } if (k.a && t_ > 0.2f) { row_ = 0; page(aMake); g.Tune(1); } break; }
            case aMake: {
                if (k.b) { page(aPick); return; } if (dy) row_ = (row_ + dy + 3) % 3, g.Sound("tick"); if (dx) { uint8_t& v = row_ == 0 ? look_.pose : row_ == 1 ? look_.base : look_.stuff; const int of = row_ == 0 ? static_cast<int>(kPoses) : row_ == 1 ? static_cast<int>(kBases) : static_cast<int>(kStuffs); v = static_cast<uint8_t>((v + dx + of) % of); g.Sound("wheel", 5); }
                if (k.a && t_ > 0.2f) Order_(); break;
            }
            case aFirst: {
                Model& m = w.s.models[show_]; ModelLook l = LookOf(m); if (t_ < 0.6f) return; if (k.a || (k.b && !l.flaw)) { if (l.flaw) { const int back = ModelPrice(m.fish, m.mm10, l) * 2 / 5; w.Earn(back); g.Toast(g.T("Jules gives some of it back", "于勒退了一部分钱")); } SetPhase(&m, mpStands); Done(); page(aLook); at_ = show_; turn_ = 0; show_ = -1; return; }
                if (k.b) { l.flaw = flNone; SetLook(&m, l); SetPhase(&m, mpWork); m.day = static_cast<uint16_t>(w.s.day + 1); g.Toast(g.T("Come back tomorrow", "请明天再来")); g.Dirty(); show_ = -1; page(aShelf); } break;
            }
            case aLook: {
                Model& m = w.s.models[at_]; if (k.b) { page(aShelf); return; } if (dx) { for (int i = 0; i < kMostModels; ++i) { at_ = (at_ + dx + kMostModels) % kMostModels; if (PhaseOf(w.s.models[at_]) == mpStands) break; } turn_ = 0; page(aLook); return; }
                if (k.select) { page(aAway); return; } if (k.a && t_ > 0.3f) { char b[200]; ModelAddress(w, m, g.zh, b, sizeof b); if (MakeCode(b, &code_)) { g.Sound("stamp"); g.Feel(fThud); page(aCode); } } break;
            }
            case aAway: if (k.a && t_ > 0.3f) { w.s.models[at_] = Model{}; g.Dirty(); page(aShelf); } else if (k.b) page(aLook); break;
            default: if ((k.a || k.b) && t_ > 0.2f) page(aLook); break;
        }
    }
    void Draw(Pen& p) override {
        const World& w = g.w; const bool zh = g.zh; char b[90]; switch (mode_) {
            case aShelf: {
                p.Rect(0, 0, 160, 86, 0x3a2e2c); for (int j = 0; j < 86; j += 9) p.Rect(0, j, 160, 1, 0x32272a); Say(p, g.T("Models", "模型"), 6, 13, kCardWhite); std::snprintf(b, sizeof b, "%d/%d", ModelsStanding(w.s), kMostModels); Tiny(p, b, 154 - TinyWidth(b), 5, kPale); const int from = at_ / (kCols * 2) * 2;
                for (int r = 0; r < 2; ++r) { const int y = 42 + r * 28; p.Rect(4, y, 152, 3, 0x8a6248); p.Rect(4, y, 152, 1, 0xb98a66); p.Rect(4, y + 3, 152, 1, 0x211b22); for (int c = 0; c < kCols; ++c) {
                    const int i = (from + r) * kCols + c, x = 20 + c * 30; const Model& m = w.s.models[i]; const bool on = i == at_; if (on) p.Rect(x - 14, y - 26, 29, 26, 0x4c3d3a);
                    switch (PhaseOf(m)) { case mpFree: if (on) { p.Rect(x - 4, y - 12, 9, 1, kPale); p.Rect(x, y - 16, 1, 9, kPale); } else p.Rect(x - 6, y - 1, 13, 1, 0x6b4c3a); break; case mpWork: case mpShow: for (int j = 0; j < 15; ++j) p.Rect(x - 4 - j / 2, y - 16 + j, 9 + j / 2 * 2, 1, j % 5 == 4 ? 0xb9ad9a : 0xd9cdb8); if (PhaseOf(m) == mpShow) p.Rect(x - 1, y - 24 + (static_cast<int>(g.t * 3) & 1), 3, 4, kWarm), p.Rect(x - 1, y - 19 + (static_cast<int>(g.t * 3) & 1), 3, 1, kWarm); break; default: Small_(p, m, x, y); break; }
                    if (on) p.Box(x - 15, y - 27, 31, 28, kWarm);
                } }
                const Model& m = w.s.models[at_]; const int ph = PhaseOf(m); const char* s = b; if (ph == mpFree) s = g.T("Order a model", "订做一件"); else if (ph == mpWork) std::snprintf(b, sizeof b, zh ? "还要 %d 天" : "%d more days", std::max(1, m.day - w.s.day)); else if (ph == mpShow) s = g.T("Jules would like you to look", "于勒请你看看"); else std::snprintf(b, sizeof b, "%s", FishName(m.fish, zh));
                p.Rect(0, 74, 160, 12, 0x241c20); Say(p, s, 80, 84, no_ > 0 ? kWarm : kCardWhite, Align::kCenter); for (int i = 0; i < kMostModels / (kCols * 2); ++i) p.Rect(150 + i * 4, 79, 2, 2, i == from / 2 ? kWarm : 0x7a655c); return;
            }
            case aPick: {
                Wall(p); Sheet(p, 6, 5, 148, 58, true); DrawPlate(p, fish_, 80, 34); p.Rect(0, 66, 160, 20, 0x241c20); Say(p, FishName(fish_, zh), 6, 80, kCardWhite); Long(b, sizeof b, w.s.best[fish_], zh); Say(p, b, 142, 80, kPale, Align::kRight); DrawSign(p, Mark::kA, 146, 70, 0); for (int s = 0; s < 2; ++s) for (int i = 0; i < 4; ++i) p.Rect(s ? 150 - i : 9 + i, 33 - i, 1, 2 * i + 1, 0x9b8d86); return;
            }
            case aMake: {
                Wall(p); Bench(p, 0, 74, 60); DrawModel(p, fish_, Size(fish_, 70, 34), look_, 38, 60, turn_, g.t); const char* v[3] = {PoseName(look_.pose, zh), BaseName(look_.base, zh), StuffName(look_.stuff, zh)}; for (int i = 0; i < 3; ++i) { const int y = 6 + i * 17; const bool on = i == row_; p.Rect(80, y, 77, 14, on ? kPaper : 0x4c3d3a); Say(p, v[i], 118, y + 11, on ? kPaperInk : kPale, Align::kCenter); if (on) for (int s = 0; s < 2; ++s) for (int q = 0; q < 3; ++q) p.Rect(s ? 153 - q : 83 + q, y + 7 - q, 1, 2 * q + 1, kBerryC); }
                const int price = ModelPrice(fish_, w.s.best[fish_], look_), days = ModelDays(fish_, w.s.best[fish_], look_); p.Rect(0, 66, 160, 20, 0x241c20); std::snprintf(b, sizeof b, zh ? "%d 天" : days == 1 ? "%d day" : "%d days", days); Say(p, b, 6, 80, kPale); Money(p, price, 120, 72, no_ > 0 ? kSignal : w.s.stamps >= static_cast<uint32_t>(price) ? kCardWhite : kDim); DrawSign(p, Mark::kA, 146, 70, 0); if (kFish[fish_].guard) Say(p, g.T("From a photo", "照片制作"), 83, 80, kDim, Align::kRight); return;
            }
            case aFirst: { const Model& m = w.s.models[std::max(0, show_)]; const ModelLook l = LookOf(m); Wall(p); Bench(p, 0, 108, 56); DrawModel(p, m.fish, Size(m.fish, 88, 36), l, 54, 56, turn_, g.t); Somebody(p, kJules, 136, 57, g.t, -1); Sheet(p, 3, 59, 154, 25); SayWrap(p, FlawSay(l.flaw, zh), 8, 70, l.flaw ? 100 : 130, 2, kPaperInk, 0, 11); if (l.flaw) { Tag(p, Mark::kA, g.T("Keep", "留下"), 143, 60, false, true, kPaperInk, 0); Tag(p, Mark::kB, g.T("Again", "重做"), 143, 72, false, true, kFaint, 0); } else DrawSign(p, Mark::kA, 144, 66, 0); return; }
            case aLook: case aAway: {
                const Model& m = w.s.models[at_]; const ModelLook l = LookOf(m); p.Rect(0, 0, 160, 86, 0x1c1820); for (int r = 62; r > 20; r -= 10) for (int y = -r * 2 / 3; y <= r * 2 / 3; ++y) { const int Y = 36 + y, wd = R(std::sqrt(std::max(0.0f, 1.0f - y * y * 2.25f / (r * r))) * r * 1.25f); if (Y >= 0 && Y < 66) p.Rect(80 - wd, Y, 2 * wd, 1, Tint(0x1c1820, 0x5a4a44, (72 - r) / 62.0f)); } p.Rect(0, 62, 160, 24, 0x2b2228); p.Rect(0, 62, 160, 1, 0x5a4a44);
                DrawModel(p, m.fish, Size(m.fish, 112, 44), l, 80, 62, turn_, g.t); Say(p, FishName(m.fish, zh), 6, 73, kCardWhite); std::snprintf(b, sizeof b, zh ? "%s，%s" : "%s, %s", StuffName(l.stuff, zh), l.flaw ? g.T("a first try", "第一次的作品") : BaseName(l.base, zh)); if (LettersWidth(b) < 118) Say(p, b, 6, 84, kDim); DrawSign(p, Mark::kA, 146, 68, 0);
                if (mode_ == aAway) { Panel(p, 22, 26, 116, 34); Say(p, g.T("Take it down?", "把它撤下来吗？"), 80, 39, kCardWhite, Align::kCenter); Tag(p, Mark::kB, g.T("Leave it", "留着"), 27, 46, false, false, kPale, 0); Tag(p, Mark::kA, g.T("Yes", "撤下"), 123, 46, false, true, kCardWhite, 0); } return;
            }
            default: DrawCodePage(p, g, code_, nullptr); return;
        }
    }
    Keys Play() override {
        Keys k; if (t_ < 1.1f) return k; t_ = 0.65f; const World& w = g.w; switch (mode_) {
            case aShelf: { int show = -1, room = -1, work = 0; for (int i = 0; i < kMostModels; ++i) { const int q = PhaseOf(w.s.models[i]); if (q == mpShow) show = i; if (q == mpFree && room < 0) room = i; work += q == mpWork; } const int want = show >= 0 ? show : w.s.stamps > 6000 && !work ? room : -1; if (want < 0 || tries_++ > 60) { tries_ = 0; k.b = true; } else if (want == at_) k.a = true; else k.right = true; break; }
            case aPick: if (g.Pick(5)) (g.Pick(2) ? k.right : k.down) = true; else k.a = true; break; case aMake: if (ModelPrice(fish_, w.s.best[fish_], look_) > static_cast<int>(w.s.stamps)) k.b = true; else if (g.Pick(3)) (g.Pick(2) ? k.right : k.down) = true; else k.a = true; break;
            case aFirst: (g.Pick(3) ? k.b : k.a) = true; break; default: k.b = true; break; } return k;
    }

private:
    enum Mode : uint8_t { aShelf, aPick, aMake, aFirst, aLook, aAway, aCode };
    static constexpr int kCols = 5;
    static int Size(int f, int most, int high) { int n = std::clamp(PixelsFor(kFish[f].to * 0.8f, most), most * 2 / 5, most); while (n > 14 && FishHeight(f, n) > high) n -= 2; return n; }
    static void Long(char* b, int size, int mm10, bool zh) { if (mm10 >= 1000) std::snprintf(b, size, zh ? "%d.%02d 米" : "%d.%02d m", mm10 / 1000, mm10 % 1000 / 10); else std::snprintf(b, size, zh ? "%d.%d 厘米" : "%d.%d cm", mm10 / 10, mm10 % 10); }
    void Wall(Pen& p) const { p.Rect(0, 0, 160, 86, 0x3a2e2c); for (int j = 0; j < 66; j += 9) p.Rect(0, j, 160, 1, 0x32272a); for (int i = 0; i < 6; ++i) p.Rect(90 + i * 11, 2, 1, 3 + i % 3 * 2, 0x5a4a44); }
    static void Bench(Pen& p, int x, int w, int y) { p.Rect(x, y, w, 3, 0x8a6a50); p.Rect(x, y, w, 1, 0xb98a66); p.Rect(x, y + 3, w, 8, 0x2b2228); }
    void DrawPlate(Pen& p, int f, int x, int y) const { Dress d; d.t = g.t; d.plate = true; DrawFish(p, f, x, y, Size(f, 104, 44), d); }
    void Small_(Pen& p, const Model& m, int x, int y) const { ModelLook k = LookOf(m); int n = 21; while (n > 9 && FishHeight(m.fish, n) > (k.pose == moLeap ? 7 : 12)) --n; k.pose = moSwim; const int f = k.flaw == flTiny ? n * 2 : n; DrawModel(p, m.fish, f, k, x, y, 0, g.t); }
    bool Pick(int by) {      // the next that has been caught; by 0: the one of last time, or the latest
        const auto& c = g.w.s.count; if (!by) { if (fish_ >= 0 && c[fish_]) return true; for (int i = 0; i < kMostFish; ++i) if (IsAnimal(i) && c[i] && (fish_ < 0 || g.w.s.first[i] >= g.w.s.first[fish_])) fish_ = i; return fish_ >= 0; }
        const int way = by > 0 ? 1 : -1; int left = std::abs(by), i = fish_; for (int n = 0; n < kMostFish * 2 && left; ++n) { i = (i + way + kMostFish) % kMostFish; if (IsAnimal(i) && c[i]) fish_ = i, --left; } return true;
    }
    void Order_() {
        World& w = g.w; const int mm10 = w.s.best[fish_], price = ModelPrice(fish_, mm10, look_); if (!w.Pay(static_cast<uint32_t>(price))) { no_ = 0.5f; g.Sound("nope"); g.Feel(fPeck); return; }
        Model& m = w.s.models[at_]; const uint32_t d = Dice(w.s.day * 31u + at_, w.s.seed ^ fish_); ModelLook l = look_; l.flaw = !ModelsStanding(w.s) || d % 100 < 38 ? static_cast<uint8_t>(1 + (d >> 8) % (kFlaws - 1)) : flNone; l.form = w.s.forms[fish_] >> oGolden & 1 ? oGolden : 0;      // the very first one is never right
        m.fish = static_cast<uint16_t>(fish_); m.mm10 = static_cast<uint16_t>(mm10); m.day = static_cast<uint16_t>(w.s.day + ModelDays(fish_, mm10, look_)); m.state = 0; SetLook(&m, l); SetPhase(&m, mpWork); g.Sound("coin", 6); g.Sound("built"); g.Feel(fThud); g.Dirty(); g.Save(); mode_ = aShelf; t_ = 0;
    }
    void Done() { g.Sound("fanfare"); g.Feel(fNew); g.w.Check(); g.Dirty(); g.Save(); }
    Mode mode_ = aShelf; int at_ = 0, fish_ = -1, row_ = 0, show_ = -1, tries_ = 0; ModelLook look_; fl t_ = 0, turn_ = 0, no_ = 0; Code code_;
};
}  // namespace
Page* NewModels(App& a) { return new ModelPage(a); }
}  // namespace games::tide
