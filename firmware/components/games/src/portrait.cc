#include "games/portrait.h"

#include <algorithm>

namespace games {
namespace {
#include "portraits.inc"
}  // namespace
FaceAt face_at;
bool FaceRow(int who, int y, uint32_t* to) {
    if (who < 0 || who >= kFaces || y < 0 || y >= kFaceRows) return false; const uint8_t* d = kFaceRuns + kFaceAt[who * kFaceRows + y]; const uint32_t* c = kFaceColours[who];
    for (int x = 0; x < 128;) { const uint8_t b = *d++; int n = b & 7; if (!n) n = *d++; const uint32_t v = c[b >> 3]; for (n = std::min(n, 128 - x); n > 0; --n) to[x++] = v; } return true;
}
bool FaceOver(const FaceAt& at, int y, const uint16_t* s, int w, uint16_t key, uint16_t* row) {
    y -= 2 * at.y; if (at.who < 0 || at.who >= kFaces || y < 0 || y >= kFaceRows) return false; const uint8_t* d = kFaceRuns + kFaceAt[at.who * kFaceRows + y]; const uint32_t* c = kFaceColours[at.who];
    for (int x = 0; x < 128;) { const uint8_t b = *d++; int n = b & 7; if (!n) n = *d++; const uint32_t v = c[b >> 3]; const auto to = static_cast<uint16_t>((v >> 8 & 0xf800) | (v >> 5 & 0x07e0) | (v >> 3 & 0x001f)); for (n = std::min(n, 128 - x); n > 0; --n, ++x) if (const int i = at.x + x / 2; i >= 0 && i < w && s[i] == key) row[2 * at.x + x] = to; } return true;
}
void PutFace(Pen& p, int who, int x, int y, int rows) {
    face_at = {static_cast<int8_t>(who), static_cast<int16_t>(x), static_cast<int16_t>(y)}; uint32_t row[128];
    for (int j = 0; j < std::min(rows, kFaceRows / 2); ++j) { if (y + j < 0 || y + j >= p.h || !FaceRow(who, 2 * j, row)) continue; for (int i = std::max(0, -x); i < 64 && x + i < p.w; ++i) p.data[(y + j) * p.w + x + i] = kFaceTag | row[2 * i]; }
}
}  // namespace games
