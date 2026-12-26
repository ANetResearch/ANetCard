// The seven rooms in full light, 160 x 86 pixels: the wall behind (32 rows), four rows of floor, the front edge as in a doll's house (walls.js).
#pragma once
#include "art.h"
#include "rooms.h"

namespace games::palace_ {

constexpr int kX0 = 8, kY0 = 32, kTileW = 18, kTileH = 12;
constexpr int Px(int i) { return kX0 + (i & 7) * kTileW; }      // the corner of a tile
constexpr int Py(int i) { return kY0 + (i >> 3) * kTileH; }

// The tones of a room: W V wall, T its edge, D E the lower part, K the darkest, A B floor, L its lines, N night, M what colours the half light
constexpr Inks MakeTone(const char* s) { Inks o = kPaint; for (const char* k = "WVTDEKABLNM"; *k; ++k, s += 3) o.Set(*k, Colour(s)); return o; }
inline constexpr Inks kTone[7] = {
    MakeTone("ukoshnRDzidjfbhb8cUQNNHGIBB445mcf"), MakeTone("jfenihMExmhfhdda89RKCOGyGyr444meb"), MakeTone("RPQMKLyvBxuzspviglWUTSQQLIK445igl"), MakeTone("filjnpEIGmpnilj9bcNNJJKFBDy345chi"),
    MakeTone("mlnjilIHHhhjfehaacJHGGDDxvw445ggk"), MakeTone("mihqmkGxqifegdc978ICxFzuwrn433me8"), MakeTone("87daagywEdbja9g65aUSV335ByI335dbn")};

void PaintRoom(Pen& page, const Room& q, Pen& mirror);      // mirror: 21 x 24, for the portrait in the hall

}  // namespace games::palace_
