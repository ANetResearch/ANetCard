// The reading face (20 px, GB2312 level 1) for answers and transcripts. It is
// too large for the app image and lives in the "fonts" data partition
// (tools/gen_assets.py -> build/readfont.bin), mapped at boot. Without the
// partition, ReadFont() is the 15 px UI face.
#pragma once

#include "assets/fonts.h"

namespace readfont {

void Init();
const anet_font_t& Get();
bool Loaded();
// The 28 px pager face (full GB2312) in the "pagerfont" partition (0.5 layout);
// the reading face when the partition is missing (a card still on the 0.4 layout).
const anet_font_t& Pager();
bool PagerLoaded();

}  // namespace readfont
