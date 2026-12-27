// What all pages of "Tidings" share: the state, the hands, paper and letters, people, the motor, music, and the news that slides in from above.
#pragma once
#include "../extra/base.h"
#include "games/cards.h"
#include "games/keep.h"
#include "radio.h"
#include "swing.h"
#include "world.h"

namespace games::tide {

// ---- the hands, as pages want them ----
struct Keys {
    bool left = false, right = false, up = false, down = false, a = false, b = false, select = false;      // pressed now; the cross repeats when held
    bool hleft = false, hright = false, hup = false, hdown = false, ha = false, hb = false;                // held
    bool a_up = false; int wheel = 0; const Motion* motion = nullptr; int motions = 0; fl tilt_x = 0, tilt_y = 0;
};
enum PageId : uint8_t { pgHarbour, pgChart, pgSea, pgCatch, pgStall, pgShop, pgMail, pgBook, pgTanks, pgEvening, pgCard, pgLamp, pgNight, pgFilm, pgGlobe, pgTale, pgCert, pgModel, pgPages };

// ---- colours of the house ----
constexpr uint32_t kPaper = 0xf1e8d8, kPaper2 = 0xe2d6c2, kPaperInk = 0x2b2430, kFaint = 0x9b8d86, kBerryC = 0x8d3751, kGlass = 0x16141b, kGlass2 = 0x2a2630, kWarm = 0xffe2a0, kHoneyC = 0xdda54c, kSignal = 0xe93024, kPale = 0xd8d2d5, kDim = 0x8a8388;

// ---- brushes ----
// As Pen::Disc and Pen::Ring, which reckon like the page with double numbers: the processor of the card has none, and a disc would cost a fifth of a millisecond.
void Blob(Pen& p, fl x, fl y, fl r, uint32_t c);
void Hoop(Pen& p, fl x, fl y, fl r, uint32_t c, fl from = 0, fl to = 6.3f);

// ---- letters and small signs ----
int Say(Pen& p, const char* text, int x, int y, uint32_t ink, Align align = Align::kLeft, int edge = 0, uint32_t line = kCardInk);      // y: the line they stand on; returns the width
int SayWrap(Pen& p, const char* text, int x, int y, int width, int most, uint32_t ink, int from = 0, int high = 13);      // returns how many lines there are in all
int Tiny(Pen& p, const char* text, int x, int y, uint32_t ink, int64_t edge = -1);      // figures of 4 x 6 and : . / x % - +; returns the width
int TinyWidth(const char* text);
void Centi(char* out, int size, int mm, bool zh);                         // a length in words: 62 cm, 1.24 m
void Panel(Pen& p, int x, int y, int w, int h);                         // dark glass
void Sheet(Pen& p, int x, int y, int w, int h, bool holes = false);     // paper, with the edge of a stamp or without
void StampSign(Pen& p, int x, int y);                                   // 7 x 7: the money
int Money(Pen& p, uint32_t n, int right, int y, uint32_t ink, int64_t edge = -1);      // the sign and the number, right-aligned; returns the left end
void Heart(Pen& p, int x, int y, uint32_t c);
void SkySign(Pen& p, int sky, int moon, bool night, int x, int y);      // 11 x 9
void BaitSign(Pen& p, int bait, int x, int y, bool on = true);          // 9 x 9
void Tag(Pen& p, Mark what, const char* text, int x, int y, bool down, bool right, uint32_t ink = kCardWhite, int edge = 1);      // a key and what it does; right: the key stands at x, the text to its left
void Postmark(Pen& p, int x, int y, int r, uint32_t c, int turn = 0);   // a round stamp with waves
void Medal(Pen& p, int rank, int x, int y);                             // 7 x 7
// A small picture that a page needs while it is open. In the pocket it lies on the sheet, 160 x 43 pixels of four bytes, from pixel At on: two that are used together must not
// overlap, and what shall be there in the next picture has to be painted anew when pocket_room.wiped has changed. In the full edition each At has one of its own for good.
template <int At> Pen& Spare(int w, int h) {
    if constexpr (kPocket) { static Pen s(1, 1, nullptr); s.w = w; s.h = h; s.data = reinterpret_cast<uint32_t*>(pocket_room.sheet) + At; return s; } else { static Pen s(w, h); return s; }
}
void KeepRows(const Pen& p, int from, int to);                          // the pocket: rows of the picture onto the sheet, with 16 bits
void TakeRows(Pen& p, int from, int to);
Pen& Scratch(int which);                                                // two sheets of the size of the display that pages may draw on; the pocket edition has none (edition.h)
void Dim(Pen& p, int k);                                                // the picture steps back: k of 256 of its light stays
void LittleMark(Pen& p, int x, int y);                                  // the smiley, 11 x 10, as on printed matter

// ---- people: the neighbours, and the cat of the stall; who comes from elsewhere is a card with legs ----
void Somebody(Pen& p, int who, int x, int y, fl t, int face, int frame = -1, bool glad = false);      // Who; x: middle, y: feet
int HeadOf(int who);                                                    // the first of the 18 rows of it that a letter shows, if it stands on row 36
int FaceOf(int who);                                                    // its portrait (games/portrait.h), or kNoFace
void Cole(Pen& p, int x, int y, const Face& f, bool rod = false);        // the one who plays, 15 pixels high; x: middle, y: feet; rod: the hands are at it
void Guest(Pen& p, int kind, int x, int y, fl t, int face, int frame, bool glad, bool sit = false);
void Cat(Pen& p, int x, int y, fl t, int face, uint32_t c = 0x1c1b1f, bool sleeps = false);

// ---- the tower, the pier and all that is painted once for many pages ----
struct Air : Tones { fl day = 0; int sky = 0; fl dark = 0; uint32_t sea = 0, deep = 0, foam = 0, haze = 0; };      // the light of a moment in this weather over this water
void SetDay(int day);                                                     // for the length of the days beyond the polar circle
Air AirAt(int minute, int sky, int place);
void Heaven(Pen& p, const Air& a, int to, fl t, int moon, int minute, int shift = 0);      // sky, sun, moon, stars, clouds
void Backdrop(Pen& p, const Air& a, int place, int cam, int surf, fl t);      // what stands behind the water; surf: the row of the surface on the display
void UnderWater(Pen& p, const Air& a, int place, int cam, int surf, int layers, fl t);      // the cut through the water below it
constexpr int kLayer = 24;                                              // rows of one layer of water
void Ground(Pen& p, const Air& a, int water, int cam, int surf, int layers, fl t);      // the lake below the sea, and the whale
void Hollow(Pen& p, int surf, int x, int y);                             // the dark of the blue hole, but for the light round the hook
void Skin(Pen& p, const Air& a, int place, int cam, int surf, fl t);      // the surface itself, with its waves; the only part that must be new in every picture
void Weather(Pen& p, const Air& a, fl t, int wind, int floor);          // rain, snow, fog, lightning, in front of all
void Boat(Pen& p, int boat, int x, int y, fl t, const Air& a, bool lit);      // y: the waterline
void Bank(Pen& p, const Air& a, int place, int cam, int surf);         // where one stands to fish from the shore
void Tower(Pen& p, int x, int y, const Air& a, bool lamp, fl t);        // y: its foot; the lighthouse

// ---- the motor ----
enum Beat : uint8_t { fTick, fPeck, fPull, fLift, fSlow, fBite, fStrike, fThud, fSnap, fNew, fRare, fOld, fCoin, fHeart, fPage, fLamp, fSoonBeat, fSoonNear, fSoonSway, fSoonDive, fSoonJump, fNod, fLow, fHigh, fLoose, fBurn, fBeats };      // fSoon..: what an animal is about to do, felt before it does it; fNod: the tip of the rod; fLow, fHigh: the rod is; fLoose: the hook; fBurn: the line is cut, and then there is nothing

// ---- those whose portrait is shown (games/portrait.h) ----
void Portrait(Pen& p, int who, bool right, int rows, fl in);              // at the left or the right edge, coming in from there (in: 0..1)
class App;
class Visit {                                                           // somebody stands there for a moment when one comes, once a day; any key goes on
public:
    void Begin(App& g, int who);
    bool Step(App& g, const Keys& k);                                    // true: only this now
    bool Draw(Pen& p, App& g) const;
private:
    int who_ = -1; fl t_ = 0;
};
class Page {
public:
    explicit Page(App& a) : g(a) {}
    virtual ~Page() = default;
    virtual void Enter() {}
    virtual void Step(const Keys& k) = 0;
    virtual void Draw(Pen& p) = 0;
    virtual Keys Play() = 0;                                            // what the card does when it plays by itself
protected:
    App& g;
};

class App {
public:
    explicit App(uint32_t seed);
    char letter[1500] = {};      // the text of the letter that is being drawn: too large for a stack
    World w; Random r; Sink* out = nullptr; num* lamps = nullptr; bool zh = false; fl t = 0; bool automatic = false; int clumsy = 0;      // clumsy, for tests: HandKind (hand.h)
    int tally[8] = {};                                                   // for tests: fights, parts, parts without a mistake, eaten, and won, sharks, and taken, mistakes
   
    int shake_x = 0, shake_y = 0;
    const char* T(const char* en, const char* z) const { return zh ? z : en; }
    fl Rnd() { return static_cast<fl>(r()); }
    fl Rnd(fl a, fl b) { return a + (b - a) * Rnd(); }
    int Pick(int n) { return std::min(n - 1, static_cast<int>(Rnd() * n)); }

    // pages
    PageId page = pgHarbour, before = pgHarbour; int arg = 0;           // arg: what the page is about
    void Go(PageId p, int a = 0) { next_ = p; next_arg_ = a; going_ = true; }
    bool Turned(PageId* p) { if (!going_) return false; going_ = false; before = page; page = next_; arg = next_arg_; *p = page; since_ = 0; return true; }
    bool Going() const { return going_; }
    fl Since() const { return since_; }

    // what one hears and feels
    void Sound(const char* name, int n = 0) { if (out) out->Sound(name, n); }
    void Feel(Beat b);                                                  // a rhythm; a new one takes the place of a weaker one
    void Hum(fl level) { hum_ = level; }                                // a pull that goes on: 0..1, for this step only
    void Shake(fl s, fl hard) { shake_t_ = std::max(shake_t_, s); shake_ = hard; }
    void Stop(fl s) { stop_ = std::max(stop_, s); }                     // everything stands still for a moment (hit stop)
    Radio radio;
    void Voice(Call c, fl chance = 1) { radio.Say(*this, c, chance); }
    int visited[4] = {-1, -1, -1, -1};                                   // the day on which this one was last seen (Visit)
    void Speak(int who, int syllables) { voice_ = who; words_ = syllables; word_t_ = 0; }      // a murmur in the voice of this neighbour, as on the radio
    bool busy = false;                                                  // a page sets it in a step in which no news may slide in
    bool Stopped() const { return stop_ > 0; }
    void Tune(int n) { if (tune_ != n) tune_ = n, beat_ = 0, beat_t_ = 0, rest_ = 1.2f; }      // -1: silence
    void Hiss(fl hz, fl level, fl noise) { air_hz_ = hz; air_ = level; air_noise_ = noise; }      // the held tone: wind, waves, the line
    void Light(int i, fl v) { if (lamps) lamps[i] = std::max<num>(lamps[i], v); }

    // news slide in from above, one after the other
    void Toast(const char* a, const char* b = nullptr, int icon = 0);   // icon: 0 none 1 letter 2 postmark 3 stamp 4 lamp
    void DrawToast(Pen& p);
    bool Telling() const { return news_n_ > 0; }

    struct { int fish = -1, find = -1, mm10 = 0, legend = 0, form = 0; bool far = false; World::Entry entry; fl metres = 0; } got;      // what has just been landed
    struct { int fish = -1, mm10 = 0, tank = -1, minute = 0, sky = 0, place = 0; bool ready = false; int form = 0; } card;      // what the postcard shows

    struct { int id = 0, about = 0, arg = 0; PageId then = pgHarbour; } film;      // what the reel shows, and where it leads
    void Show(int id, int about, PageId then, int a = 0) { film.id = id; film.about = about; film.then = then; film.arg = a; Go(pgFilm); }
    int sign_test = -1;                                                  // for tests: this sign is shown now
    bool stay_test = false, deep_test = false;                            // for tests (jump.cc): it stays on this page; the hook goes down as far as it can
    int fight_test = -1; fl force_test = 0; int fish_test = -1;                              // for pictures: a fight begins with this; for tests: how hard the last one pulled
    int trial_test = -1;                                                 // for pictures: this technique is asked for at once (Sea)
    bool Reel(int id, int about, PageId then, int a = 0, fl chance = 1);      // a film in between, if it may come now; false: nothing happens
    bool Arrive() { const Water& q = kWaters[w.Now()]; const bool river = w.Abroad() && (q.scene == kReed || q.scene == kBrook || q.scene == kRain || q.scene == kMangrove); return Reel(w.Abroad() && std::fabs(q.lat) > 58 ? fiPolar : river ? fiRiver : fiArrive, 0, pgSea, 0, 0.85f); }      // the first cast at a new place
    bool watch = false;                                                 // for tests: the one who plays by himself looks at films to their end

    struct { int row = -1; PageId then = pgHarbour; int arg = 0, find = -1, fish = -1; bool asks = false; } tale;      // what is being told, and where it leads; asks: only the question of a letter
    bool Tale(int moment, PageId then, int a = 0, int just = -1, int mm10 = 0);      // something happens: false: nothing does
    int TakeLamp() { const int l = lamp_; lamp_ = -1; return l; }      // a place whose lamp has just been lit, or -1
    int LampDue() const { return lamp_; }
    void Feed(int tank) { fed_tank_ = tank; fed_t_ = 3; }                // flakes fall into this tank for three seconds
    fl Fed(int tank) const { return tank == fed_tank_ ? fed_t_ : 0; }
    void Dirty() { dirty_ = true; }
    void Tick(const Hands& h, Keys* k);                                 // once a step, before the page
    void After();                                                       // once a step, behind it
    void Load();
    bool Ready() const { return loaded_; }
    bool Strange() const { return strange_; }                            // the record is from a later version: it stays as it is, and nothing can be played
    void DrawStrange(Pen& p) const;
    void Turning() { if (dirty_ && saved_ > 45) Save(); }               // between two pages, while it is dark: writing may hold everything up for a moment
    void Save();
    void* Desk(); void Put(void* s);                                     // where a record lies while it is read or written
    bool Jump(const char* word);                                         // jump.cc, in test builds only
    void Clock(fl minutes);                                             // the day goes on
    fl part = 0;                                                        // of a minute
    Swing swing;

private:
    int voice_ = -1, words_ = 0; fl word_t_ = 0;
    PageId next_ = pgHarbour; int next_arg_ = 0; bool going_ = false; fl since_ = 0;
    struct { uint8_t ms[10]; uint8_t n = 0, at = 0, rank = 0; fl wait = 0; } feel_; fl hum_ = 0, hum_t_ = 0;
    fl shake_t_ = 0, shake_ = 0, stop_ = 0; int tune_ = -1, beat_ = 0; fl beat_t_ = 0, rest_ = 0; fl air_hz_ = 0, air_ = 0, air_noise_ = 0;
    struct News { char a[40], b[64]; int icon; } news_[6]; int news_n_ = 0; fl news_t_ = 0;
    int fed_tank_ = -1; fl fed_t_ = 0; Keep keep_{kPocket ? "tidepock" : "tidings"}; bool dirty_ = false, loaded_ = false, lost_ = false, strange_ = false; int tries_ = 0; fl wait_ = 0; int lamp_ = -1; fl saved_ = 0, reel_t_ = 0;
    bool was_[7] = {}; fl held_[4] = {};
};

App& AppOf(Game& g);                                                    // for tests
Page* NewHarbour(App& a);
Page* NewChart(App& a);
Page* NewSea(App& a);
Page* NewTale(App& a);
Page* NewCert(App& a);
struct TaleRow;
const char* SenderOf(const TaleRow& t, bool zh);
int DrawLetter(Pen& p, App& g, int row, int day, int x, int from, fl t);      // on its sheet; returns how many lines it has
void DrawStamp(Pen& p, int slot, int x, int y, int n);                     // the stamp of a letter, n wide
bool Asks(const World& w, int row);                                       // it waits for an answer
Page* NewCatch(App& a);
Page* NewStall(App& a);
Page* NewShop(App& a);
Page* NewModels(App& a);
Page* NewMail(App& a);
Page* NewBook(App& a);
Page* NewTanks(App& a);
Page* NewEvening(App& a);
Page* NewCard(App& a);
Page* NewLamp(App& a);
Page* NewNight(App& a);
Page* NewFilm(App& a);
Page* NewGlobe(App& a);
void DrawTank(Pen& p, App& a, int tank, int x, int y, int w, int h, fl t, bool plain = false);      // a tank with all that swims in it
void DrawPostcard(Pen& p, App& a);                                      // 160 x 86, as it is printed
}  // namespace games::tide
