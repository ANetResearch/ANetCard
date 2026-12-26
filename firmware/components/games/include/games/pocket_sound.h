// The sounds of the pocket edition, for a processor without a floating point unit and a card without a large memory: samples of four bits that lie in the program and are
// unpacked while they play. They are made on a computer by the synthesis of the full edition (host/pocket_sounds.cc), under the same names, with the same loudness and at the
// same pitches, so that a fish bites with the same sound on both cards. All arithmetic is in whole numbers.
#pragma once
#include <atomic>
#include <cstdint>

namespace games {

// The block "sounds" of the packed file: how many; for each 24 bytes; then the samples (IMA ADPCM, two to a byte, the first in the low half).
struct Grain { char name[14]; uint8_t step, begin; uint32_t at, n; };      // step: which one of its name (4 bits), and above it how often 16000 samples a second are halved; begin: the step of the packing at its beginning; at: from the beginning of the block; n: samples
static_assert(sizeof(Grain) == 24);

class PocketMixer {
public:
    bool Open(const uint8_t* block, uint32_t size);
    void Start(const char* name, int n);                            // from the task of the game
    void Hold(float hz, float level, float noise);                  // a tone that is held; level 0 ends it
    bool Mix(int16_t* out, int n);                                  // from the task of the sound; n: 240 at most. false: silence
    void Stop() { stop_.store(true); }
    uint32_t missed = 0;                                            // for tests: names that are not there

private:
    static constexpr int kVoices = 5, kBlock = 240;
    struct Voice { const uint8_t* data = nullptr; uint32_t n = 0, at = 0, part = 0, step = 0; int32_t gain = 0; int16_t was = 0, now = 0; uint8_t index = 0; };
    struct Order { const Grain* grain; uint32_t step; int32_t gain; };
    void Next(Voice& v);
    const uint8_t* block_ = nullptr; const Grain* grains_ = nullptr; int count_ = 0;
    Voice v_[kVoices]; Order q_[8]; std::atomic<uint32_t> in_{0}, out_{0}; std::atomic<bool> stop_{false};
    std::atomic<int32_t> pitch_{0}, level_{0}, noise_{0};           // of the held tone: a 2^-32 of a turn for each sample; 1 is 2^20; 1 is 2^8
    uint32_t phase_ = 0, dice_ = 0x9e3779b9; int32_t lev_ = 0, inc_ = 53687091, low_ = 0; int32_t mix_[kBlock];
};
}  // namespace games
