// The portraits of the people, shared with the large game: 128 x 128 pixels of the display, one to one, on a picture whose own pixels are shown two by two.
//
// As with the fine shapes (fine.h) the picture only knows where one stands: these pixels carry kFaceTag instead of kInk, and the colour that is behind them if the picture is changed as
// a whole. Whatever is drawn over them later covers them. The portrait itself is unpacked row by row while the rows go out to the display; no second picture is needed.
#pragma once
#include <cstdint>

#include "pen.h"

namespace games {
enum FaceId : int8_t { kNoFace = -1, fcCole, fcBartleby, fcYong, fcXiaohong, fcJules, fcDou, fcHenrietta, kFaces };
constexpr uint32_t kFaceTag = 0xFD000000u;
inline bool IsFace(uint32_t v) { return (v & 0xFF000000u) == kFaceTag; }
struct FaceAt { int8_t who = kNoFace; int16_t x = 0, y = 0; };          // where the one stands that the picture shows, in pixels of the picture; one at a time
extern FaceAt face_at;
bool FacesFrom(const void* data, uint32_t size);                        // the block "faces" of the content (tools/gen_faces.py); nullptr, 0: there are none any more
bool HasFace(int who);                                                 // the small content in the program of the pocket edition has none
void PutFace(Pen& p, int who, int x, int y, int rows);                  // 64 pixels of the picture wide, so many rows of it high
bool FaceRow(int who, int y, uint32_t* to);                             // row y of the portrait: 128 colours
// The same straight onto a row of the display with 16 bits, of which the pixels of the picture are `s`: where one of them is `key`. No second row is needed.
bool FaceOver(const FaceAt& at, int y, const uint16_t* s, int w, uint16_t key, uint16_t* row);
}  // namespace games
