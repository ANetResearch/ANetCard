// Models of fish, made in Jules's workshop by length and photograph: nothing is stuffed here. One chooses how it holds itself, what it stands on and what it is made of, pays,
// waits some days, and is shown a first try that is often not quite what was meant. It may be kept all the same.
#pragma once
#include "world.h"

namespace games { class Pen; }
namespace games::tide {
enum Pose1 : uint8_t { moSwim, moLeap, moTurn, kPoses };
enum Base1 : uint8_t { baPlank, baDrift, baBrass, baStone, baLamp, kBases };
enum Stuff : uint8_t { suPaint, suPlaster, suBronze, suGlass, kStuffs };
enum Flaw : uint8_t { flNone, flTiny, flUpside, flTwice, flPip, flHalf, flLong, kFlaws };
enum Phase1 : uint8_t { mpFree, mpWork, mpShow, mpStands };             // nothing; in work; waits to be looked at; on the shelf

struct ModelLook { uint8_t pose = 0, base = 0, stuff = 0, flaw = 0, form = 0; };
ModelLook LookOf(const Model& m);
void SetLook(Model* m, const ModelLook& k);
inline int PhaseOf(const Model& m) { return m.fish == kNoFish ? mpFree : m.state >> 3 & 3; }
void SetPhase(Model* m, int phase);
int ModelPrice(int fish, int mm10, const ModelLook& k);
int ModelDays(int fish, int mm10, const ModelLook& k);
int ModelsStanding(const Saved& s);                                      // on the shelf
bool FamilyStands(const Saved& s);                                       // a whole family of at least five kinds
const char* PoseName(int i, bool zh);
const char* BaseName(int i, bool zh);
const char* StuffName(int i, bool zh);
const char* FlawSay(int i, bool zh);                                     // what Jules says about it
// x: its middle, y: the board it stands on; n: its length in pixels; turn: how far it has been turned round, in radians. Returns the row of its upper edge.
int DrawModel(Pen& p, int fish, int n, const ModelLook& k, int x, int y, fl turn, fl t);
}  // namespace games::tide
