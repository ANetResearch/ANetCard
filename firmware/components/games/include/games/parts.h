// What the games have in common besides the pen: chance, the light of the day, the small things and the smiley.
#pragma once
#include <string>

#include "games/pen.h"

namespace games {

// mulberry32, as on the page: random(seed)
struct Random {
    uint32_t a = 0;
    Random() = default;
    explicit Random(uint32_t seed) : a(seed) {}
    num operator()() {
        a += 0x6d2b79f5u; uint32_t t = a;
        t = (t ^ (t >> 15)) * (t | 1u); t ^= t + (t ^ (t >> 7)) * (t | 61u);
        return (t ^ (t >> 14)) / 4294967296.0;
    }
};

// The light of the day (light.js): 0 first light, 0.42 noon, 0.83 dusk, 1 night.
struct Tones { uint32_t top, mid, low, far, back; num warm; uint32_t ground, back2, back3, near, near2, edge, ground2, ground3, lamp, shine; };
Tones Light(num p);

// The small things (things.js): loaf ticket bell paw cup candle leaf
constexpr Inks kThingInks{{'W', 0xfbf9f6}, {'k', 0x1c1b1f}, {'b', 0x8d3751}, {'r', 0xe93024}, {'c', 0xd9a77c}, {'d', 0xa66f4e}, {'s', 0x8b8885}, {'l', 0xe8e5e2}, {'g', 0xc9c3c7}, {'f', 0xf6c98a}};
enum Kind { kLoaf, kTicket, kBell, kPaw, kCup, kCandle, kLeaf, kKinds };
extern const Art kThings[kKinds];
extern const char* const kKindNames[kKinds];
void Thing(Pen& p, int kind, num x, num y, num fade = 0, uint32_t ground = 0);
// The figures of the counter, 4 x 6, with an edge. Returns the width.
int Number(Pen& p, int n, int x, int y, uint32_t ink, uint32_t edge);

// The smiley of the logo with two legs (smiley.js). x: the middle, y: where the feet stand.
constexpr uint32_t kRed = 0xe93024;
enum class Pose : uint8_t { kStand, kJump, kFall, kSit, kWave };
enum class Eyes : uint8_t { kOpen, kShut, kTight };
enum class Mouth : uint8_t { kSmile, kOpen, kFlat, kO };
struct Face {
    int face = 1;           // 1 right, -1 left
    int frame = -1;         // 0..7 walking; -1: null
    Pose pose = Pose::kStand;
    num look[2] = {0, 0};
    Eyes eyes = Eyes::kOpen;
    Mouth mouth = Mouth::kSmile;
    num lean = 0, tail = 0, squash = 0;
    uint32_t line = kRed;
    bool front = false;
    num leg = 0, bob = 0;
};
void Smiley(Pen& p, num x, num y, const Face& o = {});

}  // namespace games
