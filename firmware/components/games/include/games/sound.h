// The sounds of the games: computed from short lists of parts (noise bursts, struck bodies, the pulse voice of a sound chip, bars, moving air) with
// the arithmetic of the page (launch/site/src/js/sound.js), so nothing is stored. Each sound is made once, when it is needed or when its
// game begins, and kept in the large memory. Knows nothing of the hardware: a task of the card asks the mixer for the next samples.
#pragma once
#include <atomic>
#include <cstdint>

namespace games {

constexpr int kSoundRate = 16000;

struct Pcm { int16_t* data = nullptr; int n = 0; };

// One sound of the pack to be played: name of the page, n: which one or how many.
struct Tone { int sound; int step; float lean; float loud; };      // lean: pitch as a factor
int Resolve(const char* what, int n, float soft, Tone out[2]);      // how many, 0: no such name
const char* NameOf(const Tone& t);                                  // of the sound that is played: "splash" may stand for one of two
// The samples of a tone; made when they are not there yet (some milliseconds on the card). One task at a time.
const Pcm* Take(const Tone& t);
bool Made(const Tone& t);
// Makes one of the sounds of a list ("jump land take"; all steps) that is not there yet. False when all are.
bool PrepareOne(const char* names);
void ForgetSounds();                                                // gives the memory back; nothing may be playing

// Up to eight voices at once; Start from one task, Mix from another.
class Mixer {
public:
    void Start(const Pcm* pcm, float gain, float rate = 1.0f);
    // A tone that is held and changes while it sounds (the dial of the radio, the breath of the lantern): level 0 ends it softly.
    void Hold(float hz, float level, float noise = 0);
    bool Mix(int16_t* out, int n);                                  // false: silence
    void Stop() { stop_.store(true); }
private:
    static constexpr int kVoices = 8;
    struct Voice { const Pcm* pcm = nullptr; uint32_t at = 0, step = 0; float gain = 0; };
    struct Order { const Pcm* pcm; float gain; uint32_t step; };
    Voice v_[kVoices];
    Order q_[16];
    std::atomic<uint32_t> in_{0}, out_{0};
    std::atomic<bool> stop_{false};
    std::atomic<float> hz_{0}, level_{0}, noise_{0};
    float phase_ = 0, lev_ = 0, now_hz_ = 200, lp_ = 0;
    uint32_t dice_ = 0x9e3779b9;
};

}  // namespace games
