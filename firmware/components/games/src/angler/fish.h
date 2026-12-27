// The fish of "Tidings": what lives where, and how it is drawn. A species is one row of data (fish_data.cc). Its body is one of some fifty outlines, its
// fins, patterns and colours are chosen one by one, so that two hundred and fifty rows give two hundred and fifty different animals. No pictures are stored.
#pragma once
#include "../extra/base.h"
#include "text.h"

namespace games::tide {
using namespace extra;

// The colours of this world: muted, warm, none of them the red of the smiley.
enum Hue : uint8_t {
    kInkH, kSoot, kSlate, kSteel, kFog, kSilver, kPearl, kWhiteH, kCream, kSandH, kStraw, kHoney, kOchre, kRust, kBrick, kClay, kPeach, kSalmon, kCoral, kRose, kBlush,
    kBerry, kWine, kPlum, kMauve, kLilac, kDusk, kNavy, kBlue, kSkyH, kIce, kTeal, kLagoon, kMint, kPine, kMoss, kOlive, kFern, kLime, kBark, kUmber, kCocoa, kTan, kLamp, kGlow, kHues
};
extern const uint32_t kHue[kHues];

// The outlines, in the order of kForms (fish_art.cc). From kRay on a part of its own draws them.
enum FormId : uint8_t {
    fPerch, fBass, fTuna, fMackerel, fHerring, fMinnow, fSalmon, fPike, fBarracuda, fBream, fDisc, fMoon, fCarp, fCatfish, fEel, fMoray, fGoby, fWrasse, fParrot, fGrouper, fScorpion, fPuffer, fBox,
    fShark, fHammer, fWhaleShark, fThresher, fMarlin, fMola, fFlat, fAngler, fHatchet, fGulper, fSturgeon, fCoelacanth, fNeedle, fArapaima, fKnife, fFlying, fCod, fLump, fTrigger, fSurgeon, fOar, fMahi, fPiranha,
    fIdol, fArcher, fBlob, fRat, fJack, fGurnard, fDragon, fHair, fTripod, fFrog, fFancy,
    fRay, fManta, fSeahorse, fSquid, fCuttle, fOctopus, fNautilus, fCrab, fLobster, fIsopod, fJelly,
    fShrimp, fMantis, fSpider, fHermit, fFiddler, fHorseshoe, fClam, fScallop, fWhelk, fCone, fLimpet, fSlug, fStar, fUrchin, fCucumber, fTurtle, fNewt, fGlass, fSitter, fBeetle, fForms
};
enum Pat : uint8_t { pNone, pBars, pThin, pStripes, pSpots, pFreckles, pNet, pMask, pSaddle, pTailSpot, pEyeSpot, pLine, pBand, pRear, pHead, pMarble, pWaves, pScales, pOblique, pBelly, pRings };
enum FinId : uint8_t { dForm, dSpiny, dSingle, dLong, dTwo, dFin, dSail, dRear, dHigh, dSpikes, dThree, dCrest, dStream, dMane, dSoft, dNone };
enum TailId : uint8_t { tForm, tFork, tMoon, tRound, tSquare, tPoint, tShark, tFan, tLyre, tNone, tLobes, tVeil, tWhip };
// what a body carries besides
enum More : uint32_t {
    mBarbels = 1, mWhiskers = 2, mSword = 4, mLure = 8, mAdipose = 16, mGlow = 32, mTeeth = 64, mTrail = 128, mHump = 256, mSpines = 512, mBeak = 1024, mFinlets = 2048, mBigEye = 4096,
    mScutes = 8192, mGills = 16384, mPout = 32768, mTips = 65536, mSnout = 1 << 17, mHighFin = 1 << 18, mHorns = 1 << 19, mSmallFin = 1 << 20, mTube = 1 << 21, mSaw = 1 << 22, mTwoEyes = 1 << 23, mPaddle = 1 << 24
};
struct Look { uint8_t form, h, back, body, belly, fin, mark, pat = 0, n = 0, pat2 = 0, n2 = 0, mark2 = 0, dorsal = 0, tail = 0; uint32_t more = 0; };

enum Place : uint8_t { kPier, kReed, kBrook, kMangrove, kKelp, kFerry, kReef, kRain, kIceEdge, kBlueWater, kTrench, kFarLight, kPlaces };
constexpr int kWaterMost = 64;         // the waters of the world; the first kPlaces of them are the home coast, one of each kind
constexpr uint16_t P(int place) { return static_cast<uint16_t>(1 << place); }
enum Hours : uint8_t { hDawn = 1, hDay = 2, hDusk = 4, hNight = 8, hAny = 15, hLow = hDawn | hDusk, hDark = hDusk | hNight, hLight = hDawn | hDay | hDusk };
enum Seasons : uint8_t { sSpring = 1, sSummer = 2, sAutumn = 4, sWinter = 8, sAny = 15 };
enum Skies : uint8_t { wClear = 1, wCloud = 2, wRain = 4, wFog = 8, wStorm = 16, wSnow = 32, wAny = 63, wWet = wRain | wStorm };
enum Bait : uint8_t { bWorm, bBread, bShrimp, bSpoon, bFly, bGlow, kBaits };
enum BiteWay : uint8_t { iNibble, iTake, iLift, iSide, iSlow };                                   // what the float does before
enum FightWay : uint8_t { gSteady, gRun, gDive, gJump, gShake, gSulk, gSpin, gDrift, gFlick, gCling, gJet, gSuck, gDead, gSoft };             // what the fish does on the line
enum Rare : uint8_t { kCommon, kUncommon, kRare, kPrized, kLegend };

struct Species {                     // names and sentences: FishName, FishLine
    uint64_t where;                    // the waters of the world in which it really lives (content/tidings/where.txt), bits
    uint16_t from, to;                 // cm
    uint16_t places;                   // the kinds of water it likes: P(kPier) | ...
    uint8_t hours, seasons, skies;
    uint8_t layers;                    // bit 0: just under the surface ... bit 6: the floor of the trench
    uint8_t rare, bait, bite, fight, force;      // force 1..20
    uint8_t kin, guard;                // its family (KinName); guard: protected, it is let go after a photograph
    Look look;
    uint8_t high = 0;                  // how high it is drawn, in hundredths of its length; measured by tools/gen_tidings.py
};
static_assert(sizeof(Species) % 8 == 0);
#if TIDE_POCKET
// The table of the pocket edition stays where its content lies. The small content has only some of the animals: which row belongs to a number stands in a table of its own
// (of), row 0 is nobody. The whole one has them all, and the unknown ones (from 696 on) stand beside it in the memory.
struct FishTable { const Species* row = nullptr; const uint16_t* of = nullptr; Species* odd = nullptr; const Species& operator[](int i) const { return of ? row[of[i]] : i >= 696 ? (odd ? odd[i - 696] : row[0]) : row[i]; } };
extern FishTable kFish;
#else
extern const Species* kFish;           // kMostFish rows: those of the packed file (text.h; kFishCount is in pack_ids.inc), then nothing, then the unknown ones
#endif
constexpr int kUnknown = 24, kMostFish = 720, kFirstUnknown = kMostFish - kUnknown;      // the unknown: made from the seed of the player, in no book         // room in a saved game: rows may be added at the end, never moved
void MakeUnknown(uint32_t seed, const uint8_t (*names)[2]);      // names: what the player has called them (two words, 0: not yet); must stay where it is
extern const char* const kWordEn[2][24];
extern const char* const kWordZh[2][24];
inline bool IsUnknown(int i) { return i >= kFirstUnknown && i < kMostFish; }
inline bool IsAnimal(int i) { return i >= 0 && (i < kFishCount || IsUnknown(i)); }
enum Form1 : uint8_t { oPlain, oPale, oGolden, oDark, oScarred, oTagged, oAgain, kForms1 };      // one animal as it alone is: nearly white, golden, nearly black, with a scar, with a tag, and the one that got away once
const char* FormName(int form, bool zh);
const char* FishName(int i, bool zh);
const char* FishLine(int i, bool zh);  // for the log book
const char* KinName(int kin, bool zh);
extern const int kKins;
int FishIndex(const char* en);         // -1: none

// The brush for one animal. It draws into its own small picture first, so that the outline can go round fins and body, and lays that on the page.
struct Dress {
    fl t = 0;                          // seconds: how it swims; the same t gives the same picture
    int face = 1;                      // 1: looks to the right
    uint32_t veil = 0; fl dark = 0;    // how much of the colour of the water lies over it
    bool edge = true;                  // the thin dark line round it
    bool shade = false;                // only its shape
    fl swim = 1;                       // how much it moves
    int turn = 0;                      // 1: hangs with its head up, -1: down
    int form = 0;                      // Form1
    bool plate = false;                // on paper: drawn in ink over colour
};
// n: the length over all, in pixels. x, y: its middle. Returns the height it takes.
int DrawFish(Pen& p, int species, fl x, fl y, int n, const Dress& d = {});
int DrawLook(Pen& p, const Look& k, fl x, fl y, int n, const Dress& d = {}, int legend = -1);
int FishHeight(int species, int n);    // about how high it is
int PixelsFor(fl cm, int most);        // a length on the display for a length in the water: big fish are bigger, small ones are still to be seen

// What is not a fish but bites: they end up in the log book, too, and stand in the tanks.
struct Find { const char *en, *zh; Art art; const char *line_en, *line_zh; };
struct Finds { Find operator[](int i) const; };
extern const Finds kFinds;
extern const int kFindCount;
void DrawFind(Pen& p, int find, int x, int y, uint32_t veil = 0, fl dark = 0, bool edge = true);
}  // namespace games::tide
