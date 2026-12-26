// The games (components/games) as a page of the product: keys, motion, microphone, sound, lamps and motor of the card for a shelf of games that knows
// nothing of them. YaKa v4.0 and the development board; the ESP32-C6 has neither the memory nor the processor for it.
#pragma once

#include "ui.h"

namespace arcade_page {

ui::Page* Page();
bool IsArcadePage(const ui::Page* page);
// The shelf or a game is on the screen: A and B belong to it at once, without the gestures of the shell.
bool WantsKeys();
// The running game is played with the volume wheel.
bool WantsWheel();
void Turn(int notches);
// Console: "games" (state), "games open", "games watch <id>" (the card plays by itself), "games jump <word>" (tests, see src/angler/jump.cc), "games key <l|r|u|d|a|b|start|select>", "games sense".
void Command(const char* arguments);

}  // namespace arcade_page
