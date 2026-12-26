// Written by tools/gen_tidings.py from content/tidings/. Do not edit.
enum TextId : int {
    xKinEn = 0, nKinEn = 46,
    xKinZh = 46, nKinZh = 46,
    xWaterEn = 92, nWaterEn = 51,
    xWaterZh = 143, nWaterZh = 51,
    xWaterSayEn = 194, nWaterSayEn = 51,
    xWaterSayZh = 245, nWaterSayZh = 51,
    xFishEn = 296, nFishEn = 684,
    xFishZh = 980, nFishZh = 684,
    xLineEn = 1664, nLineEn = 684,
    xLineZh = 2348, nLineZh = 684,
    xTale = 3032, nTale = 2422,
    xFilm = 5454, nFilm = 48,
    kTexts = 5502
};
constexpr int kFishCount = 684;
constexpr uint16_t kTrail[12][3] = {{30, 31, 32}, {33, 34, 35}, {36, 37, 38}, {39, 40, 41}, {42, 43, 44}, {45, 46, 47}, {48, 49, 50}, {51, 52, 53}, {54, 55, 56}, {57, 58, 59}, {60, 61, 62}, {63, 64, 65}};      // the letters that lead to the old one of each water of the home coast
enum FilmTitle : int { fiArrive = 2,  fiSnap = 3,  fiEmpty = 4,  fiTurtle = 5,  fiBoot = 6,  fiLetter = 7,  fiBoat = 8,  fiOld = 9 };
constexpr uint32_t kContentKey = 0x972ff7b6;
