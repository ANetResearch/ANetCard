// What happens in "Tidings", and what is written to the one who plays: tales. A letter is a tale that comes by post or in a bottle, an event is one that comes by
// itself; both have conditions, steps, choices and consequences, and both are data (content/tidings/tales*.txt, checked and packed by tools/gen_tidings.py).
//
// A tale is known by its slot, a number that tools/gen_tidings.py gives once and never again (content/tidings/slots.txt): the saved game speaks of slots only.
#pragma once
#include <cstdint>

namespace games::tide {
class World;

enum Moment : uint8_t { mDawn, mSea, mBite, mLand, mHome, mNight, mPost, mBottle, kMoments };      // the morning; between two casts; something bites that is no fish; a catch has been seen to; back in the harbour; before sleep; in the letter box; in a bottle
enum CondOp : uint8_t { cWater, cAbroad, cScene, cHour, cSky, cSeason, cMoon, cKinds, cDay, cLamps, cBoat, cLanded, cEmpty, cFind, cFlag, cAfter, cCaught, cJust, cSize, cSeasonDay, cYear, cVisits, cStamps, cCount, cLantern, cEmpties, cSailed, cDone, cNone, cMark, cLamp, cBeen, cLesson, cPieces, cModels, cWorks, cLabels, cGilts, cGolds, cForms, cFreed, cOrders, cSkill, kConds };
enum StepOp : uint8_t { eSay, ePicFind, ePicFish, ePicWater, eAsk, eStamps, eFind, eFlag, eLuck, eCount, eTime, ePost, eCatch, eSound, eFeel, eLose, eClear, eFilm, eCraft, ePiece, kSteps };
struct TaleRow { uint16_t slot; uint8_t moment, who, weight, cool; uint16_t cond, step; uint8_t conds, steps; uint16_t by; uint16_t gift; };      // who: 0..5 Who, 16+ a guest; by: the text with the name of one who is no neighbour, 0xffff: a neighbour; cool: days before it may come again, 0: never again
struct TaleCond { uint8_t op, no; uint16_t a; };                         // no: 1: must not be
struct TaleStep { uint8_t op, branch, x, n; uint16_t a, b; };            // branch: 0 always, k: only after the k-th answer; eSay: x who speaks, n so many versions, a the first text; eAsk: n answers from text a on
static_assert(sizeof(TaleRow) == 16 && sizeof(TaleCond) == 4 && sizeof(TaleStep) == 8);

constexpr int kSlots = 1024, kFlags = 128, kCounts = 16;
bool OpenTales();                                                        // after the contents have been opened
int TaleCount();
const TaleRow& TaleAt(int row);
const TaleStep& StepAt(const TaleRow& t, int i);
int TaleOf(int slot);                                                    // its row, -1: it is no longer told
void LookAt(const World& w);                                               // counts the kinds once, before many questions to Holds
bool Holds(const World& w, const TaleRow& t);                            // all its conditions
int DrawTale(World& w, int moment, int just = -1, int mm10 = 0);         // a row, or -1; just: the animal that has just been landed
bool Pressing(const World& w, int moment);                               // one that belongs to this very day (odds of 95 and more): it is told before all others, and without waiting for chance
const char* TaleText(int i, bool zh);
void Fill(const World& w, const char* text, int slot, bool zh, char* out, int size);      // {fish} {place} {day} {kinds} {name}: always the same for one player and one tale; {mine} {when} {ago}: one out of the log, the day of the first of its kind, and how many days ago that was
}  // namespace games::tide
