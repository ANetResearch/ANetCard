// What the shelf asks of a game. A game draws into a picture of 160 x 86 pixels, moves in whole steps of 1/60 s, knows nothing of the card it
// runs on, and is the same on a computer (host/) and on the board.
#pragma once
#include <cstdint>
#include <memory>

#include "games/pen.h"

namespace games {

constexpr num kStep = 1.0 / 60;

// One reading of the motion sensor: acceleration in g, rotation in degrees a second, and the seconds since the reading before.
// x to the right edge of the display, y to its upper edge, z out of it towards the eyes.
// a: whether A was down at that moment (1, 0), so that a game knows to a few milliseconds when it was let go, however slowly it draws; -1: not known.
struct Motion { float ax, ay, az, gx, gy, gz, dt; int a = -1; };

// The hands for one step. point: something leads (the finger on a board with a touch panel; games on the page also know the mouse).
struct Hands {
    bool left = false, right = false, up = false, down = false, a = false, b = false;
    bool point = false, point_down = false, touch = false;
    num x = 0, y = 0;                  // px of the display, 320 x 172
    int wheel = 0;                     // notches of the wheel since the last step
    float tilt_x = 0, tilt_y = 0;      // the card held at a slant, -1..1 (about 40 degrees); where a ball on the display would roll; 0 without a motion sensor
    float loud = 0;                    // what the microphone hears, 0..1; only for a game whose Meta asks for it
    bool select = false;               // only for a game with pages of its own (Meta::keeps_b), and b as well
    const Motion* motion = nullptr;    // what the sensor has read since the last step, for a game with Meta::uses_motion; valid during the step
    int motions = 0;
};

// The time outside. day: days since 1970, minute: of the day, both where the card is; not every card knows them.
struct Clock { bool known = false; int day = 0, minute = 0; };

// What a game tells while it runs.
class Sink {
public:
    virtual ~Sink() = default;
    virtual void Sound(const char* name, int n = 0) = 0;
    virtual void Rumble(int ms) { (void)ms; }      // the motor, beyond what belongs to a sound
    // A tone that is held until it is changed; level 0 ends it. noise: 0 a clear tone, 1 the hiss of an empty wave
    virtual void Hold(float hz, float level, float noise = 0) { (void)hz; (void)level; (void)noise; }
    // For games that go on for longer than an evening. What is saved is kept in the card under a short name (keep.h makes it safe);
    // Load returns the bytes there are, 0: none, -1: it cannot be read now. Save may return before it is written.
    virtual int Load(const char* name, void* data, int most) { (void)name; (void)data; (void)most; return 0; }
    virtual bool Save(const char* name, const void* data, int n) { (void)name; (void)data; (void)n; return false; }
    virtual bool Chinese() { return false; }
    virtual Clock Outside() { return {}; }
    // A picture to give away, kept as a file (PNG, each pixel two by two) on the memory card.
    enum class Picture : uint8_t { kNone, kBusy, kKept, kNoCard };
    virtual void KeepPicture(const char* name, const Pen& p) { (void)name; (void)p; }
    virtual Picture PictureState() { return Picture::kNone; }
    // A computer or phone at the other end (docs/link.md): whole frames of at most 180 bytes. State: 0 this card has no way, 1 it waits, 2 somebody listens.
    virtual void Wire(bool open) { (void)open; }
    virtual int WireState() { return 0; }
    virtual bool WireSend(const uint8_t* frame, int n) { (void)frame; (void)n; return false; }
    virtual int WireTake(uint8_t* frame, int most) { (void)frame; (void)most; return 0; }      // the next one that has come; 0: none
};
class HandSource {
public:
    virtual ~HandSource() = default;
    virtual Hands Next() = 0;                      // asked once before each step
};

struct Meta {
    const char *id, *name_en, *name_zh;
    const char *unit_en, *unit_zh;                 // the score: "{n} m"
    float hour;                                    // the light over the shelf, 0..1 (Light)
    enum Way : uint8_t { kA, kCross, kBoth, kTilt, kVoice, kWheel } hands;      // what the first hint shows
    bool uses_tilt = false, uses_voice = false, page_of_its_own = false;
    bool uses_motion = false, uses_wheel = false;  // the readings of the motion sensor one by one (Hands::motion); the wheel at the edge of the card
    bool keeps_b = false;                          // it has pages: B and SELECT belong to it while it runs, and START shows the way out
    bool endless = false;                          // it has no end: its score counts whenever it is left
};

class Player {      // the one who plays when nobody does
public:
    virtual ~Player() = default;
    virtual Hands Step() = 0;
};

class Game {
public:
    virtual ~Game() = default;
    virtual void Run(num dt, HandSource& hands, Sink& out) = 0;      // dt seconds go by, in whole steps
    virtual Pen& Draw() = 0;                                         // the picture as it is now
    virtual int Score() const = 0;
    virtual bool Over() const = 0;
    virtual void Rest(Sink& out) { (void)out; }                      // it is paused, left or closed: the moment to save
    virtual Player* Auto() { return nullptr; }                       // the same one each time; the game keeps it
    // A last page of its own instead of the score in figures (Meta::page_of_its_own). t: ms since the end. Returns whether everything stands.
    virtual bool LastPage(Pen& p, num t, Sink& out, bool chinese) { (void)p; (void)t; (void)out; (void)chinese; return true; }
    virtual bool Jump(const char* word, Sink& out) { (void)word; (void)out; return false; }      // for tests: straight to a place in it
    int shake_x = 0, shake_y = 0;                                    // the whole picture stands this many pixels aside (a door that falls shut)
    num lamps[6] = {};                                               // 0..4 the row, 5 the one that stands apart; 0..1
};

struct Entry {
    const Meta& meta;
    Game* (*begin)(uint32_t seed, int best);
    void (*cover)(Pen& label, num t);      // the label of its cartridge, 72 x 48 pixels; t: seconds since it is lit
};

// Only on the card: they use what a page has not got (src/extra)
extern const Meta kStackMeta, kBoatMeta, kLanternMeta, kFishMeta, kLightsMeta, kRadioMeta, kRemoteMeta;
Game* BeginStack(uint32_t seed, int best);
Game* BeginBoat(uint32_t seed, int best);
Game* BeginLantern(uint32_t seed, int best);
Game* BeginFish(uint32_t seed, int best);
Game* BeginLights(uint32_t seed, int best);
Game* BeginRadio(uint32_t seed, int best);
Game* BeginRemote(uint32_t seed, int best);
void CoverStack(Pen& p, num t);
void CoverBoat(Pen& p, num t);
void CoverLantern(Pen& p, num t);
void CoverFish(Pen& p, num t);
void CoverLights(Pen& p, num t);
void CoverRadio(Pen& p, num t);
void CoverRemote(Pen& p, num t);

// The large one (src/angler)
extern const Meta kTidingsMeta;
Game* BeginTidings(uint32_t seed, int best);
void CoverTidings(Pen& p, num t);

// The four of the page
extern const Meta kSmallMeta, kRunMeta, kQuietMeta, kPalaceMeta;
Game* BeginSmall(uint32_t seed, int best);
Game* BeginRun(uint32_t seed, int best);
Game* BeginQuiet(uint32_t seed, int best);
Game* BeginPalace(uint32_t seed, int best);
void CoverSmall(Pen& p, num t);
void CoverRun(Pen& p, num t);
void CoverQuiet(Pen& p, num t);
void CoverPalace(Pen& p, num t);

}  // namespace games
