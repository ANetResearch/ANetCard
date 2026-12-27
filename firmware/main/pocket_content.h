// The whole content of the pocket edition, copied from the TF card to the free ends of two data partitions (docs/pocket.md, section 7).
// The files are /sdcard/tidings/tidepock.0.pak, tidepock.1.pak and tidepock.2.pak, as tools/gen_tidings.py writes them.
#pragma once

namespace pocket_content {
// Once after the card has started, before the game reads its content: whether the TF card holds a content for this program that is not here yet.
bool Wanted();
// Copies a piece. 0 to 99: so many per cent are done; 100: all of it, whole; -1: it did not work, and the game plays what it has.
int Step();
bool Copying();      // it is writing itself: these writes are its own (pocket_page.cc)
// Gives everything back; what is unfinished counts as not there.
void End();
}  // namespace pocket_content
