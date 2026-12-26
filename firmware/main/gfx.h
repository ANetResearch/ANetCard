// Framebuffer graphics for the 320x172 landscape screen, ANet palette.
//
// Drawing calls use page coordinates: SetOrigin() translates them and
// SetClip() bounds them, so a page can slide or scroll without knowing it.
#pragma once

#include <cstdint>

#include <esp_err.h>

#include "assets/fonts.h"

namespace gfx {

using Color = uint16_t;  // RGB565, native byte order in the framebuffer

constexpr Color Rgb(uint8_t r, uint8_t g, uint8_t b) {
    return static_cast<Color>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// ANet brand palette (ANetResearch/ANet docs/BRAND.md).
constexpr Color kBlack = 0x0000;
constexpr Color kCarbon = Rgb(0x0A, 0x0B, 0x0D);
constexpr Color kWhite = 0xFFFF;
constexpr Color kGray950 = Rgb(0x11, 0x13, 0x16);
constexpr Color kGray900 = Rgb(0x1A, 0x1C, 0x1F);
constexpr Color kGray800 = Rgb(0x29, 0x2C, 0x30);
constexpr Color kGray700 = Rgb(0x3D, 0x41, 0x46);
constexpr Color kGray600 = Rgb(0x52, 0x56, 0x5C);
constexpr Color kGray500 = Rgb(0x6F, 0x74, 0x7A);
constexpr Color kGray400 = Rgb(0xA1, 0xA5, 0xAA);
constexpr Color kGray300 = Rgb(0xD1, 0xD4, 0xD7);
constexpr Color kGray200 = Rgb(0xE4, 0xE6, 0xE9);
constexpr Color kRed400 = Rgb(0xFE, 0x6E, 0x5D);
constexpr Color kRed500 = Rgb(0xE9, 0x30, 0x24);
constexpr Color kRed600 = Rgb(0xC9, 0x24, 0x1B);
constexpr Color kGreen500 = Rgb(0x2F, 0xC4, 0x6B);   // messages and other people
constexpr Color kPureRed = Rgb(0xFF, 0x00, 0x00);
constexpr Color kPureGreen = Rgb(0x00, 0xFF, 0x00);
constexpr Color kPureBlue = Rgb(0x00, 0x00, 0xFF);

constexpr int kWidth = 320;
constexpr int kHeight = 172;

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    int Right() const { return x + w; }
    int Bottom() const { return y + h; }
    bool Empty() const { return w <= 0 || h <= 0; }
};
Rect Union(const Rect& a, const Rect& b);
Rect Intersect(const Rect& a, const Rect& b);

esp_err_t Init();
Color* Framebuffer();

// Translation and clipping, in screen pixels.
void SetOrigin(int x, int y);
void SetClip(const Rect& clip);
// Narrows the clip to a rectangle in the current origin's coordinates (a page
// drawing inside a slide); UnclipLocal() restores the previous clip.
void ClipLocal(const Rect& clip);
void UnclipLocal();
void ResetView();

void Clear(Color color);
// Asks for the coverage tables of large radii (animations) to be released; the
// next draw rebuilds what it needs. Any task may ask (page changes do); the
// render task frees them in ServiceCache(), between frames.
void TrimCache();
void ServiceCache();
void Fill(int x, int y, int w, int h, Color color);
// Anti-aliased rounded rectangle.
void RoundFill(int x, int y, int w, int h, int radius, Color color);
void RoundOutline(int x, int y, int w, int h, int radius, Color color);
void Outline(int x, int y, int w, int h, Color color);
void Pixel(int x, int y, Color color);
void Disc(int cx, int cy, int radius, Color color);
// A one-pixel anti-aliased circle; cheap at any radius (no corner tables).
void Ring(int cx, int cy, int radius, Color color);
void Line(int x0, int y0, int x1, int y1, Color color);
// Parallelogram with anti-aliased slanted sides: the bottom edge spans
// [x, x + w), the top edge is shifted right by skew pixels (negative: left).
void Slant(int x, int y, int w, int h, int skew, Color color);
// Filled triangle (sharp edges: shards, arrows, bursts).
void Triangle(int x0, int y0, int x1, int y1, int x2, int y2, Color color);
// Comic screentone: dots of `radius` on a `step` grid, offset every other row.
void Halftone(int x, int y, int w, int h, int step, int radius, Color color);
// Shear for text and masks: every row is shifted right by
// (y_ref - y) * per_row / 256 pixels (positive leans the top to the right).
// SetShear(0, 0) turns it off.
void SetShear(int per_row_q8, int y_ref);
// Text with its top edge at y. Returns the advance width.
int Text(const anet_font_t& font, int x, int y, const char* text, Color color);
int TextWidth(const anet_font_t& font, const char* text);
// Text cut to max_width with a trailing ellipsis. Text is UTF-8; characters
// outside ASCII come from the font's Chinese fallback.
int TextFit(const anet_font_t& font, int x, int y, const char* text, int max_width, Color color);
// Wraps text to width (breaking between any two characters), at most
// max_lines; the last line ends with an ellipsis when text remains.
// Returns the number of lines drawn.
int TextWrap(const anet_font_t& font, int x, int y, int width, const char* text, Color color, int max_lines,
             int line_height);
// Line breaks for a paragraph: [begin, end) byte offsets of each line. Lines
// break between any two characters, except that closing punctuation never
// starts a line (it hangs into the margin instead); a newline forces a break.
struct Span {
    uint16_t begin;
    uint16_t end;
};
int Wrap(const anet_font_t& font, int width, const char* text, Span* lines, int max_lines);
// Draws text[begin, end).
int TextSpan(const anet_font_t& font, int x, int y, const char* text, const Span& line, Color color);
void TextCentered(const anet_font_t& font, int center_x, int y, const char* text, Color color);
void TextRight(const anet_font_t& font, int right_x, int y, const char* text, Color color);
// 8-bit alpha mask tinted with color.
void Mask(int x, int y, int w, int h, const uint8_t* alpha, Color color);
// RGB565 (native order) with a separate 8-bit alpha channel.
void ImageAlpha(int x, int y, int w, int h, const uint16_t* rgb, const uint8_t* alpha);
// Opaque native-order RGB565 pixels (w*h), e.g. a decoded sprite frame.
void Blit(int x, int y, int w, int h, const Color* pixels);
// The same, scaled bilinearly to dw x dh.
void BlitScaled(int x, int y, int dw, int dh, const Color* pixels, int w, int h);
// Palette-indexed pixels (w*h indices into a 256-colour palette), as decoded
// sprite frames are kept: half the memory of RGB565.
void BlitIndexed(int x, int y, int w, int h, const uint8_t* index, const Color* palette);
void BlitScaledIndexed(int x, int y, int dw, int dh, const uint8_t* index, const Color* palette, int w, int h);
// 8-bit alpha mask scaled bilinearly to dw x dh and tinted.
void MaskScaled(int x, int y, int dw, int dh, const uint8_t* alpha, int w, int h, Color color);
// Big-endian RGB565 asset.
void Image(int x, int y, int w, int h, const uint8_t* pixels_be);
// Inverts the luminance of neutral pixels inside a rounded rectangle (screen
// coordinates). Coloured pixels such as signal red keep their colour. This is
// the focus cursor: a light plate with dark text over a dark tile.
void InvertRounded(int x, int y, int w, int h, int radius);
// Darkens the whole frame toward black by amount/255 (dialog backdrop).
void Dim(uint8_t amount);

esp_err_t Flush();
esp_err_t FlushRect(const Rect& rect);
// A whole picture straight to the panel, past the picture memory: rows() is asked for `n` rows from `top` on (n: 5 at most, and a divisor of the height), as the panel wants
// them, the high byte first.
esp_err_t Stream(void (*rows)(void* context, int top, int n, uint16_t* to), void* context, int n);
// Drawing and sending at the same time, on the boards with memory for two pictures (elsewhere without effect). While it is on, every picture is
// drawn whole after NextFrame(), and FlushRect() returns as soon as the picture before has arrived.
void Overlap(bool on);
void NextFrame();

}  // namespace gfx
