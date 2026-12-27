// What "Tidings" reads from its packed file (pack.h): texts and the table of the animals. They are written in content/tidings/, checked and packed by
// tools/gen_tidings.py into content/tidings.pak; the numbers by which the program calls them are in pack_ids.inc.
#pragma once
#include <cstdint>

#include "../pack.h"
#include "edition.h"

namespace games::tide {
#include "pack_ids.inc"
bool OpenContent();                                         // false: the file is missing, damaged, or belongs to another version of the program
bool HasContent();
#if TIDE_POCKET
void CloseContent();                                        // nothing of it is read from now on, until OpenContent(): whoever keeps something that points into it looks at ContentTurn()
int ContentPage();
unsigned ContentTurn();                                     // another number after every closing
#else
constexpr unsigned ContentTurn() { return 0; }
#endif
uint32_t ContentVersion();                                  // of the whole content of the pocket edition; 0: it plays with the small one in the program
const Pack::Place* PartOf(int i);                                        // where the parts of the whole content lie; nullptr behind the last
uint32_t ProgramKey();
const char* Text(int id);                                   // "" when there is none
Pack::Block Content(const char* name);
}  // namespace games::tide
