// Two editions of "Tidings" are built from the same sources. The full one is for the cards with a large memory (ESP32-S3) and for computers; the pocket one is for the
// ESP32-C6, which has 60 KB to spare, no floating point unit and no partition for the packed file. The rules and nearly all pictures are the same; what differs stands
// behind kPocket (or TIDE_POCKET, where a type differs) and is little: where the texts lie, how a picture is kept, and what the pocket has no room for.
#pragma once
#ifndef TIDE_POCKET
#define TIDE_POCKET 0
#endif

namespace games::tide {
constexpr bool kPocket = TIDE_POCKET;
// The pocket edition has two contents: a small one in the program, the old pier alone, and the whole one outside it, which is there or is not (docs/pocket.md).
#if TIDE_POCKET
bool Complete();                      // the whole content has been opened (text.cc)
#else
constexpr bool Complete() { return true; }
#endif
constexpr int kMostBoat = kPocket ? 4 : 5;      // the lightship reaches the trench and the far light; the bow for the ice belongs to the voyages, which the pocket edition has not yet

// The pocket edition paints into the picture memory that the card has anyway (110,080 bytes, 320 x 172 of 16 bits), so that no picture costs it any memory of its own.
// Its two halves: the picture of 160 x 86 with 32 bits, and what stays from one picture to the next: the sheet behind the picture, with 16 bits, and the small picture in
// which an animal is painted.
constexpr int kSmallW = kPocket ? 124 : 156, kSmallH = kPocket ? 55 : 104;
// While a picture is on its way to the panel, its copy lies where the small picture is: who wants that asks PocketSmall(), which waits until it has arrived.
struct PocketRoom {
    unsigned short* sheet = nullptr; unsigned* small = nullptr;
    bool anew = true;                   // somebody else has written into the picture memory: the sheet does not hold any more
    bool soiled = true;                 // something else than a clear small picture lies in small
    void (*wait)() = nullptr;           // until nothing is on its way
    unsigned wiped = 0;                 // goes up whenever that has happened: a page that keeps something on the sheet (Spare, KeepRows) paints it anew
    unsigned* picture = nullptr;        // the picture itself, 160 x 86, which may be painted in while nothing is shown
};
extern PocketRoom pocket_room;
inline unsigned Wiped() { if constexpr (kPocket) return pocket_room.wiped; else return 0; }
unsigned* PocketSmall();
void ForgetFinds();      // the memory for the drawings of found things goes back (finds.cc)
}
