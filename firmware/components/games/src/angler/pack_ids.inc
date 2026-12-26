// Written by tools/gen_tidings.py from content/tidings/. Do not edit.
enum TextId : int {
    xKinEn = 0, nKinEn = 46,
    xKinZh = 46, nKinZh = 46,
    xMark = 92, nMark = 252,
    xSign = 344, nSign = 66,
    xWhy = 410, nWhy = 60,
    xWare = 470, nWare = 172,
    xWord = 642, nWord = 40,
    xFind = 682, nFind = 92,
    xRadioWho = 774, nRadioWho = 12,
    xRadio = 786, nRadio = 96,
    xWaterEn = 882, nWaterEn = 55,
    xWaterZh = 937, nWaterZh = 55,
    xWaterSayEn = 992, nWaterSayEn = 55,
    xWaterSayZh = 1047, nWaterSayZh = 55,
    xFishEn = 1102, nFishEn = 695,
    xFishZh = 1797, nFishZh = 695,
    xLineEn = 2492, nLineEn = 695,
    xLineZh = 3187, nLineZh = 695,
    xTale = 3882, nTale = 2874,
    xFilm = 6756, nFilm = 328,
    xCert = 7084, nCert = 216,
    xPen = 7300, nPen = 96,
    kTexts = 7396
};
constexpr int kFishCount = 695;
enum Family : int {famHerring = 0, famCarp = 1, famCatfish = 2, famSalmon = 3, famPike = 4, famEel = 5, famCod = 6, famPerch = 7, famBream = 8, famWrasse = 9, famGrouper = 10, famButterfly = 11, famGoby = 12, famScorpion = 13, famPuffer = 14, famJack = 15, famMackerel = 16, famBillfish = 17, famFlat = 18, famNeedle = 19, famHorse = 20, famRiver = 21, famAncient = 22, famOdd = 23, famShark = 24, famRay = 25, famDeep = 26, famShrimp = 27, famLobster = 28, famCrab = 29, famHermit = 30, famMantis = 31, famSquid = 32, famOctopus = 33, famShell = 34, famSnail = 35, famSlug = 36, famStar = 37, famUrchin = 38, famCucumber = 39, famJelly = 40, famAnemone = 41, famWorm = 42, famTurtle = 43, famNewt = 44, famInsect = 45};
constexpr uint16_t kTrail[12][3] = {{30, 31, 32}, {33, 34, 35}, {36, 37, 38}, {39, 40, 41}, {42, 43, 44}, {45, 46, 47}, {48, 49, 50}, {51, 52, 53}, {54, 55, 56}, {57, 58, 59}, {60, 61, 62}, {63, 64, 65}};      // the letters that lead to the old one of each water of the home coast
enum FilmTitle : int { fiArrive = 2,  fiSnap = 3,  fiEmpty = 4,  fiTurtle = 5,  fiBoot = 6,  fiLetter = 7,  fiBoat = 8,  fiOld = 9,  fiBones = 10,  fiWeed = 11,  fiHat = 12,  fiChair = 13,  fiAnchor = 14,  fiOctopus = 15,  fiShark = 16,  fiHorse = 17,  fiJelly = 18,  fiCrab = 19,  fiPuffer = 20,  fiEel = 21,  fiSnail = 22,  fiFlat = 23,  fiDeepone = 24,  fiRare = 25,  fiLegend = 26,  fiUnknown = 27,  fiFree = 28,  fiLamplit = 29,  fiTwolamps = 30,  fiSleep = 31,  fiSheep = 32,  fiMorning = 33,  fiTea = 34,  fiSnowfall = 35,  fiStormy = 36,  fiFoggy = 37,  fiRich = 38,  fiNewrod = 39,  fiNewtank = 40,  fiCrowd = 41,  fiFull = 42,  fiEmpty2 = 43,  fiMedal = 44,  fiOrder = 45,  fiGolden = 46,  fiBottle2 = 47,  fiBrothers = 48,  fiChildren = 49,  fiFestlamps = 50,  fiFestfish = 51,  fiFestdark = 52,  fiPolar = 53,  fiRiver = 54,  fiHomecome = 55,  fiBoatwalk = 56,  fiAward = 57,  fiAtelier = 58 };
constexpr uint32_t kContentKey = 0x76e96156;
