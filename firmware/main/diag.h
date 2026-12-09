// Diagnostics for the interface: an operation journal and incident capture.
//
// The journal is a ring of small entries in LP RAM that survives a software
// reset (a panic or the UI stall watchdog), so the operations that led to a
// freeze are still there after the card restarts. It records keys (with the
// interval since the previous key), page changes, the screen going on and
// off, and anomalies: slow frames, slow key handling, loop gaps (the UI task
// starved), failed panel transfers, stale screen regions (the panel shows
// something other than the frame), missing glyphs, failed allocations, low
// heap and UI stalls.
//
// The journal is appended as text to /sdcard/ANETCARD/DIAG/journal.log when
// the screen goes off and after a reset. Incidents (a stale screen, a long
// stall, or the user's mark: Start and Select held together for half a
// second) also write incident-NNNN.txt with the recent entries and the heap
// state, and incident-NNNN.bmp with the frame.
#pragma once

#include <cstddef>
#include <cstdint>

#include "hw.h"

namespace diag {

enum class Event : uint8_t {
    kBoot,        // a: reset reason
    kKey,         // a: key bit, b: 1 pressed / 0 released, c: held ms
    kPush,        // s: page, a: depth
    kPop,         // s: new top page, a: depth
    kScreen,      // a: 1 on / 0 off, b: wake reason
    kSlowFrame,   // s: page, b: update+draw ms, c: flush ms
    kSlowKey,     // s: page, c: ms spent handling the key
    kLag,         // s: page, c: ms from a key to the next frame on the panel
    kGap,         // s: page, c: ms the UI task did not run while the screen was on
    kFlushError,  // c: esp_err_t
    kStale,       // s: page, b: stale 16 px tiles
    kGlyph,       // c: code point without a glyph
    kAlloc,       // c: size, b: failures since the last entry
    kHeapLow,     // c: free bytes, b: largest block / 16
    kStall,       // s: page, c: ms (the watchdog restarts the card)
    kMark,        // the user's mark
    kIncident,    // a: kind, c: number
    kNote,        // s: text
};

enum class Incident : uint8_t { kMark, kStale, kStall, kFlush };

void Init();   // at boot, before the UI starts

void Record(Event event, uint8_t a = 0, uint16_t b = 0, uint32_t c = 0, const char* s = nullptr);
void Note(const char* static_text);

// Hooks for the UI runtime (UI task).
void Key(const hw::KeyEvent& event);
void Glyph(uint32_t code);
// Called every loop iteration; true while a capture holds the frame (the
// loop must not draw).
bool Tick(int64_t now_us);
bool Capturing();
// Start + Select held together: true when the event belongs to the chord and
// must not reach the pages.
bool SwallowKey(const hw::KeyEvent& event);

// Writes the journal to the TF card soon (the screen went off).
void Flush();
// Writes an incident (rate limited); with_frame adds the screenshot.
void Capture(Incident kind, bool with_frame);

// Failed allocations since boot.
uint32_t AllocFailures();
// TF writes wait while this returns false (a recording owns the card's bus).
void SetWriteAllowed(bool (*allowed)());

// Console: status, recent entries, files.
void PrintStatus();
void PrintJournal(int count);
void ListFiles();
void PrintFile(const char* name);

}  // namespace diag
