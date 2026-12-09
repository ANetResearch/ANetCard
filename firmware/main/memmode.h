// Operating mode: how long optional resources stay in memory after use.
//
//   responsive  the voice tasks, the audio channels, the voice service's
//               connection and the message store stay ready for a while after
//               use, so a follow-up turn starts at once.
//   lean        each is released a few seconds after use: the most memory is
//               left to message delivery (the fetch cycle).
//
// Automatic (the default) is responsive with a TF card and lean without one.
// A TF card adds storage, not memory: with one, recordings, the voice archive,
// spooled answers and the diagnostic journal live on the card, and the card
// can afford to keep resources warm. The fetch cycle and approvals work the
// same in both modes.
#pragma once

#include <cstdint>

namespace memmode {

enum class Setting : uint8_t { kAuto, kResponsive, kLean };

// After NVS and the modules it tunes (voice, audio, store, mm): reads the
// setting, probes the TF card once and applies the mode.
void Init();
Setting Get();
void Set(Setting setting);
// The mode in effect (the setting, or the TF card under kAuto).
bool Responsive();
// Re-applies the mode when the TF card has come or gone (from the main loop).
void Poll();
// "auto", "responsive" or "lean".
const char* SettingName(Setting setting);
void Print();

}  // namespace memmode
