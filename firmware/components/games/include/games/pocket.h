// "Tidings", the pocket edition, for a card with 60 KB of memory to spare (ESP32-C6): the old pier, the rules of the full edition, no packed file. It stands on no shelf: a page
// of the card runs it directly. It paints into the picture memory of the card and needs no other for its pictures; everything it takes is given back when it is deleted.
#pragma once
#include "games/game.h"

namespace games {
constexpr int kPocketFrame = 320 * 172 * 2;                    // bytes of the picture memory; must begin at a multiple of four

class Pocket : public Game {
public:
    static Pocket* Open(uint32_t seed, void* frame);           // nullptr: there is no memory for it
    static int Need();                                         // so many bytes at least, in the largest piece Largest()
    static int Largest();
    static bool Sounds(const uint8_t** data, uint32_t* size);  // for PocketMixer::Open; after Open()
    virtual void Anew() = 0;                                   // somebody else has written into the picture memory
    virtual bool Fresh() = 0;                                  // is the picture another one than the last that was drawn
    virtual void Start() = 0;                                  // the key START: pause, or on
    virtual bool Paused() const = 0;
    virtual const char* Where() const = 0;                     // the page, for the console
    // The picture of Draw() as the display wants it: two rows of 320 pixels each, 16 bits, for one row of the picture.
    static void Row(const Pen& p, int y, uint16_t* two, bool swap);
    // All of it into the picture memory itself, where a message can then be drawn over it. Whatever the game keeps there is lost (Anew is implied).
    virtual void Spread() = 0;
};
}  // namespace games
