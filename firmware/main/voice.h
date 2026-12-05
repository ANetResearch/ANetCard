// Voice on the card: voice-activity segmentation, speech-to-text, spoken
// conversation, silent capture to the TF card, reminders, and summaries of
// captures. Every network call goes straight to MiniMax (mm.h) from one
// worker task.
//
// Modes
//   talk          A held: the utterance streams to speech-to-text while A is
//                 down; the answer is spoken. One turn.
//   listen        A tapped (or "随口问"): the first utterance decides. Speech
//                 addressed to the card becomes a conversation (answer, then
//                 a follow-up window); dictation, a meeting or talk with
//                 other people becomes a capture.
//   conversation  follow-ups after a spoken answer; ends after six quiet
//                 seconds or on B.
//   capture       PWR B held, the 记录 page, or chosen by the classifier:
//                 silent. Audio is archived on the TF card, speech segments
//                 are transcribed, nothing is spoken. It ends on PWR B or
//                 after ten minutes without speech (never in always-on mode);
//                 the transcript is then summarised into the inbox, with any
//                 to-dos and reminders it contains.
#pragma once

#include <cstdint>

#include <esp_err.h>

#include "tasks.h"

namespace voice {

enum class Mode { kIdle, kTalk, kListen, kConversation, kCapture };

struct Status {
    Mode mode;
    bool speech;            // voice detected now
    bool replying;          // an answer is playing
    bool busy;              // transcribing or thinking
    bool archive;           // the TF card is recording
    float level_db;         // last block, dBFS
    uint32_t elapsed_ms;    // since the mode began
    uint32_t speech_ms;     // speech in this session
    int segments;
    int marks;
    uint32_t dropped_blocks;
    char transcript[96];    // last recognised utterance
    char reply[160];        // last answer (display copy)
    char note[64];          // what the card is doing, or what went wrong
};

void Init();
// The MiniMax key is configured (mm::Configured()).
bool Configured();

// Wi-Fi power save for the current state (screen, voice activity).
void UpdateWifiPower();
// A pressed: opens the speech-to-text request ahead of the utterance.
void Prepare();
void TalkBegin();
void TalkEnd();
void Listen();
// Starts or ends a capture. silent: no screen change (PWR B in the dark).
void ToggleCapture(bool silent);
// Always-on capture: restarts after every end, never ends on silence.
void SetAlwaysCapture(bool on);
bool AlwaysCapture();
void Mark();
// Ends the session and cuts off an answer that is playing.
void Stop();
Mode Current();
Status Get();
const char* ModeName(Mode mode);
void PrintStatus();

// Console tests: route `text` as if it had been spoken (talk mode), or speak
// `text` as it is.
void Ask(const char* text);
void Say(const char* text);

// Inbox entries the card created on its own (capture summaries, to-dos,
// reminders that fall due). loud: wake the screen and buzz; quiet entries
// show on the island only when the screen is already on.
using Notify = void (*)(const tasks::Task& task, bool loud);
void SetNotify(Notify notify);
// Voice events for the UI (mode changes, transcripts, answers).
using Changed = void (*)();
void SetChanged(Changed changed);

}  // namespace voice
