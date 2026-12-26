// A picture with few colours, kept with one byte for a pixel instead of four. An animal has a few dozen shades; fourteen of them in full colour took 185 KB of
// the large memory, which is a third of what the game may have.
#pragma once
#include <cstdint>
#include <memory>

#include "../extra/base.h"

namespace games::tide {
class Few {
public:
    Few(int w, int h) : w(w), h(h), at(new uint8_t[w * h]()) {}
    const int w, h; const std::unique_ptr<uint8_t[]> at;             // the number of the shade; 0: clear
    void Take(const Pen& p);                                         // the same picture; p has this size
    uint32_t Shade(int i) const { return shade_[i]; }                // as in Pen::data
    int Shades() const { return n_; }                                // with the clear one; 256: there may have been more, and they became their neighbours

private:
    uint32_t shade_[256] = {}; int n_ = 1;
};
}  // namespace games::tide
