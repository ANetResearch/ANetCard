// A visit to the palace: the rules, in fixed steps of 1/60 s (visit.js).
//   gate -> enter -> look -> dark -> found -> enter ... ; dark -> oops -> dark; after the third room and every fourth one: ask -> told;
//   the last candle: oops -> ended
#pragma once
#include "games/game.h"
#include "rooms.h"

namespace games::palace_ {

constexpr int kHop = 10, kScroll = 34, kStill = 62;
struct Plan { static constexpr int x = 48, y = 68, w = 18, h = 13; };      // the left edge of its first column, the ground, the size of a room

enum class State : uint8_t { kNone, kGate, kEnter, kLook, kDark, kOops, kFound, kAsk, kTold, kEnded };
enum class How : uint8_t { kNone, kWax, kFall };
struct Event { const char* name; int n; };
struct Me { int i = 0, from = 0, hop = 0, land = 99, face = 1, dir = 1, still = 0, bump = 0; };
struct Cat { int i = 0, at = -1, hop = 0, from = 0, since = 0; bool eyes = false, has = false; };

class Visit {
public:
    Visit(uint32_t seed, int best);
    void Step(const Hands& k);
    int thing() const { return !has_cat || (cat.at >= 0 && !cat.has) ? room().t : cat.has ? cat.i : room().first; }
    const Room& room() const { return rooms[room_n]; }
    Path Route(int to, bool dark) const;      // the way a press leads

    const uint32_t seed;
    std::vector<Room> rooms;      // those one has been in; the n of a room is its place here
    Room next;                    // the one behind the door
    bool known[32] = {}, bloom[32] = {};
    int stamp[32] = {};
    Me me; Cat cat; bool has_cat = false;
    num lamps[6] = {};
    State state = State::kGate;
    int t = 0, s = 0, since = 0, lights = 3, score = 0, wax = 0, full = 1;
    int room_n = -1, old = -1;    // the room one is in, the one that goes; -1: none
    int asked = 0, at = 0, goal = -1, hover = -1;
    char move = 0;                // how the picture goes to the next room: h side by side, u up, d down
    How how = How::kNone;
    bool over = false, right = false, won = false, cut = false, point = false;
    Path trace; bool traced = false;      // the way to the point, as long as it holds
    Event out[16]; int outs = 0;          // the sounds of this step

private:
    void Sound(const char* name, int n = 0) { if (outs < 16) out[outs++] = {name, n}; }
    void To(State st) { state = st; s = 0; }
    int Any(int n) { return Floor(r_() * n); }
    void Shuffle(uint8_t* a, int n) { for (int i = n - 1; i > 0; --i) std::swap(a[i], a[Any(i + 1)]); }
    void Fresh() { queued_ = held_ = 0; goal = -1; press_ = tap_ = lead_ = false; }
    bool Some() const { return press_ || tap_ || queued_ > 0; }
    int Shift() { const int d = queue_[0]; queue_[0] = queue_[1]; --queued_; return d; }
    void Read(const Hands& k);
    void Open(); void Enter(); void Leave();
    void Look(); void Dark(); void Oops(); void Found(); void Ask();
    void Prowl(); void Walk(bool dark); int Want(bool dark); void Hop(int d, bool dark); void Landed(bool dark);
    void Lose(How h); void Take(); int CellAt(num x, num y) const; void Answer(); void Shine();

    Random r_; const int best_;
    uint8_t kinds_[42], types_[49];
    Path exit_;
    int queue_[2] = {}, queued_ = 0, held_ = 0, held_for_ = 0, saw_ = -2, steps_ = 0, notes_ = 0;
    num x_ = 0, y_ = 0;
    bool was_[4] = {}, was_a_ = false, press_ = false, tap_ = false, lead_ = false, touch_ = false;
};

}  // namespace games::palace_
