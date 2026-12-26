// The smiley's walk through the day: fixed steps, nothing but numbers. x: the middle of the smiley, h: its feet above the ground (negative in a
// gap). A jump begins with two steps in the knees and rises while A is held; let go early, it is a small one. (game/walk.js)
#pragma once
#include <span>

#include "games/game.h"
#include "small/day.h"

namespace games::small_ {

struct Keys { bool left = false, right = false, a = false; };
enum class Mode : uint8_t { kWalk, kHome, kSit, kWet, kUnder, kHop };

struct Event {
    enum Type : uint8_t { kStep, kJump, kLand, kTake, kSplash, kDip, kHop, kPlace, kHome, kOver } type;
    num x, h, speed;             // speed: of a landing
    const Item* thing;           // kTake
    const Piece* puddle;         // kSplash
};

// Copied to be walked ahead: numbers and pointers into the day, which never changes. What has been found is a bit of `gone`.
class Walk {
public:
    explicit Walk(const Day& day);
    void Step(const Keys& keys);           // what has happened is in `out`
    num Progress() const { return std::min(1.0, std::max(0.0, (x - 40) / (day->home - 40))); }
    bool Taken(int i) const { return gone >> i & 1; }
    // the things that lie near and are not taken yet, one bit for each
    uint32_t Near() const;
    // a copy that knows only what lies near and, of the things, those in `things`; its finds are its own
    Walk Ahead(uint32_t things) const;

    const Day* day;
    std::span<const Piece> boxes, boards, puddles, gaps;
    uint32_t gone = 0;
    num t = 0, x = 40, h = 0, vx = 0, vh = 0, grace = 0, early = 0, mode_t = 0, stride = 0, still = 0, land = 1, fell = 0;
    int face = 1, knees = 0, steps = 0, splashes = 0, place = 0, found = 0;
    bool ground = true, rising = false, was_a = false, over = false;
    Mode mode = Mode::kWalk;
    const Piece *wet = nullptr, *gap = nullptr;      // the puddle it stands in; the last gap it fell into
    List<Event, 12> out;

private:
    void Say(Event::Type type, num speed = 0, const Item* q = nullptr, const Piece* p = nullptr) { out.Add({type, x, h, speed, q, p}); }
    const Piece* GapAt(num at) const { for (auto& g : gaps) if (at > g.x + 1 && at < g.x + g.w - 1) return &g; return nullptr; }
    const Piece* PuddleAt(num at) const { for (auto& q : puddles) if (at > q.x - 1 && at < q.x + q.w + 1) return &q; return nullptr; }
    num Floor(num at, num from, num to) const;
};

}  // namespace games::small_
