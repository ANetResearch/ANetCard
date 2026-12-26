// The radio at sea: now and then somebody says something. One reads it, and hears a murmur of a few syllables in the voice of whoever it is. The lines stand in
// content/tidings/radio.txt.
#pragma once
#include "../extra/base.h"
#include "fish.h"
#include "text.h"

namespace games::tide {
class App;

// The moments. The names stand in radio.txt; the later ones may cut the earlier ones off (Rank).
enum Call : uint8_t { rcIdle, rcDawn, rcNight, rcSmall, rcFine, rcRecord, rcAgain, rcThin, rcFree, rcHalf, rcNear, rcBig, rcOff, rcBroke, rcJump, rcEaten, rcEatenGot, rcEatenOff, rcShark, rcSharkLet, rcSharkNear, rcSharkGone, rcSharkTook, kCalls };

class Radio {
public:
    void Say(App& g, Call c, fl chance = 1);      // chance: how often it is said at all; nothing is said right after something else, unless it matters more
    void Step(App& g);
    void Draw(App& g, Pen& p, bool low);          // low: at the lower edge, because something stands above
    bool On() const { return row_ >= 0; }
private:
    int row_ = -1; Call what_ = rcIdle; fl t_ = 0, end_ = 0, rest_ = 0, next_ = 0; int left_ = 0; uint64_t said_[2] = {};
};
}  // namespace games::tide
