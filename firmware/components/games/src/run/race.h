// The runner and the rules (run.js). The smiley runs by itself; all that a player decides is when it leaves the ground and how long it stays
// away. Move is the whole physics: the game and the hand that plays by itself use the same function.
#pragma once
#include "course.h"

namespace games::run_ {

struct Body { num h = 0, v = 0, held = 0, landed = 0; int grace = 6, early = 0, i0 = 0, f0 = 0; bool ground = true, up = false, was = true, jumped = false; };
extern const Item kFallen;      // what one has run into when it is a hole
// One step to step n of the course c. a: A is held; down: the quick way down; safe: nothing can happen (a friend has just helped).
// Returns what one has run into, kFallen, or null.
const Item* Move(Course& c, Body& b, int n, bool a, bool down = false, bool safe = false);
// the first item and the first floor that matter for a body at step n
void Seek(Course& c, Body& b, int n);

enum Type : uint8_t { eFly, eOff, eJump, eLand, eNear, eSaved, eHit, eTake, eFriend, eRecord, eBeat, eHundred, ePlace, eBell };
struct Event { Type type; int n = 0; num v = 0; const Gift* gift = nullptr; const Item* hit = nullptr; };      // v: how fast (land), how high (saved)
struct Events { Event e[24]; int n = 0; const Event* begin() const { return e; } const Event* end() const { return e + n; } };

class Race {
public:
    Race(uint32_t seed, int from, int skip, bool guide, int best = 0) : c(seed, from, skip, guide), best(best) {}
    Course c; Body b; const int best;
    enum Mode : uint8_t { kRun, kFlight, kEnd } mode = kRun;
    int n = 0, stop = 0, best_at = 0, safe = 0, lamps = 0, taken = 0, near = 0;
    num t = 0, x = 0, mode_t = 0, best_x = 0;
    bool record = false, over = false, with_friend = false;
    const Item* cause = nullptr;
    float trail[64] = {};      // the heights of the last steps: the friend goes the same way

    num beat() const { return c.Beat(n); }
    int score() const { return Floor(beat() * kScore + 1e-6); }
    Place place() const { return c.place(Floor(beat() / 16)); }
    num speed() const { return n ? c.X(n) - c.X(n - 1) : 0; }
    const Events& Step(bool a, bool down);

private:
    static constexpr num kScore = 6.25;      // points a beat: sixteen beats are a hundred
    void Say(const Event& e) { if (out_.n < 24) out_.e[out_.n++] = e; }
    void Fly(const Flight& f, bool a);
    void Graze();
    bool Inside();
    void Mistake(const Item* hit);
    void Gather();
    Events out_;
};

}  // namespace games::run_
