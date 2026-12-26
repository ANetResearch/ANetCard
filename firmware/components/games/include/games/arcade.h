// The games of the card: the shelf they stand on, their beginning, pause and end. After arcade.js, shelf.js and pad.js of the page, for as many games
// as there are: four stand in the board at a time, and it moves on.
//
// On the shelf: left, right and the wheel choose, A or START puts the cartridge in, B leaves. In a game: START pauses, B goes back to the shelf,
// where the game waits in its cartridge, SELECT leaves the games. After the end A begins again at once.
// Knows nothing of the hardware: what it needs comes through Host, its picture is 160 x 86 pixels, times are in ms.
#pragma once
#include <memory>

#include "games/cards.h"
#include "games/game.h"

namespace games {

struct Shell { uint32_t face, edge, shade; };                         // the colours of a cartridge
struct Cartridge { Entry entry; Shell shell; Art sign; Inks inks; const char* sounds; };      // sounds: made while its title stands
extern const Cartridge* const kShelf[];
extern const int kShelfCount;
int ShelfIndex(const char* id);                                       // -1: none

enum class Button : uint8_t { kLeft, kRight, kUp, kDown, kA, kB, kStart, kSelect };

class Host {
public:
    virtual ~Host() = default;
    virtual void Sound(const char* name, int n, float soft) = 0;
    virtual void Rumble(int ms) = 0;
    virtual void Hold(float hz, float level, float noise) = 0;        // a tone that is held; level 0 ends it
    virtual void Prepare(const char* sounds) = 0;
    virtual int Best(const char* id) = 0;
    virtual void KeepBest(const char* id, int n) = 0;
    virtual bool Chinese() = 0;
    virtual uint32_t Seed() = 0;
    virtual void Senses(bool tilt, bool voice) = 0;                   // the running game needs them
    // For a game that saves, swings or gives pictures away (game.h, Sink); a host without them leaves them out.
    virtual void Motions(bool on) { (void)on; }                       // the running game wants every reading: Arcade::Swing
    virtual int Load(const char* name, void* data, int most) { (void)name; (void)data; (void)most; return 0; }
    virtual bool Save(const char* name, const void* data, int n) { (void)name; (void)data; (void)n; return false; }
    virtual Clock Outside() { return {}; }
    virtual void KeepPicture(const char* name, const Pen& p) { (void)name; (void)p; }
    virtual Sink::Picture PictureState() { return Sink::Picture::kNone; }
    virtual void Wire(bool open) { (void)open; }
    virtual int WireState() { return 0; }
    virtual bool WireSend(const uint8_t* frame, int n) { (void)frame; (void)n; return false; }
    virtual int WireTake(uint8_t* frame, int most) { (void)frame; (void)most; return 0; }
};

class Arcade : private Sink, private HandSource {
public:
    explicit Arcade(Host& host);
    ~Arcade() override;
    void Open(num now);                                               // the shelf comes
    bool Key(Button k, bool down, num now);                           // false: leave the games
    void Turn(int notches, num now);                                  // the wheel
    void Point(bool down, bool lead, num x, num y, num now);          // a finger on the picture, px of the display
    void Feel(float tilt_x, float tilt_y, float loud) { tilt_x_ = tilt_x; tilt_y_ = tilt_y; loud_ = loud; }
    void Swing(const Motion* m, int n);                               // readings of the motion sensor since the last Move
    bool WantsWheel() const { return mode_ == Mode::kRun && M().uses_wheel; }
    bool Endless() const { return M().endless; }
    bool Move(num dt, num now);                                       // dt: seconds; false: nothing moves
    Pen& Draw(num now);
    void Lamps(num out[6], num now) const;
    void Pause(num now);                                              // the card sleeps, or somebody calls
    void Close();                                                     // memory back; a game that waits is lost
    // for tests: the card plays this game by itself
    bool Watch(const char* id, num now);
    bool Jump(const char* word) { return own_ && game_ && mode_ == Mode::kRun && game_->Jump(word, *this); }      // only after Watch: what the owner has saved stays untouched
    bool Running() const { return mode_ == Mode::kRun; }
    bool Playing() const { return game_ && mode_ != Mode::kPause && mode_ != Mode::kOver; }
    const char* Id() const { return game_ ? kShelf[at_]->entry.meta.id : ""; }
    const char* State() const;
    int Score() const { return game_ ? game_->Score() : 0; }

private:
    enum class Mode : uint8_t { kNone, kTitle, kRun, kPause, kCount, kOver };
    void Sound(const char* name, int n) override { host_.Sound(name, n, 1); }
    void Rumble(int ms) override { host_.Rumble(ms); }
    void Hold(float hz, float level, float noise) override { host_.Hold(hz, level, noise); }
    Hands Next() override;
    // A game that the card plays by itself neither reads nor writes what the owner has saved.
    int Load(const char* name, void* data, int most) override { return own_ ? 0 : host_.Load(name, data, most); }
    bool Save(const char* name, const void* data, int n) override { return (!own_ || !std::strcmp(name, "tidtest.0") || !std::strcmp(name, "tidtest.1")) && host_.Save(name, data, n); }      // tidtest: Jump("save"), a record of its own
    bool Chinese() override { return host_.Chinese(); }
    Clock Outside() override { return host_.Outside(); }
    void KeepPicture(const char* name, const Pen& p) override { if (!own_) host_.KeepPicture(name, p); }
    Picture PictureState() override { return host_.PictureState(); }
    void Wire(bool open) override { host_.Wire(open); }
    int WireState() override { return host_.WireState(); }
    bool WireSend(const uint8_t* frame, int n) override { return host_.WireSend(frame, n); }
    int WireTake(uint8_t* frame, int most) override { return host_.WireTake(frame, most); }
    void Rest();
    void Choose(int i, num now);
    void Insert(num now);
    void Begin(num now);
    void Play(num now);
    void GoOn(num now);
    void Finish(num now);
    void Again(num now);
    void Back(num now);
    void Pressed(num now);
    void Clear();
    std::unique_ptr<Game> Fresh();
    const Meta& M() const { return kShelf[at_]->entry.meta; }
    const char* NameOf(int i) const;
    const char* UnitOf(int i) const;
    FootWords Words(const char* right) const;
    void MoveShelf(num dt, num now);
    void MoveGame(num dt, num now);
    void DrawShelf(num now);
    void DrawWall(const Tones& L, int from, int to);
    void DrawCartridge(const Tones& L, int i);
    void Through(Pen& from, num k, int dy);
    bool BestLine(char* out, int size, int i) const;

    Host& host_;
    Pen pen_, label_;
    int at_ = 0, first_ = 0;
    num cam_ = 0, cam_from_ = 0;
    static constexpr int kMost = 16;
    num open_[kMost] = {}, from_[kMost] = {}, fall_[kMost] = {};
    int px_[kMost] = {}, pw_[kMost] = {};
    struct { int x, y, w, h; bool wide; } box_[kMost] = {};
    num day_, day_from_, lift_ = 4, hop_ = 0, label_t_ = 0; int jolt_ = 0, landed_ = 0; bool blink_ = false, tap_ = false;
    num chosen_at_ = -1e9, dawn_at_ = -1e9, hop_at_ = -1e9, shut_at_ = -1e9, iris_at_ = -1e9, fell_at_ = -1e9, woke_at_ = 0, push_at_ = 0;
    bool on_shelf_ = true;

    std::unique_ptr<Game> game_, kept_, last_;      // kept: waits in its cartridge; last: its picture is still closing
    int kept_at_ = -1;
    Player* auto_ = nullptr;
    bool own_ = false, acted_ = false, new_best_ = false;
    Mode mode_ = Mode::kNone;
    num since_ = 0, name_out_ = 0, hint_at_ = 0; int beat_ = -1, shown_ = 0, score_ = 0; bool page_done_ = false;
    // the hands: what is down, and what has changed since the last step (a press may be shorter than a picture)
    bool held_[8] = {}, seen_[8] = {}; uint8_t queue_[24]; int queued_ = 0;
    bool point_ = false, point_down_ = false; num x_ = 0, y_ = 0;
    int wheel_ = 0;
    float tilt_x_ = 0, tilt_y_ = 0, loud_ = 0;
    Motion swing_[48]; int swings_ = 0;
};

}  // namespace games
