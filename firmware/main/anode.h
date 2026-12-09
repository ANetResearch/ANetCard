// The card's own ANet identity and its traffic through the hub: messages to
// and from contacts (other cards), with delivery receipts. Built on the
// anetlite light node (components/anetlite). Work runs in short cycles in a
// task of its own, created for the cycle and deleted after it, so that no
// memory is held between cycles.
#pragma once

#include <cstddef>
#include <cstdint>

namespace anode {

struct Status {
    bool identity;          // a key pair exists
    bool registered;        // accepted by the hub
    int pow_percent;        // registration proof of work, -1 when not running
    char aid[64];           // "" before the identity exists
    char state[40];         // short state for the ANet page and the log
    int cycles;
    int sent;
    int received;
    int failures;
    uint32_t last_ok;       // Unix seconds of the last successful exchange, 0 for none
};

void Init();
// From the UI loop (screen on and off): finishes a cycle that has ended
// (Busy() turns false) and, with may_start, starts one when it is due.
void Tick(int64_t now_us, bool may_start = true);
// A message was queued or a contact changed: run a cycle soon.
void Kick(int delay_ms = 2000);
// The card answered a request: a cycle starts at once to send the answer.
void AnswerQueued();
// An answer is awaited: cycles come every few seconds for this long (at
// most 15 minutes). Thread safe; Kick() starts the next one at once.
void Hurry(int seconds);
// An answer is awaited (within the time given to Hurry): deep sleep waits.
bool Waiting();
// A cycle runs (state sync waits for it: both need the heap).
bool Busy();
Status Get();
const char* Aid();   // "" before the identity exists
// Forgets the identity (a new one is made on the next cycle).
void Reset();
void PrintStatus();
void PrintWait();   // console only (needs the voice module)

}  // namespace anode
