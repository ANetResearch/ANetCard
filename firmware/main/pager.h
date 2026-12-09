// Large-type "pager" layout shared by the answer, conversation and message
// screens (docs/interaction.rst, 屏幕).
//
//   header  0..31   state dot or face, title, right-aligned meta
//   accent  31..34  a full-width line in the state colour, animated per state
//   body    38..168 four lines of the 28 px pager face (readfont::Pager)
//
// Text that does not fit scrolls up one line at a time, like a pager: either
// on its own (dwell time per line from its length) or following a position
// (an answer being read aloud). The state colours match the LED language
// (fx.h): cyan listens, amber thinks, blue speaks, red records, green is other
// people, white is the system.
#pragma once

#include <cstdint>

#include "gfx.h"

namespace pager {

enum class Tone : uint8_t { kNeutral, kListen, kThink, kSpeak, kRecord, kPeople, kDone, kError, kMine };
gfx::Color ToneColor(Tone tone);

constexpr int kHeaderH = 31;
constexpr int kBodyY = 38;
constexpr int kLineH = 33;
constexpr int kVisibleLines = 4;
constexpr int kBodyX = 12;
constexpr int kBodyW = gfx::kWidth - 2 * kBodyX;

// The accent line under the header; phase advances with time (seconds).
// level (0..1) drives the speaking and listening styles.
void DrawAccent(Tone tone, float phase, float level = 0.0f, int y = kHeaderH);
// Header: a dot in the tone colour (pulsing while live), the title and meta.
void DrawHeader(const char* title, const char* meta, Tone tone, float phase, bool live);

class Body {
public:
    static constexpr int kMaxText = 640;
    static constexpr int kMaxLines = 40;

    // Lays out text (copied); keeps the position when the text only grew.
    void SetText(const char* text);
    // Line width for the next SetText (default kBodyW).
    void SetWidth(int width) { width_ = width; }
    const char* Text() const { return text_; }
    // Auto: scroll on a timer, pause at the end, then start over (loop) or stay.
    void SetAuto(bool on, bool loop) {
        auto_ = on;
        loop_ = loop;
    }
    // Follow a reading position (0..1 of the characters); < 0 stops following.
    void Follow(float position) { follow_ = position; }
    void Scroll(int lines);   // manual, stops the automatic scroll
    bool Update(float dt);    // true while the picture changes
    void Draw(gfx::Color color, int y = kBodyY, int lines = kVisibleLines) const;
    // Scroll position for an indicator: first visible line and line count.
    int First() const { return target_; }
    int Lines() const { return count_; }
    bool Overflows() const { return count_ > kVisibleLines; }
    void DrawScrollbar(int y = kBodyY, int h = kVisibleLines * kLineH) const;

private:
    int MaxFirst() const { return count_ > kVisibleLines ? count_ - kVisibleLines : 0; }
    float DwellFor(int line) const;
    char text_[kMaxText] = "";
    int width_ = kBodyW;
    gfx::Span spans_[kMaxLines] = {};
    int chars_before_[kMaxLines + 1] = {};
    int count_ = 0;
    int target_ = 0;          // first visible line
    float offset_ = 0.0f;     // drawn first line (animated toward target_)
    float velocity_ = 0.0f;
    float clock_ = 0.0f;      // time on the current line
    float follow_ = -1.0f;
    bool auto_ = true;
    bool loop_ = true;
    bool manual_ = false;
};

}  // namespace pager
