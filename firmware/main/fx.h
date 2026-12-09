// Light and touch feedback: the status LED, the five-LED chain and the
// vibration motor. A low-priority task renders a continuous state (listening,
// thinking, speaking, recording progress, the standby breath) and short cues
// for discrete moments (a key, a hold, unlock, a reminder) on top of it.
//
// Colours: red records, cyan listens, amber thinks, blue speaks, green is
// messages and other people (results, pairing, pings), white is the system
// (keys, unlock, volume).
//
// LED language
//   standby    screen off: the status LED breathes slowly; the colour says
//              what is waiting (calm blue-white, amber for new results, an
//              amber double beat for a reminder that went off, red for a
//              low battery)
//   listen     chain: a cyan ripple from the centre
//   hear       chain: a cyan level meter from the centre
//   think      chain: an amber comet sweeping back and forth
//   speak      chain: a blue level meter that follows the answer
//   pair       chain: a green ripple while searching for another card
//   capture    chain: one LED per minute, the current one breathing; every
//              five minutes a new lap starts in the next colour over the
//              previous one (red, amber, green, cyan, violet), so 7 minutes
//              reads as two amber over three dim red. Dimmed, with a
//              heartbeat instead of a breath, while the screen is off.
//
// Settings (stored): lights, haptics, and the standby breath. Reminders
// vibrate whatever the haptics setting says: they are alerts, not feedback.
#pragma once

#include <cstdint>

namespace fx {

enum class Ambient : uint8_t { kOff, kStandby, kListen, kHear, kThink, kSpeak, kCapture, kPair };
enum class Mood : uint8_t { kCalm, kUnread, kReminder, kLowBattery };

enum class Cue : uint8_t {
    kKey,            // a key went down
    kHold,           // a hold registered: talk starts
    kRelease,        // talk sent
    kUnlock,
    kLock,           // the screen went off (light only)
    kCaptureStart,
    kCaptureEnd,
    kCaptureChosen,  // a quick question turned into a capture
    kMark,
    kAnswered,       // an answer finished (light only)
    kDone,           // a result arrived
    kNotice,         // a quiet notification
    kReminder,       // a reminder went off (always vibrates)
    kError,
    kVolume,         // arg: volume level 1..10
    kPairStart,      // pairing mode entered
    kPairFound,      // another card answered: compare the codes
    kPaired,
    kPing,           // a paired card is calling
    kAlarm,          // an alarm is ringing (repeated by the alarm page; always vibrates)
    kCelebrate,      // a friend was added: a colour sweep and a happy rhythm
    kAccent,         // arg 0xRRGGBB: a short sweep in a function's colour (home, choices)
};

// Light style (stored): active lights the chain for every state; quiet keeps
// it dark and lets the status LED breathe softly and briefly. In quiet style a
// recording shows no light at all (two even pulses say it started), and
// alerts (reminders, alarms, calls) still light up, dimmer.
enum class Style : uint8_t { kActive, kQuiet };
Style GetStyle();
void SetStyle(Style style);

struct State {
    Ambient ambient;
    Mood mood;
    float level;          // 0..1, for hear and speak
    uint32_t capture_ms;  // for capture
    bool screen_on;
};
using StateFn = State (*)();

void Init(StateFn state);
// The state may have changed: render now (any task).
void Poke();
void Play(Cue cue, int arg = 0);
// Unlock gesture in progress: the chain fills with p (0..1); p < 0 clears.
void UnlockProgress(float p);
// While suspended (hardware check) fx leaves the LEDs alone.
void Suspend(bool suspended);
// A dark wake from standby (standby.h): no light, vibration or chime until
// the card is woken; an alarm still rings.
void Mute(bool muted);

bool Lights();
void SetLights(bool on);
bool Haptics();
void SetHaptics(bool on);
bool Breathing();
void SetBreathing(bool on);

}  // namespace fx
