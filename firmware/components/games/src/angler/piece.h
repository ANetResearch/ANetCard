// What lies on the ground in pieces: the ferry of 7.40, five instruments, and four charts of deep waters that are on no other map. A piece is found like a find
// (sea.cc: its number stands behind those of the found things), one never finds the same twice, and what is whole helps from then on.
#pragma once
#include "../extra/base.h"

namespace games { class Pen; }
namespace games::tide {
using namespace extra;
struct Saved;

enum PieceSet : uint8_t { psFerry, psSextant, psGlass, psClock, psCompass, psSpyglass, psHole, psWell, psFall, psCalm, kPieceSets };
constexpr int kPieces = 80, kPieceFind = 100, kDeepRoute = 5;           // a find of 100 and more is a piece; the deep waters stand under routes 5 to 8 (content/tidings/stops.txt)
struct PieceRow { const char *en, *zh; uint8_t parts, across, tile; uint8_t first; const char *say_en, *say_zh, *whole_en, *whole_zh; };      // tile: pixels of one part, across: how many in a row; first: the number of its first piece
const PieceRow& PieceAt(int set);
int PieceSetOf(int piece);
bool HasPiece(const Saved& s, int piece);
int PiecesOf(const Saved& s, int set);
int PiecesAll(const Saved& s);
inline bool Whole(const Saved& s, int set) { return PiecesOf(s, set) >= PieceAt(set).parts; }
bool GivePiece(Saved* s, int piece);                                    // true: it was new
int NextPiece(const Saved& s, int set, uint32_t seed);                  // one that is still missing, or -1
int PieceIn(const Saved& s, int water, uint32_t seed);                  // what may lie there now, or -1
fl PieceChance(const Saved& s);                                         // of a cast
int DeepOf(int water);                                                   // 0 the blue hole, 1 the salt well, 2 the whale fall, 3 the calm; -1: an ordinary water
void DrawSet(Pen& p, int set, const Saved& s, int x, int y, int fresh = -1, fl q = 1);      // what one has of it, on its sheet; fresh: this part arrives, q 0 to 1
void DrawPiece(Pen& p, int piece, int x, int y);                        // one of them on the hook
}  // namespace games::tide
