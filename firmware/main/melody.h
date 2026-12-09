// The pairing tune: plays the note table in assets/melody_data.h (made by
// tools/melody/transcribe.py from an 8-bit recording) with three voices in
// the 8-bit manner: a square-wave lead, 25 % pulse chord stabs and a square
// bass. Every voice is band-limited below 9 kHz, so the sound channel's data
// tones above 17 kHz can be mixed in on top (ultra::SendOverMusic).
#pragma once

#include <cstdint>

namespace melody {

class Player {
public:
    // `speed` 0.75 plays at three quarters of the recorded tempo. Allocates
    // the wavetables (3 KB) until End().
    bool Begin(uint32_t rate, float speed);
    void End();
    // Adds the next `n` samples, scaled by `gain` (0..256), to `out`.
    void Mix(int16_t* out, int n, int gain);
    bool Finished() const { return finished_; }
    // Samples to the next beat (four sixteenths): a place to stop.
    uint32_t SamplesToBeat() const;
    uint32_t Position() const { return pos_; }

private:
    struct Voice {
        const int16_t* table = nullptr;
        uint32_t phase = 0, step = 0;
        int32_t env = 0;          // 0..32767
        int32_t attack = 0;       // per sample
        int32_t decay_q16 = 65536;// per 32 samples, Q16 multiplier
        uint32_t off_at = 0;      // sample where the release starts
        int32_t level = 0;        // peak amplitude
        bool on = false;
    };
    void Start(Voice& v, const int16_t* table, int midi, int32_t level, uint32_t length, uint32_t attack_samples,
               int32_t decay_q16);
    int32_t Next(Voice& v);
    void Events(uint32_t cell);

    int16_t* tables_ = nullptr;   // square (lead), pulse (chords), square (bass), 512 each
    Voice lead_, bass_, chord_[2];
    uint32_t rate_ = 48000;
    uint64_t cell_q16_ = 0;       // samples per sixteenth, Q16
    uint32_t pos_ = 0;
    int next_cell_ = 0;
    int lead_i_ = 0, bass_i_ = 0, chord_i_ = 0;
    bool finished_ = false;
};

}  // namespace melody
