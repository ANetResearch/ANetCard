#include "label.h"

#include "app.h"
#include "few.h"
#include "text.h"

namespace games::tide {
namespace {
constexpr int kLW = 32, kLH = 40;
bool Bit(const uint8_t* b, int i) { return b[i >> 3] >> (i & 7) & 1; }
}  // namespace

// The four of a water differ in what they ask for: a large one of the common kinds, a good one of the less common, a middling rare one, and one that is hardly ever seen.
// Which season asks for which, differs from water to water. No animal is on two labels of the same water, unless so few live there.
Label LabelAt(const World& w, int water, int season) {
    static constexpr struct { uint8_t from, to; fl size; } kAsk[4] = {{rCommon, rCommon, 0.68f}, {rUncommon, rUncommon, 0.55f}, {rUncommon, rRare, 0.42f}, {rRare, rVeryRare, 0}};
    if (!Complete()) return {};      // the old pier alone has no album to put them in
    int had[4] = {-1, -1, -1, -1}; const uint32_t own = Dice(static_cast<uint32_t>(water) * 131 + 7, w.s.seed); Label l;
    for (int q = 0; q <= season; ++q) {
        const auto& a = kAsk[(own + q) & 3]; int best = -1; uint32_t top = 0; int near = 99;
        for (int i = 0; i < kFishCount; ++i) {
            const Species& f = kFish[i]; if (!w.Lives(i, water) || f.rare == kLegend || !(f.seasons >> q & 1)) continue;
            int off = 0; const int g = w.GradeOf(i, water); off = g < a.from ? a.from - g : g > a.to ? g - a.to : 0; for (int k = 0; k < q; ++k) off += had[k] == i ? 5 : 0;
            const uint32_t d = Dice(static_cast<uint32_t>(i), own + q); if (off < near || (off == near && d > top)) near = off, top = d, best = i;
        }
        had[q] = best; if (q != season || best < 0) continue; const Species& f = kFish[best]; const int step = f.to >= 20 ? 10 : 1;
        const auto at = [&](fl u) { const int mm = static_cast<int>(std::ceil((f.from + (f.to - f.from) * u) * 10 / step)) * step; return std::min(mm, static_cast<int>(f.to * 10)); };
        l.fish = best; l.mm10 = a.size > 0 ? at(a.size) : 0; l.gilt = at(0.88f);
    }
    return l;
}
Label LabelNow(const World& w) {
    static int water_ = -1;
    static Label l; static uint32_t seed = 0; static unsigned turn = 0; if (turn != ContentTurn()) turn = ContentTurn(), water_ = -1; static int season = -1; const int a = w.Now(), b = w.SeasonNow();
    if (a != water_ || b != season || seed != w.s.seed) water_ = a, season = b, seed = w.s.seed, l = LabelAt(w, a, b); return l;
}
bool HasLabel(const Saved& s, int label, bool gilt) { return Bit(gilt ? s.gilts : s.labels, label); }
int LabelsOf(const Saved& s, bool gilt) { int n = 0; for (int i = 0; i < kWaterCount * 4; ++i) n += HasLabel(s, i, gilt); return n; }
int LabelOpen(const World& w, int water) { const int i = water * 4 + w.SeasonAt(water); return !HasLabel(w.s, i) ? 2 : !HasLabel(w.s, i, true) ? 1 : 0; }
int GiveLabel(World* w, int fish, int mm10) {
    const Label l = LabelNow(*w); if (l.fish != fish || mm10 < l.mm10) return 0; const int i = w->Now() * 4 + w->SeasonNow(); int got = 0;
    if (!HasLabel(w->s, i)) w->s.labels[i >> 3] |= 1 << (i & 7), got |= 1; if (mm10 >= l.gilt && !HasLabel(w->s, i, true)) w->s.gilts[i >> 3] |= 1 << (i & 7), got |= 2; return got;
}
static void Print(Pen& p, const World& w, int water, int season, int x, int y) {
    static constexpr uint32_t kGround[4] = {0x8f9f78, 0x5f8a90, 0xb0764c, 0x565b7c}, kDisc[4] = {0xe8d9b0, 0xf0dfae, 0xf0d2a0, 0xd8dce4};
    const int i = water * 4 + season; const bool has = HasLabel(w.s, i), gilt = HasLabel(w.s, i, true); const Label l = LabelAt(w, water, season); if (l.fish < 0) return;
    Pen& s = Spare<6280>(kLW - 6, 22); s.Clear(); int n = kLW - 8; while (n > 12 && FishHeight(l.fish, n) > 18) n -= 2; Dress d; d.t = 0.4f; d.form = 0; d.shade = !has; d.veil = has ? 0 : 0xc9b9a0; d.dark = 0; DrawFish(s, l.fish, s.w / 2, 11, n, d);
    if (!has) { for (int k = 0; k < kLW; k += 2) p.Dot(x + k, y, kFaint), p.Dot(x + k, y + kLH - 1, kFaint); for (int k = 0; k < kLH; k += 2) p.Dot(x, y + k, kFaint), p.Dot(x + kLW - 1, y + k, kFaint); }
    else {
        p.Rect(x + 1, y + 1, kLW, kLH, 0xc9b9a0); p.Rect(x, y, kLW, kLH, 0xf8f0de); if (gilt) p.Box(x, y, kLW, kLH, kHoneyC), p.Box(x + 1, y + 1, kLW - 2, kLH - 2, 0xf3d58a);
        const uint32_t g = Tint(kGround[season], 0x2b2430, (Dice(water, 5) & 3) * 0.05f); p.Rect(x + 2, y + 2, kLW - 4, kLH - 4, g);
        for (int v = -9; v <= 9; ++v) { const int q = static_cast<int>(std::sqrt(90.0f - v * v)); p.Rect(x + 16 - q, y + 14 + v, 2 * q, 1, kDisc[season]); }      // a sun, a moon: something round behind the animal, as on all matchboxes
        for (int k = 0; k < 3; ++k) for (int u = 2; u < kLW - 2; ++u) if ((u + k * 3 + water) % 6 < 4 - k) p.Dot(x + u, y + 24 + k * 2, kDisc[season]);
        p.Rect(x + 2, y + 30, kLW - 4, 8, 0xf8f0de); char b[8]; std::snprintf(b, sizeof b, "%d", i + 1); Tiny(p, b, x + 16 - TinyWidth(b) / 2, y + 31, Tint(g, 0x2b2430, 0.4f));
    }
    for (int v = 0; v < s.h; ++v) for (int u = 0; u < s.w; ++u) if (const uint32_t c = s.data[v * s.w + u]) p.Dot(x + 3 + u, y + 3 + v, c & 0xffffff);
}
// An animal costs milliseconds; the last four labels are therefore kept, as many as the page of the log book shows.
#if TIDE_POCKET
void DrawLabel(Pen& p, const World& w, int water, int season, int x, int y) { Print(p, w, water, season, x, y); }      // painted each time: there is no memory to keep them in
#else
void DrawLabel(Pen& p, const World& w, int water, int season, int x, int y) {
    constexpr int W = kLW + 1, H = kLH + 1; struct Kept { uint32_t seed = 0; int key = -1; Few few{W, H}; }; static Kept kept[4]; static int next = 0;
    const int i = water * 4 + season, key = i * 4 + HasLabel(w.s, i) + HasLabel(w.s, i, true) * 2; Kept* k = nullptr; for (Kept& q : kept) if (q.key == key && q.seed == w.s.seed) k = &q;
    if (!k) { static Pen one(W, H); one.Clear(); Print(one, w, water, season, 0, 0); k = &kept[next]; next = (next + 1) & 3; k->key = key; k->seed = w.s.seed; k->few.Take(one); }
    for (int v = 0; v < H; ++v) for (int u = 0; u < W; ++u) if (const int c = k->few.at[v * W + u]) p.Dot(x + u, y + v, k->few.Shade(c) & 0xffffff);
}
#endif
}  // namespace games::tide
