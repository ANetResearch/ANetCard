// The state of "Tidings" and its rules without any picture: the day and the weather, what bites where, money, tackle, orders, letters, the tanks,
// the log book and the postmarks. All that is saved stands in Saved.
#pragma once
#include <cstddef>

#include "fish.h"

namespace games::tide {

// ---- what is saved ----
constexpr uint16_t kSaveVersion = 2;                                     // 1: the home coast alone, 288 species (Take1 in world.cc reads it)
constexpr int kMostHold = 24, kMostTanks = 10, kPerTank = 5, kMostPets = kMostTanks * kPerTank, kOrders = 3, kMostFinds = 48, kMostMail = 24, kMostPast = 72, kMostDue = 12;
constexpr uint16_t kNoFish = 0xffff, kNoSlot = 0xffff;
struct Caught { uint16_t fish = kNoFish, mm10 = 0; uint8_t form = 0; };                   // a tenth of a centimetre
struct Model { uint16_t fish = kNoFish, mm10 = 0, day = 0; uint8_t look = 0, state = 0; };      // a model of a fish (model.h): when it is ready; how it looks; what became of it
constexpr int kMostModels = 20, kModelKinds = 45;                        // from so many kinds on Jules makes them
struct Pet { uint16_t fish = kNoFish, mm10 = 0; uint8_t tank = 0, fed = 0, form = 0; };
struct Order { uint8_t who = 0, kind = 0, need = 0, got = 0; uint16_t what = 0, size = 0, pay = 0, day = 0; };      // kind 0: empty
struct Stub { uint16_t slot = kNoSlot, day = 0; };                      // a tale (tale.h) and a day
// What the hand did in a hundred fights: signs before a movement, and those answered in time; strikes, and the sum of the time each took, in hundredths of a second; casts, and the perfect ones.
struct HandRow { uint16_t asked = 0, answered = 0, strikes = 0, slow = 0, casts = 0, perfect = 0; };
struct Saved {
    uint32_t seed = 1, stamps = 0, earned = 0;
    uint16_t day = 0, minute = 5 * 60 + 30;                             // the first day is 0; minutes since midnight, up to 26 hours
    uint8_t place = 0, boat = 0, rod = 0, line = 0, reel = 0, crate = 0, lantern = 0, tanks = 2, baits = 1, bait = 0;
    uint8_t opened = 0, luck = 0, hold_n = 0, mail_n = 0, told = 0, spare = 0;      // opened: the evening of this day is over; told: hints already given (bits 0..7); spare: letters that have been read
    uint64_t lights = 0, visited = 0; uint8_t base = 0, routes = 0; uint16_t seen_day = 0; uint32_t letters = 0, sailed = 0;      // base: where the ship lies, 0: at home; sailed: kilometres
                  // lights: places whose lamp burns; letters: how many have come
    uint16_t count[kMostFish] = {}, best[kMostFish] = {}, first[kMostFish] = {};      // how many, the longest (mm10), the day of the first + 1
    uint8_t finds[kMostFinds] = {};
    Caught hold[kMostHold] = {}; Pet pets[kMostPets] = {}; uint8_t decor[kMostTanks][2] = {}; uint8_t sand[kMostTanks] = {};
    Order orders[kOrders] = {}; Stub mail[kMostMail] = {};
    uint32_t marks[2] = {};                                             // postmarks, bits
    uint32_t casts = 0, swings = 0, perfect = 0, landed = 0, lost = 0, snapped = 0, freed = 0, visitors = 0, hearts = 0, delivered = 0;
    uint16_t farthest = 0, sent = 0, streak = 0, guided = 0, night = 0, rainy = 0, storms = 0, clean = 0;      // farthest: tenths of a metre
    uint16_t day_catch = 0, day_new = 0; uint32_t day_pay = 0;           // for the page at the end of a day
    uint8_t seen[128] = {}, done[128] = {}, flags[16] = {}, counts[16] = {};      // tales told, tales answered (bits, by slot); what the choices have left behind
    Stub past[kMostPast] = {}, due[kMostDue] = {}; uint8_t forms[kMostFish] = {}, names[kUnknown][2] = {};             // which Form1 of a kind one has seen (bits); what the unknown are called
    uint16_t dry = 0, dry_far = 0; Caught fled; uint8_t fled_at = 0; uint16_t fled_day = 0;      // catches since the last rare one, since the last very rare one; the one that got away: where and when
    uint8_t certs[24] = {}, pen[2] = {};                                 // certificates that have been announced (bits, CertBit); the two words of the pen name
    uint8_t signs[12] = {}; uint8_t past_at = 0, day_cast = 0;      // signs: how often each sign on the water has led to a bite
     uint16_t empty = 0, empties = 0;      // the last ones told; letters that will come; days in a row, and in all, without a fish
    int32_t date = 0;                                                   // the day outside whose postcard has been read
    uint8_t films[64] = {}; uint64_t been = 0;                                         // how often each short film has been shown, up to 15 times, two in a byte; the waters one has fished in
    Model models[kMostModels] = {};
    uint8_t pieces[10] = {}; uint16_t piece_dry = 0;                    // what has been found of the ferry, the instruments and the charts (bits, piece.h); catches since the last piece
    uint16_t craft[8] = {}, craft_day = 0; uint8_t crafts = 0, craft_next = 0;                    // how often each technique has been done well; the day of the last lesson; which have been told of (bits)
    uint8_t works = 0;                                                  // how many of the public works stand (works.h)
    uint8_t labels[kWaterMost / 2] = {}, gilts[kWaterMost / 2] = {};      // the matchbox labels one has, and those with a gilt edge (bits, label.h)
    uint16_t free_fish[kMostFish / 16] = {};                            // species that have been let go once, bits
    // ---- from here on: what records have not had from the start (kFirstSaved). Older ones read as noughts here, so nought must mean "as before". ----
    alignas(8) uint8_t back[3] = {}, hand_n = 0;                        // rod, line, reel: how many steps behind the newest is the one in use; fights since the last full hundred
    uint16_t hundreds = 0; HandRow hand_first, hand_last, hand_now;     // the first hundred fights, the last full hundred, and those since
};

constexpr int kFirstSaved = 7088;                                       // the size of the first records of version 2
static_assert(offsetof(Saved, back) == kFirstSaved && sizeof(Saved) + 20 <= 7168);

// ---- the day ----
enum Season : uint8_t { kSpring, kSummer, kAutumn, kWinter };
constexpr int kSeasonDays = 5;
enum Sky : uint8_t { kClear, kCloud, kRainy, kFoggy, kStormy, kSnowy, kSkies };
constexpr int kNightFall = 19 * 60 + 30, kDawnMin = 5 * 60, kDayEnd = 26 * 60, kOpenFrom = 16 * 60;
fl LightOf(int minute);                                                  // for Light(): 0 first light .. 1 night
int HourBit(int minute);                                                 // hDawn ...
const char* SkyName(int sky, bool zh);
const char* SeasonName(int season, bool zh);

// ---- the waters ----
struct Water {
    fl lat, lon; uint16_t homes;                                         // where on earth; which kinds of water there are: P(kKelp) | ...
    uint8_t scene, route, layers; uint16_t metres;                       // how it looks (a Place); the chart it takes to get there; how deep: layers, and metres of each
};
extern const Water kWaters[];
extern const int kWaterCount;
const char* WaterName(int i, bool zh);
const char* WaterSay(int i, bool zh);
struct Home {                                                            // the twelve of the home coast
    uint8_t boat, kinds;                                                 // what it takes to get there: a boat, and so many species in the log
    uint16_t trip;                                                       // minutes there and back
    int16_t x, y;                                                        // on the chart
    uint8_t shore;                                                       // 1: fished from the shore
};
extern const Home kHomes[kPlaces];
struct Route { const char *en, *zh, *say_en, *say_zh; uint16_t price; };
constexpr int kRoutes = 5, kShip = 4;                                    // the charts of the world; the boat that crosses oceans
extern const Route kRouteCharts[kRoutes];

// ---- things to have ----
struct Ware { const char *en, *zh; int price; const char *say_en, *say_zh; };
constexpr int kLevels = 5;
// Tackle is worth having for being different, not for being more: each has something it does better than the others and something it does worse, and one takes the one that suits
// the day (the workshop; Saved::back). Only a longer cast and a deeper reel open anything.
struct RodRow { fl range, press, leap, quick; };                         // metres of the longest cast; how much sooner an animal tires against it; how much of the hold a leap costs; how long a strike counts as clean or good
struct LineRow { fl strength, bite, warn, leap, jar; };                       // in the measure of Species::force; how soon a fish takes notice, in clear water; how early one feels what it is about to do; as above; how much of the hold a second of reeling against a large one's run costs
struct ReelRow { fl speed, give; uint16_t spool; uint8_t layers; };      // metres a second; how fast the line loosens when one lets go; metres of line; layers it reaches
extern const RodRow kRodRows[kLevels]; extern const LineRow kLineRows[kLevels]; extern const ReelRow kReelRows[kLevels];
struct Wares { int first; Ware operator[](int i) const; };              // their names and sentences are read from the packed file (content/tidings/words.txt)
extern const Wares kBoats, kRods, kLines, kReels, kCrates, kBaitWares, kLanternWare, kTankWare;
int TankPrice(int have);

// ---- what the water shows: never the animal itself (sea.cc), and what one has learnt about it (the notebook in book.cc) ----
enum SignId : uint8_t { gsShadow, gsRings, gsSwirl, gsBubbles, gsFlash, gsFry, gsBirds, gsFin, gsWeed, gsGlow, gsSheen, kSigns };
struct SignRow { const char *en, *zh, *say_en, *say_zh, *more_en, *more_zh; };      // its name; what it means; what one knows after many times
struct Signs { SignRow operator[](int i) const; };
extern const Signs kSignRows;

// ---- people and their letters ----
enum Who : uint8_t { kXiaohong, kJules, kHenrietta, kSeven, kDou, kKeeper, kWhos };      // the order stands in saved games
struct Person { const char *en, *zh, *what_en, *what_zh; uint32_t line; };
extern const Person kPeople[kWhos];
enum OrderKind : uint8_t { oNone, oFish, oPlace, oSize, oTrait, oFree };      // a species; anything from a place; anything so long; a kind of look; let so many go
enum Trait : uint8_t { qGlow, qFlat, qLong, qRound, qBars, qSpots, qSpiny, qTiny, qHuge, qShark, qRiver, qOdd, kTraits };
bool Has(int fish, int trait);
const char* TraitName(int trait, bool zh);

// ---- postmarks ----
struct MarkRow { const char *en, *zh, *say_en, *say_zh; };
struct Marks { MarkRow operator[](int i) const; };
extern const Marks kMarks;
extern const int kMarkCount;

enum Grade : uint8_t { rCommon, rUncommon, rRare, rVeryRare, rLegendary, rUnknown, kGrades };
const char* GradeName(int grade, bool zh);
enum SpecialKind : uint8_t { pRun, pGuest, pBloom, pBig, kSpecials };      // a shoal passes; a rare one has been seen; the water is full of light; everything is larger than it should be
struct Told { enum What : uint8_t { kMark, kLight, kOrderDone, kLetter, kHint, kCert, kLabel } what; int n; };      // news for the display

class World {
public:
    Saved s;
    Random r;
    void Fresh(uint32_t seed);
    bool Take1(const void* data, int n);                                 // a saved game of version 1; false: it is none
    void Mend();                                                         // after loading: nothing out of range

    int SeasonAt(int water) const { return (s.day / kSeasonDays + (kWaters[water].lat < 0 ? 2 : 0)) % 4; }      // the other half of the earth has the other half of the year
    int SeasonNow() const { return SeasonAt(Now()); }
    int Now() const { return !Complete() ? 0 : s.place ? s.place : s.base; }               // the water one is at
    int SkyAt(int day, int minute, int water) const;
    int sky_test = -1;                                                   // for tests: this weather
    int SkyNow() const { return sky_test >= 0 ? sky_test : SkyAt(s.day, s.minute, Now()); }
    fl ClearAt(int water) const;                                         // how far one sees into the water there, now: 0 not at all .. 1 to the ground
    int Moon() const { return (s.day + 3) % 8; }                         // 4: full
    int HourNow() const { return HourBit(s.minute); }

    int Kinds() const;                                                   // in the log
    int Known(int place, int* of) const;                                 // of those that live there; the one that is in no book is not counted
    int LightAt(int place) const;                                        // so many species light the lamp there
    bool Open(int place) const;                                          // can one fish there today: from the quay, or from where the ship lies
    bool Abroad() const { return Complete() && s.base != 0; }      // a pocket without the whole content is at the pier, and the record keeps where the ship lies
    int Trip(int water) const { return water < kPlaces ? kHomes[water].trip : 20; }      // minutes there and back; abroad the ship lies in the water one fishes
    static bool Shore(int water) { return water < kPlaces && kHomes[water].shore; }
    struct Voyage { int km = 0, days = 0, fare = 0; bool chart = false, ship = false; };      // chart, ship: one has them
    Voyage To(int water) const;
    void Sail(int water);                                                // pays, and lets the days go by
    bool Lives(int fish, int water) const { return kFish[fish].where >> water & 1; }
    bool Bites(int fish, int place, int minute, int sky) const;          // now, there
    // The weeks differ. For seven days a kind is plentiful in a water (1), scarce there (-1), or as always (0); and one in six keeps other hours than the book says.
    // Which ones, only this player's sea knows. Nobody wanders to where he does not live.
    int Drift(int fish, int water) const;
    int HoursOf(int fish) const;
    int GradeOf(int fish, int water) const;                              // how rare it is there: Grade
    void Odds(int water, int sky, fl far, fl out[kGrades]) const;        // the chance of each grade there and now, in all 1
    fl Weight(int fish, int place, int layer, int bait, int sky, int date) const;      // among those of its grade; 0: not now
    int Choose(int place, int layer, fl far, int bait);                  // the species of the next shadow, -1: a find
    int LegendOf(int place) const;
    bool LegendReady(int place) const;
    int Trail(int place) const { int n = 0; if (place < kPlaces) for (const uint16_t q : kTrail[place]) n += q < 1024 && Told_(q); return n; }      // how many of the three letters about it one has had
    int Wanted() const { for (int p = 0; p < kPlaces; ++p) if (const int i = LegendOf(p); i >= 0 && !s.count[i] && Open(p) && s.lights >> p & 1 && Trail(p) == 3) return p; return -1; }      // an old one one knows how to meet
    fl Tide(int water) const;                                            // -1 ebb .. 1 flood; 0 in lakes and rivers
    bool Storm(int sky) const;                                           // within the hour, and not yet here
    struct Special { int water = 0, kind = 0, fish = -1, from = 0, to = 0; };      // what is out of the ordinary somewhere today: SpecialKind, between two minutes of the day
    Special Today(int k) const;                                          // k: 0..2
    const Special* Here(int water, int kind) const;                      // is it so there now
    int FormOf();                                                        // of the next animal: Form1
    void Fled(int fish, int mm10);                                       // it got away: it may come again
    int SizeOf(int fish, fl far);                                        // mm10
    int Rank(int fish, int mm10) const;                                  // 0..3 by the size: plain, bronze, silver, gold
    int Price(int fish, int mm10) const;
    int Charm(int fish, int mm10) const;                                 // what visitors give for it

    int InUse(int what) const { const int have = what == 0 ? s.rod : what == 1 ? s.line : s.reel; return std::max(0, have - s.back[what]); }      // 0 rod, 1 line, 2 reel
    const RodRow& Rod() const { return kRodRows[InUse(0)]; }
    const LineRow& Line() const { return kLineRows[InUse(1)]; }
    const ReelRow& Reel() const { return kReelRows[InUse(2)]; }
    void Fight();                                                        // one begins: the counts of the hand go on to the next hundred
    fl Range() const;                                                    // metres of the longest cast
    fl Strength() const;                                                 // of the line, in the measure of Species::force
    fl ReelSpeed() const;                                                // metres a second
    fl Spool() const;                                                    // metres of line
    int Layers(int place) const;                                         // how many the reel reaches there
    int HoldRoom() const;

    struct Entry { bool form = false, fresh = false, record = false, date = false; int rank = 0, label = 0; };      // label: GiveLabel
    Entry Note(int fish, int mm10, int form = 0);                                      // into the log book; date: the fish of the day
    void Free(int fish);                                                 // let go
    bool Store(int fish, int mm10, int form = 0);                                      // into the crate
    void Drop(int hold);
    int SellAll();                                                       // what is left in the crate after orders; the stamps for it
    int Worth() const;
    bool Pay(int n) { if (s.stamps < static_cast<uint32_t>(n)) return false; s.stamps -= n; return true; }
    void Earn(int n) { s.stamps = std::min<uint32_t>(s.stamps + n, 999999); s.earned = std::min<uint32_t>(s.earned + n, 9999999); s.day_pay += n; }

    static int TankMost(int tank) { return tank < 5 ? 60 : tank < 8 ? 150 : 250; }      // the longest animal it takes, in cm: large ones need large tanks
    int TankCount(int tank) const;
    bool ToTank(int hold, int tank);                                     // from the crate
    int PetAt(int tank, int k) const;
    void Feed(int tank);
    int TankCharm(int tank) const;

    int FilmSeen(int id) const { return s.films[id >> 1 & 63] >> (id & 1) * 4 & 15; }
    void SeeFilm(int id) { if (FilmSeen(id) < 15) s.films[id >> 1 & 63] = static_cast<uint8_t>(s.films[id >> 1 & 63] + (id & 1 ? 16 : 1)); }
    bool Told_(int slot) const { return s.seen[slot >> 3] >> (slot & 7) & 1; }
    void Tell_(int slot);                                                // it has been told now
    bool Lately(int slot, int days) const;
    int LastTold(int slot) const;                                         // the day, or 0
    void Later(int slot, int days);                                      // a letter that will come
    void Post(int row, bool read);                                       // into the letter box; read: it was read at once, out of a bottle
    void Mail();
    void NextDay();
    void FillOrders();
    bool Fits(const Order& o, int fish, int mm10) const;
    int Give(int order);                                                 // hands over what fits from the crate; how many
    void OrderText(const Order& o, bool zh, char* out, int size) const;
    int DateFish() const;
    int DateFish_() const;
    struct DateKey { int64_t outside = 0; uint64_t lights = 0; uint16_t day = 0; uint8_t base = 0, boat = 0, lantern = 0, season = 0; unsigned turn = 0; bool operator==(const DateKey&) const = default; }; mutable DateKey date_key_; mutable int date_fish_ = -2;                                                // the fish of the day outside (or of this day)
    int Certify();                                                       // announces the certificates that have been earned since; the row of the best of them, or -1
    int Lesson() const;                                                  // the technique that somebody would tell of now, or -1
    int outside = 0;                                                     // the day outside, 0: not known

    void Check();                                                        // postmarks, lamps and letters that are due now
    bool News(Told* t) { if (!news_n_) return false; *t = news_[0]; for (int i = 1; i < news_n_; ++i) news_[i - 1] = news_[i]; --news_n_; return true; }
    bool Hint(int n) { if (s.told >> n & 1) return false; s.told |= 1 << n; return true; }
    fl Rnd() { return static_cast<fl>(r()); }
    int Pick(int n) { return std::min(n - 1, static_cast<int>(Rnd() * n)); }

private:
    void Tell(Told::What w, int n) { if (news_n_ < 12) news_[news_n_++] = {w, n}; }
    void Win(int mark) { if (s.marks[mark >> 5] >> (mark & 31) & 1) return; s.marks[mark >> 5] |= 1u << (mark & 31); Tell(Told::kMark, mark); }
    Order Make(int who);
    Told news_[12]; int news_n_ = 0;
};
uint32_t Dice(uint32_t a, uint32_t b);                                   // the same two numbers, the same chance
}  // namespace games::tide
