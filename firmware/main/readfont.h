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

}  // namespace readfont
