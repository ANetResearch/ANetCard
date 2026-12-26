// Cartridges: games of the Game Boy, Game Boy Color and Game Boy Advance from the TF card (components/mgba). A list, and the page they are
// played on. YaKa v4.0 and the development board.
#pragma once

#include "ui.h"

namespace emu_page {

ui::Page* Page();
bool IsEmuPage(const ui::Page* page);
// A game is on the screen: every key belongs to it at once.
bool WantsKeys();
// A game runs and is not paused.
bool Playing();
// The wheel is L and R of the game (a choice in the menu; else it is the volume).
bool WantsWheel();
void Turn(int notches);
// Console: "emu" (state), "emu list", "emu open <file>", "emu key <name>[+|-]", "emu keep|back|menu|quit"; the development board also plays
// from an address in its own network: "emu http <url>".
void Command(const char* arguments);

}  // namespace emu_page
