// The card's visual language (0.6), after the ANet brand standard
// (anetresearch.github.io/ANet-Entertainment/brand, v1.1) and shadcn/ui:
//
//   colour   the Agent Network interface palette on a black glass: near-white
//            text, cool greys, dark cards with hairline borders; brand red
//            (#E60000) only for emphasis (unread counts, recording, the one
//            primary action). The logo red (#E93024) belongs to the smiley.
//            Red is never a status colour.
//   type     Inter for every Latin glyph (display words in Inter Black Italic,
//            capitals, as the brand tagline), Noto Sans CJK for Chinese.
//   icons    Lucide strokes; a changing icon morphs (morph.h).
//   motion   transitions.dev tokens: 150 ms text swaps, 250 ms page and icon
//            changes on cubic-bezier(0.22, 1, 0.36, 1), 8 px travel.
//   form     shadcn components: card, badge, switch, progress, separator.
#pragma once

#include <cstdint>

#include "assets/fonts.h"
#include "gfx.h"

namespace look {

using gfx::Color;

// ------------------------------------------------------------- colours ----
constexpr Color kBg = gfx::kBlack;                      // the glass
constexpr Color kCard = gfx::Rgb(0x10, 0x12, 0x16);     // dark card
constexpr Color kSecondary = gfx::Rgb(0x1A, 0x1D, 0x23);  // raised, pressed
constexpr Color kBorder = gfx::Rgb(0x23, 0x26, 0x2D);   // dark divider
constexpr Color kFg = gfx::Rgb(0xF7, 0xF8, 0xFB);       // text
constexpr Color kMuted = gfx::Rgb(0x9A, 0xA0, 0xA8);    // secondary text
constexpr Color kFaint = gfx::Rgb(0x5F, 0x64, 0x6B);    // tertiary text, inactive
constexpr Color kPrimary = gfx::Rgb(0xE6, 0x00, 0x00);  // brand red: emphasis only
constexpr Color kIndigo = gfx::Rgb(0x5B, 0x6C, 0xFF);   // text accent, sparingly
constexpr Color kTeal = gfx::Rgb(0x12, 0xA5, 0x94);     // text accent, sparingly
constexpr Color kLogoRed = gfx::Rgb(0xE9, 0x30, 0x24);  // the smiley's red

// RGB888 for the LEDs.
constexpr uint32_t Rgb888(Color c) {
    return ((((c >> 11) & 31u) * 255u / 31u) << 16) | ((((c >> 5) & 63u) * 255u / 63u) << 8) | ((c & 31u) * 255u / 31u);
}

// --------------------------------------------------------------- shape ----
constexpr int kInset = 12;     // content keeps this far from the glass edge
constexpr int kRadius = 10;    // cards (0.625 rem)
constexpr int kRadiusSm = 6;   // badges, small controls
constexpr int kHeaderY = 7;    // page titles

// -------------------------------------------------------------- motion ----
// transitions.dev durations (seconds) and the smooth-out curve.
constexpr float kQuick = 0.150f;
constexpr float kFast = 0.250f;
constexpr float kSlow = 0.400f;
constexpr int kTravel = 8;     // page and text travel, pixels
// cubic-bezier(0.22, 1, 0.36, 1) at t in [0, 1].
float EaseOut(float t);
float EaseInOut(float t);

// ---------------------------------------------------------- components ----
// Card: dark surface, hairline border; selected rings it in the text colour.
void Card(int x, int y, int w, int h, bool selected = false);
// Page header: title at the top left, an optional quiet note at the right.
void Header(const char* title, const char* right = nullptr);
// A label in capitals (Inter Black Italic, 0.09 em), the brand tagline style.
int Caps(int x, int y, const char* text, Color color = kMuted);
void Separator(int x, int y, int w);

enum class Badge { kDefault, kSecondary, kOutline, kPrimary };
// A pill with text; returns its width.
int Pill(int x, int y, const char* text, Badge variant = Badge::kSecondary);
int PillWidth(const char* text);
// A count in brand red (unread); returns its width.
int Count(int x, int y, int value);
int CountWidth(int value);

void Progress(int x, int y, int w, int h, float value);
void Switch(int x, int y, bool on);
constexpr int kSwitchW = 30;
constexpr int kSwitchH = 17;

// A status icon (22 px) with its count; selected draws it on a light tile.
void StatusIcon(int x, int y, const uint8_t* icon, int count, bool selected, Color color = kFg);

}  // namespace look
