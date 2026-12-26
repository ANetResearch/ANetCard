// Saved games that survive a flat battery. A record is written to two places in turn, each with a number that grows and a checksum: whatever happens
// while one is written, the other is whole. Reading takes the newer of those that are sound.
#pragma once
#include <cstdint>

#include "games/game.h"

namespace games {

constexpr int kKeepHead = 20;                  // bytes in front of the data
uint32_t Crc32(const void* data, int n, uint32_t crc = 0);

class Keep {
public:
    explicit Keep(const char* name) : name_(name) {}
    // Returns the bytes of the newest sound record (cut to `most`), 0 when there is none, -1 when the
    // memory cannot be read now (then nothing must be written either), kNewer when the newest one is longer than `most`: a later version has written it, and it is
    // to be left alone. *version is what Write was told.
    static constexpr int kNewer = -2;
    int Read(Sink& out, void* data, int most, uint16_t* version);
    bool Write(Sink& out, const void* data, int n, uint16_t version);
    uint32_t Number() const { return number_; }
    // Memory for one record with its head, for a card that has none to give for the moment of reading or writing. Without it the heap is asked.
    void Desk(void* room) { desk_ = room; }

private:
    const char* name_;                         // at most 10 letters
    uint32_t number_ = 0;
    void* desk_ = nullptr;
};

// A picture as a PNG file, each pixel two by two. put is handed one piece after the other; returns the length of the file.
int WritePng(const Pen& p, void (*put)(void* to, const uint8_t* data, int n), void* to);

}  // namespace games
