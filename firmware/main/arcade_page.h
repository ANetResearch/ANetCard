// The games (components/games) as a page of the product: keys, motion, microphone, sound, lamps and motor of the card for a shelf of games that knows
// nothing of them. YaKa v4.0 and the development board; on the ESP32-C6 it is one game, the pocket edition of "Tidings" (pocket_page.cc).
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
// The game has the memory that a cycle of the network would need (ESP32-C6): no new one begins.
bool Playing();
// Its picture goes into the picture memory, for a screenshot: a page that sends its pictures by itself does not keep them there.
void Show();
// Console: "games" (state), "games open", "games watch <id>" (the card plays by itself), "games jump <word>" (tests, see src/angler/jump.cc), "games key <l|r|u|d|a|b|start|select>", "games sense".
// On the ESP32-C6: "games", "games open", "games watch", "games key <name> [down|up]", "games speed" (the time of a million instructions, of a picture, and of sending it),
// "games save" (writes the record three times while something sounds), "games catch" (plays by itself until it has landed something, and keeps nothing of it).
void Command(const char* arguments);

}  // namespace arcade_page
