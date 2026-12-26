// The palace from outside, cut open like a doll's house: every room that has been found again is a lit window (plan.js).
#pragma once
#include "art.h"
#include "visit.h"

namespace games::palace_ {

void DrawPalace(Hand& p, const Visit& v, int t, bool blink);      // before the first room, and for "where was the key?"
void DrawFar(Hand& p, const Visit& v, int t, bool blink);         // the end: from the other side of the lake
void DrawLabel(Pen& label, num t);                                // the label of the cartridge

}  // namespace games::palace_
