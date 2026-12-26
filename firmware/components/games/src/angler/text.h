// The texts of "Tidings": names, sentences, letters and events. They are written in content/tidings/, checked and packed by tools/gen_tidings.py, and
// unpacked here a block at a time, when something is shown. A text stays where it is until some others have been asked for: use it, do not keep it.
#pragma once
#include <cstdint>

namespace games::tide {
#include "pack_ids.inc"
const char* Text(int id);                                   // "" when there is none
int TextsRead();                                            // blocks unpacked so far, for tests
}  // namespace games::tide
