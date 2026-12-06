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
// From the UI loop (screen on and off): starts a cycle when one is due.
void Tick(int64_t now_us);
// A message was queued or a contact changed: run a cycle soon.
void Kick();
// A cycle runs (state sync waits for it: both need the heap).
bool Busy();
Status Get();
const char* Aid();   // "" before the identity exists
// Forgets the identity (a new one is made on the next cycle).
void Reset();
void PrintStatus();

}  // namespace anode
