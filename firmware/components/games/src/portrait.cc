#include "games/portrait.h"

#include <algorithm>

namespace games {
namespace {
const uint32_t* colours = nullptr; const uint16_t* begins = nullptr; const uint8_t* runs = nullptr; int faces = 0, kept = 0;
const uint8_t* At(int who, int y) { return HasFace(who) && y >= 0 && y < kept ? runs + begins[who * kept + y] : nullptr; }
}  // namespace
bool FacesFrom(const void* data, uint32_t size) {
    faces = kept = 0; if (!data || size < 8) return false; const auto* h = static_cast<const uint32_t*>(data); const uint32_t n = h[0], rows = h[1], head = 8 + n * 128 + n * rows * 2; if (!n || n > 64 || !rows || rows > 128 || head >= size) return false;
    colours = h + 2; begins = reinterpret_cast<const uint16_t*>(colours + 32 * n); runs = reinterpret_cast<const uint8_t*>(begins + n * rows); if (head + begins[n * rows - 1] >= size) return false; faces = static_cast<int>(n); kept = static_cast<int>(rows); return true;
}
bool HasFace(int who) { return who >= 0 && who < faces; }
FaceAt face_at;
bool FaceRow(int who, int y, uint32_t* to) {
    const uint8_t* d = At(who, y); if (!d) return false; const uint32_t* c = colours + 32 * who;
    for (int x = 0; x < 128;) { const uint8_t b = *d++; int n = b & 7; if (!n) n = *d++; const uint32_t v = c[b >> 3]; for (n = std::min(n, 128 - x); n > 0; --n) to[x++] = v; } return true;
}
bool FaceOver(const FaceAt& at, int y, const uint16_t* s, int w, uint16_t key, uint16_t* row) {
    y -= 2 * at.y; const uint8_t* d = At(at.who, y); if (!d) return false; const uint32_t* c = colours + 32 * at.who;
    for (int x = 0; x < 128;) { const uint8_t b = *d++; int n = b & 7; if (!n) n = *d++; const uint32_t v = c[b >> 3]; const auto to = static_cast<uint16_t>((v >> 8 & 0xf800) | (v >> 5 & 0x07e0) | (v >> 3 & 0x001f)); for (n = std::min(n, 128 - x); n > 0; --n, ++x) if (const int i = at.x + x / 2; i >= 0 && i < w && s[i] == key) row[2 * at.x + x] = to; } return true;
}
void PutFace(Pen& p, int who, int x, int y, int rows) {
    face_at = {static_cast<int8_t>(who), static_cast<int16_t>(x), static_cast<int16_t>(y)}; uint32_t row[128];
    for (int j = 0; j < std::min(rows, kept / 2); ++j) { if (y + j < 0 || y + j >= p.h || !FaceRow(who, 2 * j, row)) continue; for (int i = std::max(0, -x); i < 64 && x + i < p.w; ++i) p.data[(y + j) * p.w + x + i] = kFaceTag | row[2 * i]; }
}
}  // namespace games
