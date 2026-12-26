// Matchbox labels. Whoever keeps lamps needs matches, and every harbour prints its own box: four in a year, one for each season, with an animal of that water on it.
// One gets a label by landing that animal there, in that season, at least as large as it says; a very large one gives the label a gilt edge.
// Which animals are on them, only this player's sea knows (Saved::seed). They are what is left to do when the letters have been read: a place, a season, a name.
#pragma once
#include "world.h"

namespace games::tide {
constexpr int kLabels = kWaterMost * 4;                                 // room for them; label = water * 4 + season
constexpr int kLabelKinds = 60;                                         // from this many kinds on, somebody speaks of them
struct Label { int fish = -1, mm10 = 0, gilt = 0; };                    // the animal, how long it has to be, and how long for the gilt edge; fish -1: nothing is printed there
Label LabelAt(const World& w, int water, int season);
Label LabelNow(const World& w);                                         // here, in this season; it is kept, so that every cast may ask for it
bool HasLabel(const Saved& s, int label, bool gilt = false);
int LabelsOf(const Saved& s, bool gilt = false);
int LabelOpen(const World& w, int water);                               // what is to be had there now: 2 the label, 1 its gilt edge, 0 nothing
int GiveLabel(World* w, int fish, int mm10);                            // here and now: 0 nothing 1 the label 2 its gilt edge 3 both
void DrawLabel(Pen& p, const World& w, int water, int season, int x, int y);      // 32 x 40
}  // namespace games::tide
