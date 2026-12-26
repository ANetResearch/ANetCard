// Passing by: two cards that come near each other remember it, and become
// friends when both of their owners want to (docs/passing.rst).
//
// Off until the user turns it on. While it is on, the card says now and then,
// over its own radio and without a network: a number made up for this purpose,
// a display name, the avatar, one of a few fixed greetings and a public key. It
// never says its ANet identity or its card number. A card that hears it keeps
// an entry; nothing else happens until somebody waves.
//
// A wave carries the identity line, sealed for that one card. When both have
// waved, each has the other's line and both halves of the link key: the two
// become friends, with the direct link of nearby.h.
#pragma once

#include <cstddef>
#include <cstdint>

#include "ui.h"

namespace passing {

void Init();              // after nearby::Init
void Poll(int64_t now);   // UI task, every loop
bool On();
void SetOn(bool on);
int Waiting();            // people who waved and have no answer yet

// From the radio's callback (Wi-Fi task): copies, returns at once.
void Heard(const uint8_t mac[6], int rssi, uint8_t channel, const uint8_t* frame, size_t n);

ui::Page* Page();
// Console: "passing" (state), "passing on|off", "passing wave <n>",
// "passing forget <n>", "passing now" (says hello at once), "passing clear".
void Console(const char* args);

}  // namespace passing
