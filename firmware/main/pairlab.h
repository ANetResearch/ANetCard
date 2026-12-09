// Pairing in person (A+B held on both cards): finds the other card over the
// radio and then tries every channel between the two cards in turn, so each
// can be judged on its own (docs/nearby.rst):
//
//   radio      ESP-NOW, without a Wi-Fi network: finds the card, agrees a key
//              (X25519) and swaps identities; both show a four-digit code.
//   NFC        the identity proof through the NFC coils (skipped unless NFC
//              card emulation is allowed: on this board it can hold the bus).
//   vibration  HapticLink: one card's motor, the other's accelerometer, the
//              cards back to back.
//   sound      the pairing tune (melody.h, three quarters of its recorded
//              tempo) with the proof on top of it at 17.6–20.8 kHz, repeated
//              until the other card has it; the tune then ends.
//
// Each channel carries a proof derived from the agreed key; the card whose id
// sorts first sends and the other checks and reports back over the radio,
// so both screens show the same results. Afterwards A adds the other card as
// a friend (with the direct link), as tap to add does.
#pragma once

#include <cstdint>

namespace pairlab {

enum class Step : uint8_t { kRadio, kNfc, kVibration, kSound };
constexpr int kSteps = 4;
enum class Result : uint8_t { kWaiting, kRunning, kPassed, kFailed, kSkipped };
enum class Phase : uint8_t { kOff, kSearching, kTesting, kDone, kNotFound };

struct Status {
    Phase phase;
    Result result[kSteps];
    uint32_t ms[kSteps];
    int current;            // the running step, -1 none
    bool stack_prompt;      // vibration: the cards are to be put back to back
    int stack_left_s;
    bool leader;
    int code;               // 0..9999, the same on both cards
    char card[8];           // the other card
    char name[32];
};

// `identity` is this card's identity line ("anet-card:1;aid=…").
void Start(const char* identity);
void Cancel();
Status Get();
bool Active();
// On the summary: adds the other card as a friend; false when there is none.
bool Confirm();
// Pairing runs the radio and then the sound step (the tune); the NFC and
// vibration steps only for tests ("pair channels all").
void SetFullTest(bool on);
bool FullTest();
const char* StepName(Step step);

}  // namespace pairlab
