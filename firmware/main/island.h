// The island: a black pill at the top centre of the product screens that
// carries whatever is in progress (listening, an agent at work, a capture)
// and announces outcomes.
//
//   compact   34 px high, the 28 px smiley and a short title
//   expanded  300 x 64, the 48 px smiley, a title and a detail line
//
// Show() expands the island for expand_ms, then it settles to compact. A
// terminal state (done, error, happy) ends on its final frame, so the outcome
// stays readable in the compact pill until Clear().
#pragma once

#include <cstdint>

#include "gfx.h"
#include "uianim.h"

namespace island {

enum class Kind { kNone, kListen, kThink, kSearch, kWork, kDone, kAsk, kError, kSpeak, kRec, kHappy };

void Init();
void Show(Kind kind, const char* title, const char* detail = "", uint32_t expand_ms = 2600);
// Updates the text of the current state without restarting its animation.
void SetText(const char* title, const char* detail = nullptr);
// Drops the island entirely.
void Clear();
Kind Current();
bool Expanded();
// Pages that draw their own full-screen content can hide it.
void SetHidden(bool hidden);
// The island's 48 px smiley, for a page that hides the island (the voice
// page); the island restarts its own state when it is shown again.
uianim::Player* SharedFace();
bool Update(float dt, gfx::Rect* dirty);
void Draw();
const char* StateName(Kind kind);

}  // namespace island
