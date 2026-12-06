// Two-way sync of the card's state document with the paired ANet Local
// (GET/PUT /v2/card/state, docs/card-protocol.rst): display name, home
// layout, quick phrases, settings, contacts and usage counts. Edits on the
// Mac win over older card values; the card sends its own changes back.
#pragma once

#include <cstddef>
#include <cstdint>

namespace cardsync {

constexpr int kMaxPhrases = 8;

struct State {
    char name[48];
    char home[4][12];        // "messages", "records", ...
    char phrases[kMaxPhrases][40];
    int phrase_count;
    char readout[12];        // always, screen_off, never
    int screen_off_s;        // 0: always on
    int auto_lock_s;
    int volume;
    char network[8];         // ask, allow, deny
};

struct Hooks {
    void (*read)(State* out);                 // the card's current values
    void (*apply)(const State& in);           // values from the Mac
    int (*counts)(char* json, size_t size);   // "\"messages\":3,..." (no braces)
};

void Init(const Hooks& hooks);
// From the UI loop: syncs when due (60 s with the screen on, 10 min off).
void Tick(int64_t now_us);
// A local change: send it soon.
void MarkDirty();
// A contact deleted on the card: reported once with the next write.
void ContactRemoved(const char* aid);
bool Busy();
void PrintStatus();

}  // namespace cardsync
