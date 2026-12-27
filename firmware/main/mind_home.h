// Where the memory lives: on the TF card when one is in the slot, and the newest part in the internal flash. Everything here is called with the lock of the store held.
#pragma once

#include <cstdint>

#include "mind_core.h"

namespace mind::home {

enum class Tf : uint8_t {
    kUnknown,
    kOut,          // no card, or none that can be read
    kHere,         // the complete memory is attached
    kOther,        // the folder belongs to another card: its recovery code opens it. Nothing is written
    kOld,          // the folder is an older copy that lacks memories; nothing is written
    kFull,         // it could not be written
};

void Come(Vault* vault, bool (*key)(uint8_t out[32]), Vault::Random random);   // attaches when it can; asks an empty slot once a minute at most
enum class Opens : uint8_t { kYes, kNoCard, kNoFolder, kOther, kFailed };
Opens Try(Vault* vault, const uint8_t key[32], Vault::Random random);          // whether this key opens the folder in the slot; nothing is written
bool Tend(Vault* vault);                                                       // one step of index work; true when there is more
bool Claimed();                                                                // the TF card is mounted for the memory, or about to be: no fetch over the network now
bool Yielded();
void Want(bool to);                                                            // a game is about to open: whoever waits for the TF card stops waiting
bool Idle(Vault* vault, bool now = false);                                     // after 6 s without use the TF card is let go; true when it was
void Yield(Vault* vault, bool to);                                             // nullptr when there is none yet
void Retry();                                                                  // the slot may have changed: ask again at once
Tf State();
uint32_t StackLeft();                                                          // of the task that does the work on the TF card, the least so far
struct Figures { uint32_t mount_ms, open_ms, attach_ms, reads, read_us, writes, write_us, flushes, flush_us; };
#ifdef ANET_TEST_BUILD
void Block(Vault* vault, bool out);                                            // as if the slot were empty
void Wipe(Vault* vault);                                                       // the folder of the bench, only that
#endif
Figures Take();                                                                // since the last call

}  // namespace mind::home
