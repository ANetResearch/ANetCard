// Boot animations stored in the "bootanim" flash partition.
//
// Pack layout (little-endian), written by tools/make_bootanim.py:
//   Pack       "ANBP", u16 version (1), u16 count, count x {name[16], u32 offset, u32 size}
//   Animation  "ANIM", u16 width, height, frames, duration_ms, palette_size, flags,
//              u32 max_frame_bytes, u16 palette[256] (RGB565),
//              u32 frame_offsets[frames + 1] (from the animation start)
//   Frame      u16 pts_ms, u8 scale (block size in pixels), u8 rect_count, then per
//              rectangle: u16 x, y, w, h (in blocks) and codes over its blocks,
//              row-major:
//                0x00-0x7F  literal: (c + 1) palette indices follow
//                0x80-0xBF  run: the next index repeated (c - 0x7F) times
//                0xC0-0xFF  skip: (c - 0xBF) blocks keep their previous content
// Frames are deltas: the player keeps the previous frame in the framebuffer and
// sends only the listed rectangles to the panel.
#pragma once

#include <cstdint>

#include <esp_err.h>

namespace bootanim {

constexpr int kNone = -1;

struct Info {
    char name[17];
    uint16_t frames;
    uint16_t duration_ms;
};

struct Stats {
    int frames = 0;          // frames shown
    int total = 0;           // frames in the animation
    int late = 0;            // frames shown more than 4 ms after their time
    int duration_ms = 0;     // measured playback time
    float fps = 0.0f;        // frames shown per second while moving
    float mean_ms = 0.0f;    // read + decode + panel time per frame
    float worst_ms = 0.0f;
    bool skipped = false;
    esp_err_t result = ESP_OK;
};

// Number of animations in the partition (0 when it is absent or empty).
int Count();
bool Describe(int index, Info* info);
// Plays one animation full screen on the calling task; the last frame stays in
// the framebuffer and on the panel. When skippable, a key press ends playback.
esp_err_t Play(int index, bool skippable, Stats* stats = nullptr);
// Boot selection (NVS): an index, or kNone for the static boot page.
int Selected();
void Select(int index);
// Starts the selected animation on its own task so that the remaining
// initialisation runs in its idle time. Returns false when nothing plays.
bool StartBoot();
// Waits for StartBoot playback. Returns true when the animation ran to its
// last frame (the framebuffer then holds the final lockup).
bool WaitBoot();
void PrintStats(const char* label, int index, const Stats& stats);

}  // namespace bootanim
