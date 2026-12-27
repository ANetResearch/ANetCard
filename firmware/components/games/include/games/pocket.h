// "Tidings", the pocket edition, for a card with 60 KB of memory to spare (ESP32-C6): the home coast from a content outside the program, or the old pier alone, by the rules of the full edition. It stands on no shelf: a page
// of the card runs it directly. It paints into the picture memory of the card and needs no other for its pictures; everything it takes is given back when it is deleted.
#pragma once
#include "games/game.h"

namespace games {
constexpr int kPocketFrame = 320 * 172 * 2;                    // bytes of the picture memory; must begin at a multiple of four

class Pocket : public Game {
public:
    static Pocket* Open(uint32_t seed, void* frame, void* at = nullptr);      // at: room of Largest() bytes to live in; then not delete but ~Pocket() ends it           // nullptr: there is no memory for it
    static int Need();                                         // so many bytes at least, in the largest piece Largest()
    static int Largest();
    static void Release();                                     // after the game has been deleted, or was never opened: nothing of the content is read or mapped any more
    static int FirstPage();                                    // the page of the chip the whole content is mapped into, for the console
    static unsigned Content();                                 // the version of the whole content; 0: the small one in the program, with the old pier alone
    // Where the parts of the whole content belong: a data partition, its kind, where in it, how much room there is. For whoever puts them there, before Need(), Content() or Open() is called for the first time.
    struct Part { const char* partition; int kind; uint32_t at, room; };
    static bool PartAt(int i, Part* p);
    static uint32_t Key();                                     // the content this program was made with: the block "id" of every part
    static bool Sounds(const uint8_t** data, uint32_t* size);  // for PocketMixer::Open; after Open()
    virtual void Anew() = 0;                                   // somebody else has written into the picture memory
    virtual bool GoTo(const char* word) = 0;                    // for tests: straight to a page, with enough of everything; only in the game that plays by itself, which saves nothing
    virtual bool Fresh() = 0;                                  // is the picture another one than the last that was drawn
    virtual void Start() = 0;                                  // the key START: pause, or on
    virtual bool Paused() const = 0;
    virtual const char* Where() const = 0;                     // the page, for the console
    // The picture of Draw() as the display wants it: two rows of 320 pixels each, 16 bits, for one row of the picture.
    static void Row(const Pen& p, int y, uint16_t* two);
    // The way to the panel. Changed() copies the picture that Draw() has painted and says which of its 86 rows are others than the last time, in runs from top to bottom;
    // a few rows between two runs go along, since a new window costs the panel as much time as they do. From then on the next picture may be painted while the copy is sent,
    // row by row (160 pixels of 16 bits, each to be shown two by two). Whoever sends tells with Wait() how to wait for the end of it; Changed() waits by itself.
    struct Rows { uint8_t from, n; };
    static constexpr int kMostRuns = 6;
    virtual int Changed(Rows* runs) = 0;
    virtual const uint16_t* Copy(int y) const = 0;
    // A row of the copy with a portrait on it: its two rows of the display, 320 pixels each, 16 bits. false: it has none, and is shown two by two like the others.
    virtual bool Faced(int y, int half, uint16_t* row) const = 0;
    virtual void Forget() = 0;                                 // the panel shows something else: all rows are to be sent
    virtual void Wait(void (*until_sent)()) = 0;
    virtual void Keep(Sink& out) = 0;                          // writes the record at once; not while it plays by itself
    virtual void Counts(int* landed, int* lost) const = 0;     // of all days, for tests
    // All of it into the picture memory itself, where a message can then be drawn over it. Whatever the game keeps there is lost (Anew is implied).
    virtual void Spread() = 0;
};
}  // namespace games
