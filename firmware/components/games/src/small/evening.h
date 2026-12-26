// The evening of "Small things", its last page: what the day has brought, in rows, and the line for the diary. What one has walked past is there,
// too, hardly to be seen. The things are drawn here, upon whatever the pen holds; the words are left to the one who has the letters. (game/evening.js)
#pragma once
#include <vector>

#include "games/game.h"

namespace games::small_ {

struct Find { uint8_t kind; bool taken; };      // all things of the day, in the order of the way

// A text for the display, in px of 320 x 172.
struct Word {
    enum Align : uint8_t { kLeft, kRight };
    const char* text = nullptr;      // its name in the page's T.games: none one all day; tomorrow. nullptr: not there yet
    int n = 0;                       // the number in it
    int letters = 0;                 // how many letters of it stand by now, the space at a line's end counted
    int x = 0, y = 0, width = 0, pitch = 0;      // where it begins, or ends for kRight (y: see line and foot); where lines are broken; from line to line
    Align align = kLeft;
    int size = 0;                    // of the font, px
    uint32_t colour = 0xffffff;
    num in = 1;                      // 0..1: how far it has come up from below (the keys at the foot)
};

class Evening {
public:
    // letters: the length of the line for the diary in the language shown; the keys come when all of it stands
    explicit Evening(int letters) : letters_(letters) {}
    // ms: since the day was over. still: no movement, everything at once. The things take 160 x 86 pixels.
    void Draw(Pen& p, const std::vector<Find>& found, num ms, Sink& out, bool still = false);
    Word line, foot;                 // the line for the diary (y: the top of its box of 34); the word at the key A (y: the foot of the letters)
    bool done = false;               // everything stands

private:
    int letters_, shown_ = 0;
};

}  // namespace games::small_
