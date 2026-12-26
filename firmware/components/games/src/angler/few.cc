#include "few.h"

#include <cstdlib>
#include <cstring>

namespace games::tide {
void Few::Take(const Pen& p) {
    uint8_t find[512] = {}; n_ = 1; uint32_t last = 0; int is = 0;      // find: open addressing, so that a shade is not looked for in the whole list
    for (int i = 0, all = w * h; i < all; ++i) {
        const uint32_t c = p.data[i]; if (!c) { at[i] = 0; continue; } if (c == last) { at[i] = static_cast<uint8_t>(is); continue; }
        uint32_t k = c * 2654435761u >> 23; while (find[k] && shade_[find[k]] != c) k = (k + 1) & 511;
        if (find[k]) is = find[k]; else if (n_ < 256) { is = n_++; shade_[is] = c; find[k] = static_cast<uint8_t>(is); }
        else { int best = 1 << 30; for (int j = 1; j < 256; ++j) { int d = 0; for (int s = 0; s < 24; s += 8) d += std::abs(static_cast<int>(c >> s & 255) - static_cast<int>(shade_[j] >> s & 255)); if (d < best) best = d, is = j; } }
        last = c; at[i] = static_cast<uint8_t>(is);
    }
}
}  // namespace games::tide
