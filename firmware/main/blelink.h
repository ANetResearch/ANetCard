// The card and a computer or phone, over Bluetooth Low Energy: whole frames of
// at most 180 bytes in both directions (docs/link.rst). The radio of Bluetooth and
// its memory exist only between Start and Stop.
#pragma once

#include <cstddef>
#include <cstdint>

namespace blelink {

constexpr size_t kMaxFrame = 180;
// Called on the Bluetooth task: copy and return.
using Sink = void (*)(const uint8_t* frame, size_t n);

bool Start(Sink sink);       // false: not enough memory now, or already running
void Stop();
bool Running();
bool Connected();            // the other side listens
bool Send(const uint8_t* frame, size_t n);      // false when it could not be queued: the next one carries on

void Console(const char* args);      // "link", "link start|stop", "link rate <seconds>"

}  // namespace blelink
