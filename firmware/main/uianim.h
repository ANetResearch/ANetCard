// Smiley status animations in the "uianim" flash partition (subtype 0x41),
// written by tools/make_uianim.py in the boot-animation format (bootanim.h).
//
// Entries are named <size>_<state>_<part>: size lg (76 px), md (48 px) or
// sm (28 px); part "in" (once), "loop" (repeated after "in") or "p"
// (progress-indexed, every frame a key frame). A state without a loop holds
// the last frame of "in": terminal states end on a defined picture.
#pragma once

#include <cstdint>

#include <esp_err.h>

#include "gfx.h"

namespace uianim {

struct Anim;  // a parsed entry in the mapped partition

esp_err_t Init();
const Anim* Find(const char* name);
int Size(const Anim* anim);

class Player {
public:
    // size: "lg", "md" or "sm".
    explicit Player(const char* size);
    ~Player();
    // Plays <size>_<state>_in once (if present), then <size>_<state>_loop
    // (if present), otherwise holds the last frame. Restarting the current
    // state is ignored unless force is set.
    void Play(const char* state, bool force = false);
    // Shows frame round(progress * (frames - 1)) of <size>_<state>_p.
    void Progress(const char* state, float progress);
    // Advances by dt seconds; true when the picture changed.
    bool Update(float dt);
    // Draws the current picture with its top-left corner at (x, y).
    void Draw(int x, int y) const;
    // The same picture scaled to size x size (bilinear).
    void DrawScaled(int x, int y, int size) const;
    int Pixels() const { return px_; }
    const char* State() const { return state_; }
    // The frame shown, and the frame count of the animation it belongs to
    // (-1 and 0 before the first Play).
    int Frame() const { return frame_; }
    int Frames() const;
    // True once a state without a loop has reached its last frame.
    bool Settled() const;

private:
    void Start(const Anim* anim);
    bool DecodeTo(int frame);
    char size_[4];
    char state_[12] = "";
    int px_ = 0;
    uint8_t* pixels_ = nullptr;   // palette indices of the decoded frame (0 is black)
    const Anim* current_ = nullptr;
    const Anim* next_ = nullptr;   // the loop after "in"
    int frame_ = -1;               // last decoded frame of current_
    uint32_t clock_us_ = 0;        // time into current_, whole microseconds
};

}  // namespace uianim
