#include "small/day.h"

namespace games::small_ {
namespace {

constexpr int kBox = 16, kLow = 13;
constexpr uint8_t kLikes[kPlaces][4] = {{kLoaf, kCup, kLoaf, kCandle}, {kTicket, kLeaf, kTicket, kCup}, {kBell, kLeaf, kBell, kCandle}, {kPaw, kLeaf, kPaw, kTicket}, {kCup, kCandle, kCup, kPaw}};

enum Kit : uint8_t { kNone, kPath, kAir, kTwo, kCrate, kBare, kSteps, kPuddle, kWet, kGap, kBoard, kCare };
// the pieces of each place, in groups: one of each group, the groups in order (the first are the easier ones)
constexpr Kit kPlan[kPlaces][5][2] = {
    {{kPath}, {kAir}, {kCrate, kPuddle}, {kPuddle, kCrate}, {kTwo, kAir}},
    {{kCrate, kSteps}, {kWet, kAir}, {kGap}, {kPath, kTwo}, {kBoard, kCrate}},
    {{kSteps, kBoard}, {kAir, kPath}, {kCrate, kCare}, {kBoard, kTwo}, {kWet, kBare}},
    {{kPuddle}, {kWet}, {kGap}, {kPuddle, kCare}, {kPath, kAir}},
    {{kCrate, kBare}, {kTwo, kAir}, {kWet, kPuddle}, {kPath, kCrate}, {}},
};

struct Maker {
    Day& day;
    Random r;
    Place place = kKitchen;
    int n = 0, last = -1;

    // chance: whether it lies there at all
    void Thing(num x, num h, num chance = 1) {
        if (chance < 1 && r() > chance) return;
        const uint8_t* likes = kLikes[place];
        int kind = likes[n++ % 4];
        if (kind == last && r() < 0.5) kind = likes[n++ % 4];
        last = kind;
        day.things.Add({Round(x), Round(h), static_cast<uint8_t>(kind)});
    }
    void Box(int x, int h) { r(); day.boxes.Add({x, kBox, h, place}); }        // the page draws a look for it that nobody uses
    void Board(int x, int w, int h) { day.boards.Add({x, w, h, place}); }
    void Puddle(int x, int w) { day.puddles.Add({x, w, 0, place}); }
    void Gap(int x, int w) { day.gaps.Add({x, w, 0, place}); }

    // Puts things from x on and says where the next may begin.
    int Put(Kit k, int x) {
        switch (k) {
        case kPath: Thing(x + 8, 11); return x + 46;                                       // walking finds it
        case kAir: Thing(x + 14, 35 + r() * 3); return x + 62;                             // a jump
        case kTwo: Thing(x + 10, 34); Thing(x + 26, 38); return x + 78;
        case kCrate: Box(x + 12, kLow); Thing(x + 12 + kBox / 2, kLow + 11, 0.7); return x + 78;
        case kBare: Box(x + 12, kLow); return x + 70;
        case kSteps: Box(x + 10, kLow); Box(x + 10 + kBox, 2 * kLow); Thing(x + 10 + kBox * 1.5, 2 * kLow + 11); return x + 98;
        case kPuddle: { const int w = 17 + Round(r() * 5); Puddle(x + 16, w); Thing(x + 16 + w / 2.0, 35, 0.6); return x + 84; }
        case kWet: { const int w = 15 + Round(r() * 5); Puddle(x + 14, w); return x + 72; }
        case kGap: { const int w = 19 + Round(r() * 3); Gap(x + 18, w); Thing(x + 18 + w / 2.0, 36, 0.35); return x + 88; }
        case kBoard: Box(x + 10, kLow); Board(x + 34, 40, 30); Thing(x + 45, 41, 0.6); Thing(x + 64, 41); return x + 116;
        case kCare: Box(x + 10, kLow); Puddle(x + 44, 15); return x + 102;
        case kNone: break;
        }
        return x;
    }
};

}  // namespace

Day::Day(uint32_t s) : seed(s) {
    Maker d{*this, Random(s)};
    int x = 96;                                   // a few steps before the first thing
    for (int i = 0; i < kPlaces; ++i) {
        d.place = static_cast<Place>(i);
        const int from = x - (i == kKitchen ? 96 : 30);
        for (auto& group : kPlan[i]) {
            if (group[0] == kNone) continue;
            const Kit k = group[Floor(d.r() * (group[1] == kNone ? 1 : 2))];
            x = d.Put(k, x + Round(d.r() * 16)) + 14;
        }
        x += 26;
        places[i] = {from, x};
    }
    home = x + 34;
    length = home + 105;                          // the last picture shows both chairs in its middle
    places[kCafe].to = length;
    for (int i = 1; i < kPlaces; ++i) places[i].from = places[i - 1].to;
}

}  // namespace games::small_
