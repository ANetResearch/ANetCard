// ANet Card product firmware: lock screen, home, voice, capture, inbox and
// settings over the shared UI runtime. The hardware check stays reachable
// from Settings.
#pragma once

namespace card {

// Never returns.
void Run(bool boot_animation_shown);
// Product console commands; false when the line is not one of them.
bool HandleConsole(const char* line);

}  // namespace card
