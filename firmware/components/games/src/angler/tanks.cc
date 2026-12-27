// The tanks in the tower: what swims in them, how one arranges them, the tanks of friends that one may look into, and the evening with visitors.
#include <cstdio>

#include "app.h"
#include "few.h"
#include "text.h"
#include "model.h"

namespace games::tide {
namespace {
// Pictures of swimming animals, kept and only now and then made anew: an animal costs milliseconds, its picture costs nothing.
#if TIDE_POCKET      // fourteen of them would take more than there is: the few that one sees are painted each time
struct Shoal { void Swim(Pen& p, int key, int fish, int n, fl x, fl y, int face, fl t, int, int, int, int, uint32_t veil, fl dark, bool still, int form) { Dress d; d.t = still ? 0.3f + key * 0.4f : t + key * 0.7f; d.veil = veil; d.dark = dark; d.form = form; d.face = face; if (x + n / 2 > 0 && x - n / 2 < p.w) DrawFish(p, fish, x, y, n, d); } };
#else
class Shoal {
public:
    static constexpr int kSlots = 14, kW = 72, kH = 46;
    void Swim(Pen& p, int key, int fish, int n, fl x, fl y, int face, fl t, int x0, int y0, int x1, int y1, uint32_t veil, fl dark, bool still, int form) {
        if (t != now_) now_ = t, made_ = 0; Slot* s = nullptr; for (Slot& q : slots_) if (q.key == key && q.fish == fish && q.n == n) { s = &q; break; }
        const bool fresh = !s; if (!s) { if (made_ >= 3 && !still) return; s = &slots_[0]; for (Slot& q : slots_) if (q.used < s->used) s = &q; s->key = key; s->fish = fish; s->n = n; if (!s->few) s->few = std::make_unique<Few>(kW, kH); s->drawn = -9; }
        s->used = ++clock_; if (fresh || still || (made_ < 1 && t - s->drawn > 0.09f) || t < s->drawn) { ++made_; s->drawn = t; static Pen pen(kW, kH); pen.Clear(); Dress d; d.t = still ? 0.3f + key * 0.4f : t + key * 0.7f; d.veil = veil; d.dark = dark; d.edge = true; d.form = form; DrawFish(pen, fish, kW / 2, kH / 2, n, d); s->few->Take(pen); }
        const int X = R(x) - kW / 2, Y = R(y) - kH / 2; for (int v = std::max(0, y0 - Y); v < std::min(kH, y1 - Y); ++v) { const uint8_t* a = s->few->at.get() + v * kW; for (int u = 0; u < kW; ++u) { const int q = X + (face > 0 ? u : kW - 1 - u); if (a[u] && q >= x0 && q < x1 && q >= 0 && q < p.w && Y + v >= 0 && Y + v < p.h) p.data[(Y + v) * p.w + q] = s->few->Shade(a[u]); } }
    }
private:
    struct Slot { int key = -1, fish = -1, n = 0; uint32_t used = 0; fl drawn = -9; std::unique_ptr<Few> few; };
    Slot slots_[kSlots]; uint32_t clock_ = 0; fl now_ = -1; int made_ = 0;
};
#endif
Shoal& Fish_() { static Shoal s; return s; }

constexpr int kFriends = 3, kFriend = 100;      // tanks from kFriend on belong to somebody else
const int kFriendWho[kFriends] = {kDou, kHenrietta, kKeeper};
bool FriendOpen(const World& w, int k) { return k == 0 ? w.Told_(4) : k == 1 ? w.s.lights & 1 : (w.s.lights & (w.s.lights - 1)) != 0; }
int FriendFish(const World& w, int k, int i) {      // the same all day long
    static constexpr int many[kFriends] = {2, 4, 5}; if (i >= many[k]) return -1; uint32_t d = Dice(w.s.day / (k == 0 ? 3 : 1) + 11 * k, i + 40 * k);
    for (int t = 0; t < 200; ++t, d = Dice(d, t)) { const int f = d % kFishCount; const Species& s = kFish[f]; if (s.to > 60 || s.rare == kLegend) continue; if (k == 0 ? s.rare == kCommon && s.to < 30 : k == 1 ? s.rare >= kUncommon && w.s.count[f] : s.rare >= kRare && !w.s.count[f]) return f; } return k == 1 ? -1 : static_cast<int>(d % 20);
}
struct Kind { uint32_t top, low, sand, weed, stone; };
constexpr Kind kKinds[4] = {{0x3f7d84, 0x255560, 0xc9b48a, 0x7c9559, 0xa58a78}, {0x54705e, 0x2c4238, 0x6f6350, 0x66803f, 0x7c7468}, {0x31507c, 0x1a2c50, 0x8b929c, 0x55704c, 0x5c6470}, {0x1d1b30, 0x0e0d18, 0x2c2836, 0x46526a, 0x3c3748}};
fl Hop(fl v) { v = std::fmod(v, 2.0f); if (v < 0) v += 2; return v < 1 ? v : 2 - v; }
}  // namespace

void DrawTank(Pen& p, App& g, int tank, int x, int y, int w, int h, fl t, bool plain) {
    const World& W = g.w; const bool guest = tank >= kFriend; const Kind& k = kKinds[guest ? (tank == kFriend ? 1 : tank == kFriend + 1 ? 2 : 3) : W.s.sand[tank] & 3]; const int x1 = x + w, y1 = y + h, bed = y1 - 6;
    if (x1 < 0 || x > p.w) return;
    for (int j = y; j < y1; ++j) p.Rect(x, j, w, 1, Tint(k.top, k.low, static_cast<fl>(j - y) / h)); for (int j = 1; j < h - 8; ++j) for (int s = 0; s < 3; ++s) { const int u = x + (s * w / 3 + j / 3 + 6), wide = 5 + s; for (int i = 0; i < wide; ++i) if (((u + i + j) & 1) && u + i < x1 && u + i >= 0 && u + i < p.w) { uint32_t& d = p.data[(y + j) * p.w + u + i]; d = Tint(d & 0xffffff, kWarm, 0.10f * (1 - static_cast<fl>(j) / h)) | kInk; } }
    for (int i = 0; i < w; ++i) { const int q = R(std::sin((i + tank * 9) * 0.21f) * 1.3f); p.Rect(x + i, bed - q, 1, y1 - bed + q, k.sand); if (Dice(i, tank) % 7 == 0) p.Dot(x + i, bed + 2 + Dice(i, 3) % 3, Tint(k.sand, 0x17151d, 0.25f)); if (Dice(i, tank + 5) % 5 == 0) p.Dot(x + i, bed - q, Tint(k.sand, 0xffffff, 0.3f)); }
    for (int i = 0; i < w / 14; ++i) { const uint32_t d = Dice(i, tank * 3 + (guest ? 50 : W.s.sand[tank])); const int u = x + 5 + i * 14 + d % 7, high = 5 + (d >> 5) % (h / 3); if (d >> 11 & 1) for (int s = 0; s < 3; ++s) for (int j = 0; j < high - s * 2; ++j) { const int q = u + (s - 1) * 2 + R(std::sin(t * 1.1f + i + j * 0.3f) * j * 0.1f); if (q > x && q < x1) p.Dot(q, bed - j, s == 1 ? k.weed : Tint(k.weed, k.low, 0.3f)); } else { const int r = 2 + (d >> 13) % 4; for (int j = 0; j < r; ++j) p.Rect(u - r + j / 2, bed - j, std::min(2 * r - j, x1 - u + r), 1, j == r - 1 ? Tint(k.stone, 0xffffff, 0.15f) : k.stone); } }
    if (!guest) for (int i = 0; i < 2; ++i) if (W.s.decor[tank][i]) { const Art& a = kFinds[W.s.decor[tank][i] - 1].art; DrawFind(p, W.s.decor[tank][i] - 1, i ? x1 - 5 - a.w / 2 : x + 5 + a.w / 2, bed + 1 - a.h / 2); }
    for (int i = 0; i < 3; ++i) { const fl q = std::fmod(t * 0.45f + i * 0.37f, 1.0f); p.Dot(x + w * 3 / 4 + R(std::sin(t * 3 + i * 2) * 1.5f), bed - 2 - R(q * (h - 9)), 0xcfe0e4); }
    int n = 0; const int pets = guest ? kPerTank : kMostPets; for (int i = 0; i < pets && n < kPerTank; ++i) {
        int fish, mm, form = 0; if (guest) { fish = FriendFish(W, tank - kFriend, i); if (fish < 0) break; mm = kFish[fish].from * 5 + kFish[fish].to * 5; } else { const Pet& q = W.s.pets[i]; if (q.fish == kNoFish || q.tank != tank) continue; fish = q.fish; mm = q.mm10; form = q.form; }
        const Species& s = kFish[fish]; const int room = guest ? 60 : World::TankMost(tank); int len = std::clamp(R(mm * 0.1f * w * (room <= 60 ? 0.0034f : room <= 150 ? 0.0022f : 0.0015f)), 5, std::min(66, w * 6 / 10)); while (len > 5 && FishHeight(fish, len) > h * 6 / 10) --len; const int fh = FishHeight(fish, len) / 2 + 1; const int key = tank * 64 + i;
        const uint32_t d = Dice(key, fish); const fl span = std::max(1, w - len - 2), v = (0.035f + (d & 15) * 0.0035f) * (s.fight == gRun ? 1.7f : s.fight == gDrift ? 0.45f : s.fight == gSulk ? 0.3f : 1) * 60 / std::max(30, w), ph = (d >> 4 & 255) / 128.0f + n * 0.41f; const fl u = Hop(t * v + ph); const int face = std::fmod(t * v + ph, 2.0f) < 1 ? 1 : -1; const bool low = s.layers == 4 || s.fight == gSulk, high = s.layers == 1;
        fl top = static_cast<fl>(y + fh + 3), bot = static_cast<fl>(bed - fh - 1); if (bot < top) bot = top; fl fy = Lerp(top, bot, low ? 0.94f : high ? 0.12f : Sat(0.14f + 0.72f * ((n * 0.38f + (d >> 12 & 7) * 0.05f) - static_cast<int>(n * 0.38f + (d >> 12 & 7) * 0.05f)))) + std::sin(t * 0.8f + n * 2) * 1.5f; fy = Sat(fy, top, bot);
        if (g.Fed(tank) > 0) fy = Lerp(fy, top + n * 2, Sat(g.Fed(tank) * 0.8f)); Fish_().Swim(p, key, fish, len, x + 1 + len * 0.5f + span * u, fy, face, t, x, y, x1, y1, k.low, 0.1f, plain, form); ++n;
    }
    if (g.Fed(tank) > 0) for (int i = 0; i < 12; ++i) { const fl q = std::fmod((3 - g.Fed(tank)) * 0.4f + (Dice(i, 4) & 63) / 64.0f, 1.0f); p.Dot(x + w / 4 + Dice(i, 6) % (w / 2) + R(std::sin(t * 2 + i)), y + 2 + R(q * h * 0.6f), i & 1 ? 0xc48464 : 0xecb68e); }
    p.Rect(x, y, w, 1, Tint(k.top, 0xffffff, 0.45f)); for (int j = 3; j < 12; ++j) { p.Dot(x + 3 + (12 - j) / 2, y + j, Tint(k.top, 0xffffff, 0.3f)); p.Dot(x + 6 + (12 - j) / 2, y + j, Tint(k.top, 0xffffff, 0.18f)); }
}
namespace {
void Hall(Pen& p, int cam, fl t) {      // inside the tower: panelling, a warm lamp here and there
    p.Rect(0, 0, 160, 86, 0x2f2531); for (int i = -1; i < 9; ++i) { const int u = i * 22 - cam % 22; p.Rect(u, 0, 1, 72, 0x281f2a); } p.Rect(0, 10, 160, 1, 0x46363f); p.Rect(0, 11, 160, 1, 0x231b25); p.Rect(0, 72, 160, 14, 0x5c4438); p.Rect(0, 72, 160, 1, 0x8a6a50); p.Rect(0, 76, 160, 1, 0x4c372e); p.Rect(0, 81, 160, 1, 0x4c372e); (void)t;
}
void Frame(Pen& p, int x, int y, int w, int h, bool on) { const uint32_t c = on ? 0xb98238 : 0x5a4640; p.Box(x - 1, y - 1, w + 2, h + 2, 0x17131a); p.Box(x - 2, y - 2, w + 4, h + 4, c); p.Rect(x - 3, y + h + 2, w + 6, 2, on ? 0x8a6248 : 0x4a3832); }

// ---- to look after them ----
class TanksPage final : public Page {
public:
    explicit TanksPage(App& a) : Page(a) {}
    enum Do : uint8_t { aFeed, aAdd, aFree, aLeft, aRight, aSand, aCard, aAll };
    static constexpr int kDo = kPocket ? aCard : aAll;      // no postcards in the pocket
    void Enter() override { t_ = 0; mode_ = 0; if (g.before != pgCard) { at_ = 0; do_ = g.w.s.hold_n ? aAdd : aFeed; } g.Tune(4); cam_ = static_cast<fl>(at_ * kStride); }
    void Step(const Keys& k) override {
        World& w = g.w; t_ += kDt; cam_ += (at_ * kStride - cam_) * std::min(1.0f, 9 * kDt); wave_ = std::max(0.0f, wave_ - kDt); const int most = Most();
        if (mode_ == 1) { const int n = w.s.hold_n; if (k.right || k.wheel > 0) pick_ = (pick_ + 1) % n, g.Sound("tick"); if (k.left || k.wheel < 0) pick_ = (pick_ + n - 1) % n, g.Sound("tick"); if (k.b) mode_ = 0; if (k.a) { if (w.ToTank(pick_, at_)) { g.Sound("splash"); g.Feel(fPeck); w.Check(); g.Dirty(); pick_ = std::min(pick_, std::max(0, w.s.hold_n - 1)); } else g.Sound("nope"); if (!w.s.hold_n || w.TankCount(at_) >= kPerTank) mode_ = 0, do_ = aFeed; } return; }
        if (mode_ == 2) { const int n = w.TankCount(at_); if (!n) { mode_ = 0; return; } pick_ %= n; if (k.right || k.wheel > 0) pick_ = (pick_ + 1) % n, g.Sound("tick"); if (k.left || k.wheel < 0) pick_ = (pick_ + n - 1) % n, g.Sound("tick"); if (k.b) mode_ = 0; if (k.a) { Pet& q = w.s.pets[w.PetAt(at_, pick_)]; w.Free(q.fish); q = Pet{}; g.Sound("splash"); g.Feel(fPeck); g.Dirty(); mode_ = 0; } return; }
        const int was = at_; if (k.right || k.wheel > 0) at_ = at_ + 1 > most ? -Friends() : at_ + 1; if (k.left || k.wheel < 0) at_ = at_ - 1 < -Friends() ? most : at_ - 1; if (was != at_) g.Sound("tick"); if (k.b) { g.Sound("door"); g.Go(pgHarbour); return; }
        if (at_ < 0) { if (k.a && wave_ <= 0) { wave_ = 1.6f; g.Sound("friend"); g.Feel(fHeart); } return; }
        if (at_ >= w.s.tanks) { if (k.a) { if (w.Pay(TankPrice(w.s.tanks))) { ++w.s.tanks; g.Sound("built"); g.Feel(fNew); w.Check(); g.Dirty(); g.Reel(fiNewtank, 0, pgTanks); } else g.Sound("nope"); } return; }
        if (k.down) do_ = (do_ + 1) % kDo, g.Sound("tick"); if (k.up) do_ = (do_ + kDo - 1) % kDo, g.Sound("tick"); if (!k.a || t_ < 0.2f) return;
        switch (do_) {
            case aFeed: if (!w.TankCount(at_)) { g.Sound("nope"); break; } w.Feed(at_); g.Feed(at_); g.Sound("bubbles"); g.Feel(fPeck); g.Dirty(); break;
            case aAdd: if (!w.s.hold_n || w.TankCount(at_) >= kPerTank) { g.Sound("nope"); break; } mode_ = 1; pick_ = Best(); g.Sound("page"); break;
            case aFree: if (!w.TankCount(at_)) { g.Sound("nope"); break; } mode_ = 2; pick_ = 0; g.Sound("page"); break;
            case aLeft: case aRight: { uint8_t& d = w.s.decor[at_][do_ == aRight]; int n = 0; do d = static_cast<uint8_t>((d + 1) % (kFindCount + 1)); while (d && !w.s.finds[d - 1] && ++n < 40); g.Sound(d ? "place" : "tick"); g.Dirty(); break; }
            case aSand: w.s.sand[at_] = (w.s.sand[at_] + 1) & 3; g.Sound("bubbles"); g.Dirty(); break;
            default: if (kPocket) break; g.card = {-1, 0, at_, w.s.minute, 0, 0, true}; g.Go(pgCard); break;
        }
    }
    void Draw(Pen& p) override {
        World& w = g.w; const bool zh = g.zh; char b[72]; const fl t = g.t; const int cam = R(cam_); Hall(p, cam, t);
        for (int i = std::max(-Friends(), at_ - 1); i <= std::min(Most(), at_ + 1); ++i) {
            const int x = 19 + i * kStride - cam; const bool on = i == at_; if (x > 160 || x + kWide < 0) continue; if (i >= w.s.tanks) { p.Rect(x, 14, kWide, kHigh, 0x231b25); Frame(p, x, 14, kWide, kHigh, on); for (int k = 0; k < 5; ++k) p.Line(x + 10 + k * 24, 14 + kHigh - 2, x + 22 + k * 24, 16, 0x2b222d); if (on) { Say(p, zh ? kTankWare[0].zh : kTankWare[0].en, 80, 38, kPale, Align::kCenter); const int price = TankPrice(w.s.tanks); Money(p, price, 92, 45, static_cast<int>(w.s.stamps) >= price ? kWarm : kDim); } continue; }
            DrawTank(p, g, i < 0 ? kFriend + (-i - 1) : i, x, 14, kWide, kHigh, t); Frame(p, x, 14, kWide, kHigh, on);
            if (i < 0) { for (int j = 0; j < kHigh; j += 2) for (int u = (j & 2) / 2; u < kWide; u += 6) if (x + u >= 0 && x + u < 160) p.Dot(x + u, 14 + j, 0x2a2734); }      // it comes by wire: fine lines
        }
        if (at_ < 0) { const int who = kFriendWho[-at_ - 1]; Somebody(p, who, 128, 70, t, -1, -1, wave_ > 0); if (wave_ > 0) for (int i = 0; i < 3; ++i) Heart(p, 116 + i * 8, 40 - R((1.6f - wave_) * 9) - i % 2 * 3, 0xd59aa0); std::snprintf(b, sizeof b, zh ? "%s的水缸" : who == kKeeper ? "%s's tank" : "%s's tank", zh ? kPeople[who].zh : kPeople[who].en); p.Rect(0, 72, 160, 14, kGlass); Tag(p, Mark::kA, g.T("Wave", "招手"), 146, 74, false, true, kCardWhite, 0); Say(p, b, 5, 83, kPale); Money(p, w.s.stamps, 157, 3, kPale); return; }
        Say(p, "", 0, 0, 0); p.Rect(0, 72, 160, 14, kGlass); if (at_ >= w.s.tanks) { Tag(p, Mark::kA, g.T("Buy", "购买"), 146, 74, false, true, kCardWhite, 0); Money(p, w.s.stamps, 60, 76, kPale); return; }
        if (mode_ == 1 && w.s.hold_n) { const Caught& c = w.s.hold[std::min<int>(pick_, w.s.hold_n - 1)]; p.Rect(0, 57, 160, 29, kGlass); p.Rect(0, 57, 160, 1, kGlass2); int len = 38; while (len > 14 && FishHeight(c.fish, len) > 22) len -= 2; DrawFish(p, c.fish, 24, 71, len, {}); Say(p, FishName(c.fish, zh), 48, 69, kCardWhite); if (c.mm10 <= World::TankMost(at_) * 10) Tag(p, Mark::kA, g.T("Put in", "放入"), 146, 73, false, true, kCardWhite, 0); else std::snprintf(b, sizeof b, zh ? "太长，至多 %d" : "%d cm at most", World::TankMost(at_)), Say(p, b, 157, 83, kHoneyC, Align::kRight); Tag(p, Mark::kB, "", 48, 73, false, false, kPale, 0); std::snprintf(b, sizeof b, "%d/%d", pick_ + 1, w.s.hold_n); Tiny(p, b, 62, 76, kDim); return; }
        if (mode_ == 2) { const int q = w.PetAt(at_, pick_); if (q >= 0) { const int f = w.s.pets[q].fish; p.Rect(0, 57, 160, 29, kGlass); p.Rect(0, 57, 160, 1, kGlass2); int len = 38; while (len > 14 && FishHeight(f, len) > 22) len -= 2; DrawFish(p, f, 24, 71, len, {}); Say(p, FishName(f, zh), 48, 69, kCardWhite); Tag(p, Mark::kA, g.T("Let go", "放走"), 146, 73, false, true, kCardWhite, 0); Tag(p, Mark::kB, "", 48, 73, false, false, kPale, 0); } return; }
        static constexpr const char* what[2][aAll] = {{"Feed", "Put a fish in", "Let one go", "Left corner", "Right corner", "Sand", "Postcard"}, {"喂食", "放一条鱼进来", "放走一条", "左边摆设", "右边摆设", "换底沙", "明信片"}}; const bool can = do_ == aAdd ? w.s.hold_n && w.TankCount(at_) < kPerTank : do_ == aFeed || do_ == aFree ? w.TankCount(at_) > 0 : true;
        DrawSign(p, Mark::kA, 4, 74, 0); Say(p, what[zh][do_], 17, 83, can ? kCardWhite : kDim); const int ux = 151; for (int i = 0; i < 3; ++i) { p.Rect(ux - i, 75 + i, 2 * i + 1, 1, kPale); p.Rect(ux - i, 83 - i, 2 * i + 1, 1, kPale); }
        std::snprintf(b, sizeof b, "%d/%d", w.TankCount(at_), kPerTank); Tiny(p, b, 5, 3, kPale); Heart(p, 28, 3, 0xd59aa0); std::snprintf(b, sizeof b, "%d", w.TankCharm(at_)); Tiny(p, b, 36, 3, kPale); std::snprintf(b, sizeof b, zh ? "%d 号水缸" : "Tank %d", at_ + 1); Say(p, b, 156, 10, kPale, Align::kRight);
    }
    Keys Play() override { Keys k; if (t_ < 0.4f) return k; t_ = 0.2f; World& w = g.w; if (mode_ == 1) { if (w.s.hold_n && w.s.hold[std::min<int>(pick_, w.s.hold_n - 1)].mm10 <= World::TankMost(at_) * 10) k.a = true; else if (++no_ > w.s.hold_n) no_ = 0, k.b = true; else k.right = true; return k; } if (mode_ == 2) { k.b = true; return k; } int free = -1; for (int i = 0; i < w.s.tanks; ++i) if (w.TankCount(i) < kPerTank) { free = i; break; }
        if (free >= 0 && w.s.hold_n && put_ < 3) { if (at_ != free) k.right = true; else if (do_ != aAdd) k.down = true; else k.a = true, ++put_; return k; } if (w.s.tanks < kMostTanks && static_cast<int>(w.s.stamps) > TankPrice(w.s.tanks) * 2 && free < 0) { if (at_ != w.s.tanks) k.right = true; else k.a = true; return k; }
        if (fed_ < w.s.tanks) { if (at_ != fed_) k.right = true; else if (do_ != aFeed) k.down = true; else k.a = true, ++fed_; return k; } fed_ = 0; put_ = 0; k.b = true; return k; }

private:
    static constexpr int kWide = 122, kHigh = 48, kStride = 134;
    int Friends() const { int n = 0; while (n < kFriends && FriendOpen(g.w, n)) ++n; return n; }
    int Most() const { return g.w.s.tanks < kMostTanks ? g.w.s.tanks : kMostTanks - 1; }
    int Best() const { const World& w = g.w; int at = 0; for (int i = 1; i < w.s.hold_n; ++i) if (w.Charm(w.s.hold[i].fish, w.s.hold[i].mm10) > w.Charm(w.s.hold[at].fish, w.s.hold[at].mm10)) at = i; return at; }
    int no_ = 0, at_ = 0, do_ = 0, mode_ = 0, pick_ = 0, put_ = 0, fed_ = 0; fl t_ = 0, cam_ = 0, wave_ = 0;
};

// ---- the evening: the tower is open. Everybody has a wish; one walks with them to the tank that has it ----
class EveningPage final : public Page {
public:
    explicit EveningPage(App& a) : Page(a) {}
    void Enter() override {
        World& w = g.w; t_ = 0; int charm = 0; tanks_ = 0; for (int i = 0; i < w.s.tanks; ++i) if (w.TankCount(i)) row_[tanks_++] = i, charm += w.TankCharm(i); models_ = ModelsStanding(w.s); total_ = std::clamp(3 + charm / 14 + models_ / 5, 3, 10); served_ = 0; pay_ = hearts_ = 0; shown_ = 0; streak_ = 0; x_ = 40; cam_ = 0; end_ = false; Next(); g.Tune(4); g.Sound("door");
    }
    void Step(const Keys& k) override {
        World& w = g.w; t_ += kDt; say_t_ = std::max(0.0f, say_t_ - kDt); burst_ = std::max(0.0f, burst_ - kDt); if (shown_ < pay_ && (roll_ += kDt) > 0.05f) { roll_ = 0; ++shown_; g.Sound("coin", std::min(9, shown_ / 4)); }
        if (end_) { if (t_ > 0.8f && k.a && shown_ >= pay_) { w.s.opened = 1; w.s.minute = std::max<uint16_t>(w.s.minute, 21 * 60); w.Check(); g.Dirty(); g.Save(); g.Go(pgHarbour); } return; }
        const int right = tanks_ * kStride + 26; const fl was = x_; fl v = 0; if (k.hleft) v = -1; if (k.hright) v = 1; if (k.wheel) goal_ = Sat(static_cast<fl>(Tank(Front() + (k.wheel > 0 ? 1 : -1))), 30, right - 20.0f); if (v) goal_ = -1; else if (goal_ >= 0) { if (std::fabs(goal_ - x_) < 2) goal_ = -1; else v = goal_ > x_ ? 1 : -1; }
        run_ = v ? std::min(1.0f, run_ + kDt * 3) : 0; x_ = Sat(x_ + v * (56 + 50 * run_) * kDt, 14, right - 10.0f); if (v) face_ = v > 0 ? 1 : -1; moving_ = std::fabs(x_ - was) > 0.1f; cam_ += (Sat(x_ - 80, 0, std::max(0, right - 160)) - cam_) * std::min(1.0f, 6 * kDt);
        const fl to = state_ == 2 ? -20 : x_ - face_ * 21; const fl gv = Sat(to - gx_, -1, 1) * (state_ == 2 ? 74 : 96) * kDt; gmove_ = std::fabs(to - gx_) > 1.5f; if (gmove_) gx_ += gv, gface_ = gv > 0 ? 1 : -1; else gface_ = Front() >= 0 && std::fabs(Tank(Front()) - gx_) > 4 ? (Tank(Front()) > gx_ ? 1 : -1) : face_;
        if (state_ == 0 && std::fabs(gx_ - x_) < 40) {
            state_ = 1; g.Sound("chat", kind_ & 7); g.Feel(fPeck);
            if (models_ && g.Rnd() < 0.3f) {      // what one hears at the shelf by the door
                static constexpr const char* en[] = {"The bronze one followed me", "Is that one asleep?", "It turns when I turn", "May one dust them?", "That one is smiling", "My aunt looks like that", "I knew one like this"}; static constexpr const char* zh[] = {"那条铜的一直在看我", "那条是睡着了吗", "我一转身，它也转", "可以替它们掸灰吗", "那条在笑", "我姨妈也长这样", "我认识这样的一条"};
                const int i = g.Pick(7); Speak(en[i], zh[i]); say_t_ = 2.2f; g.w.Earn(1); ++pay_;
            }
        }
        if (state_ == 2 && gx_ < cam_ - 16) { if (++served_ >= total_) { end_ = true; t_ = 0; g.Sound("home"); } else Next(); }
        if (state_ == 1 && k.a && !moving_) {
            const int at = Front(); if (at < 0) return; const int tank = row_[at]; int fit = 0; for (const Pet& q : w.s.pets) if (q.fish != kNoFish && q.tank == tank && Suits(q.fish)) ++fit;
            if (fit) { ++streak_; const int charm = w.TankCharm(tank), n = 1 + std::min(4, fit) + (tries_ == 0); const int pay = models_ + std::max(2, R((3 + charm * 0.55f) * (tries_ == 0 ? 1.3f : 0.8f) * (1 + 0.08f * std::min(5, streak_ - 1)))); pay_ += pay; hearts_ += n; w.s.hearts += n; w.Earn(pay); if (tries_ == 0) ++w.s.guided; ++w.s.visitors; glad_ = true; burst_ = 1.2f; count_ = n; state_ = 2; wait_ = 1.3f; Speak(streak_ > 2 ? "Oh. Oh, look at that" : fit > 1 ? "There are even more" : "That one. Exactly", streak_ > 2 ? "哇，快看快看" : fit > 1 ? "还不止一条" : "就是它"); g.Sound("friend"); g.Feel(fHeart); for (int i = 0; i < 5; ++i) g.Light(i, 1); }
            else { ++tries_; streak_ = 0; g.Sound("nope"); if (tries_ >= 3) { ++w.s.visitors; const int pay = 1; pay_ += pay; w.Earn(pay); state_ = 2; wait_ = 1; Speak("Nice anyway", "也很好看"); } else Speak(tries_ == 1 ? "Pretty. Not quite" : "Hm. The next one", tries_ == 1 ? "好看，但不是" : "嗯，再看看"); }
        }
        if (state_ == 2 && wait_ > 0) { wait_ -= kDt; gx_ -= gv; gmove_ = false; }
    }
    void Draw(Pen& p) override {
        const World& w = g.w; const bool zh = g.zh; const fl t = g.t; char b[72]; const int cam = R(cam_); Hall(p, cam, t);
        for (int i = 0; i < tanks_; ++i) { const int x = R(Tank(i)) - 33 - cam; if (x > 160 || x < -70) continue; const bool on = i == Front() && !end_; DrawTank(p, g, row_[i], x, 17, 66, 32, t); Frame(p, x, 17, 66, 32, on); const int lx = x + 71 + 5; if (lx > -8 && lx < 168) { p.Rect(lx - 2, 22, 5, 5, kWarm); p.Rect(lx - 1, 23, 3, 3, 0xfffbe8); p.Rect(lx - 3, 21, 7, 1, 0x5a3f36); p.Rect(lx, 27, 1, 3, 0x5a3f36); } }
        { const int x = 8 - cam; if (x > -20) { p.Rect(x - 8, 40, 15, 32, 0x17131a); p.Rect(x - 7, 41, 13, 31, 0x3a3450); p.Dot(x - 3, 46, kWarm); p.Dot(x + 2, 51, 0xcfd4dc); } }
        const int y = 74; if (!end_) Guest(p, kind_, R(gx_) - cam, y, t, gface_, gmove_ ? static_cast<int>(gx_ / 5) & 3 : -1, glad_); Face f; f.face = face_; f.frame = moving_ ? static_cast<int>(x_ / 5) & 3 : -1; f.eyes = std::fmod(t, 3.3f) < 0.12f ? Eyes::kShut : Eyes::kOpen; if (glad_) f.mouth = Mouth::kOpen; Cole(p, R(x_) - cam, y, f);
        if (burst_ > 0) for (int i = 0; i < count_; ++i) { const fl q = 1.2f - burst_; Heart(p, R(gx_) - cam - 2 + R((i - (count_ - 1) * 0.5f) * 9), R(50 - EaseOut(q) * 16 - (i & 1) * 4), 0xd59aa0); }
        p.Rect(0, 0, 160, 14, kGlass); if (!end_) { if (say_t_ > 0) Say(p, zh ? said_zh_ : said_, 5, 11, kWarm); else if (state_ == 1) { if (zh) std::snprintf(b, sizeof b, "想看%s", Wish()); else std::snprintf(b, sizeof b, place_ ? "%s?" : "Something %s?", Wish()); Say(p, b, 5, 11, kCardWhite); } std::snprintf(b, sizeof b, "%d/%d", std::min(total_, served_ + 1), total_); Tiny(p, b, 157 - TinyWidth(b), 4, kDim); }
        if (state_ == 1 && !moving_ && Front() >= 0 && !end_ && w.s.guided < 12) { const char* s = g.T("Here", "这里"); const int wide = LettersWidth(s) + 18, x = std::clamp(R(x_) - cam + 13, 2, 158 - wide); p.Rect(x, 60, wide, 12, kGlass); Tag(p, Mark::kA, s, x + 2, 61, false, false, kCardWhite, 0); }
        if (end_) { Sheet(p, 26, 18, 108, 50); Say(p, g.T("The tower closes", "灯塔打烊了"), 80, 31, kPaperInk, Align::kCenter); p.Rect(36, 35, 88, 1, kPaper2); Heart(p, 40, 42, kBerryC); std::snprintf(b, sizeof b, "%d", hearts_); Tiny(p, b, 50, 42, kPaperInk); Money(p, shown_, 120, 42, kPaperInk); std::snprintf(b, sizeof b, zh ? "%d 位客人" : "%d visitors", served_); Say(p, b, 80, 62, kFaint, Align::kCenter); if (shown_ >= pay_) DrawSign(p, Mark::kA, 138, 73, 0); }
    }
    Keys Play() override { Keys k; if (end_) { k.a = true; return k; } if (state_ != 1 || say_t_ > 0.3f) return k; int want = -1; for (int i = 0; i < tanks_ && want < 0; ++i) for (const Pet& q : g.w.s.pets) if (q.fish != kNoFish && q.tank == row_[i] && Suits(q.fish)) want = i; if (want < 0) want = 0; const fl d = Tank(want) - x_; if (std::fabs(d) > 5) { k.hright = d > 0; k.hleft = d < 0; } else k.a = !moving_; return k; }

private:
    static constexpr int kStride = 80;
    fl Tank(int i) const { return static_cast<fl>(62 + std::clamp(i, 0, std::max(0, tanks_ - 1)) * kStride); }
    int Front() const { int best = -1; fl d = 34; for (int i = 0; i < tanks_; ++i) if (std::fabs(Tank(i) - x_) < d) d = std::fabs(Tank(i) - x_), best = i; return best; }
    bool Suits(int fish) const { return place_ ? g.w.Lives(fish, trait_) : Has(fish, trait_); }
    const char* Wish() const { static char b[60]; if (!place_) return TraitName(trait_, g.zh); if (g.zh) std::snprintf(b, sizeof b, "%s的", WaterName(trait_, true)); else std::snprintf(b, sizeof b, "From %c%s", WaterName(trait_, false)[0] | 32, WaterName(trait_, false) + 1); return b; }
    int models_ = 0;                                                     // they stand at the entrance, and everybody has seen them
    void Speak(const char* en, const char* zh) { said_ = en; said_zh_ = zh; say_t_ = 1.5f; }
    void Next() {      // a wish that at least one of the tanks can grant
        const World& w = g.w; kind_ = g.Pick(128); if (g.Pick(3)) kind_ &= ~16; gx_ = -14; state_ = 0; tries_ = 0; glad_ = false; wait_ = 0; place_ = false; trait_ = 0; const int was = last_;
        for (int k = 0; k < 40; ++k) { place_ = g.Rnd() < 0.25f; trait_ = g.Pick(place_ ? static_cast<int>(kPlaces) : static_cast<int>(kTraits)); if (trait_ + place_ * 50 == was) continue; int n = 0, all = 0; for (int i = 0; i < tanks_; ++i) { bool any = false; for (const Pet& q : w.s.pets) any |= q.fish != kNoFish && q.tank == row_[i] && Suits(q.fish); n += any; ++all; } if (n && (n < all || all == 1 || k > 25)) { last_ = trait_ + place_ * 50; return; } }
        for (const Pet& q : w.s.pets) if (q.fish != kNoFish) { place_ = true; for (trait_ = 0; trait_ < kPlaces - 1 && !w.Lives(q.fish, trait_); ++trait_) {} }
    }
    int row_[kMostTanks] = {}, tanks_ = 0, total_ = 3, served_ = 0, pay_ = 0, hearts_ = 0, shown_ = 0, streak_ = 0, state_ = 0, tries_ = 0, kind_ = 0, trait_ = 0, last_ = -1, count_ = 0, face_ = 1, gface_ = 1; bool place_ = false, moving_ = false, gmove_ = false, glad_ = false, end_ = false; const char *said_ = "", *said_zh_ = "";
    fl t_ = 0, x_ = 40, cam_ = 0, gx_ = 0, run_ = 0, say_t_ = 0, burst_ = 0, wait_ = 0, goal_ = -1, roll_ = 0;
};
}  // namespace
Page* NewTanks(App& a) { return new TanksPage(a); }
Page* NewEvening(App& a) { return new EveningPage(a); }
}  // namespace games::tide
