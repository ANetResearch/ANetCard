// What stands over a game: its name at the start, the signs for the hands, the pause, the end; and the letters of all this, the pixel face with a
// dark edge, so that they can be read on every picture. All of it in the pixels of the games, 160 x 86. After launch/site/src/js/os/games/cards.js.
#pragma once
#include "games/game.h"
#include "games/parts.h"

namespace games {

constexpr uint32_t kCardInk = 0x1c1b1f, kCardWhite = 0xfbf9f6, kCardGrey = 0x8a8388, kCardGold = 0xe8b866;
enum class Align : uint8_t { kLeft, kCenter, kRight };
struct Script { uint32_t ink = kCardWhite, edge = kCardInk; int e = -1; Align align = Align::kCenter; };      // e: width of the edge; -1: by the size
// y: the line the letters stand on; s: pixels for one of the face (12 high). Returns the width.
int Letters(Pen& p, const char* text, num x, num y, int s = 1, const Script& o = {});
bool LettersFrom(const uint8_t* block, uint32_t size);      // the pocket edition alone: its typeface is a part of its content
int LettersWidth(const char* text, int s = 1);
// Breaks a text into lines of at most `width`; returns how many. Each: [from, to) in bytes.
int LettersWrap(const char* text, int width, int s, int (*lines)[2], int most);

num EaseOut(num t);

enum class Mark : uint8_t { kA, kB, kFinger, kBack };
void DrawSign(Pen& p, Mark what, int x, int y, int down = 0);
void DrawHint(Pen& p, Meta::Way way, num t);                         // in the lower left corner, until the hands do it
void DrawName(Pen& p, const char* text, num at, num away);
void DrawTurn(Pen& p, const char* text, num t);
void DrawCount(Pen& p, num beat);
struct FootWords { const char *back, *right; bool a, b; };          // a, b: the key is down
void DrawFoot(Pen& p, const FootWords& w, num at = 1, int e = 1);
void DrawPaused(Pen& p, const char* word, const FootWords& w, num t);
struct EndCard { num t; int n; const char* unit; const char* best; bool fresh; FootWords foot; int shown; };      // unit: "{n} m"; best: a line or null
int DrawEnd(Pen& p, const EndCard& c, Sink& out);                    // the last beat of the counting that was heard
void Fill(char* out, int size, const char* unit, int n);             // "{n} m" -> "120 m"

}  // namespace games
