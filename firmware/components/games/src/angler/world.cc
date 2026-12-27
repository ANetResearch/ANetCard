#include "world.h"
#include "craft.h"
#include "model.h"
#include "piece.h"

#include <cstdio>
#include <new>

#include "globe.h"
#include "tale.h"
#include "text.h"
#include "label.h"
#include "works.h"

namespace games::tide {
uint32_t Dice(uint32_t a, uint32_t b) { uint32_t h = a * 2654435761u ^ (b + 0x9e3779b9u) * 2246822519u; h ^= h >> 15; h *= 2654435761u; return h ^ h >> 13; }

// ---- the day ----
fl LightOf(int m) {
    static constexpr struct { int at; fl p; } k[] = {{0, 1}, {4 * 60 + 20, 1}, {5 * 60, 0.93f}, {5 * 60 + 1, 0}, {6 * 60 + 30, 0.09f}, {8 * 60 + 30, 0.2f}, {12 * 60, 0.42f}, {15 * 60 + 30, 0.56f}, {15 * 60 + 31, 0.565f}, {16 * 60 + 30, 0.79f}, {18 * 60, 0.83f}, {19 * 60 + 30, 0.92f}, {21 * 60, 1}, {30 * 60, 1}};
    m = m >= 24 * 60 ? 23 * 60 : m; int i = 0; while (i < 12 && m > k[i + 1].at) ++i;
    return Lerp(k[i].p, k[i + 1].p, Sat(static_cast<fl>(m - k[i].at) / std::max(1, k[i + 1].at - k[i].at)));
}
int HourBit(int m) { return m >= 24 * 60 || m < 4 * 60 + 30 ? hNight : m < 8 * 60 ? hDawn : m < 16 * 60 + 30 ? hDay : m < 19 * 60 + 45 ? hDusk : hNight; }
const char* SkyName(int k, bool zh) { static constexpr const char* n[2][kSkies] = {{"Clear", "Cloudy", "Rain", "Fog", "Storm", "Snow"}, {"晴", "多云", "雨", "雾", "风暴", "雪"}}; return n[zh][k]; }
const char* SeasonName(int k, bool zh) { static constexpr const char* n[2][4] = {{"Spring", "Summer", "Autumn", "Winter"}, {"春", "夏", "秋", "冬"}}; return n[zh][k]; }

// ---- the waters ----
const Water kWaters[] = {
#include "water_rows.inc"
};
const int kWaterCount = sizeof kWaters / sizeof *kWaters;
static_assert(sizeof kWaters / sizeof *kWaters <= kWaterMost);
const char* WaterName(int i, bool zh) { return Text((zh ? xWaterZh : xWaterEn) + i); }
const char* WaterSay(int i, bool zh) { return Text((zh ? xWaterSayZh : xWaterSayEn) + i); }
const Home kHomes[kPlaces] = {{0, 0, 0, 40, 47, 1}, {0, 4, 40, 19, 38, 1}, {0, 14, 70, 24, 20, 1}, {1, 16, 60, 56, 61, 0}, {1, 24, 60, 62, 29, 0}, {2, 40, 80, 83, 45, 0}, {2, 52, 110, 92, 68, 0}, {3, 70, 130, 121, 63, 0}, {3, 95, 150, 78, 12, 0}, {3, 80, 120, 112, 36, 0}, {4, 110, 150, 133, 45, 0}, {4, 120, 170, 145, 18, 0}};
const Route kRouteCharts[kRoutes] = {{"The home coast", "家乡海岸", "", "", 0}, {"The near seas", "近海航线图", "Comes with the ship. Jules had it in a drawer.", "随船附送，于勒一直放在抽屉里。", 0}, {"The warm current", "暖流航线图", "Go with it, and it carries you half the way.", "顺着它走，一半的路它替你走。", 2400},
    {"The west wind", "西风航线图", "Forty degrees south there is nobody to ask.", "过了南纬四十度，就没有人可以问路了。", 6500}, {"The two poles", "极地航线图", "White on both ends. Somebody forgot to fill it in.", "两头都是白的，画图的人忘了填。", 14000}};

// ---- things to have ----
namespace { constexpr int kPrices[] = {0, 90, 420, 1000, 2400, 7600, 0, 60, 380, 1500, 5000, 0, 70, 420, 1700, 5600, 0, 80, 450, 1800, 6000, 0, 50, 320, 1400, 0, 12, 40, 110, 180, 900, 70, 0, 2500, 4000, 6000, 9000, 14000, 20000, 28000, 40000, 60000, 90000}; }
Ware Wares::operator[](int i) const { const int k = xWare + (first + i) * 4; return {Text(k), Text(k + 1), kPocket && first + i >= 33 ? (i ? kPrices[first + i] / 300 * 200 : 1400) : kPrices[first + i], Text(k + 2), Text(k + 3)}; }
// The public works cost two thirds in the pocket edition, the first a little less: from 1,500 on it comes after the ship, some hours later.
const Wares kBoats{0}, kRods{6}, kLines{11}, kReels{16}, kCrates{21}, kBaitWares{25}, kLanternWare{31}, kTankWare{32}, kWorks{33};
int TankPrice(int have) { static constexpr int k[] = {0, 0, 60, 140, 300, 620, 1200, 2200, 3600, 5400}; return k[std::clamp(have, 0, kMostTanks - 1)]; }

// ---- people ----
const Person kPeople[kWhos] = {
    {"Xiaohong", "小红", "Buys fish. Calls the prices.", "收鱼的，鱼市上喊价。", 0x8a8388}, {"Jules", "于勒", "Boats, rods, receipts.", "修船、修竿、要收条。", 0xb98a3c}, {"Henrietta", "亨丽埃塔", "Studies fish. Borrows jars.", "研究鱼的，到处借瓶子。", 0xc8743c},
    {"Unit 7", "七号", "An agent. Orders for others.", "一个助手，替别人下单。", 0x7ca0c0}, {"Dou", "豆豆", "Seven.", "七岁。", 0xc48464}, {"The far light", "远灯", "Answers.", "会回信。", 0xffe2a0}};

bool Has(int i, int q) {
    const Species& s = kFish[i]; const Look& k = s.look;
    switch (q) {
        case qGlow: return (k.more & (mGlow | mLure) && s.places & P(kTrench)) || (s.places == P(kFarLight) && s.rare == kLegend);
        case qFlat: return k.form == fFlat || k.form == fRay || k.form == fManta;
        case qLong: return k.form == fEel || k.form == fMoray || k.form == fOar || k.form == fHair || k.form == fNeedle || k.form == fKnife || k.form == fGulper;
        case qRound: return k.form == fPuffer || k.form == fBox || k.form == fMola || k.form == fMoon || k.form == fLump || k.form == fFrog || k.form == fDisc;
        case qBars: return k.pat == pBars || k.pat == pThin || k.pat2 == pBars || k.pat == pStripes || k.pat2 == pStripes;
        case qSpots: return k.pat == pSpots || k.pat2 == pSpots || k.pat == pFreckles || k.pat == pRings;
        case qSpiny: return k.form == fScorpion || k.more & mSpines || k.dorsal == dMane;
        case qTiny: return s.to <= 20;
        case qHuge: return s.to >= 180;
        case qShark: return k.form >= fShark && k.form <= fThresher;
        case qRiver: return s.places & (P(kReed) | P(kBrook) | P(kRain));
        default: return k.form >= fSeahorse || k.form == fBlob || k.form == fTripod;
    }
}
const char* TraitName(int q, bool zh) {
    static constexpr const char* n[2][kTraits] = {{"that glows", "that is flat", "that is long", "that is round", "with stripes", "with spots", "with spines", "that is tiny", "that is huge", "that is a shark", "from fresh water", "that is hardly a fish"},
        {"会发光的", "扁平的", "长长的", "圆圆的", "有条纹的", "有斑点的", "带刺的", "很小的", "很大的", "鲨鱼一类的", "住在淡水里的", "不太像鱼的"}};
    return n[zh][q];
}
namespace {
}  // namespace

// ---- postmarks ----
enum MarkId { mkFirst, mkTen, mkThirty, mkSixty, mkHundred, mkHundredFifty, mkTwoHundred, mkAll, mkLamp, mkSixLamps, mkTwelveLamps, mkSwing, mkSwing100, mkPerfect, mkPerfect50, mkForty, mkSeventy, mkClean, mkMetre, mkThree, mkTen10, mkThumb, mkGold, mkGold25,
    mkFree, mkFree50, mkNight, mkRain, mkStorm, mkOld, mkOldSix, mkOldAll, mkFind, mkFindAll, mkEvening, mkHearts, mkHearts300, mkTanks, mkGlowTank, mkGuide, mkOrders, mkOrders40, mkBoat, mkFleet, mkTackle, mkStamps, mkStamps50k, mkCard, mkCards10, mkSnap,
    mkWinter, mkYear, mkBusy, mkShark, mkEverywhere, mkBaits, mkDate, mkModel, mkFlawed, mkWall, mkFerry, mkTools, mkDeep, mkMarkCount };
const Signs kSignRows;
SignRow Signs::operator[](int i) const { const int k = xSign + i * 6; return {Text(k), Text(k + 1), Text(k + 2), Text(k + 3), Text(k + 4), Text(k + 5)}; }
const Marks kMarks;
MarkRow Marks::operator[](int i) const { const int k = xMark + i * 4; return {Text(k), Text(k + 1), Text(k + 2), Text(k + 3)}; }
const int kMarkCount = nMark / 4;
static_assert(nMark == mkMarkCount * 4 && mkMarkCount <= 64);

// ---- the state ----
// One after the other: only when the one before has been practised, and not on the day after it.
int World::Lesson() const { for (int i = 0; i < kCrafts; ++i) { if (s.crafts >> i & 1) { if (!s.craft[i]) return -1; continue; } return Kinds() >= CraftKinds(i) && s.day >= s.craft_day + 2 ? i : -1; } return -1; }
void World::Fresh(uint32_t seed) { new (&s) Saved{};      // in its place: "s = Saved{}" would build 7 KB on the stack first, and a task has 8
    s.seed = seed | 1; s.pen[0] = static_cast<uint8_t>(s.seed >> 5 & 15); s.pen[1] = static_cast<uint8_t>(s.seed >> 9 & 15); MakeUnknown(s.seed, s.names); r = Random(seed ^ 0x51ed27); for (int i = 0; i < kMostTanks; ++i) s.sand[i] = i % 4; const int hello = TaleOf(0); if (hello >= 0) Post(hello, false); news_n_ = 0; }
namespace {
constexpr int kFish1 = 288, kOldMail = 12, kOldFinds = 24;
struct Saved1 {      // as version 1 wrote it
    uint32_t seed, stamps, earned; uint16_t day, minute; uint8_t place, boat, rod, line, reel, crate, lantern, tanks, baits, bait, opened, luck, hold_n, mail_n, told, spare; uint16_t lights, seen_day; uint32_t story; uint16_t count[kFish1], best[kFish1], first[kFish1]; uint8_t finds[kOldFinds];
    struct { uint16_t fish, mm10; } hold[kMostHold]; struct { uint16_t fish, mm10; uint8_t tank, fed; } pets[kMostPets]; uint8_t decor[kMostTanks][2], sand[kMostTanks]; Order orders[kOrders]; uint8_t mail[kOldMail]; uint32_t marks[2]; uint32_t casts, swings, perfect, landed, lost, snapped, freed, visitors, hearts, delivered; uint16_t farthest, sent, streak, guided, night, rainy, storms, clean, day_catch, day_new; uint32_t day_pay; int32_t date; uint16_t free_fish[kFish1 / 16];
};
}  // namespace
bool World::Take1(const void* data, int n) {
    if (n != static_cast<int>(sizeof(Saved1))) return false; const Saved1& a = *static_cast<const Saved1*>(data); new (&s) Saved;
    s.seed = a.seed; s.pen[0] = static_cast<uint8_t>(s.seed >> 5 & 15); s.pen[1] = static_cast<uint8_t>(s.seed >> 9 & 15); s.stamps = a.stamps; s.earned = a.earned; s.day = a.day; s.minute = a.minute; s.boat = a.boat; s.rod = a.rod; s.line = a.line; s.reel = a.reel; s.crate = a.crate; s.lantern = a.lantern; s.tanks = a.tanks; s.baits = a.baits; s.bait = a.bait; s.opened = a.opened; s.luck = a.luck; s.hold_n = a.hold_n; s.told = a.told; s.spare = a.spare; s.letters = a.mail_n;
    s.lights = a.lights; s.seen_day = a.seen_day; for (int i = 0; i < 26; ++i) if (a.story >> i & 1) s.seen[i >> 3] |= 1 << (i & 7);      // the letters of version 1 have the first slots
    std::memcpy(s.finds, a.finds, sizeof a.finds); for (int i = 0; i < kMostHold; ++i) s.hold[i] = {a.hold[i].fish, a.hold[i].mm10, 0}; for (int i = 0; i < kMostPets; ++i) s.pets[i] = {a.pets[i].fish, a.pets[i].mm10, a.pets[i].tank, a.pets[i].fed, 0}; std::memcpy(s.decor, a.decor, sizeof a.decor); std::memcpy(s.sand, a.sand, sizeof a.sand); std::memcpy(s.orders, a.orders, sizeof a.orders); for (int i = 0; i < std::min<int>(a.mail_n, kOldMail); ++i) s.mail[i] = {a.mail[i], a.day}; s.mail_n = std::min<uint8_t>(a.mail_n, kOldMail); std::memcpy(s.marks, a.marks, sizeof a.marks);
    for (int i = 0; i < kFish1; ++i) s.count[i] = a.count[i], s.best[i] = a.best[i], s.first[i] = a.first[i]; std::memcpy(s.free_fish, a.free_fish, sizeof a.free_fish);
    s.casts = a.casts; s.swings = a.swings; s.perfect = a.perfect; s.landed = a.landed; s.lost = a.lost; s.snapped = a.snapped; s.freed = a.freed; s.visitors = a.visitors; s.hearts = a.hearts; s.delivered = a.delivered; s.farthest = a.farthest; s.sent = a.sent; s.streak = a.streak; s.guided = a.guided; s.night = a.night; s.rainy = a.rainy; s.storms = a.storms; s.clean = a.clean; s.day_catch = a.day_catch; s.day_new = a.day_new; s.day_pay = a.day_pay; s.date = a.date;
    Mend(); return true;
}
void World::Mend() {
    auto top = [](auto& v, int most) { if (v > static_cast<std::remove_reference_t<decltype(v)>>(most)) v = static_cast<std::remove_reference_t<decltype(v)>>(most); };
    top(s.base, kWaterCount - 1); if (s.base < kPlaces) s.base = 0; top(s.place, kWaterCount - 1); top(s.routes, kRoutes - 1); if (s.boat >= kShip) s.routes = std::max<uint8_t>(s.routes, 1); top(s.boat, 5); top(s.rod, kLevels - 1); top(s.line, kLevels - 1); top(s.reel, kLevels - 1); top(s.back[0], s.rod); top(s.back[1], s.line); top(s.back[2], s.reel); top(s.hand_n, 100); top(s.crate, 3); top(s.tanks, kMostTanks); s.tanks = std::max<uint8_t>(s.tanks, 2); top(s.bait, kBaits - 1); s.baits |= 1; if (!(s.baits >> s.bait & 1)) s.bait = 0;
    for (Model& m : s.models) if (!IsAnimal(m.fish) || !(m.state >> 3 & 3)) m = Model{};
    top(s.hold_n, kMostHold); top(s.mail_n, kMostMail); top(s.minute, kDayEnd); top(s.stamps, 999999); top(s.luck, 5); top(s.pen[0], 23); top(s.pen[1], 23); for (int i = 0; i < kCrafts; ++i) if (!(s.crafts >> i & 1)) s.craft[i] = 0; r = Random(s.seed ^ s.day * 7919u ^ s.casts * 31u); MakeUnknown(s.seed, s.names); if (!IsAnimal(s.fled.fish)) s.fled = Caught{};
    int n = 0; for (int i = 0; i < s.hold_n; ++i) if (IsAnimal(s.hold[i].fish)) s.hold[n++] = s.hold[i]; s.hold_n = static_cast<uint8_t>(n);
    for (Pet& p : s.pets) if (!IsAnimal(p.fish) || p.tank >= s.tanks) p = Pet{};
    for (Order& o : s.orders) if (o.who >= kWhos || o.kind > oFree || (o.kind == oFish && o.what >= kFishCount) || (o.kind == oPlace && o.what >= kWaterCount) || (o.kind == oTrait && o.what >= kTraits)) o = Order{};
    n = 0; for (int i = 0; i < s.mail_n; ++i) if (s.mail[i].slot < kSlots && (!Complete() || TaleOf(s.mail[i].slot) >= 0)) s.mail[n++] = s.mail[i]; s.mail_n = static_cast<uint8_t>(n); top(s.spare, s.mail_n); top(s.past_at, kMostPast - 1);
    for (Stub& d : s.due) if (d.slot >= kSlots) d = Stub{};
    for (auto& d : s.decor) for (uint8_t& v : d) if (v > kMostFinds) v = 0;
    if (!Open(s.place)) s.place = s.base;
}
int World::SkyAt(int day, int minute, int at) const {
    static constexpr uint8_t k[4][kSkies] = {{40, 25, 20, 12, 3, 0}, {52, 20, 14, 4, 10, 0}, {32, 25, 20, 15, 8, 0}, {34, 22, 5, 10, 5, 24}};
    const int season = (day / kSeasonDays + (kWaters[at].lat < 0 ? 2 : 0)) % 4; const fl lat = std::fabs(kWaters[at].lat);      // no snow near the equator, no rain where it freezes
    const int part = minute < 9 * 60 ? 0 : minute < 14 * 60 ? 1 : minute < 18 * 60 ? 2 : 3; if (!day && part < 3) return part == 2 ? kCloud : kClear;
    int now = kClear; for (int i = 0; i <= part; ++i) { const uint32_t d = Dice(s.seed + day * 4 + i, 77 + at / kPlaces * at); if (i && d % 100 < 45) continue; int v = d >> 8 & 0xffff; v %= 100; int w = 0; while (w < kSkies - 1 && v >= k[season][w]) v -= k[season][w++]; now = w; }
    if (now == kSnowy && lat < 32) now = kRainy; if (now == kRainy && lat > 60 && season != 1) now = kSnowy; if (now == kFoggy && lat < 20) now = kCloud; if (DeepOf(at) == 3) now = now == kClear || now == kCloud ? now : kCloud; return now;
}
fl World::ClearAt(int water) const {
    static constexpr fl k[kPlaces] = {0.52f, 0.42f, 0.86f, 0.16f, 0.58f, 0.46f, 0.95f, 0.07f, 0.8f, 0.9f, 0.34f, 0.62f}; const int sky = SkyNow(); if (k[kWaters[water].scene] < 0.1f) return k[kWaters[water].scene]; if (const int d = DeepOf(water); d >= 0) { static constexpr fl q[4] = {0.9f, 0.4f, 0.3f, 0.02f}; return q[d]; }      // a brown river stays brown
    const fl v = k[kWaters[water].scene] + (sky == kRainy ? -0.14f : sky == kStormy ? -0.34f : sky == kClear ? 0.05f : 0) + (SeasonAt(water) == kWinter ? 0.1f : 0) + ((Dice(s.day * 64u + water, s.seed) & 255) / 255.0f - 0.5f) * 0.3f; return Sat(v, 0.05f, 1);
}
int World::Kinds() const { int n = 0; for (int i = 0; i < kFishCount; ++i) n += s.count[i] > 0; return n; }
int World::Known(int place, int* of) const { int n = 0, all = 0; for (int i = 0; i < kFishCount; ++i) if (Lives(i, place) && kFish[i].rare != kLegend) ++all, n += s.count[i] > 0; if (of) *of = all; return n; }
int World::LightAt(int place) const { int all; Known(place, &all); return place < kPlaces ? std::clamp(all * 45 / 100, 4, place == kPier ? 10 : 18) : std::clamp(all * 55 / 100, 5, 55); }
bool World::Open(int p) const {
    if (!Complete() && p) return false;
    if (s.base) return p == s.base; if (p >= kPlaces) return false; const Home& w = kHomes[p]; if (s.boat < w.boat) return false; if (p == kFarLight) { int n = 0; for (int i = 0; i < kFarLight; ++i) n += s.lights >> i & 1; return n >= 9; }
    return Kinds() >= w.kinds;
}
World::Voyage World::To(int to) const {
    Voyage v; const Water &a = kWaters[s.base], &b = kWaters[to]; v.km = R(Between(a.lat, a.lon, b.lat, b.lon)); v.days = std::clamp((v.km + 1200) / 2400, 1, 6); v.fare = to == 0 ? 0 : 60 + v.km / 30;      // the way home is free: nobody is left standing at the end of the world
    if (Whole(s, psSextant)) v.fare = v.fare * 4 / 5; v.ship = s.boat >= kShip + (b.route == 4); v.chart = b.route < kDeepRoute ? b.route <= s.routes : Whole(s, psHole + DeepOf(to)); return v;
}
void World::Sail(int to) { const Voyage v = To(to); if (!Pay(v.fare)) return; s.sailed += v.km; for (int i = 0; i < v.days; ++i) NextDay(); s.base = static_cast<uint8_t>(to >= kPlaces ? to : 0); s.place = s.base; s.visited |= 1ull << s.base; for (Order& o : s.orders) if (o.kind == oFish || o.kind == oPlace) o = Order{}; FillOrders(); Check(); }
int World::Drift(int fish, int water) const { const uint32_t d = Dice(static_cast<uint32_t>(fish * 64 + water), s.seed ^ static_cast<uint32_t>(s.day / 7 * 7919)) % 12; return s.day < 7 ? 0 : d < 2 ? 1 : d < 4 ? -1 : 0; }
int World::HoursOf(int i) const { const int h = kFish[i].hours, all = (hNight << 1) - 1; const uint32_t d = Dice(static_cast<uint32_t>(i), s.seed ^ static_cast<uint32_t>(s.day / 7 * 104729)) % 12; return s.day < 7 || d > 1 || kFish[i].rare == kLegend ? h : d ? (h | h << 1) & all : h | h >> 1; }
bool World::Bites(int i, int place, int minute, int sky) const { const Species& f = kFish[i]; return Lives(i, place) && HoursOf(i) & HourBit(minute) && f.seasons >> SeasonAt(place) & 1 && f.skies >> sky & 1; }
int World::LegendOf(int place) const { for (int i = kFishCount - 1; i >= 0; --i) if (kFish[i].rare == kLegend && kFish[i].where == 1ull << place) return i; return -1; }
bool World::LegendReady(int place) const { const int i = LegendOf(place); return i >= 0 && s.lights >> place & 1 && Bites(i, place, s.minute, SkyNow()) && (place != kMangrove || (Moon() >= 3 && Moon() <= 5)); }
// ---- how rare something is ----
// Every water has a table of its own (tools/gen_tidings.py makes it of the records of that water and of how rare the kind is at all). First the grade is drawn, then one
// of that grade that is there at this hour, this deep, in this weather. So a rare one stays rare in a water with many kinds and in one with few.
int World::GradeOf(int i, int water) const {
    if (IsUnknown(i)) return rUnknown; if (kFish[i].rare == kLegend) return rLegendary; static Pack::Block b; static unsigned turn = ~0u; if (turn != ContentTurn()) turn = ContentTurn(), b = Content("grade");
#if TIDE_POCKET
    if (!Complete()) { static const int rows = static_cast<int>(Content("fish").size / sizeof(Species)); return b.data[water * rows + kFish.of[i]]; }
#endif
    return b.size ? b.data[water * kFishCount + i] : kFish[i].rare;
}
const char* GradeName(int g, bool zh) { static constexpr const char *en[kGrades] = {"Common here", "Not so common here", "Rare here", "Very rare here", "Hardly believed here", "In no book"}, *z[kGrades] = {"这里常见", "这里不多见", "这里少见", "这里罕见", "这里只有传说", "书里没有"}; return (zh ? z[std::clamp(g, 0, kGrades - 1)] : en[std::clamp(g, 0, kGrades - 1)]); }
fl World::Tide(int water) const { const int c = kWaters[water].scene; if (c == kReed || c == kBrook || c == kRain) return 0; return std::sin((s.minute + s.day * 1440) / 745.0f * 2 * kPiF); }
bool World::Storm(int sky) const { return sky != kStormy && SkyAt(s.day, std::min(kDayEnd, s.minute + 60), Now()) == kStormy; }
void World::Odds(int water, int sky, fl far, fl out[kGrades]) const {
    static constexpr fl k[kGrades] = {0.6f, 0.275f, 0.095f, 0.025f, 0.0035f, 0.02f}; const fl good = 0.75f + 0.5f * (Dice(water * 13u + 5, s.seed) & 255) / 255.0f;      // some waters are kinder than others, and not the same ones for every player
    fl m = good * (1 + 0.55f * far) * (1 + 0.13f * s.luck) * (1 + 0.12f * Tide(water)); if (Moon() == 0 || Moon() == 4) m *= 1.2f; if (Storm(sky)) m *= 2.2f; if (Here(water, pBloom)) m *= 1.7f;
    const fl a = std::min(4.0f, 1 + 0.09f * std::max(0, s.dry - 7)), b = std::min(6.0f, 1 + 0.035f * std::max(0, s.dry_far - 30));      // nobody waits for ever: after bad luck the chances rise, slowly and without a word
    out[0] = 0; fl sum = 0; for (int i = 1; i < kGrades; ++i) { out[i] = k[i] * (i == 1 ? 0.8f + 0.2f * m : m * (i == rRare ? a : b)); if (i == rUnknown && Kinds() < 40) out[i] = 0; sum += out[i]; } if (sum > 0.8f) { for (int i = 1; i < kGrades; ++i) out[i] *= 0.8f / sum; sum = 0.8f; } out[0] = 1 - sum;
}
World::Special World::Today(int k) const {
    Special q; const uint32_t d = Dice(s.seed + 9001, s.day * 3u + k); int at[kWaterMost], n = 0; for (int p = 0; p < kPlaces; ++p) if (!s.base ? Open(p) : p == 0) at[n++] = p;      // at home one of the waters one can reach; on a voyage first the one where one is
    if (s.base && k == 0) { if (d >> 20 & 1) at[0] = s.base, n = 1; else return q; } else if (s.base) return q; else if (n > 3 && k == 2 && s.visited) { int m = 0, far[kWaterMost]; for (int p = kPlaces; p < kWaterCount; ++p) if (s.visited >> p & 1) far[m++] = p; if (m) at[0] = far[d % m], n = 1; }
    q.water = at[d % static_cast<uint32_t>(n)]; for (int j = 0; j < k; ++j) if (Today(j).fish >= 0 && Today(j).water == q.water) return Special{};
    q.kind = static_cast<int>((Dice(s.seed, s.day) >> 8) + k) & 3; static constexpr int from[4] = {5 * 60 + 30, 9 * 60, 14 * 60, 16 * 60}; q.from = from[d >> 12 & 3]; q.to = q.from + 5 * 60; if (q.kind == pBloom) q.from = 18 * 60, q.to = 24 * 60;
    for (int t = 0, i = static_cast<int>((d >> 4) % kFishCount); t < kFishCount; ++t, i = (i + 1) % kFishCount) { const int g = Lives(i, q.water) && kFish[i].rare != kLegend && kFish[i].seasons >> SeasonAt(q.water) & 1 ? GradeOf(i, q.water) : -1; if (g < 0 || (q.kind == pRun ? g > rUncommon || kFish[i].fight == gCling : q.kind == pGuest ? g < rRare || g > rVeryRare : q.kind == pBloom && !Has(i, qGlow))) continue; q.fish = i; break; }
    if (q.fish < 0 && q.kind == pBloom) q.fish = 0; return q;
}
const World::Special* World::Here(int water, int kind) const {
    static Special all[3]; static uint32_t key = 0; const uint32_t now = s.seed * 31u + s.day * 64u + s.base + 1; if (key != now) { key = now; for (int k = 0; k < 3; ++k) all[k] = Today(k); }      // reckoned once a day: this is asked for every animal
    for (const Special& q : all) if (q.fish >= 0 && q.water == water && q.kind == kind && s.minute >= q.from && s.minute < q.to) return &q; return nullptr;
}
fl World::Weight(int i, int place, int layer, int bait, int sky, int date) const {
    const Species& f = kFish[i]; const int all = (1 << kWaters[place].layers) - 1, at = f.layers & all ? f.layers & all : (all + 1) / 2;      // who lives deeper than this water goes, lies on its ground
    if (!(at >> layer & 1) || f.rare == kLegend || !Bites(i, place, s.minute, sky)) return 0;
    fl w = f.bait == bait ? 1.7f : 1; if (!s.count[i]) w *= 1.35f; if (i == date) w *= 2.5f; const int more = Drift(i, place); return more ? w * (more > 0 ? 2.4f : 0.3f) : w;
}
int World::Choose(int place, int layer, fl far, int bait) {
    if (Rnd() < 0.035f) return -1;
    const int sky = SkyNow(), date = DateFish(); const Label label = LabelNow(*this); const int open = place == Now() ? LabelOpen(*this, place) : 0; const Special *run = Here(place, pRun), *guest = Here(place, pGuest); auto weigh = [&](int i) { fl w = Weight(i, place, layer, bait, sky, date); if (open && label.fish == i) w *= 1 + open; if (w > 0 && run && run->fish == i) w *= 9; if (w > 0 && guest && guest->fish == i) w *= 5; return w; };
    fl sum[kGrades] = {}, odds[kGrades]; const auto each = [&](auto&& f) { for (int i = 0; i < kFishCount; ++i) if (Lives(i, place)) f(i); for (int i = kFirstUnknown; i < kMostFish; ++i) if (Lives(i, place)) f(i); };
    each([&](int i) { sum[GradeOf(i, place)] += weigh(i); }); Odds(place, sky, far, odds); if (guest) odds[GradeOf(guest->fish, place)] *= 2.5f;
    fl all = 0; for (int g = 0; g < kGrades; ++g) { if (sum[g] <= 0) odds[g] = 0; all += odds[g]; } if (all <= 0) return -2; if (sum[0] <= 0 && sum[1] <= 0 && Rnd() > all * 2.5f) return -2;      // only rare ones about: then the water is mostly empty
    fl v = Rnd() * all; int g = 0; while (g < kGrades - 1 && (v -= odds[g]) >= 0) ++g; while (g > 0 && sum[g] <= 0) --g; while (g < kGrades - 1 && sum[g] <= 0) ++g;
    v = Rnd() * sum[g]; int got = -2; each([&](int i) { if (got != -2 && v < 0) return; if (GradeOf(i, place) != g) return; const fl w = weigh(i); if (w > 0) got = i, v -= w; }); return got;
}
int World::FormOf() { const fl u = Rnd(); return u < 0.0045f ? oPale : u < 0.0075f ? oGolden : u < 0.0115f ? oDark : u < 0.037f ? oScarred : u < 0.052f ? oTagged : oPlain; }
void World::Fled(int i, int mm) { if (!IsAnimal(i) || kFish[i].rare == kLegend || (s.fled.fish != kNoFish && Price(i, mm) < Price(s.fled.fish, s.fled.mm10))) return; s.fled = {static_cast<uint16_t>(i), static_cast<uint16_t>(mm), 0}; s.fled_at = static_cast<uint8_t>(Now()); s.fled_day = s.day; }
int World::SizeOf(int i, fl far) {      // most are of middle size; now and then one is larger than the book says
    const Species& f = kFish[i]; const fl big = Here(Now(), pBig) ? 0.16f : 0; if (Rnd() < 0.012f + 0.05f * big) return R(std::min(30000.0f, f.to * 10 * (1.0f + 0.14f * Rnd())));
    const fl u = Sat(0.36f + 0.09f * far + big + (Rnd() + Rnd() + Rnd() - 1.5f) * 0.42f); return R((f.from + (f.to - f.from) * u) * 10);
}
int World::Rank(int i, int mm) const { const Species& f = kFish[i]; if (f.rare == kLegend) return 3; const fl q = (mm * 0.1f - f.from) / std::max(1, f.to - f.from); return q >= 0.88f ? 3 : q >= 0.68f ? 2 : q >= 0.42f ? 1 : 0; }
int World::Price(int i, int mm) const { static constexpr fl k[5] = {2.2f, 5, 13, 42, 320}; const Species& f = kFish[i]; const fl q = Sat((mm * 0.1f - f.from) / std::max(1, f.to - f.from)); return std::max(1, R(k[f.rare] * (0.6f + 0.8f * q + f.force * 0.055f))); }
int World::Charm(int i, int mm) const { static constexpr fl k[5] = {1, 1.8f, 3.2f, 6.5f, 20}; const Species& f = kFish[i]; const fl q = Sat((mm * 0.1f - f.from) / std::max(1, f.to - f.from)); return std::max(1, R(k[f.rare] * (0.8f + 0.7f * q))); }
// Better and worse, side by side (docs/angler.rst says it in words). A perfect swing with the first rod goes nearly as far as the last one does by keys. No water and no animal needs a long cast; it only makes rare and large ones a little more likely.
//                                 metres press leap  quick
const RodRow kRodRows[kLevels] = {{40, 1.4f, 0.6f, 1.0f},      // bamboo: bends with a leap; short
                                  {46, 1.8f, 1.0f, 0.85f},     // ash: tires a runner soonest; slow at the strike
                                  {52, 1.5f, 0.8f, 1.3f},      // split cane: quick at the strike; nothing else
                                  {58, 1.6f, 1.6f, 1.1f},      // carbon: far; stiff, a leap shakes the hook out
                                  {64, 1.25f, 1.0f, 1.0f}};    // the keeper's: farthest; an animal hardly tires against it
//                                  strength bite  warn  leap  jar
const LineRow kLineRows[kLevels] = {{6, 1.0f, 1.0f, 0.8f, 0},     // cotton: soft; weakest
                                    {7.5f, 1.35f, 0.8f, 0.7f, 0},    // nylon: hardly seen, and stretches; one feels everything later
                                    {9, 0.8f, 1.35f, 1.2f, 0},    // braid: one feels everything early; seen from afar
                                    {11, 0.65f, 1.0f, 1.0f, 1.05f},   // steel: strongest; they wait and look at it, and it does not stretch: who reels against the run of a large one tears the hook out
                                    {8, 1.2f, 1.2f, 1.1f, 0}};    // silk: hardly seen, and tells early; no stronger than braid
//                                  m/s   give  spool layers
const ReelRow kReelRows[kLevels] = {{4.2f, 1.35f, 60, 3},      // cotton reel: gives line at once; slow, and not deep
                                    {5.0f, 1.15f, 85, 4},      // brass
                                    {6.2f, 0.95f, 125, 5},     // sewing machine: fastest
                                    {4.6f, 0.8f, 180, 6},      // anchor winch: deep; slow to wind and to give
                                    {5.4f, 0.65f, 260, 7}};    // lift motor: deepest; slowest to give
fl World::Range() const { return Rod().range; }
fl World::Strength() const { return Line().strength; }
fl World::ReelSpeed() const { return Reel().speed; }
fl World::Spool() const { return Reel().spool; }
int World::Layers(int place) const { return std::min<int>(kWaters[place].layers, Reel().layers); }
void World::Fight() {
    if (s.hand_n >= 100) { if (!s.hundreds) s.hand_first = s.hand_now; s.hand_last = s.hand_now; s.hand_now = {}; s.hand_n = 0; if (s.hundreds < 65000) ++s.hundreds; }
    ++s.hand_n;
}
int World::HoldRoom() const { static constexpr int k[4] = {8, 12, 18, 24}; return k[s.crate]; }

World::Entry World::Note(int i, int mm, int form) {
    Entry e; if (form && !(s.forms[i] >> form & 1)) s.forms[i] |= 1 << form, e.form = true; const int g = GradeOf(i, Now()); s.dry = g >= rRare ? 0 : static_cast<uint16_t>(std::min(9999, s.dry + 1)); s.dry_far = g >= rVeryRare ? 0 : static_cast<uint16_t>(std::min(9999, s.dry_far + 1)); if (form == oAgain) s.fled = Caught{};
     e.fresh = !s.count[i]; e.record = !e.fresh && mm > s.best[i]; e.rank = Rank(i, mm); e.date = i == DateFish();
    if (s.count[i] < 0xffff) ++s.count[i]; s.best[i] = static_cast<uint16_t>(std::max<int>(s.best[i], mm)); if (!s.first[i]) s.first[i] = static_cast<uint16_t>(s.day + 1);
    ++s.landed; ++s.day_catch; if (e.fresh) ++s.day_new; if (e.date) Win(mkDate); if (HourNow() == hNight) ++s.night; const int sky = SkyNow(); if (sky == kRainy || sky == kStormy) ++s.rainy; if (sky == kStormy) ++s.storms;
    if (kFish[i].rare >= kRare) s.luck = 0;
    if ((e.label = GiveLabel(this, i, mm))) Earn(e.label & 2 ? 120 : 40), Tell(Told::kLabel, Now() * 4 + SeasonNow());
    Check(); return e;
}
void World::Free(int i) { ++s.freed; s.free_fish[i >> 4] |= 1 << (i & 15); s.luck = static_cast<uint8_t>(std::min(5, s.luck + 1)); for (Order& o : s.orders) if (o.kind == oFree && o.got < o.need) { ++o.got; if (o.got >= o.need) { Earn(o.pay); ++s.delivered; Tell(Told::kOrderDone, o.who); o = Order{}; } break; } Check(); }
bool World::Store(int i, int mm, int form) { if (s.hold_n >= HoldRoom()) return false; s.hold[s.hold_n++] = {static_cast<uint16_t>(i), static_cast<uint16_t>(mm), static_cast<uint8_t>(form)}; return true; }
void World::Drop(int k) { if (k < 0 || k >= s.hold_n) return; for (int i = k + 1; i < s.hold_n; ++i) s.hold[i - 1] = s.hold[i]; --s.hold_n; }
int World::Worth() const { int n = 0; for (int i = 0; i < s.hold_n; ++i) n += Price(s.hold[i].fish, s.hold[i].mm10); return n; }
int World::SellAll() {
    int n = 0; for (int i = s.hold_n - 1; i >= 0; --i) { bool wanted = !kFish[s.hold[i].fish].to;      // the old pier alone does not know all animals: what it does not know stays in the crate
        for (const Order& o : s.orders) wanted |= o.kind && Fits(o, s.hold[i].fish, s.hold[i].mm10); if (!wanted) n += Price(s.hold[i].fish, s.hold[i].mm10), Drop(i); }
    Earn(n); Check(); return n;
}

int World::TankCount(int t) const { int n = 0; for (const Pet& p : s.pets) n += p.fish != kNoFish && p.tank == t; return n; }
bool World::ToTank(int hold, int t) {
    if (hold < 0 || hold >= s.hold_n || TankCount(t) >= kPerTank || s.hold[hold].mm10 > TankMost(t) * 10) return false;
    for (Pet& p : s.pets) if (p.fish == kNoFish) { p = {s.hold[hold].fish, s.hold[hold].mm10, static_cast<uint8_t>(t), 1, s.hold[hold].form}; Drop(hold); Check(); return true; }
    return false;
}
int World::PetAt(int t, int k) const { for (int i = 0; i < kMostPets; ++i) if (s.pets[i].fish != kNoFish && s.pets[i].tank == t && k-- == 0) return i; return -1; }
void World::Feed(int t) { for (Pet& p : s.pets) if (p.fish != kNoFish && p.tank == t) p.fed = 2; }
int World::TankCharm(int t) const { int n = 0, all = 0; for (const Pet& p : s.pets) if (p.fish != kNoFish && p.tank == t) n += Charm(p.fish, p.mm10) * (p.fed ? 3 : 2), ++all; for (uint8_t d : s.decor[t]) if (d) n += 3; return all ? (n + 1) / 2 : 0; }

void World::NextDay() {
    if (s.day_catch) s.empty = 0; else if (s.day_cast) ++s.empty, ++s.empties;      // a day at the water without a single fish
    s.day_cast = 0;
    ++s.day; for (Model& m : s.models) if (PhaseOf(m) == mpWork && m.day <= s.day) SetPhase(&m, mpShow); s.minute = 5 * 60 + 30; s.opened = 0; s.place = s.base; s.day_catch = s.day_new = 0; s.day_pay = 0;
    if (!Complete()) { Check(); return; }      // without the whole content the pier is all there is: orders, letters and tanks wait as they are
    for (Pet& p : s.pets) if (p.fish != kNoFish) { if (p.fed > 1) p.mm10 = static_cast<uint16_t>(std::min<int>(kFish[p.fish].to * 10, p.mm10 + 1 + p.mm10 / 120)); if (p.fed) --p.fed; }      // who was fed grows a little
    for (Order& o : s.orders) if (o.kind && s.day - o.day > 5) o = Order{};      // nobody minds
    FillOrders(); Check(); Mail();
}
Order World::Make(int who) {
    Order o; o.who = static_cast<uint8_t>(who); o.day = s.day; const int known = Kinds(); int places[kPlaces], n = 0; if (s.base) places[n++] = s.base; else for (int p = 0; p < kPlaces; ++p) if (Open(p)) places[n++] = p;
    const fl pick = Rnd(); const int place = places[std::max(Pick(n), Pick(n))];
    if (pick < 0.42f) {      // a species one can catch in this season, seen before or common enough
        static constexpr fl heavy[kLevels] = {6.6f, 11, 15.5f, 21, 28};      // nobody is asked for what would be a fight for life with the line one has
        for (int k = 0; k < 60; ++k) { const int i = Pick(kFishCount); const Species& f = kFish[i]; if (!Lives(i, place) || !(f.seasons >> SeasonAt(place) & 1) || f.guard || f.rare >= kPrized || f.force > heavy[s.line] || (!s.count[i] && f.rare > (known > 40 ? kUncommon : kCommon)) || (f.hours == hNight && !s.lantern) || !(s.baits >> f.bait & 1) || (f.skies != wAny && f.rare)) continue; o.kind = oFish; o.what = static_cast<uint16_t>(i); o.need = static_cast<uint8_t>(f.rare == kCommon ? 1 + Pick(3) : 1); o.pay = static_cast<uint16_t>(o.need * Price(i, f.to * 6) * 2 + 8); return o; }
    }
    if (pick < 0.6f) { o.kind = oPlace; o.what = static_cast<uint16_t>(place); o.need = static_cast<uint8_t>(3 + Pick(3)); o.pay = static_cast<uint16_t>(o.need * (place < kPlaces ? 6 + kHomes[place].kinds / 4 : 26) + 10); return o; }
    if (pick < 0.76f) { static constexpr uint16_t k[5] = {40, 60, 80, 100, 130}; o.kind = oSize; o.need = 1; o.size = k[std::min(4, static_cast<int>(s.line + (Rnd() < 0.5f)))]; o.pay = static_cast<uint16_t>(o.size / 3 + 6); return o; }
    if (pick < 0.9f) { for (int k = 0; k < 20; ++k) { const int q = Pick(kTraits); int c = 0; for (int i = 0; i < kFishCount; ++i) if (Has(i, q) && s.count[i]) ++c; if (c < 2) continue; o.kind = oTrait; o.what = static_cast<uint16_t>(q); o.need = static_cast<uint8_t>(1 + Pick(2)); o.pay = static_cast<uint16_t>(o.need * 14 + known / 3); return o; } }
    o.kind = oFree; o.need = static_cast<uint8_t>(3 + Pick(3)); o.pay = static_cast<uint16_t>(o.need * 5 + known / 4 + 6); return o;
}
void World::FillOrders() {
    if (Complete()) for (int k = 0; k < kOrders; ++k) if (!s.orders[k].kind && (k == 0 || s.day >= k)) { const int most = s.lights & 1 ? kWhos : kWhos - 1; int who = Pick(most); for (int t = 0; t < 6; ++t) { bool taken = false; for (const Order& o : s.orders) taken |= o.kind && o.who == who; if (!taken) break; who = (who + 1) % most; } s.orders[k] = Make(who); }
}
bool World::Fits(const Order& o, int i, int mm) const { return !Complete() ? false : o.kind == oFish ? i == o.what : o.kind == oPlace ? Lives(i, o.what) : o.kind == oSize ? mm >= o.size * 10 : o.kind == oTrait ? Has(i, o.what) : false; }
int World::Give(int k) {
    Order& o = s.orders[k]; int n = 0; if (!o.kind) return 0;
    while (o.got < o.need) { int at = -1, worth = 1 << 30; for (int i = 0; i < s.hold_n; ++i) if (Fits(o, s.hold[i].fish, s.hold[i].mm10) && Price(s.hold[i].fish, s.hold[i].mm10) < worth) at = i, worth = Price(s.hold[i].fish, s.hold[i].mm10); if (at < 0) break; Drop(at); ++o.got; ++n; }      // the least dear of those that fit
    if (o.got >= o.need) { Earn(o.pay); ++s.delivered; Tell(Told::kOrderDone, o.who); o = Order{}; Check(); }
    return n;
}
void World::OrderText(const Order& o, bool zh, char* out, int size) const {
    const char* why = Text(xWhy + (o.who * 5 + static_cast<int>(Dice(o.day * 8 + o.who, o.what) % 5)) * 2 + zh); const int n = o.need;
    switch (o.kind) {
        case oFish: if (zh) std::snprintf(out, size, "%s，%d 条。%s", FishName(o.what, true), n, why); else std::snprintf(out, size, "%s, %d. %s", FishName(o.what, false), n, why); break;
        case oPlace: if (zh) std::snprintf(out, size, "%s的鱼，%d 条。%s", WaterName(o.what, true), n, why); else std::snprintf(out, size, o.what < kPlaces ? "%d fish from %c%s. %s" : "%d fish from here, %c%s. %s", n, WaterName(o.what, false)[0] | (o.what < kPlaces ? 32 : 0), WaterName(o.what, false) + 1, why); break;
        case oSize: if (zh) std::snprintf(out, size, "一条 %d 厘米以上的鱼。%s", o.size, why); else std::snprintf(out, size, "A fish of %d cm or more. %s", o.size, why); break;
        case oTrait: if (zh) std::snprintf(out, size, "%s，%d 条。%s", TraitName(o.what, true), n, why); else std::snprintf(out, size, "Something %s, %d. %s", TraitName(o.what, false), n, why); break;
        case oFree: if (zh) std::snprintf(out, size, "请放走 %d 条鱼。%s", n, "不用带来，放了就好。"); else std::snprintf(out, size, "Let %d fish go. %s", n, "No need to bring them."); break;
        default: std::snprintf(out, size, "%s", ""); break;
    }
}
int World::DateFish() const {      // asked for at every choice of an animal, and the same for a whole day: worked out again only when something it depends on has changed
    const DateKey k{outside, s.lights, s.day, s.base, s.boat, s.lantern, static_cast<uint8_t>(SeasonNow()), ContentTurn()}; if (date_fish_ == -2 || !(k == date_key_)) date_key_ = k, date_fish_ = DateFish_(); return date_fish_;
}
int World::DateFish_() const {
    const uint32_t day = outside ? static_cast<uint32_t>(outside) : s.day + 4000u; int n = 0, got = -1;
    for (int i = 0; i < kFishCount; ++i) { const Species& f = kFish[i]; if (f.rare > kRare || f.guard || !(f.seasons >> SeasonNow() & 1)) continue; bool open = s.base && Lives(i, s.base); for (int p = 0; p < kPlaces && !open; ++p) open = Lives(i, p) && (s.lights >> p & 1 || p == 0) && Open(p); if (!open || (f.hours == hNight && !s.lantern)) continue; if (Dice(day, 5) % static_cast<uint32_t>(++n) == 0) got = i; }
    return got;
}

// ---- tales: what has been told, what waits, what lies in the letter box ----
void World::Tell_(int slot) {
    s.seen[slot >> 3] |= 1 << (slot & 7); s.past[s.past_at] = {static_cast<uint16_t>(slot), s.day}; s.past_at = static_cast<uint8_t>((s.past_at + 1) % kMostPast);
}
bool World::Lately(int slot, int days) const { for (const Stub& p : s.past) if (p.slot == slot && p.day + days > s.day) return true; return false; }
int World::LastTold(int slot) const { int day = 0; for (const Stub& p : s.past) if (p.slot == slot) day = std::max<int>(day, p.day); for (const Stub& p : s.mail) if (p.slot == slot) day = std::max<int>(day, p.day); return day; }
void World::Later(int slot, int days) { for (Stub& d : s.due) if (d.slot == kNoSlot) { d = {static_cast<uint16_t>(slot), static_cast<uint16_t>(s.day + days)}; return; } }
void World::Post(int row, bool read) {
    const TaleRow& t = TaleAt(row); if (Told_(t.slot) && !t.cool) return; Tell_(t.slot);
    if (s.mail_n >= kMostMail) { for (int i = 1; i < s.mail_n; ++i) s.mail[i - 1] = s.mail[i]; --s.mail_n; if (s.spare) --s.spare; }
    if (read && s.spare == s.mail_n) ++s.spare;
    s.mail[s.mail_n++] = {t.slot, s.day}; ++s.letters; if (t.gift) Earn(t.gift); if (!read) Tell(Told::kLetter, row);
}
void World::Mail() {      // the post of a morning: first what somebody has promised, then what is due, at most two
    int n = 0; for (Stub& d : s.due) if (d.slot != kNoSlot && d.day <= s.day && n < 2) { const int row = TaleOf(d.slot); d = Stub{}; if (row >= 0) Post(row, false), ++n; }
    LookAt(*this); for (int i = 0; i < TaleCount() && n < 2; ++i) { const TaleRow& t = TaleAt(i); if (t.moment == mPost && t.weight >= 90 && !Told_(t.slot) && Holds(*this, t)) Post(i, false), ++n; }
    if (!n && Rnd() < 0.6f) { const int i = DrawTale(*this, mPost); if (i >= 0) Post(i, false); }
}
void World::Check() {
    if (s.boat >= kShip && !s.routes) s.routes = 1;      // the first chart lies in the ship
    const int n = Kinds(); int lamps = 0, golds = 0, old = 0, finds = 0, tanks = 0; bool metre = false, three = false, nine = false, thumb = false, shark = false;
    if (kPocket && Complete()) for (int p = 1; p < kPlaces; ++p) if (s.lights >> p & 1 && !(s.been >> p & 1) && Known(p, nullptr) < LightAt(p)) s.lights &= ~(1ull << p);      // the first pocket edition lit them too early: it did not know how many animals live there
    for (int p = 0; p < (Complete() ? kWaterCount : 1); ++p) { if (!(s.lights >> p & 1) && (p < kPlaces || s.visited >> p & 1) && Known(p, nullptr) >= LightAt(p)) { s.lights |= 1ull << p; Earn(p < kPlaces ? 20 + 25 * p : 400); Tell(Told::kLight, p); } lamps += s.lights >> p & 1; }
    uint16_t where = 0; for (int i = 0; i < kFishCount; ++i) if (s.count[i] && kFish[i].to) { const int mm = s.best[i]; golds += Rank(i, mm) == 3; old += kFish[i].rare == kLegend; metre |= mm >= 1000; three |= mm >= 3000; nine |= mm >= 9000; thumb |= kFish[i].from < 5; shark |= Has(i, qShark); for (int p = 0; p < kPlaces; ++p) if (Lives(i, p)) where |= 1 << p; }
    for (int i = 0; i < kFindCount; ++i) finds += s.finds[i] > 0;
    for (int t = 0; t < s.tanks; ++t) { int g = 0; for (const Pet& p : s.pets) if (p.fish != kNoFish && p.tank == t && Has(p.fish, qGlow)) ++g; if (g >= 3) Win(mkGlowTank); tanks += TankCount(t) > 0; }
    static constexpr struct { int at, mark; } kSteps[] = {{1, mkFirst}, {10, mkTen}, {30, mkThirty}, {60, mkSixty}, {100, mkHundred}, {150, mkHundredFifty}, {200, mkTwoHundred}};
    for (const auto& k : kSteps) if (n >= k.at) Win(k.mark);
    const struct { bool is; int mark; } all[] = {{n >= 600, mkAll}, {lamps >= 1, mkLamp}, {lamps >= 6, mkSixLamps}, {lamps >= 12, mkTwelveLamps}, {s.swings >= 1, mkSwing}, {s.swings >= 100, mkSwing100}, {s.perfect >= 10, mkPerfect}, {s.perfect >= 50, mkPerfect50}, {s.farthest >= 500, mkForty}, {s.farthest >= 650, mkSeventy}, {s.clean >= 25, mkClean},
        {metre, mkMetre}, {three, mkThree}, {nine, mkTen10}, {thumb, mkThumb}, {golds >= 1, mkGold}, {golds >= 25, mkGold25}, {s.freed >= 5, mkFree}, {s.freed >= 50, mkFree50}, {s.night >= 10, mkNight}, {s.rainy >= 10, mkRain}, {s.storms >= 1, mkStorm}, {old >= 1, mkOld}, {old >= 6, mkOldSix}, {old >= 12, mkOldAll}, {finds >= 1, mkFind}, {finds >= kFindCount, mkFindAll},
        {s.visitors >= 1, mkEvening}, {s.hearts >= 50, mkHearts}, {s.hearts >= 300, mkHearts300}, {tanks >= 6, mkTanks}, {s.guided >= 30, mkGuide}, {s.delivered >= 5, mkOrders}, {s.delivered >= 40, mkOrders40}, {s.boat >= 1, mkBoat}, {s.boat >= 5, mkFleet}, {s.rod == kLevels - 1 && s.line == kLevels - 1 && s.reel == kLevels - 1, mkTackle}, {s.earned >= 2000, mkStamps}, {s.earned >= 50000, mkStamps50k},
        {s.sent >= 1, mkCard}, {s.sent >= 10, mkCards10}, {s.snapped >= 10, mkSnap}, {SeasonNow() == kWinter && s.day_catch, mkWinter}, {s.day >= 4 * kSeasonDays, mkYear}, {s.day_new >= 5 && s.day > 0, mkBusy}, {shark, mkShark}, {where == (1 << kPlaces) - 1, mkEverywhere}, {s.baits == (1 << kBaits) - 1, mkBaits},
        {ModelsStanding(s) >= 1, mkModel}, {std::any_of(std::begin(s.models), std::end(s.models), [](const Model& m) { return PhaseOf(m) == mpStands && LookOf(m).flaw; }), mkFlawed}, {FamilyStands(s), mkWall}, {Whole(s, psFerry), mkFerry}, {Whole(s, psSextant) && Whole(s, psGlass) && Whole(s, psClock) && Whole(s, psCompass) && Whole(s, psSpyglass), mkTools}, {(s.been >> 51 & 15) == 15, mkDeep}};
    for (const auto& k : all) if (k.is) Win(k.mark);
}
}  // namespace games::tide
