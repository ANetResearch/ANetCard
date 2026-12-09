// Recordings on the TF card (/sdcard/ANET) and their analysis.
//
// A recording is S######.WAV (16 kHz mono PCM) with S######.TXT, the index
// the recorder writes as it goes ("session … start …", "seg <ms> <len>",
// "mark <ms>", and "text <ms> <transcript>" lines), and S######.JSN, the
// metadata and analysis result written here:
//   {"v":1,"state":"done","started":1765080000,"duration_s":1834,
//    "title":"…","summary":"…","todos":[{"title":"…","due":0}],"error":""}
// Meeting recordings are local only while they run; the analysis
// (speech-to-text of every segment, then a summary with to-dos) runs
// afterwards in the background when the card is online and idle.
#pragma once

#include <cstddef>
#include <cstdint>

namespace rec {

enum class State : uint8_t { kRecorded, kQueued, kAnalyzing, kDone, kFailed };
const char* StateName(State state);    // "recorded", "queued", …
const char* StateLabel(State state);   // label in the interface language

struct Item {
    char id[8];            // S000012
    uint32_t started;      // Unix time, 0 when the clock was not set
    uint32_t duration_s;
    uint32_t bytes;        // WAV size
    State state;
    char title[64];
    char summary[256];
};

constexpr char kDir[] = "/sdcard/ANET";

// "S" and six digits.
bool ValidId(const char* id);

// The storage must be mounted (hw::StorageMount) for the calls below.
// Newest first; returns the number written.
int List(Item* out, int capacity);
bool Load(const char* id, Item* out);
bool Delete(const char* id);
// The transcript lines in order; the sink returns false to stop.
using LineSink = bool (*)(uint32_t at_ms, const char* text, void* arg);
bool Transcript(const char* id, LineSink sink, void* arg);
int Marks(const char* id, uint32_t* out_ms, int capacity);
// The "todos" array of the analysis as JSON text ("[]" when none).
bool Todos(const char* id, char* out, size_t size);
// Path of a recording file: kind "WAV", "TXT" or "JSN".
void PathOf(const char* id, const char* kind, char* out, size_t size);

// The recorder closed a recording: writes its metadata and queues the
// analysis. Any task.
void Finished(const char* id, uint32_t started, uint32_t duration_s);

// The background analysis.
void Init();
// While paused (portal, OTA, a conversation) no new step starts.
void SetPaused(bool paused);
// Queues every recording that has not been analysed (or failed).
int QueuePending();
struct Progress {
    char id[8];            // the recording being analysed, "" when idle
    int segments_done;
    int segments_total;
    int queued;
};
Progress GetProgress();
// Results changed since the last call (UI redraw trigger).
bool TakeChanged();
bool Paused();

// For the analysis worker (voice.cc). Storage mounted.
// The oldest recording waiting for analysis (queued or interrupted).
// False when no recording waits for analysis (known without mounting the card).
bool MaybeQueued();
bool NextQueued(char* id, size_t size);
void SetState(const char* id, State state, const char* error = "");
// Speech segments of a recording, as WAV offsets (ms), in order.
int SegmentCount(const char* id);
bool SegmentAt(const char* id, int index, uint32_t* start_ms, uint32_t* length_ms);
// Segments already transcribed ("asr" lines): analysis resumes after them.
int SegmentsDone(const char* id);
// Records the transcript of segment `index` (text may be empty).
bool AppendTranscript(const char* id, int index, uint32_t at_ms, const char* text);
// The whole transcript as "[mm:ss] text" lines, cut to size.
int TranscriptText(const char* id, char* out, size_t size);
bool SaveResult(const char* id, const char* title, const char* summary, const char* todos_json);
void SetProgress(const char* id, int done, int total);

}  // namespace rec
