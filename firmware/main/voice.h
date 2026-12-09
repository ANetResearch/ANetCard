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

enum class Mode { kIdle, kTalk, kListen, kConversation, kCapture, kMessage };

struct Status {
    Mode mode;
    bool speech;            // voice detected now
    bool hearing;           // an utterance is open (speech being recorded)
    uint32_t listen_left_ms;  // listening with nothing heard: time before it stops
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
    char reply[480];        // last answer (display copy)
    uint32_t reply_id;      // changes with every new answer
    uint32_t played_ms;     // answer audio played so far
    uint32_t total_ms;      // answer length once fully received, 0 before
    float play_level;       // 0..1, loudness of the answer now playing
    char note[64];          // what the card is doing, or what went wrong
    char intent[12];        // the ANet intent service's reading of the last utterance ("" if none)
    float intent_p;         // its confidence
    uint16_t intent_seq;    // the utterance it belongs to
};

void Init();
// The model service is configured (mm::Configured()).
bool Configured();
// How long the recorder and player tasks stay after their last use (memmode).
void SetTaskIdleMs(uint32_t ms);

// Wi-Fi power save for the current state (screen, voice activity).
void UpdateWifiPower();
// A pressed: opens the speech-to-text request ahead of the utterance.
void Prepare();
void TalkBegin();
void TalkEnd();
// Hands-free question (a tap on A): listens until a pause, then answers.
void Listen();
// A voice message for a contact: records µ-law (16 kHz) to `path` until
// MessageEnd, at most 60 s. Returns false while a capture runs or without memory.
bool MessageBegin(const char* path);
// Ends the recording; the length in ms (0 when the file could not be written).
uint32_t MessageEnd();
// Speech-to-text of a recorded message, in the voice task; `done` runs there
// with the words (ok false: none). False when the model service or the
// network is not there (nothing is queued).
bool MessageText(const char* path, void (*done)(const char* text, bool ok));
// The upload storage, lent while voice is idle (the ANet node runs its cycles
// on it). Voice asks for it back (LendWanted) and waits until it is returned.
uint8_t* BorrowIdle(size_t* size);
void ReturnIdle();
bool LendWanted();
// Plays a recorded voice message; false while recording or answering.
bool PlayFile(const char* path);
// Starts or ends a capture. silent: no screen change (PWR B in the dark).
void ToggleCapture(bool silent);
// Always-on capture: restarts after every end, never ends on silence.
void SetAlwaysCapture(bool on);
bool AlwaysCapture();
void Mark();
// B: ends the session, cuts off an answer that is playing, and keeps the
// rest of this turn silent (an answer still being written is not spoken).
// The next Talk/Listen/Ask/Say starts afresh.
void Stop();
bool Dismissed();
// Cuts off speech that is playing and nothing else (a capture goes on).
void Hush();
// Cuts off the answer but keeps the conversation: the card listens for what
// the user says next.
void Interrupt();
Mode Current();
Status Get();
const char* ModeName(Mode mode);
void PrintStatus();
// Prints the noise floor and the loudest block once a second (gate tuning).
void LogLevels(bool on);

// When answers are read aloud (stored). Messages the user asks to hear and
// the volume sample are always spoken.
enum class Readout : uint8_t { kAlways, kScreenOff, kNever };
void SetReadout(Readout r);
Readout GetReadout();

// Speaker volume, kVolumeMin..kVolumeMax (stored).
constexpr int kVolumeMin = 1;
constexpr int kVolumeMax = 10;
void SetVolume(int level);
int Volume();

// Console tests: route `text` as if it had been spoken (talk mode), or speak
// `text` as it is.
void Ask(const char* text);
void Say(const char* text);
// Layout tests: `text` becomes the last answer, nothing is spoken.
void DemoReply(const char* text);

// Inbox entries the card created on its own (capture summaries, to-dos,
// reminders that fall due). loud: wake the screen and buzz; quiet entries
// show on the island only when the screen is already on.
using Notify = void (*)(const tasks::Task& task, bool loud);
void SetNotify(Notify notify);
// Voice events for the UI (mode changes, transcripts, answers).
using Changed = void (*)();
void SetChanged(Changed changed);

}  // namespace voice
