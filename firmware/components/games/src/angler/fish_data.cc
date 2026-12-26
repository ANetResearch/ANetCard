// All that lives in the waters of "Tidings". The rows are written in content/tidings/fish.txt and checked by tools/gen_tidings.py.
#include <cstring>

#include "fish.h"
#include "text.h"

namespace games::tide {
const Species kFish[] = {
#include "fish_rows.inc"
};
const int kFishCount = sizeof kFish / sizeof *kFish;
static_assert(sizeof kFish / sizeof *kFish <= kMostFish);
const int kKins = nKinEn;
const char* FishName(int i, bool zh) { return Text((zh ? xFishZh : xFishEn) + i); }
const char* FishLine(int i, bool zh) { return Text((zh ? xLineZh : xLineEn) + i); }
const char* KinName(int k, bool zh) { return Text((zh ? xKinZh : xKinEn) + k); }
int FishIndex(const char* en) { for (int i = 0; i < kFishCount; ++i) if (!std::strcmp(FishName(i, false), en)) return i; return -1; }
}  // namespace games::tide
