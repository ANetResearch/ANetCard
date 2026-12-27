#include "voice.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <strings.h>

#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/stream_buffer.h>
#include <freertos/task.h>
#include <nvs.h>
#include <sys/stat.h>
#include <unistd.h>

#include "anet.h"
#include "app.h"
#include "fx.h"
#include "hw.h"
#include "i18n.h"
#include "json.h"
#include "rec.h"
#include "mind.h"
#include "mind_keep.h"
#include "mm.h"
#include "nearby.h"
#include "power.h"
#include "standby.h"
#include "store.h"
#include "turn.h"

namespace voice {
namespace {

constexpr char kNamespace[] = "anetcard";
constexpr int kRate = hw::kAudioSampleRate;
constexpr int kBlockMs = 15;
constexpr int kPrerollSamples = kRate * 300 / 1000;
// The upload stream carries mu-law (one byte a sample): 1 s of speech, enough
// to cover the TLS handshake at the start of a turn. It and the pre-roll are
// allocated once at boot so sessions never fragment the heap.
constexpr size_t kUpBytes = 16 * 1024;
constexpr size_t kArchiveBytes = 8 * 1024;
constexpr int kStartBlocks = 3;                     // 45 ms of speech opens an utterance
constexpr int kEndBlocksTalk = 800 / kBlockMs;      // listen / conversation
constexpr int kEndBlocksCapture = 1500 / kBlockMs;
constexpr int kMaxUtteranceBlocks = 60000 / kBlockMs;
constexpr uint32_t kListenTimeoutMs = 6000;
// Noise gate (0.6). Room noise used to open an utterance every two seconds:
// each was uploaded, came back empty, and the page flipped between listening
// and thinking. An utterance now opens only on a clear onset above the noise
// floor, and is sent only if it held enough speech; the first 300 ms (the
// codec's start-up click, the floor being learned) open nothing.
constexpr int kSettleBlocks = 300 / kBlockMs;
constexpr int kVoicedMinBlocks = 240 / kBlockMs;
constexpr float kOnsetOverFloorDb = 15.0f;
constexpr float kOnsetMinDb = -48.0f;
constexpr uint32_t kCaptureQuietEndMs = 10 * 60 * 1000;
constexpr int64_t kHistoryTtlUs = 5LL * 60 * 1000000;
constexpr size_t kCaptureText = 4096;
constexpr char kArchiveDir[] = "/sdcard/ANET";
// Meeting recordings (TF card present) are local: speech segments are only
// marked in the index while recording; they are transcribed afterwards
// (rec.h). A local segment is cut after 30 s so each request stays small.
constexpr int kMaxLocalBlocks = 30000 / kBlockMs;
constexpr uint32_t kPrerollMs = 300;

struct Utterance {
    Mode mode;
    uint32_t session;
    uint16_t seq;
    uint32_t start_ms;
};

enum class JobKind : uint8_t { kUtterance, kSummary, kAsk, kSay, kWarm, kMessage, kPlay, kTranscribe };

struct Job {
    JobKind kind;
    Utterance u;
    char text[200];
};

SemaphoreHandle_t mutex = nullptr;
SemaphoreHandle_t file_lock = nullptr;
Status status{};
std::atomic<Mode> mode{Mode::kIdle};
std::atomic<bool> recording{false};
std::atomic<bool> stop_request{false};
// Set by Stop() (B: "stop and go back"), cleared by the next thing the user
// starts. While set, nothing of the dismissed turn is spoken: an answer that
// was still being written when B was pressed stays silent.
std::atomic<bool> dismissed{false};
std::atomic<uint8_t> readout{static_cast<uint8_t>(Readout::kNever)};   // default: text only
std::atomic<bool> utter_open{false};
std::atomic<bool> replying{false};
std::atomic<bool> busy{false};
// Recordings being analysed in the background (rec.h). Kept apart from busy,
// which is the conversation's own state: the page showed "Thinking" and a
// listening session never ended while a recording was being transcribed.
std::atomic<bool> analysing{false};
std::atomic<bool> abort_reply{false};
std::atomic<bool> always_capture{false};
std::atomic<bool> ring_busy{false};      // the upload storage holds an answer
SemaphoreHandle_t start_signal = nullptr;
// The recorder and the player run only while in use (7 KB of stacks): each
// is created on demand and ends after TaskIdleTicks() without work. The lock
// orders creation against a task's decision to end.
SemaphoreHandle_t task_lock = nullptr;
TaskHandle_t recorder_task = nullptr;
std::atomic<uint32_t> task_idle_ms{30000};   // memmode
TickType_t TaskIdleTicks() { return pdMS_TO_TICKS(task_idle_ms.load()); }
QueueHandle_t jobs = nullptr;
StreamBufferHandle_t up_stream = nullptr;
StreamBufferHandle_t archive_stream = nullptr;
// Voice message: the recorder fills up_stream, the worker writes the file.
std::atomic<bool> message_open{false};
std::atomic<int> message_blocks{0};
std::atomic<uint32_t> message_written{0};
char message_path[48] = "";
SemaphoreHandle_t message_done = nullptr;
// The upload stream's storage doubles as the answer's playback ring: the card
// is half duplex, so it never uploads while an answer plays.
// Inside on every chip: the mail cycle borrows it for its stack (BorrowUplink), and a stack must be there while the flash is written.
DRAM_ATTR alignas(16) uint8_t up_storage[kUpBytes + 1];
DRAM_ATTR StaticStreamBuffer_t up_stream_struct;
Notify notify_cb = nullptr;
Changed changed_cb = nullptr;

// Session bookkeeping (recorder task).
uint32_t session = 0;
uint16_t seq = 0;
int64_t mode_since = 0;
std::atomic<int64_t> last_speech{0};
bool listen_heard = false;

// Voice-activity detection.
float floor_db = -60.0f;
int speech_run = 0;
int silence_run = 0;
int onset_run = 0;              // blocks above the onset level in a row
int settle_blocks = 0;          // blocks since the session started
int utter_voiced = 0;           // loud blocks in the open utterance
float utter_peak_db = -100.0f;  // loudest block of the open utterance
Mode utter_mode = Mode::kIdle;
std::atomic<int> noise_seq{-1};   // the last utterance the gate refused
std::atomic<bool> level_log{false};  // console "vlevels": the gate's view once a second
float level_max_db = -100.0f;
int level_blocks = 0;
int utter_blocks = 0;
uint8_t* preroll = nullptr;   // mu-law ring, allocated for a session
// The upload storage is lent to the ANet node's cycles while voice is idle
// (as their task stack); voice asks for it back and waits for it.
std::atomic<bool> lent{false};
std::atomic<bool> lend_wanted{false};
int preroll_pos = 0;
bool preroll_full = false;

// TF archive (archive task).
std::atomic<bool> local_capture{false};   // this capture records locally (no live speech-to-text)
std::atomic<uint32_t> archive_start_ms{0};
bool local_open = false;                   // recorder task
int local_blocks = 0;
std::atomic<bool> archive_on{false};
std::atomic<bool> archive_open_request{false};
std::atomic<bool> archive_close_request{false};
void StartArchiveTask();
FILE* archive_file = nullptr;
uint32_t archive_session = 0;
time_t archive_started = 0;
FILE* index_file = nullptr;
uint32_t archive_bytes = 0;

// Capture transcript for the summary (worker task).
char* capture_text = nullptr;   // allocated for a capture, freed after its summary
size_t capture_len = 0;
uint32_t capture_session = 0;
time_t capture_started = 0;
int capture_segments = 0;

// Speech-to-text request opened ahead of an utterance (worker task): A
// pressed opens it, so the TLS handshake overlaps the hold.
constexpr int64_t kWarmUs = 12LL * 1000000;
mm::Transcriber asr;
int64_t asr_warm_at = 0;

// Conversation memory (worker task).
struct HistoryTurn {
    bool user;
    char text[256];
};
HistoryTurn history[6];
int history_count = 0;
int64_t history_at = 0;

void Lock() { xSemaphoreTake(mutex, portMAX_DELAY); }
void Unlock() { xSemaphoreGive(mutex); }

void NotifyChanged() {
    if (changed_cb) changed_cb();
}

uint32_t ModeMs() { return static_cast<uint32_t>((esp_timer_get_time() - mode_since) / 1000); }

void SetNote(const char* note) {
    Lock();
    std::snprintf(status.note, sizeof(status.note), "%s", note);
    Unlock();
    NotifyChanged();
}

void SetMode(Mode m) {
    const Mode before = mode.exchange(m);
    mode_since = esp_timer_get_time();
    Lock();
    status.mode = m;
    if (m != Mode::kIdle && before == Mode::kIdle) {
        status.segments = 0;
        status.speech_ms = 0;
        status.marks = 0;
        status.transcript[0] = '\0';
        status.reply[0] = '\0';
        status.note[0] = '\0';
    }
    Unlock();
    if (m == Mode::kCapture && before != Mode::kCapture && recording.load()) {
        local_capture = true;   // a quick question that became a capture records locally from here
        local_open = false;
        archive_open_request = true;
        StartArchiveTask();
    }
    std::printf("HC voice mode=%s session=%lu\n", ModeName(m), static_cast<unsigned long>(session));
    NotifyChanged();
}

uint32_t NextSession() {
    nvs_handle_t handle;
    uint32_t n = 0;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) == ESP_OK) {
        nvs_get_u32(handle, "voice_seq", &n);
        ++n;
        nvs_set_u32(handle, "voice_seq", n);
        nvs_commit(handle);
        nvs_close(handle);
    }
    return n;
}

// Chinese in every interface language: the text goes into model prompts and
// into the TF card index ("start ..."), whose reader expects this form.
void FormatNow(char* out, size_t size) {
    static const char* kDays[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    if (!hw::TimeValid()) {
        std::snprintf(out, size, "%s", "未知（时钟未同步）");
        return;
    }
    const time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    std::snprintf(out, size, "%04d-%02d-%02d %s %02d:%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, kDays[t.tm_wday],
                  t.tm_hour, t.tm_min);
}

// The unit after a count of speech segments.
const char* Parts(int n) { return T(n == 1 ? "part" : "parts", "段"); }

void Publish(tasks::Task task, bool loud) {
    task.updated = static_cast<uint32_t>(time(nullptr));
    tasks::Upsert(task);
    std::printf("HC voice inbox id=%s status=%s loud=%d due=%lu title=\"%s\" detail=\"%s\"\n", task.id,
                tasks::StatusName(task.status), loud, static_cast<unsigned long>(task.due), task.title, task.detail);
    if (notify_cb) notify_cb(task, loud);
}

}  // namespace

void UpdateWifiPower() {
    // No power save while a turn runs (each TLS round trip would wait for a
    // beacon), the light one while the screen is on, the deep one otherwise.
    const bool local = recording.load() && mode.load() == Mode::kCapture && local_capture.load() && !utter_open.load();
    const bool active =
        (recording.load() && !local) || busy.load() || analysing.load() || replying.load() || asr.Active() || nearby::Busy();
    if (hw::NetApActive()) return;   // the setup access point keeps the radio awake
    esp_wifi_set_ps(active ? WIFI_PS_NONE : power::ScreenOn() ? WIFI_PS_MIN_MODEM : WIFI_PS_MAX_MODEM);
}

namespace {

// ----------------------------------------------------------- recorder ----

// G.711 mu-law.
uint8_t MuLaw(int16_t pcm) {
    constexpr int kBias = 0x84;
    constexpr int kClip = 32635;
    int sample = pcm;
    const int sign = sample < 0 ? 0x80 : 0;
    if (sample < 0) sample = -sample;
    sample = std::min(sample, kClip) + kBias;
    int exponent = 7;
    for (int mask = 0x4000; exponent > 0 && !(sample & mask); mask >>= 1) --exponent;
    const int mantissa = (sample >> (exponent + 3)) & 0x0F;
    return static_cast<uint8_t>(~(sign | (exponent << 4) | mantissa));
}

void Preroll(const int16_t* samples, size_t count) {
    if (!preroll) return;
    for (size_t i = 0; i < count; ++i) {
        preroll[preroll_pos++] = MuLaw(samples[i]);
        if (preroll_pos == kPrerollSamples) {
            preroll_pos = 0;
            preroll_full = true;
        }
    }
}

void PushBytes(const void* data, size_t bytes) {
    if (xStreamBufferSend(up_stream, data, bytes, 0) != bytes) {
        Lock();
        ++status.dropped_blocks;
        Unlock();
    }
}

void PushUp(const int16_t* samples, size_t count) {
    uint8_t encoded[256];
    while (count) {
        const size_t n = std::min(count, sizeof(encoded));
        for (size_t i = 0; i < n; ++i) encoded[i] = MuLaw(samples[i]);
        PushBytes(encoded, n);
        samples += n;
        count -= n;
    }
}

void OpenUtterance(Mode m, bool with_preroll) {
    Job job{};
    job.kind = JobKind::kUtterance;
    job.u = {m, session, seq++, ModeMs()};
    xStreamBufferReset(up_stream);
    if (with_preroll && preroll) {
        if (preroll_full) PushBytes(preroll + preroll_pos, kPrerollSamples - preroll_pos);
        PushBytes(preroll, preroll_pos);
    }
    utter_open = true;
    utter_blocks = 0;
    utter_voiced = speech_run;
    utter_peak_db = -100.0f;
    utter_mode = m;
    busy = true;
    xQueueSend(jobs, &job, 0);
    std::printf("HC voice utterance open mode=%s seq=%u\n", ModeName(m), job.u.seq);
}

void CloseUtterance() {
    if (!utter_open) return;
    // Push-to-talk is always sent (the key says it is meant for the card).
    const float gate = std::max(floor_db + kOnsetOverFloorDb, kOnsetMinDb);
    const bool noise = utter_mode != Mode::kTalk && (utter_voiced < kVoicedMinBlocks || utter_peak_db < gate);
    if (noise) noise_seq = seq - 1;   // set before the worker can see the close
    utter_open = false;
    std::printf("HC voice utterance close ms=%d voiced_ms=%d peak_db=%.1f floor_db=%.1f sent=%d\n", utter_blocks * kBlockMs,
                utter_voiced * kBlockMs, utter_peak_db, floor_db, !noise);
    if (file_lock && xSemaphoreTake(file_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        if (index_file) std::fprintf(index_file, "seg %lu %d\n", static_cast<unsigned long>(ModeMs()), utter_blocks * kBlockMs);
        xSemaphoreGive(file_lock);
    }
}

void CloseLocalSegment() {
    if (!local_open) return;
    local_open = false;
    const uint32_t end_ms = ModeMs();
    const uint32_t len_ms = local_blocks * kBlockMs;
    if (file_lock && xSemaphoreTake(file_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        if (index_file) std::fprintf(index_file, "seg %lu %lu\n", static_cast<unsigned long>(end_ms), static_cast<unsigned long>(len_ms));
        xSemaphoreGive(file_lock);
    }
    Lock();
    ++status.segments;
    Unlock();
}

bool OnBlock(const int16_t* samples, size_t count, float peak_dbfs, void*) {
    if (stop_request.load()) return false;
    int64_t sum = 0;
    for (size_t i = 0; i < count; ++i) sum += static_cast<int32_t>(samples[i]) * samples[i];
    const float mean = static_cast<float>(sum) / std::max<size_t>(1, count);
    const float db = 10.0f * std::log10(mean / (32768.0f * 32768.0f) + 1e-10f);
    floor_db = db < floor_db ? db : floor_db + 0.003f * (db - floor_db);
    const bool loud = db > std::max(floor_db + 12.0f, -52.0f);
    const bool onset = db > std::max(floor_db + kOnsetOverFloorDb, kOnsetMinDb);
    speech_run = loud ? speech_run + 1 : 0;
    silence_run = loud ? 0 : silence_run + 1;
    onset_run = onset ? onset_run + 1 : 0;
    if (settle_blocks <= kSettleBlocks) ++settle_blocks;
    if (level_log.load()) {
        level_max_db = std::max(level_max_db, db);
        if (++level_blocks >= 1000 / kBlockMs) {
            std::printf("HC voice levels floor_db=%.1f max_db=%.1f onset_db=%.1f\n", floor_db, level_max_db,
                        std::max(floor_db + kOnsetOverFloorDb, kOnsetMinDb));
            level_max_db = -100.0f;
            level_blocks = 0;
        }
    }
    if (utter_open) {
        if (loud) ++utter_voiced;
        utter_peak_db = std::max(utter_peak_db, db);
    }
    const Mode m = mode.load();
    const int64_t now = esp_timer_get_time();

    if (archive_on.load()) xStreamBufferSend(archive_stream, samples, count * sizeof(int16_t), 0);

    const bool speech = speech_run >= kStartBlocks || (utter_open && silence_run < 5);
    // Only speech that opened an utterance keeps a listening session open:
    // room noise does not.
    if (speech && utter_open) last_speech = now;
    Lock();
    status.level_db = peak_dbfs;
    status.speech = speech;
    status.hearing = utter_open.load();
    status.elapsed_ms = ModeMs();
    if (loud) status.speech_ms += kBlockMs;
    Unlock();

    if (m == Mode::kTalk) {
        if (utter_open) {
            PushUp(samples, count);
            ++utter_blocks;
        }
        return true;
    }
    if (m == Mode::kMessage) {
        if (!message_open.load()) return false;
        PushUp(samples, count);
        if (++message_blocks >= kMaxUtteranceBlocks) {
            message_open = false;
            return false;
        }
        return true;
    }
    // Half duplex: the card does not listen to its own answer, nor open a
    // conversation turn while the last one is still being answered.
    if (replying.load() || ((m == Mode::kConversation || m == Mode::kListen) && busy.load() && !utter_open)) {
        speech_run = 0;
        Preroll(samples, count);
        return true;
    }
    const int end_blocks = m == Mode::kCapture ? kEndBlocksCapture : kEndBlocksTalk;
    if (m == Mode::kCapture && local_capture.load() && !utter_open) {
        // Meeting recording: mark speech segments in the index, upload nothing.
        if (!local_open) {
            if (speech_run >= kStartBlocks) {
                local_open = true;
                local_blocks = speech_run;
            }
        } else if (++local_blocks >= kMaxLocalBlocks || silence_run >= end_blocks) {
            CloseLocalSegment();
        }
    } else if (!utter_open) {
        // Listen and conversation: an utterance opens on a clear onset once
        // the session has settled.
        if (settle_blocks > kSettleBlocks && onset_run >= kStartBlocks && speech_run >= kStartBlocks) {
            if (m == Mode::kListen) listen_heard = true;
            OpenUtterance(m, true);
        }
        Preroll(samples, count);
    } else {
        PushUp(samples, count);
        if (++utter_blocks >= kMaxUtteranceBlocks || silence_run >= end_blocks) CloseUtterance();
    }
    // Silent ends.
    const uint32_t quiet_ms = static_cast<uint32_t>((now - std::max(last_speech.load(), mode_since)) / 1000);
    if ((m == Mode::kListen || m == Mode::kConversation) && !utter_open && quiet_ms > kListenTimeoutMs && !busy.load() &&
        uxQueueMessagesWaiting(jobs) == 0) {
        std::printf("HC voice end reason=quiet mode=%s\n", ModeName(m));
        return false;
    }
    if (m == Mode::kCapture && !always_capture.load() && quiet_ms > kCaptureQuietEndMs) {
        std::printf("HC voice end reason=capture_quiet\n");
        return false;
    }
    return true;
}

// ------------------------------------------------------------ archive ----

void OpenArchive() {
    if (hw::StorageMount() != ESP_OK) {
        // No TF card: the capture falls back to live speech-to-text.
        local_capture = false;
        std::printf("HC voice archive unavailable: live transcription\n");
        return;
    }
    mkdir(kArchiveDir, 0775);
    char path[48];
    std::snprintf(path, sizeof(path), "%s/S%06lu.WAV", kArchiveDir, static_cast<unsigned long>(session % 1000000));
    archive_session = session;
    archive_started = hw::TimeValid() ? time(nullptr) : 0;
    archive_file = std::fopen(path, "wb");
    if (!archive_file) {
        local_capture = false;
        hw::StorageUnmount();
        return;
    }
    std::snprintf(path, sizeof(path), "%s/S%06lu.TXT", kArchiveDir, static_cast<unsigned long>(session % 1000000));
    xSemaphoreTake(file_lock, portMAX_DELAY);
    index_file = std::fopen(path, "w");
    if (index_file) {
        char now[40];
        FormatNow(now, sizeof(now));
        std::fprintf(index_file, "session %lu card %s start %s\n", static_cast<unsigned long>(session), app::DeviceId(), now);
        // Where the WAV begins on the mode clock the seg and mark lines use.
        archive_start_ms = ModeMs();
        std::fprintf(index_file, "epoch %lu\n", hw::TimeValid() ? static_cast<unsigned long>(time(nullptr)) : 0UL);
        std::fprintf(index_file, "wav_start %lu\n", static_cast<unsigned long>(archive_start_ms.load()));
        std::fprintf(index_file, "local %d\n", local_capture.load() ? 1 : 0);
        std::fflush(index_file);
    }
    xSemaphoreGive(file_lock);
    // RIFF sizes are fixed up when the file closes.
    const uint8_t header[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0,
                                0x80, 0x3E, 0, 0, 0, 0x7D, 0, 0, 2, 0, 16, 0, 'd', 'a', 't', 'a', 0, 0, 0, 0};
    std::fwrite(header, 1, sizeof(header), archive_file);
    archive_bytes = 0;
    if (!archive_stream) archive_stream = xStreamBufferCreate(kArchiveBytes, 1);
    if (!archive_stream) {
        std::printf("HC voice archive no memory\n");
        return;
    }
    archive_on = true;
    Lock();
    status.archive = true;
    Unlock();
    NotifyChanged();
    std::printf("HC voice archive open file=S%06lu.WAV\n", static_cast<unsigned long>(session % 1000000));
}

void CloseArchive() {
    if (archive_stream) {
        vStreamBufferDelete(archive_stream);
        archive_stream = nullptr;
    }
    if (archive_file) {
        const uint32_t riff = archive_bytes + 36;
        std::fseek(archive_file, 4, SEEK_SET);
        std::fwrite(&riff, 4, 1, archive_file);
        std::fseek(archive_file, 40, SEEK_SET);
        std::fwrite(&archive_bytes, 4, 1, archive_file);
        std::fclose(archive_file);
        archive_file = nullptr;
        std::printf("HC voice archive close bytes=%lu seconds=%lu local=%d\n", static_cast<unsigned long>(archive_bytes),
                    static_cast<unsigned long>(archive_bytes / (2 * kRate)), local_capture.load());
        xSemaphoreTake(file_lock, portMAX_DELAY);
        if (index_file) {
            std::fclose(index_file);
            index_file = nullptr;
        }
        xSemaphoreGive(file_lock);
        hw::StorageUnmount();
        if (local_capture.load()) {
            char id[12];
            std::snprintf(id, sizeof(id), "S%06lu", static_cast<unsigned long>(archive_session % 1000000));
            rec::Finished(id, static_cast<uint32_t>(archive_started), archive_bytes / (2 * kRate));
        }
    }
    Lock();
    status.archive = false;
    Unlock();
}

// The TF writer runs only while a recording is archived: it starts with the
// first open request and ends once nothing is open or asked for, returning
// its stack and buffer (6 KB) to the heap.
std::atomic<bool> archive_task_running{false};

void ArchiveTask(void*) {
    auto* buffer = static_cast<uint8_t*>(std::malloc(2048));
    while (buffer) {
        if (archive_open_request.exchange(false) && !archive_file) OpenArchive();
        if (!archive_stream) {
            if (archive_close_request.exchange(false)) CloseArchive();
            if (!archive_open_request.load() && !archive_file) {
                archive_task_running = false;
                // A request that came in meanwhile keeps this task.
                if (!archive_open_request.load() || archive_task_running.exchange(true)) break;
            }
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        const size_t n = xStreamBufferReceive(archive_stream, buffer, 2048, pdMS_TO_TICKS(200));
        if (n && archive_file) {
            std::fwrite(buffer, 1, n, archive_file);
            archive_bytes += n;
        }
        if (archive_close_request.load() && xStreamBufferIsEmpty(archive_stream)) {
            archive_close_request = false;
            CloseArchive();
        }
    }
    if (!buffer) archive_task_running = false;
    std::free(buffer);
    vTaskDelete(nullptr);
}

void StartArchiveTask() {
    if (archive_task_running.exchange(true)) return;
    if (xTaskCreate(ArchiveTask, "voice_tf", 4096, nullptr, 4, nullptr) != pdPASS) {
        archive_task_running = false;
        std::printf("HC voice archive task no memory\n");
    }
}

// ----------------------------------------------------------- sessions ----

void RecorderTask(void*) {
    while (true) {
        if (xSemaphoreTake(start_signal, TaskIdleTicks()) != pdTRUE) {
            xSemaphoreTake(task_lock, portMAX_DELAY);
            if (uxSemaphoreGetCount(start_signal) > 0) {
                xSemaphoreGive(task_lock);
                continue;
            }
            recorder_task = nullptr;
            xSemaphoreGive(task_lock);
            vTaskDelete(nullptr);
        }
        session = NextSession();
        seq = 0;
        speech_run = silence_run = onset_run = settle_blocks = 0;
        floor_db = 0.0f;   // learned again from the first blocks
        noise_seq = -1;
        preroll_pos = 0;
        preroll_full = false;
        listen_heard = false;
        last_speech = 0;
        stop_request = false;
        if (lent.load()) {
            const int64_t t0 = esp_timer_get_time();
            lend_wanted = true;
            for (int i = 0; i < 2000 && lent.load(); ++i) vTaskDelay(pdMS_TO_TICKS(10));
            std::printf("HC voice waited for the lent buffer ms=%lld returned=%d\n", (esp_timer_get_time() - t0) / 1000,
                        !lent.load());
        }
        if (!preroll) preroll = static_cast<uint8_t*>(std::malloc(kPrerollSamples));
        if (!up_stream || !preroll || lent.load()) {
            std::printf("HC voice no memory for a session heap_free=%u\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
            SetNote(T("Out of memory", "内存不足"));
            SetMode(Mode::kIdle);
            continue;
        }
        const Mode started = mode.load();
        local_capture = started == Mode::kCapture;   // until the archive turns out to be unavailable
        local_open = false;
        recording = true;
        UpdateWifiPower();
        if (started == Mode::kCapture) {
            archive_open_request = true;
            StartArchiveTask();
        }
        if (started == Mode::kMessage) {
            for (int i = 0; i < 50 && ring_busy.load(); ++i) vTaskDelay(pdMS_TO_TICKS(10));
            xStreamBufferReset(up_stream);
            Job job{};
            job.kind = JobKind::kMessage;
            xQueueSend(jobs, &job, pdMS_TO_TICKS(100));
        }
        if (started == Mode::kTalk) {
            // Talking over an answer: the ring in the upload storage is free
            // once the player has stopped (abort_reply is already set).
            for (int i = 0; i < 50 && ring_busy.load(); ++i) vTaskDelay(pdMS_TO_TICKS(10));
            OpenUtterance(Mode::kTalk, false);
        }
        const esp_err_t result = hw::AudioRecordStream(OnBlock, nullptr);
        CloseUtterance();
        CloseLocalSegment();
        if (archive_on.exchange(false)) archive_close_request = true;
        archive_open_request = false;
        recording = false;
        const Mode ended = mode.load();
        // Let the worker finish the last utterance and its answer, unless a
        // new session (talk over an answer) is already waiting.
        auto pending = [] { return uxSemaphoreGetCount(start_signal) > 0; };
        while ((busy.load() || replying.load() || uxQueueMessagesWaiting(jobs)) && !pending()) vTaskDelay(pdMS_TO_TICKS(50));
        std::printf("HC voice stop result=%s mode=%s\n", esp_err_to_name(result), ModeName(ended));
        if (ended == Mode::kCapture && local_capture.load()) {
            // Analysed later (rec.h); the inbox shows it as in progress now.
            tasks::Task item{};
            std::snprintf(item.id, sizeof(item.id), "C%lu", static_cast<unsigned long>(session));
            item.status = tasks::Status::kWorking;
            char started[8] = "";
            if (hw::TimeValid()) {
                const time_t now = time(nullptr) - status.elapsed_ms / 1000;
                struct tm t;
                localtime_r(&now, &t);
                std::snprintf(started, sizeof(started), "%02d:%02d", t.tm_hour, t.tm_min);
            }
            std::snprintf(item.title, sizeof(item.title), T("Recording %s", "录音 %s"), started);
            std::snprintf(item.detail, sizeof(item.detail),
                          T("%lu min · %d %s · Saved to the TF card; processed when online",
                            "%lu 分钟 · %d %s · 已保存到 TF 卡，联网后自动整理"),
                          static_cast<unsigned long>((status.elapsed_ms + 59999) / 60000), status.segments,
                          Parts(status.segments));
            Publish(item, false);
        } else if (ended == Mode::kCapture) {
            Job job{};
            job.kind = JobKind::kSummary;
            job.u.session = session;
            xQueueSend(jobs, &job, pdMS_TO_TICKS(100));
        }
        if (pending()) continue;
        std::free(preroll);   // 4.8 KB back while idle
        preroll = nullptr;
        hw::AudioPower(false);
        SetMode(Mode::kIdle);
        UpdateWifiPower();
        if (ended == Mode::kCapture && always_capture.load()) {
            SetMode(Mode::kCapture);
            xSemaphoreGive(start_signal);
        }
    }
}

void Start(Mode m) {
    if (recording.load()) {
        if (m == Mode::kCapture && mode.load() != Mode::kCapture) SetMode(Mode::kCapture);
        return;
    }
    SetMode(m);
    xSemaphoreTake(task_lock, portMAX_DELAY);
    if (!recorder_task && xTaskCreate(RecorderTask, "voice_rec", 4096, nullptr, 6, &recorder_task) != pdPASS) {
        recorder_task = nullptr;
        xSemaphoreGive(task_lock);
        std::printf("HC voice no memory for the recorder heap_free=%u\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        SetNote(T("Out of memory", "内存不足"));
        SetMode(Mode::kIdle);
        return;
    }
    xSemaphoreGive(task_lock);
    xSemaphoreGive(start_signal);
}

// ------------------------------------------------------------- worker ----

void Remember(bool user, const char* text) {
    constexpr int kTurns = sizeof(history) / sizeof(history[0]);
    if (history_count == kTurns) {
        std::memmove(history, history + 1, sizeof(history) - sizeof(history[0]));
        --history_count;
    }
    history[history_count].user = user;
    std::snprintf(history[history_count].text, sizeof(history[0].text), "%s", text);
    ++history_count;
    history_at = esp_timer_get_time();
}

// ------------------------------------------------------------ playback ----
// Answers arrive far faster than real time, but each 16 KB TLS record must be
// complete before it decrypts, and the I2S queue holds only 60 ms: written
// straight to I2S, every record boundary was an audible gap. The worker now
// fills a ring (in the upload storage) and a player task plays from it after
// a short prebuffer, rebuffering briefly if the ring ever runs dry.
constexpr uint32_t kRingSamples = kUpBytes / sizeof(int16_t);          // 512 ms
constexpr uint32_t kPrebufferSamples = 16 * 320;                        // 320 ms
constexpr uint32_t kRebufferSamples = 16 * 200;
constexpr uint32_t kPlayChunk = 240;                                    // 15 ms

int16_t* const ring = reinterpret_cast<int16_t*>(up_storage);
std::atomic<uint32_t> ring_head{0};      // samples written (monotonic)
std::atomic<uint32_t> ring_tail{0};      // samples played
std::atomic<bool> ring_ended{false};     // the stream is complete
std::atomic<bool> play_done{true};
TaskHandle_t player_task = nullptr;

void PlayerTask(void*);

// True when the player task runs (created here if needed).
bool PlayerReady() {
    xSemaphoreTake(task_lock, portMAX_DELAY);
    if (!player_task && xTaskCreate(PlayerTask, "voice_play", 3072, nullptr, 7, &player_task) != pdPASS) {
        player_task = nullptr;
        std::printf("HC voice no memory for the player heap_free=%u\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    }
    const bool ready = player_task != nullptr;
    xSemaphoreGive(task_lock);
    return ready;
}

// Wakes the player (made ready by PlayerReady; created again should it have
// ended in between).
void WakePlayer() {
    if (PlayerReady()) {
        xSemaphoreTake(task_lock, portMAX_DELAY);
        if (player_task) xTaskNotifyGive(player_task);
        xSemaphoreGive(task_lock);
    }
}
uint32_t play_underruns = 0;
int volume_level = 8;

// With a TF card the answer is spooled to a file and playback starts once
// three seconds are on the card (or the answer is complete): a slow network
// then costs time before the answer, not gaps inside it.
constexpr char kSpoolPath[] = "/sdcard/ANET/SPOOL.PCM";
constexpr uint32_t kSpoolPrebuffer = 16000 * 3;
constexpr uint32_t kSpoolRebuffer = 16000 * 1;
constexpr uint32_t kSpoolSyncEvery = 16000 / 2;
std::atomic<bool> spool_mode{false};
std::atomic<uint32_t> spool_synced{0};   // samples on the card, readable
FILE* spool_file = nullptr;              // writer (worker task)
uint32_t spool_written = 0;
int64_t spool_retry_at = 0;              // no card: not tried again before this

void PlaySpool() {
    FILE* f = nullptr;
    uint32_t pos = 0;
    bool started = false;
    uint32_t i2s_before = hw::AudioUnderruns();
    int16_t chunk[kPlayChunk];
    while (!abort_reply.load()) {
        const uint32_t synced = spool_synced.load();
        const bool ended = ring_ended.load();
        const uint32_t avail = synced - pos;
        if (!started) {
            const uint32_t want = play_underruns ? kSpoolRebuffer : kSpoolPrebuffer;
            if (avail >= want || (ended && avail)) {
                started = true;
            } else if (ended) {
                break;
            } else {
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
        }
        if (avail == 0) {
            if (ended) break;
            ++play_underruns;
            started = false;
            continue;
        }
        if (!f) {
            f = std::fopen(kSpoolPath, "rb");
            if (!f || std::fseek(f, static_cast<long>(pos) * 2, SEEK_SET) != 0) break;
        }
        const size_t got = std::fread(chunk, sizeof(int16_t), std::min(avail, kPlayChunk), f);
        if (got == 0) {
            // This handle saw the file before the last sync: open it again.
            std::fclose(f);
            f = nullptr;
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        int peak = 0;
        for (size_t i = 0; i < got; ++i) peak = std::max(peak, std::abs(static_cast<int>(chunk[i])));
        hw::AudioPlayStream(chunk, got);
        pos += got;
        ring_tail.store(pos);
        Lock();
        status.played_ms = pos / 16;
        status.play_level = std::min(1.0f, peak / 16384.0f);
        Unlock();
    }
    if (f) std::fclose(f);
    Lock();
    status.play_level = 0.0f;
    Unlock();
    std::printf("HC voice play spool ms=%lu spooled_ms=%lu rebuffers=%lu i2s_underflows=%lu aborted=%d\n",
                static_cast<unsigned long>(pos / 16), static_cast<unsigned long>(spool_synced.load() / 16),
                static_cast<unsigned long>(play_underruns), static_cast<unsigned long>(hw::AudioUnderruns() - i2s_before),
                abort_reply.load());
}

void PlayerTask(void*) {
    while (true) {
        if (ulTaskNotifyTake(pdTRUE, TaskIdleTicks()) == 0) {
            xSemaphoreTake(task_lock, portMAX_DELAY);
            if (ulTaskNotifyTake(pdTRUE, 0) == 0) {
                player_task = nullptr;
                xSemaphoreGive(task_lock);
                vTaskDelete(nullptr);
            }
            xSemaphoreGive(task_lock);
        }
        if (spool_mode.load()) {
            play_underruns = 0;
            PlaySpool();
            play_done = true;
            continue;
        }
        bool started = false;
        play_underruns = 0;
        uint32_t i2s_before = 0;
        bool first = true;
        while (!abort_reply.load()) {
            const uint32_t head = ring_head.load();
            uint32_t tail = ring_tail.load();
            const uint32_t avail = head - tail;
            const bool ended = ring_ended.load();
            if (!started) {
                const uint32_t want = play_underruns ? kRebufferSamples : kPrebufferSamples;
                if (avail >= want || (ended && avail)) {
                    started = true;
                } else if (ended) {
                    break;
                } else {
                    vTaskDelay(pdMS_TO_TICKS(5));
                    continue;
                }
            }
            if (avail == 0) {
                if (ended) break;
                ++play_underruns;
                started = false;
                continue;
            }
            const uint32_t at = tail % kRingSamples;
            const uint32_t n = std::min({avail, kPlayChunk, kRingSamples - at});
            int peak = 0;
            for (uint32_t i = 0; i < n; ++i) peak = std::max(peak, std::abs(static_cast<int>(ring[at + i])));
            hw::AudioPlayStream(ring + at, n);
            if (first) {
                first = false;
                i2s_before = hw::AudioUnderruns();
            }
            tail += n;
            ring_tail.store(tail);
            Lock();
            status.played_ms = tail / 16;
            status.play_level = std::min(1.0f, peak / 16384.0f);
            Unlock();
        }
        Lock();
        status.play_level = 0.0f;
        Unlock();
        std::printf("HC voice play ms=%lu rebuffers=%lu i2s_underflows=%lu aborted=%d heap_free=%u heap_largest=%u\n",
                    static_cast<unsigned long>(ring_tail.load() / 16), static_cast<unsigned long>(play_underruns),
                    static_cast<unsigned long>(hw::AudioUnderruns() - i2s_before), abort_reply.load(),
                    heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        play_done = true;
    }
}

// Producer side (worker task): waits for room, so the network read follows
// playback once the ring is full.
bool SpeakSink(const int16_t* samples, size_t count, void*) {
    while (count) {
        if (abort_reply.load()) return false;
        const uint32_t head = ring_head.load();
        const uint32_t space = kRingSamples - (head - ring_tail.load());
        if (space == 0) {
            vTaskDelay(pdMS_TO_TICKS(8));
            continue;
        }
        const uint32_t at = head % kRingSamples;
        const uint32_t n = std::min({static_cast<uint32_t>(count), space, kRingSamples - at});
        std::memcpy(ring + at, samples, n * sizeof(int16_t));
        ring_head.store(head + n);
        samples += n;
        count -= n;
    }
    return true;
}

bool SpoolSink(const int16_t* samples, size_t count, void*) {
    if (abort_reply.load()) return false;
    if (std::fwrite(samples, sizeof(int16_t), count, spool_file) != count) return false;
    spool_written += count;
    if (spool_written - spool_synced.load() >= kSpoolSyncEvery) {
        std::fflush(spool_file);
        fsync(fileno(spool_file));
        spool_synced.store(spool_written);
    }
    return true;
}

// Opens the spool on the TF card; false without a card (then not tried again
// for five minutes, since a failed mount takes a while).
bool OpenSpool() {
    if (esp_timer_get_time() < spool_retry_at) return false;
    if (hw::StorageMount() != ESP_OK) {
        spool_retry_at = esp_timer_get_time() + 300 * 1000000LL;
        return false;
    }
    mkdir(kArchiveDir, 0775);
    spool_file = std::fopen(kSpoolPath, "wb");
    if (!spool_file) {
        hw::StorageUnmount();
        spool_retry_at = esp_timer_get_time() + 60 * 1000000LL;
        return false;
    }
    spool_written = 0;
    spool_synced = 0;
    return true;
}

void CloseSpool() {
    if (spool_file) std::fclose(spool_file);
    spool_file = nullptr;
    unlink(kSpoolPath);
    hw::StorageUnmount();
}

// Direct playback, for the rare answer that must not take the upload storage
// (a console "say" during a capture).
bool DirectSink(const int16_t* samples, size_t count, void*) {
    if (abort_reply.load()) return false;
    hw::AudioPlayStream(samples, count);
    return true;
}

void SpeakText(const char* text) {
    if (!text[0]) return;
    // Reset first, then look: a Stop() after the look sets abort_reply again.
    abort_reply = false;
    if (dismissed.load()) {
        std::printf("HC voice speak skipped reason=dismissed\n");
        return;
    }
    replying = true;
    Lock();
    status.played_ms = 0;
    status.total_ms = 0;
    Unlock();
    NotifyChanged();
    const bool was_powered = hw::AudioPowered();
    hw::AudioPower(true);
    const bool use_ring = !lent.load() && !utter_open.load() && mode.load() != Mode::kCapture &&
                          xStreamBufferIsEmpty(up_stream) && PlayerReady();
    esp_err_t result;
    if (use_ring && OpenSpool()) {
        // The upload storage stays free: a new utterance can start at once.
        ring_tail = 0;
        ring_ended = false;
        spool_mode = true;
        play_done = false;
        WakePlayer();
        result = mm::Speak(text, SpoolSink, nullptr);
        if (spool_file) {
            std::fflush(spool_file);
            fsync(fileno(spool_file));
        }
        spool_synced.store(spool_written);
        Lock();
        status.total_ms = spool_written / 16;
        Unlock();
        ring_ended = true;
        NotifyChanged();
        while (!play_done.load()) vTaskDelay(pdMS_TO_TICKS(10));
        spool_mode = false;
        CloseSpool();
    } else if (use_ring) {
        ring_busy = true;
        ring_head = 0;
        ring_tail = 0;
        ring_ended = false;
        play_done = false;
        WakePlayer();
        result = mm::Speak(text, SpeakSink, nullptr);
        Lock();
        status.total_ms = ring_head.load() / 16;
        Unlock();
        ring_ended = true;
        NotifyChanged();
        while (!play_done.load()) vTaskDelay(pdMS_TO_TICKS(10));
        xStreamBufferReset(up_stream);
        ring_busy = false;
    } else {
        result = mm::Speak(text, DirectSink, nullptr);
    }
    hw::AudioPlayStop();
    if (!was_powered && !recording.load()) hw::AudioPower(false);
    replying = false;
    last_speech = esp_timer_get_time();   // the follow-up window starts after the answer
    if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) {
        SetNote(T("Playback failed", "语音播放失败"));
        fx::Play(fx::Cue::kError);
    } else if (result == ESP_OK) {
        fx::Play(fx::Cue::kAnswered);
    }
    NotifyChanged();
}

// Answers follow the readout setting; what the user asked to hear (a message
// read aloud, the volume sample) is always spoken.
void SpeakAnswer(const char* text) {
    const Readout r = static_cast<Readout>(readout.load());
    if (r == Readout::kNever || (r == Readout::kScreenOff && power::ScreenOn())) {
        std::printf("HC voice speak skipped reason=readout_%s\n", r == Readout::kNever ? "off" : "screen_on");
        fx::Play(fx::Cue::kAnswered);
        last_speech = esp_timer_get_time();   // the follow-up window starts when the answer appears
        return;
    }
    SpeakText(text);
}

float VolumeDb(int level) {
    static constexpr float kDb[] = {-30, -26, -22, -18, -15, -12, -9, -6, -3, 0};
    return kDb[std::clamp(level, kVolumeMin, kVolumeMax) - kVolumeMin];
}

// Copies the value after "NAME:" (or the full-width colon) on its own line.
bool Field(const char* text, const char* name, char* out, size_t size) {
    const size_t n = std::strlen(name);
    for (const char* line = text; line && *line;) {
        while (*line == ' ' || *line == '\n') ++line;
        if (strncasecmp(line, name, n) == 0) {
            const char* p = line + n;
            bool ok = true;
            if (*p == ':') ++p;
            else if (std::strncmp(p, "：", 3) == 0) p += 3;
            else ok = false;
            if (ok) {
                while (*p == ' ') ++p;
                const char* end = std::strchr(p, '\n');
                const size_t len = end ? static_cast<size_t>(end - p) : std::strlen(p);
                std::snprintf(out, size, "%.*s", static_cast<int>(std::min(len, size - 1)), p);
                return true;
            }
        }
        line = std::strchr(line, '\n');
    }
    out[0] = '\0';
    return false;
}

uint32_t ParseDue(const char* text) {
    int y, mo, d, h, mi;
    while (*text == ' ') ++text;
    if (std::sscanf(text, "%d-%d-%d %d:%d", &y, &mo, &d, &h, &mi) != 5) return 0;
    struct tm t{};
    t.tm_year = y - 1900;
    t.tm_mon = mo - 1;
    t.tm_mday = d;
    t.tm_hour = h;
    t.tm_min = mi;
    t.tm_isdst = -1;
    const time_t when = mktime(&t);
    return when > 0 ? static_cast<uint32_t>(when) : 0;
}

// kind: 'T' a to-do or reminder, 'A' an alarm (rings until stopped), 'N' a note.
void AddTodo(const char* title, const char* detail, uint32_t due, char kind = 'T') {
    tasks::Task task{};
    std::snprintf(task.id, sizeof(task.id), "%c%lu", kind, static_cast<unsigned long>(esp_random() % 100000000));
    std::snprintf(task.title, sizeof(task.title), "%s", title[0] ? title : T("To-do", "待办"));
    std::snprintf(task.detail, sizeof(task.detail), "%s", detail);
    task.status = tasks::Status::kTodo;
    task.due = due > static_cast<uint32_t>(time(nullptr)) ? due : 0;
    task.unread = true;
    Publish(task, false);
}

constexpr char kRouterPrompt[] =
    "你是 ANet Card 的语音助手。ANet Card 是一张随身携带的语音卡片：用户对着卡片说话，你的回答由卡片上的小喇叭播放，"
    "屏幕只能显示一两行字。现在是 %s。\n"
    "判断用户最后一句话的意图，严格按以下格式输出，不要输出任何其他内容：\n"
    "第一行只写一个词：conversation、todo、alarm、note、capture 或 ignore。\n"
    "conversation：用户在向你提问或与你交谈。从第二行起直接写回答：口语化、简洁，一般一到两句，最多三句；"
    "不要使用列表、标题、Markdown、表情或括号注释。不知道的事情如实说明。\n"
    "todo：用户要你记下一件事，或在某个时间提醒他。第二行写 TITLE: 不超过十二个字的标题；"
    "第三行写 DETAIL: 一句话说明；第四行写 DUE: 提醒时间，格式 YYYY-MM-DD HH:MM，没有明确时间写 -；"
    "第五行写 SAY: 一句简短的口头确认，包含时间。\n"
    "alarm：用户要定闹钟，或要求在某个时间叫醒他；格式与 todo 相同，DUE 必须是具体时间。\n"
    "note：用户要你记下一条备忘或想法，没有要做的事和时间；第二行写 TITLE: 不超过十二个字的标题；"
    "第三行写 DETAIL: 备忘的完整内容；第四行写 SAY: 一句简短的口头确认。\n"
    "capture：用户不是在对你说话，而是在口述笔记、开会、讲课或与别人交谈，应当安静记录。%s\n"
    "ignore：噪声、残句或无法理解的内容。\n"
    "当前模式：%s。";

void Route(const char* transcript, Mode m, uint16_t seq_no) {
    if (dismissed.load()) {
        std::printf("HC voice route skipped reason=dismissed seq=%u\n", seq_no);
        return;
    }
    if (history_count && esp_timer_get_time() - history_at > kHistoryTtlUs) history_count = 0;
    char now[40];
    FormatNow(now, sizeof(now));
    const bool listen = false;   // a tap on A is a question as well (see TurnMode)
    const char* mode_text = m == Mode::kTalk || m == Mode::kListen ? "talk（用户按键后对你说话）"
                                                                   : "conversation（上一轮回答之后的追问）";
    constexpr size_t kSize = 3000;
    auto* system = static_cast<char*>(std::malloc(kSize));
    auto* answer = static_cast<char*>(std::malloc(kSize));
    if (!system || !answer) {
        std::free(system);
        std::free(answer);
        SetNote(T("Out of memory", "内存不足"));
        return;
    }
    bool from_memory = false;
    const int used = std::snprintf(system, kSize, kRouterPrompt, now, listen ? "" : "当前模式下不要输出 capture。", mode_text);
    {
        // What the owner once said about it goes along with the question.
        char known[1100];
        mind::Recall(transcript, known, sizeof(known));
        from_memory = known[0] != 0;
        if (known[0]) std::snprintf(system + used, kSize - used, "\n卡片记得关于主人的这些事，只在与问题有关时使用，回答时可以说出日期，不要逐条复述：%s", known);
    }
    mm::Turn turns[8];
    int n = 0;
    for (int i = 0; i < history_count; ++i) turns[n++] = {history[i].user, history[i].text};
    turns[n++] = {true, transcript};
    SetNote(T("Thinking", "思考中"));
    const esp_err_t result = mm::Chat(system, turns, n, 400, answer, kSize);
    std::free(system);
    if (result != ESP_OK) {
        std::free(answer);
        SetNote(hw::NetConnected() ? T("Voice unavailable", "语音服务暂时不可用") : T("No network", "网络未连接"));
        fx::Play(fx::Cue::kError);
        return;
    }
    // First line: the decision.
    char decision[16] = "";
    std::sscanf(answer, "%15s", decision);
    for (char* p = decision; *p; ++p) *p = static_cast<char>(std::tolower(static_cast<unsigned char>(*p)));
    // The body follows the decision word (normally on the next line).
    const char* body = answer;
    while (*body == ' ' || *body == '\n') ++body;
    body += std::strlen(decision);
    while (*body == ' ' || *body == '\n' || *body == ':') ++body;
    std::printf("HC voice decision=%s seq=%u\n", decision, seq_no);
    Lock();
    status.note[0] = '\0';
    Unlock();
    if (std::strcmp(decision, "capture") == 0 && listen) {
        SetMode(Mode::kCapture);
        fx::Play(fx::Cue::kCaptureChosen);
    } else if (std::strcmp(decision, "todo") == 0 || std::strcmp(decision, "alarm") == 0 ||
               std::strcmp(decision, "note") == 0) {
        char title[72], detail[160], due[40], say[200];
        Field(body, "TITLE", title, sizeof(title));
        Field(body, "DETAIL", detail, sizeof(detail));
        Field(body, "DUE", due, sizeof(due));
        Field(body, "SAY", say, sizeof(say));
        const char kind = decision[0] == 'a' ? 'A' : decision[0] == 'n' ? 'N' : 'T';
        const uint32_t when = kind == 'N' ? 0 : ParseDue(due);
        // Chinese in every interface language: shown as the answer and spoken
        // by the Chinese voice, like the model's own answers.
        if (kind == 'A' && !when) std::snprintf(say, sizeof(say), "%s", "请说出闹钟的具体时间。");
        else AddTodo(title, detail[0] ? detail : transcript, when, kind);
        if (kind == 'N') mind::Note(mind::Kind::kWords, detail[0] ? detail : transcript, "", "voice note");
        if (!say[0]) std::snprintf(say, sizeof(say), "%s", "好的，记下了。");
        Lock();
        std::snprintf(status.reply, sizeof(status.reply), "%s", say);
        ++status.reply_id;
        Unlock();
        Remember(true, transcript);
        Remember(false, say);
        if (m == Mode::kListen) SetMode(Mode::kConversation);
        SpeakAnswer(say);
    } else if (std::strcmp(decision, "ignore") == 0 || std::strcmp(decision, "capture") == 0) {
        if (m == Mode::kTalk || m == Mode::kListen) SetNote(T("Speech unclear", "没有听清"));
        if (m == Mode::kListen) {
            listen_heard = false;
            last_speech = esp_timer_get_time();
        }
    } else {
        // conversation, or an answer that skipped the decision line.
        const char* reply = std::strcmp(decision, "conversation") == 0 ? body : answer;
        Lock();
        std::snprintf(status.reply, sizeof(status.reply), "%s", reply);
        ++status.reply_id;
        Unlock();
        std::printf("HC voice reply text=\"%s\"\n", from_memory ? "(from the memory)" : reply);
        Remember(true, transcript);
        Remember(false, reply);
        if (m == Mode::kListen) SetMode(Mode::kConversation);
        SpeakAnswer(reply);
    }
    std::free(answer);
}

void BeginCaptureText(uint32_t for_session) {
    capture_session = for_session;
    capture_len = 0;
    if (!capture_text) capture_text = static_cast<char*>(std::malloc(kCaptureText));
    if (capture_text) capture_text[0] = '\0';
    capture_segments = 0;
    capture_started = time(nullptr);
}

void AppendCapture(const char* text, uint32_t at_ms) {
    char line[440];
    const time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    const int n = std::snprintf(line, sizeof(line), "[%02d:%02d] %s\n", t.tm_hour, t.tm_min, text);
    if (capture_text && n > 0 && capture_len + n < kCaptureText) {
        std::memcpy(capture_text + capture_len, line, n);
        capture_len += n;
        capture_text[capture_len] = '\0';
    }
    ++capture_segments;
    if (file_lock && xSemaphoreTake(file_lock, pdMS_TO_TICKS(200)) == pdTRUE) {
        if (index_file) {
            std::fprintf(index_file, "text %lu %s\n", static_cast<unsigned long>(at_ms), text);
            std::fflush(index_file);
        }
        xSemaphoreGive(file_lock);
    }
}

// Asks the ANet intent service (intent.classify) about the utterance while
// the router answers it. The reading is recorded and logged next to the
// router's decision; it does not change the routing yet.
void OnIntent(esp_err_t result, const anet::Result& r, void* arg) {
    const auto seq = static_cast<uint16_t>(reinterpret_cast<uintptr_t>(arg));
    char kind[12] = "";
    char where[12] = "";
    double p = 0;
    if (result == ESP_OK) {
        const json::Value v = json::Parse(r.output, r.output_len);
        v.Get("mode").Str(kind, sizeof(kind));
        v.Get("p").Num(&p);
        double phone = 0;
        v.Path("where.phone").Num(&phone);
        std::snprintf(where, sizeof(where), "%s", phone >= 0.5 ? "phone" : "computer");
        Lock();
        std::snprintf(status.intent, sizeof(status.intent), "%s", kind);
        status.intent_p = static_cast<float>(p);
        status.intent_seq = seq;
        Unlock();
    }
    std::printf("HC voice intent seq=%u result=%s mode=%s p=%.3f where=%s provider=\"%s\" ms=%d\n", seq,
                esp_err_to_name(result), kind[0] ? kind : "-", p, where[0] ? where : "-", r.provider, r.elapsed_ms);
}

void ClassifyOnAnet(const char* text, uint16_t seq) {
    if (!anet::Configured()) return;
    char escaped[300];
    char args[340];
    if (json::Escape(text, escaped, sizeof(escaped)) < 0) return;
    std::snprintf(args, sizeof(args), "{\"text\":\"%s\"}", escaped);
    const esp_err_t result = anet::Submit("intent.classify", args, 8000, 1024, OnIntent,
                                          reinterpret_cast<void*>(static_cast<uintptr_t>(seq)));
    if (result != ESP_OK) std::printf("HC voice intent seq=%u skipped=%s\n", seq, esp_err_to_name(result));
}

// ------------------------------------------------- LAN voice turn (L) ----
// With a paired, reachable gateway the whole turn runs on the user's Mac:
// the card streams µ-law while it records and shows (and, with readout on,
// plays) the answer as it arrives.

uint8_t utter_buffer[2048];

struct LanTurn {
    Utterance u;
    char transcript[400];
    char decision[16];
    bool audio_started;
    bool use_ring;
    bool replied;
    bool failed;
};
LanTurn lan{};

bool WantReadout() {
    const Readout r = static_cast<Readout>(readout.load());
    return !dismissed.load() && (r == Readout::kAlways || (r == Readout::kScreenOff && !power::ScreenOn()));
}

void LanAsr(const char* text) {
    std::snprintf(lan.transcript, sizeof(lan.transcript), "%s", text);
    Lock();
    std::snprintf(status.transcript, sizeof(status.transcript), "%s", text);
    status.note[0] = '\0';
    Unlock();
    std::printf("HC voice transcript seq=%u mode=%s text=\"%s\" path=lan\n", lan.u.seq, ModeName(lan.u.mode), text);
    if (!text[0]) {
        if (lan.u.mode == Mode::kTalk) SetNote(T("Speech unclear", "没有听清"));
        if (lan.u.mode == Mode::kListen) {
            listen_heard = false;
            last_speech = esp_timer_get_time();
        }
    } else {
        SetNote(T("Thinking", "思考中"));
    }
    NotifyChanged();
}

void LanRoute(const char* decision) {
    std::snprintf(lan.decision, sizeof(lan.decision), "%s", decision);
    std::printf("HC voice decision=%s seq=%u path=lan\n", decision, lan.u.seq);
    const bool listen = lan.u.mode == Mode::kListen;
    if (std::strcmp(decision, "capture") == 0 && listen) {
        SetNote("");
        SetMode(Mode::kCapture);
        fx::Play(fx::Cue::kCaptureChosen);
        BeginCaptureText(lan.u.session);
        AppendCapture(lan.transcript, lan.u.start_ms);
    } else if (std::strcmp(decision, "ignore") == 0 || std::strcmp(decision, "capture") == 0) {
        SetNote(lan.u.mode != Mode::kConversation ? T("Speech unclear", "没有听清") : "");
        if (listen) {
            listen_heard = false;
            last_speech = esp_timer_get_time();
        }
    } else if (listen) {
        SetMode(Mode::kConversation);
    }
}

// Copies text without leading and trailing white space (ASCII and the ideographic space).
void Trimmed(const char* in, char* out, size_t size) {
    while (*in == ' ' || *in == '\n' || *in == '\t' || std::strncmp(in, "\u3000", 3) == 0) in += static_cast<unsigned char>(*in) >= 0x80 ? 3 : 1;
    size_t n = std::min(std::strlen(in), size - 1);
    std::memcpy(out, in, n);
    out[n] = '\0';
    while (n && (out[n - 1] == ' ' || out[n - 1] == '\n' || out[n - 1] == '\t')) out[--n] = '\0';
    while (n >= 3 && std::strcmp(out + n - 3, "\u3000") == 0) out[n -= 3] = '\0';
}

void LanTodo(const char* raw_title, const char* raw_detail, uint32_t due, const char* say) {
    char title[72], detail[160];
    Trimmed(raw_title, title, sizeof(title));
    Trimmed(raw_detail, detail, sizeof(detail));
    AddTodo(title, detail[0] ? detail : lan.transcript, due);
    Lock();
    // The fallback is only shown (any audio comes from the node), so it follows the interface language.
    std::snprintf(status.reply, sizeof(status.reply), "%s", say[0] ? say : T("Noted.", "好的，记下了。"));
    ++status.reply_id;
    status.note[0] = '\0';
    Unlock();
    lan.replied = true;
    NotifyChanged();
}

void LanSentence(int index, const char* text) {
    std::printf("HC voice sentence i=%d text=\"%s\"\n", index, text);
    Lock();
    if (index == 0 || !lan.replied) {
        std::snprintf(status.reply, sizeof(status.reply), "%s", text);
        ++status.reply_id;
    } else {
        const size_t used = std::strlen(status.reply);
        // Whole sentences only: one that does not fit is left out.
        if (used + std::strlen(text) + 1 < sizeof(status.reply)) {
            std::snprintf(status.reply + used, sizeof(status.reply) - used, "%s", text);
        }
    }
    status.note[0] = '\0';
    Unlock();
    lan.replied = true;
    NotifyChanged();
}

void LanAudioBegin(int) {
    if (lan.audio_started || !WantReadout()) return;
    lan.audio_started = true;
    abort_reply = false;
    replying = true;
    Lock();
    status.played_ms = 0;
    status.total_ms = 0;
    Unlock();
    hw::AudioPower(true);
    lan.use_ring = !lent.load() && !utter_open.load() && mode.load() != Mode::kCapture &&
                   xStreamBufferIsEmpty(up_stream) && PlayerReady();
    if (lan.use_ring) {
        ring_busy = true;
        ring_head = 0;
        ring_tail = 0;
        ring_ended = false;
        play_done = false;
        WakePlayer();
    }
    NotifyChanged();
}

bool LanAudio(const int16_t* pcm, size_t count) {
    if (!lan.audio_started) return true;   // readout off: the audio is skipped
    if (abort_reply.load() || dismissed.load()) return false;
    const bool ok = lan.use_ring ? SpeakSink(pcm, count, nullptr) : DirectSink(pcm, count, nullptr);
    if (lan.use_ring) {
        Lock();
        status.total_ms = ring_head.load() / 16;
        Unlock();
    }
    return ok;
}

void LanDone(const char*, const char*, int, int) {}

void LanError(const char*, const char* message) {
    lan.failed = true;
    SetNote(message && message[0] ? message : T("Node unavailable", "本地节点暂时不可用"));
}

// Ends playback (if any) after the answer stream closed.
void LanFinishAudio() {
    if (!lan.audio_started) return;
    if (lan.use_ring) {
        ring_ended = true;
        while (!play_done.load()) vTaskDelay(pdMS_TO_TICKS(10));
        xStreamBufferReset(up_stream);
        ring_busy = false;
    }
    hw::AudioPlayStop();
    if (!recording.load()) hw::AudioPower(false);
    replying = false;
}

constexpr turn::Events kLanEvents = {LanAsr, LanRoute, LanTodo, LanSentence, LanAudioBegin,
                                     LanAudio, nullptr, LanDone, LanError};

// A tap on A is addressed to the card as much as holding it (0.6): both are
// "talk", so the router never turns a question into a recording; meeting
// recording has its own entry.
const char* TurnMode(Mode m) {
    return m == Mode::kTalk || m == Mode::kListen ? "talk" : "conversation";
}

void LanResult(esp_err_t result) {
    LanFinishAudio();
    last_speech = esp_timer_get_time();   // the follow-up window starts with the answer
    if (lan.failed || result != ESP_OK) {
        if (!lan.failed) SetNote(T("Node unavailable", "本地节点暂时不可用"));
        fx::Play(fx::Cue::kError);
    } else if (lan.replied) {
        Remember(true, lan.transcript);
        Lock();
        char reply[sizeof(status.reply)];
        std::snprintf(reply, sizeof(reply), "%s", status.reply);
        Unlock();
        Remember(false, reply);
        fx::Play(fx::Cue::kAnswered);
    }
    NotifyChanged();
}

// An utterance the gate refused: nothing was heard, keep listening.
void DropNoise(const Utterance& u) {
    std::printf("HC voice utterance dropped seq=%u reason=noise\n", u.seq);
    SetNote("");
    if (u.mode == Mode::kListen) listen_heard = false;
    NotifyChanged();
}

// Returns false when the gateway could not be opened (the direct path then
// takes the utterance, which is still in the upload buffer).
bool LanUtterance(const Utterance& u) {
    if (asr.Active()) asr.Abort();   // the direct connection is not needed
    lan = {};
    lan.u = u;
    SetNote(T("Transcribing", "正在识别"));
    turn::Upload upload;
    if (upload.Begin(TurnMode(u.mode), WantReadout(), u.session) != ESP_OK) return false;
    esp_err_t result = ESP_OK;
    size_t sent = 0;
    while (true) {
        const size_t n = xStreamBufferReceive(up_stream, utter_buffer, sizeof(utter_buffer), pdMS_TO_TICKS(60));
        if (n && result == ESP_OK) {
            result = upload.Write(utter_buffer, n);
            sent += n;
        }
        if (!utter_open.load() && xStreamBufferIsEmpty(up_stream)) break;
    }
    if (noise_seq.load() == u.seq) {
        upload.Abort();
        DropNoise(u);
        return true;
    }
    std::printf("HC voice lan upload bytes=%u result=%s\n", static_cast<unsigned>(sent), esp_err_to_name(result));
    if (result == ESP_OK) result = upload.Finish(kLanEvents);
    else upload.Abort();
    LanResult(result);
    return true;
}

void LanText(const char* text) {
    lan = {};
    lan.u.mode = Mode::kTalk;
    lan.u.session = session;
    std::snprintf(lan.transcript, sizeof(lan.transcript), "%s", text);
    SetNote(T("Thinking", "思考中"));
    LanResult(turn::Text(text, "talk", WantReadout(), session, kLanEvents));
}

void ProcessUtterance(const Utterance& u) {
    if (u.mode != Mode::kCapture && mode.load() != Mode::kCapture && turn::Available() && LanUtterance(u)) return;
    uint8_t* buffer = utter_buffer;
    SetNote(T("Transcribing", "正在识别"));
    if (asr.Active() && esp_timer_get_time() - asr_warm_at > kWarmUs) asr.Abort();
    mm::Transcriber& transcriber = asr;
    esp_err_t result = !mm::Configured()     ? ESP_ERR_INVALID_STATE
                       : !hw::NetConnected() ? ESP_ERR_INVALID_RESPONSE
                       : asr.Active()        ? ESP_OK
                                             : transcriber.Begin();
    while (true) {
        const size_t n = xStreamBufferReceive(up_stream, buffer, sizeof(utter_buffer), pdMS_TO_TICKS(60));
        if (n && result == ESP_OK) result = transcriber.Write(buffer, n);
        if (!utter_open.load() && xStreamBufferIsEmpty(up_stream)) break;
    }
    if (noise_seq.load() == u.seq && u.mode != Mode::kCapture) {
        transcriber.Abort();
        DropNoise(u);
        return;
    }
    char text[400] = "";
    if (result == ESP_OK) result = transcriber.End(text, sizeof(text));
    else transcriber.Abort();
    const bool capture = u.mode == Mode::kCapture || mode.load() == Mode::kCapture;
    if (capture && capture_session != u.session) BeginCaptureText(u.session);
    if (result != ESP_OK) {
        SetNote(!mm::Configured()     ? T("Voice not set up", "未配置语音服务")
                : !hw::NetConnected() ? T("No network", "网络未连接")
                                      : T("Not recognized", "识别失败"));
        if (!capture) fx::Play(fx::Cue::kError);
        if (capture) ++capture_segments;
        return;
    }
    Lock();
    std::snprintf(status.transcript, sizeof(status.transcript), "%s", text);
    status.note[0] = '\0';
    Unlock();
    std::printf("HC voice transcript seq=%u mode=%s text=\"%s\"\n", u.seq, ModeName(u.mode), text);
    NotifyChanged();
    if (!text[0]) {
        if (u.mode == Mode::kTalk) SetNote(T("Speech unclear", "没有听清"));
        // Noise in listen mode: keep listening for the real first utterance.
        if (u.mode == Mode::kListen) {
            listen_heard = false;
            last_speech = esp_timer_get_time();
        }
        return;
    }
    if (capture) {
        AppendCapture(text, u.start_ms);
        return;
    }
    ClassifyOnAnet(text, u.seq);
    // A listen utterance that arrives after the first one was classified
    // follows that decision.
    const Mode now_mode = mode.load();
    Route(text, u.mode == Mode::kListen && now_mode == Mode::kConversation ? now_mode : u.mode, u.seq);
    // The capture decision makes this utterance the first capture segment.
    if (mode.load() == Mode::kCapture && u.mode == Mode::kListen) {
        BeginCaptureText(u.session);
        AppendCapture(text, u.start_ms);
    }
}

constexpr char kSummaryPrompt[] =
    "下面是一段随身录音的语音转写，可能有识别错误。现在是 %s。请整理，严格按以下格式输出，不要输出其他内容：\n"
    "TITLE: 不超过十二个字的标题\n"
    "SUMMARY: 不超过六十个字的摘要\n"
    "TODO: 录音中明确提到要做的事，每条一行，最多三条；有明确时间的在末尾加 | YYYY-MM-DD HH:MM；"
    "没有待办则不写 TODO 行。";

void Summarize(uint32_t ended_session) {
    tasks::Task item{};
    std::snprintf(item.id, sizeof(item.id), "C%lu", static_cast<unsigned long>(ended_session));
    item.status = tasks::Status::kDone;
    item.unread = true;
    char started[8] = "";
    if (capture_started && hw::TimeValid()) {
        struct tm t;
        localtime_r(&capture_started, &t);
        std::snprintf(started, sizeof(started), "%02d:%02d", t.tm_hour, t.tm_min);
    }
    if (capture_session != ended_session || capture_len == 0) {
        std::snprintf(item.title, sizeof(item.title), T("Recording %s", "随身记录 %s"), started);
        std::snprintf(item.detail, sizeof(item.detail), "%s",
                      capture_session == ended_session && capture_segments
                          ? T("Recording saved; transcription failed.", "录音已保存，转写未成功。")
                          : T("No speech detected.", "没有识别到语音。"));
        std::free(capture_text);
        capture_text = nullptr;
        capture_len = 0;
        Publish(item, false);
        return;
    }
    SetNote(T("Summarizing", "正在整理记录"));
    char now[40];
    FormatNow(now, sizeof(now));
    auto* system = static_cast<char*>(std::malloc(2200));
    auto* answer = static_cast<char*>(std::malloc(3200));
    esp_err_t result = ESP_ERR_NO_MEM;
    if (system && answer) {
        const int n = std::snprintf(system, 2200, kSummaryPrompt, now);
        if (mind::Learning()) std::snprintf(system + n, 2200 - n, "%s", mind::KeepRules());
        const mm::Turn turn{true, capture_text};
        result = mm::Chat(system, &turn, 1, 1100, answer, 3200);
    }
    if (result == ESP_OK) {
        char title[72], summary[160];
        Field(answer, "TITLE", title, sizeof(title));
        Field(answer, "SUMMARY", summary, sizeof(summary));
        std::snprintf(item.title, sizeof(item.title), "%s", title[0] ? title : T("Recording", "随身记录"));
        std::snprintf(item.detail, sizeof(item.detail), "%s%s%d %s · %s", started, started[0] ? " · " : "", capture_segments,
                      Parts(capture_segments), summary[0] ? summary : T("Transcribed", "已转写"));
        char source[24];
        std::snprintf(source, sizeof(source), "voice C%lu", static_cast<unsigned long>(ended_session));
        mind::Keep(answer, source);
        // To-dos, each optionally "| YYYY-MM-DD HH:MM".
        int todos = 0;
        for (const char* line = answer; line && *line && todos < 3;) {
            while (*line == '\n' || *line == ' ') ++line;
            if (strncasecmp(line, "TODO", 4) == 0) {
                const char* p = line + 4;
                if (*p == ':') ++p;
                else if (std::strncmp(p, "：", 3) == 0) p += 3;
                while (*p == ' ' || *p == '-') ++p;
                const char* end = std::strchr(p, '\n');
                char text[160];
                std::snprintf(text, sizeof(text), "%.*s", static_cast<int>(end ? end - p : std::strlen(p)), p);
                uint32_t due = 0;
                if (char* bar = std::strchr(text, '|')) {
                    due = ParseDue(bar + 1);
                    *bar = '\0';
                }
                for (int k = static_cast<int>(std::strlen(text)) - 1; k >= 0 && text[k] == ' '; --k) text[k] = '\0';
                if (text[0] && std::strcmp(text, "无") != 0) {
                    char detail[160];
                    std::snprintf(detail, sizeof(detail), T("From recording: %s", "来自记录：%s"), item.title);
                    AddTodo(text, detail, due);
                    ++todos;
                }
            }
            line = std::strchr(line, '\n');
        }
    } else {
        std::snprintf(item.title, sizeof(item.title), T("Recording %s", "随身记录 %s"), started);
        const char* first = std::strchr(capture_text, ']');
        std::snprintf(item.detail, sizeof(item.detail), "%d %s · %s", capture_segments, Parts(capture_segments),
                      first ? first + 2 : "");
    }
    std::free(system);
    std::free(answer);
    capture_len = 0;
    std::free(capture_text);
    capture_text = nullptr;
    SetNote("");
    Publish(item, false);
}

bool ReminderSoon() {
    if (!hw::TimeValid()) return false;
    const uint32_t now = static_cast<uint32_t>(time(nullptr));
    for (int i = 0; i < tasks::Count(); ++i) {
        const tasks::Task& t = tasks::At(i);
        if (t.status == tasks::Status::kTodo && t.due && !t.fired && t.due <= now + 6) return true;
    }
    return false;
}

void CheckReminders() {
    if (!hw::TimeValid()) return;
    const uint32_t now = static_cast<uint32_t>(time(nullptr));
    for (int i = 0; i < tasks::Count(); ++i) {
        tasks::Task t = tasks::At(i);
        if (t.status == tasks::Status::kTodo && t.due && !t.fired && t.due <= now) {
            t.fired = true;
            t.unread = true;
            Publish(t, true);
            break;   // the list re-sorts; the next one goes on the next pass
        }
    }
}

// Drains the recording into the message file while it is being recorded.
void WriteMessage() {
    store::Pin(true);
    FILE* f = std::fopen(message_path, "wb");
    uint32_t written = 0;
    bool ok = f != nullptr;
    while (true) {
        const size_t n = xStreamBufferReceive(up_stream, utter_buffer, sizeof(utter_buffer), pdMS_TO_TICKS(60));
        if (n && ok) {
            ok = std::fwrite(utter_buffer, 1, n, f) == n;
            written += n;
        }
        if (!message_open.load() && !recording.load() && xStreamBufferIsEmpty(up_stream)) break;
    }
    if (f) ok = std::fclose(f) == 0 && ok;
    if (!ok) unlink(message_path);
    store::Pin(false);
    message_written = ok ? written : 0;
    std::printf("HC voice message bytes=%lu ok=%d\n", static_cast<unsigned long>(written), ok);
    xSemaphoreGive(message_done);
}

int16_t MuLawExpand(uint8_t u) {
    u = ~u;
    const int t = (((u & 0x0F) << 3) + 0x84) << ((u & 0x70) >> 4);
    return static_cast<int16_t>((u & 0x80) ? 0x84 - t : t - 0x84);
}

void (*transcribed)(const char* text, bool ok) = nullptr;

// A recorded voice message through speech-to-text, so its words travel with it.
// The connection opens before the store mounts: the service's certificate
// chain needs a software RSA-4096 check (beyond the RSA hardware), and the
// mount's 8 KB of buffers would leave too little for it.
void TranscribeMessage(const char* path) {
    char text[sizeof(Job::text)] = "";
    bool ok = false;
    if (asr.Active()) asr.Abort();
    store::Release();
    esp_err_t result = asr.Begin();
    if (result == ESP_OK) {
        UpdateWifiPower();   // awake while it uploads: each record would wait for a beacon
        store::Pin(true);
        FILE* f = std::fopen(path, "rb");
        if (!f) result = ESP_ERR_NOT_FOUND;
        // Whole records (this task's utterance buffer, 2 KB): small writes
        // cost a record and a round trip each.
        while (f && result == ESP_OK) {
            const size_t n = std::fread(utter_buffer, 1, sizeof(utter_buffer), f);
            if (n == 0) break;
            result = asr.Write(utter_buffer, n);
        }
        if (f) std::fclose(f);
        store::Pin(false);
        if (result == ESP_OK) {
            result = asr.End(text, sizeof(text));
            ok = result == ESP_OK;
        } else {
            asr.Abort();
        }
    }
    std::printf("HC voice message text ok=%d chars=%u result=%s heap_min=%u\n", ok,
                static_cast<unsigned>(std::strlen(text)), esp_err_to_name(result),
                static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)));
    UpdateWifiPower();
    if (transcribed) transcribed(ok ? text : "", ok);
}

// Plays a voice message file (µ-law, 16 kHz).
void PlayMessage(const char* path) {
    store::Pin(true);
    FILE* f = std::fopen(path, "rb");
    if (!f) {
        store::Pin(false);
        SetNote(T("File not found", "语音文件不存在"));
        return;
    }
    abort_reply = false;
    replying = true;
    NotifyChanged();
    const bool was_powered = hw::AudioPowered();
    hw::AudioPower(true);
    int16_t pcm[512];
    uint8_t* raw = utter_buffer;
    size_t total = 0;
    while (!abort_reply.load()) {
        const size_t n = std::fread(raw, 1, sizeof(pcm) / sizeof(pcm[0]), f);
        if (n == 0) break;
        for (size_t i = 0; i < n; ++i) pcm[i] = MuLawExpand(raw[i]);
        hw::AudioPlayStream(pcm, n);
        total += n;
    }
    std::fclose(f);
    store::Pin(false);
    hw::AudioPlayStop();
    if (!was_powered && !recording.load()) hw::AudioPower(false);
    replying = false;
    std::printf("HC voice message play ms=%u aborted=%d\n", static_cast<unsigned>(total / 16), abort_reply.load());
    NotifyChanged();
}

// ------------------------------------------------------------ analysis ----

constexpr char kMeetingPrompt[] =
    "下面是一段会议或随身录音的语音转写，按时间分段，可能有识别错误。现在是 %s。请整理，严格按以下格式输出，不要输出其他内容：\n"
    "TITLE: 不超过十二个字的标题\n"
    "SUMMARY: 不超过一百二十个字的摘要，概括主要议题、结论与分工\n"
    "TODO: 录音中明确提到要做的事，每条一行，最多五条；有明确时间的在末尾加 | YYYY-MM-DD HH:MM；"
    "没有待办则不写 TODO 行。";

int64_t analysis_retry_at = 0;
constexpr uint32_t kAnalysisMinHeap = 36 * 1024;
char analysis_failing[8] = "";   // the recording whose segment keeps failing
int analysis_failing_segment = -1;
int analysis_failures = 0;

// The card is not needed for anything else: no session, no job, no answer,
// and the screen is off. A summary's TLS connection takes nearly all free
// memory: with the screen on it starved conversations ("out of memory").
// A timed wake from standby has its own short task and does not analyse.
bool AnalysisIdle() {
    return mode.load() == Mode::kIdle && !recording.load() && !replying.load() && !utter_open.load() &&
           uxQueueMessagesWaiting(jobs) == 0 && uxSemaphoreGetCount(start_signal) == 0 && !power::ScreenOn() &&
           !standby::Dark();
}

// One segment of a recording from the TF card through speech-to-text.
esp_err_t TranscribeSegment(const char* id, uint32_t start_ms, uint32_t length_ms, char* text, size_t size) {
    char path[48];
    rec::PathOf(id, "WAV", path, sizeof(path));
    FILE* f = std::fopen(path, "rb");
    if (!f) return ESP_ERR_NOT_FOUND;
    std::fseek(f, 44 + static_cast<long>(start_ms) * (kRate / 1000) * 2, SEEK_SET);
    if (asr.Active()) asr.Abort();
    esp_err_t result = asr.Begin();
    if (result != ESP_OK) {
        std::fclose(f);
        return result;
    }
    int16_t pcm[256];
    uint8_t mu[256];
    size_t left = static_cast<size_t>(length_ms) * (kRate / 1000);
    while (left && result == ESP_OK) {
        const size_t n = std::fread(pcm, sizeof(int16_t), std::min<size_t>(left, 256), f);
        if (n == 0) break;
        for (size_t i = 0; i < n; ++i) mu[i] = MuLaw(pcm[i]);
        result = asr.Write(mu, n);
        left -= n;
        if (!AnalysisIdle()) result = ESP_ERR_INVALID_STATE;   // the user wants the card: stop at once
    }
    std::fclose(f);
    if (result != ESP_OK) {
        asr.Abort();
        return result;
    }
    text[0] = '\0';
    return asr.End(text, size);
}

// The summary, to-dos and inbox entry of a transcribed recording.
esp_err_t SummarizeRecording(const char* id) {
    rec::Item item{};
    rec::Load(id, &item);
    const unsigned long session = std::strtoul(id + 1, nullptr, 10);
    tasks::Task entry{};
    std::snprintf(entry.id, sizeof(entry.id), "C%lu", session);
    entry.status = tasks::Status::kDone;
    entry.unread = true;
    char started[8] = "";
    if (item.started) {
        const time_t t0 = item.started;
        struct tm t;
        localtime_r(&t0, &t);
        std::snprintf(started, sizeof(started), "%02d:%02d", t.tm_hour, t.tm_min);
    }
    const unsigned long minutes = (item.duration_s + 59) / 60;
    char* text = static_cast<char*>(std::malloc(6144));
    if (!text) return ESP_ERR_NO_MEM;
    rec::TranscriptText(id, text, 6144);
    if (!text[0]) {
        std::free(text);
        rec::SaveResult(id, T("Recording", "录音"), T("No speech detected.", "没有识别到语音。"), "[]");
        std::snprintf(entry.title, sizeof(entry.title), T("Recording %s", "录音 %s"), started);
        std::snprintf(entry.detail, sizeof(entry.detail), T("%lu min · No speech detected", "%lu 分钟 · 没有识别到语音"),
                      minutes);
        Publish(entry, false);
        return ESP_OK;
    }
    char now[40];
    FormatNow(now, sizeof(now));
    auto* system = static_cast<char*>(std::malloc(2300));
    auto* answer = static_cast<char*>(std::malloc(3600));
    esp_err_t result = ESP_ERR_NO_MEM;
    if (system && answer) {
        const int n = std::snprintf(system, 2300, kMeetingPrompt, now);
        if (mind::Learning()) std::snprintf(system + n, 2300 - n, "%s", mind::KeepRules());
        const mm::Turn turn{true, text};
        result = mm::Chat(system, &turn, 1, 1300, answer, 3600);
    }
    std::free(text);
    if (result == ESP_OK) {
        char title[72], summary[400];
        Field(answer, "TITLE", title, sizeof(title));
        Field(answer, "SUMMARY", summary, sizeof(summary));
        if (!title[0]) std::snprintf(title, sizeof(title), T("Recording %s", "录音 %s"), started);
        // To-dos as JSON for the page, and as inbox entries with reminders.
        char todos[1024] = "[";
        size_t used = 1;
        int count = 0;
        for (const char* line = answer; line && *line && count < 5;) {
            while (*line == '\n' || *line == ' ') ++line;
            if (strncasecmp(line, "TODO", 4) == 0) {
                const char* p = line + 4;
                if (*p == ':') ++p;
                else if (std::strncmp(p, "：", 3) == 0) p += 3;
                while (*p == ' ' || *p == '-') ++p;
                const char* end = std::strchr(p, '\n');
                char todo[160];
                std::snprintf(todo, sizeof(todo), "%.*s", static_cast<int>(end ? end - p : std::strlen(p)), p);
                uint32_t due = 0;
                if (char* bar = std::strchr(todo, '|')) {
                    due = ParseDue(bar + 1);
                    *bar = '\0';
                }
                for (int k = static_cast<int>(std::strlen(todo)) - 1; k >= 0 && todo[k] == ' '; --k) todo[k] = '\0';
                if (todo[0] && std::strcmp(todo, "无") != 0) {
                    char escaped[320];
                    if (mm::JsonEscape(todo, escaped, sizeof(escaped)) >= 0) {
                        const int n = std::snprintf(todos + used, sizeof(todos) - used, "%s{\"title\":\"%s\",\"due\":%lu}",
                                                    count ? "," : "", escaped, static_cast<unsigned long>(due));
                        if (n > 0 && used + n < sizeof(todos) - 2) used += n;
                    }
                    char detail[160];
                    std::snprintf(detail, sizeof(detail), T("From recording: %s", "来自录音：%s"), title);
                    AddTodo(todo, detail, due);
                    ++count;
                }
            }
            line = std::strchr(line, '\n');
        }
        todos[used++] = ']';
        todos[used] = '\0';
        rec::SaveResult(id, title, summary[0] ? summary : T("Transcribed.", "已转写。"), todos);
        char source[24];
        std::snprintf(source, sizeof(source), "rec %s", id);
        mind::Keep(answer, source);
        mind::Backup();
        std::snprintf(entry.title, sizeof(entry.title), "%s", title);
        std::snprintf(entry.detail, sizeof(entry.detail), T("%s%s%lu min · %s", "%s%s%lu 分钟 · %s"), started,
                      started[0] ? " · " : "", minutes, summary[0] ? summary : T("Transcribed", "已转写"));
        Publish(entry, true);
        std::printf("HC rec summary id=%s title=\"%s\" todos=%d\n", id, title, count);
    } else {
        std::printf("HC rec summary failed id=%s result=%s\n", id, esp_err_to_name(result));
    }
    std::free(system);
    std::free(answer);
    return result;
}

// Works through queued recordings while the card is idle and online.
void AnalysisStep() {
    const int64_t now = esp_timer_get_time();
    if (now < analysis_retry_at || rec::Paused() || !AnalysisIdle() || !mm::Configured() || !hw::NetConnected() ||
        !rec::MaybeQueued()) {
        return;
    }
    // Speech-to-text and the summary open a TLS connection with the full
    // certificate bundle: with less memory than this they fail half-way,
    // fragment the heap and keep the hub cycle (messages) from starting.
    if (esp_get_free_heap_size() < kAnalysisMinHeap) {
        analysis_retry_at = now + 60 * 1000000LL;
        return;
    }
    if (hw::StorageMount() != ESP_OK) {
        analysis_retry_at = now + 120 * 1000000LL;
        return;
    }
    struct Unmount {
        ~Unmount() { hw::StorageUnmount(); }
    } unmount;
    char id[8];
    if (!rec::NextQueued(id, sizeof(id))) {
        analysis_retry_at = now + 30 * 1000000LL;
        return;
    }
    const int total = rec::SegmentCount(id);
    int done = rec::SegmentsDone(id);
    rec::SetState(id, rec::State::kAnalyzing);
    rec::SetProgress(id, done, total);
    std::printf("HC rec analyse id=%s segments=%d done=%d\n", id, total, done);
    analysing = true;
    NotifyChanged();
    while (done < total) {
        if (!AnalysisIdle() || rec::Paused()) break;
        uint32_t start = 0, length = 0;
        if (!rec::SegmentAt(id, done, &start, &length)) break;
        char text[400];
        const esp_err_t result = TranscribeSegment(id, start, length, text, sizeof(text));
        if (result == ESP_ERR_INVALID_STATE && !AnalysisIdle()) break;   // interrupted by the user
        if (result != ESP_OK) {
            // The same segment failing again and again is skipped; anything
            // else (network) is retried in a minute.
            if (std::strcmp(analysis_failing, id) == 0 && analysis_failing_segment == done) {
                ++analysis_failures;
            } else {
                std::snprintf(analysis_failing, sizeof(analysis_failing), "%s", id);
                analysis_failing_segment = done;
                analysis_failures = 1;
            }
            std::printf("HC rec segment failed id=%s index=%d result=%s attempt=%d\n", id, done, esp_err_to_name(result),
                        analysis_failures);
            if (analysis_failures < 3) {
                analysis_retry_at = esp_timer_get_time() + 60 * 1000000LL;
                break;
            }
            text[0] = '\0';
        }
        rec::AppendTranscript(id, done, start, text);
        ++done;
        rec::SetProgress(id, done, total);
        std::printf("HC rec segment id=%s index=%d/%d chars=%u\n", id, done, total, static_cast<unsigned>(std::strlen(text)));
    }
    if (done >= total && AnalysisIdle()) {
        if (SummarizeRecording(id) != ESP_OK) analysis_retry_at = esp_timer_get_time() + 600 * 1000000LL;
    }
    rec::SetProgress("", 0, 0);
    analysing = false;
    busy = utter_open.load() || uxQueueMessagesWaiting(jobs) > 0;
    UpdateWifiPower();
    NotifyChanged();
}

void WorkerTask(void*) {
    while (true) {
        Job job;
        // A reminder due within seconds is checked often enough to ring at the minute.
        const uint32_t wait_ms = asr.Active() ? 1000 : ReminderSoon() ? 250 : 5000;
        if (xQueueReceive(jobs, &job, pdMS_TO_TICKS(wait_ms)) == pdTRUE) {
            if (job.kind != JobKind::kWarm) busy = true;
            // Anything else needs the connection: drop an unused warm-up.
            if (job.kind != JobKind::kUtterance && job.kind != JobKind::kWarm && asr.Active()) asr.Abort();
            switch (job.kind) {
                case JobKind::kWarm:
                    if (!asr.Active() && mm::Configured() && hw::NetConnected() && asr.Begin() == ESP_OK) {
                        asr_warm_at = esp_timer_get_time();
                    }
                    break;
                case JobKind::kUtterance:
                    ProcessUtterance(job.u);
                    // A talk turn ends once its answer has played.
                    if (job.u.mode == Mode::kTalk && mode.load() == Mode::kTalk) stop_request = true;
                    break;
                case JobKind::kSummary:
                    Summarize(job.u.session);
                    break;
                case JobKind::kAsk:
                    Lock();
                    std::snprintf(status.transcript, sizeof(status.transcript), "%s", job.text);
                    Unlock();
                    if (turn::Available()) LanText(job.text);
                    else Route(job.text, Mode::kTalk, 0);
                    break;
                case JobKind::kSay:
                    SpeakText(job.text);
                    break;
                case JobKind::kMessage:
                    WriteMessage();
                    break;
                case JobKind::kPlay:
                    PlayMessage(job.text);
                    break;
                case JobKind::kTranscribe:
                    TranscribeMessage(job.text);
                    break;
            }
            busy = utter_open.load() || uxQueueMessagesWaiting(jobs) > 0;
            if (job.kind != JobKind::kWarm) NotifyChanged();
            if (!recording.load() && !busy.load()) UpdateWifiPower();
        } else if (asr.Active() && !utter_open.load() && esp_timer_get_time() - asr_warm_at > kWarmUs) {
            asr.Abort();
            std::printf("HC voice warm-up unused\n");
            if (!recording.load()) UpdateWifiPower();
        } else if (!asr.Active()) {
            AnalysisStep();
        }
        CheckReminders();
        if (!busy.load() && !asr.Active()) mm::Idle();
    }
}

}  // namespace

const char* ModeName(Mode m) {
    switch (m) {
        case Mode::kIdle: return "idle";
        case Mode::kTalk: return "talk";
        case Mode::kListen: return "listen";
        case Mode::kConversation: return "conversation";
        case Mode::kCapture: return "capture";
        case Mode::kMessage: return "message";
    }
    return "?";
}

void Init() {
    if (!message_done) message_done = xSemaphoreCreateBinary();
    if (mutex) return;
    mm::Init();
    mutex = xSemaphoreCreateMutex();
    file_lock = xSemaphoreCreateMutex();
    start_signal = xSemaphoreCreateBinary();
    task_lock = xSemaphoreCreateMutex();
    jobs = xQueueCreate(4, sizeof(Job));
    up_stream = xStreamBufferCreateStatic(kUpBytes, 1, up_storage, &up_stream_struct);
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READONLY, &handle) == ESP_OK) {
        uint8_t always = 0;
        nvs_get_u8(handle, "capture_on", &always);
        always_capture = always;
        uint8_t level = 0;
        if (nvs_get_u8(handle, "volume", &level) == ESP_OK) volume_level = std::clamp<int>(level, kVolumeMin, kVolumeMax);
        uint8_t r = 0;
        if (nvs_get_u8(handle, "readout", &r) == ESP_OK && r <= static_cast<uint8_t>(Readout::kNever)) readout = r;
        nvs_close(handle);
    }
    hw::AudioSetVolume(VolumeDb(volume_level));
    xTaskCreate(WorkerTask, "voice_work", 8192, nullptr, 5, nullptr);
    std::printf("HC voice init configured=%d always_capture=%d heap_free=%u heap_largest=%u\n", mm::Configured(),
                always_capture.load(), heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    if (always_capture.load()) Start(Mode::kCapture);
}

bool Configured() { return mm::Configured(); }

void SetTaskIdleMs(uint32_t ms) { task_idle_ms = ms; }

void SetVolume(int level) {
    volume_level = std::clamp(level, kVolumeMin, kVolumeMax);
    hw::AudioSetVolume(VolumeDb(volume_level));
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) == ESP_OK) {
        nvs_set_u8(handle, "volume", static_cast<uint8_t>(volume_level));
        nvs_commit(handle);
        nvs_close(handle);
    }
    std::printf("HC voice volume level=%d db=%.0f\n", volume_level, VolumeDb(volume_level));
}

int Volume() { return volume_level; }

void TalkBegin() {
    dismissed = false;
    if (mode.load() == Mode::kCapture) {
        // A deliberate press during a capture marks the moment; the capture
        // itself is never interrupted.
        Mark();
        return;
    }
    if (replying.load()) abort_reply = true;
    if (recording.load()) {
        // Talking over a listen or conversation: this turn becomes a talk.
        stop_request = true;
        for (int i = 0; i < 300 && recording.load(); ++i) vTaskDelay(pdMS_TO_TICKS(10));
    }
    Start(Mode::kTalk);
}

void TalkEnd() {
    if (mode.load() == Mode::kTalk) CloseUtterance();
}

bool MessageBegin(const char* path) {
    if (!message_done || mode.load() == Mode::kCapture || !up_stream) return false;
    dismissed = false;
    if (replying.load()) abort_reply = true;
    if (recording.load()) {
        stop_request = true;
        for (int i = 0; i < 300 && recording.load(); ++i) vTaskDelay(pdMS_TO_TICKS(10));
        if (recording.load()) return false;
    }
    std::snprintf(message_path, sizeof(message_path), "%s", path);
    message_blocks = 0;
    message_written = 0;
    xSemaphoreTake(message_done, 0);
    message_open = true;
    hw::AudioPower(true);
    Start(Mode::kMessage);
    return true;
}

bool MessageText(const char* path, void (*done)(const char* text, bool ok)) {
    if (!mm::Configured() || !hw::NetConnected() || !jobs) return false;
    transcribed = done;
    Job job{};
    job.kind = JobKind::kTranscribe;
    std::snprintf(job.text, sizeof(job.text), "%s", path);
    return xQueueSend(jobs, &job, pdMS_TO_TICKS(100)) == pdTRUE;
}

uint32_t MessageEnd() {
    if (!message_open.exchange(false) && mode.load() != Mode::kMessage) return 0;
    // The recorder sees message_open fall within one block; the worker then
    // flushes the rest of the stream and closes the file.
    if (xSemaphoreTake(message_done, pdMS_TO_TICKS(3000)) != pdTRUE) return 0;
    return message_written.load() ? message_blocks.load() * kBlockMs : 0;
}

void Listen() {
    dismissed = false;
    if (recording.load()) return;
    Start(Mode::kListen);
}

void ToggleCapture(bool silent) {
    if (mode.load() == Mode::kCapture && recording.load()) {
        std::printf("HC voice capture end silent=%d\n", silent);
        stop_request = true;
        fx::Play(fx::Cue::kCaptureEnd);
        return;
    }
    std::printf("HC voice capture start silent=%d\n", silent);
    fx::Play(fx::Cue::kCaptureStart);
    Start(Mode::kCapture);
}

void DemoReply(const char* text) {
    Lock();
    std::snprintf(status.reply, sizeof(status.reply), "%s", text);
    ++status.reply_id;
    Unlock();
    NotifyChanged();
}

void SetAlwaysCapture(bool on) {
    always_capture = on;
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) == ESP_OK) {
        nvs_set_u8(handle, "capture_on", on ? 1 : 0);
        nvs_commit(handle);
        nvs_close(handle);
    }
    if (on && !recording.load()) Start(Mode::kCapture);
}

bool AlwaysCapture() { return always_capture.load(); }

void Mark() {
    const uint32_t at = ModeMs();
    Lock();
    ++status.marks;
    Unlock();
    if (file_lock && xSemaphoreTake(file_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        if (index_file) std::fprintf(index_file, "mark %lu\n", static_cast<unsigned long>(at));
        xSemaphoreGive(file_lock);
    }
    std::printf("HC voice mark at_ms=%lu\n", static_cast<unsigned long>(at));
    fx::Play(fx::Cue::kMark);
    NotifyChanged();
}

void Stop() {
    dismissed = true;
    abort_reply = true;
    if (recording.load()) stop_request = true;
    std::printf("HC voice stop requested replying=%d mode=%s\n", replying.load(), ModeName(mode.load()));
}

void Hush() {
    if (!replying.load()) return;
    abort_reply = true;
    std::printf("HC voice hush\n");
}

bool Dismissed() { return dismissed.load(); }

void SetReadout(Readout r) {
    readout = static_cast<uint8_t>(r);
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) == ESP_OK) {
        nvs_set_u8(handle, "readout", static_cast<uint8_t>(r));
        nvs_commit(handle);
        nvs_close(handle);
    }
}

Readout GetReadout() { return static_cast<Readout>(readout.load()); }

void Interrupt() {
    if (!replying.load()) return;
    // A talk turn would end with its answer; as a conversation it listens on.
    if (mode.load() == Mode::kTalk) SetMode(Mode::kConversation);
    abort_reply = true;
    std::printf("HC voice interrupt\n");
}

Mode Current() { return mode.load(); }

void LogLevels(bool on) { level_log = on; }

Status Get() {
    Lock();
    Status s = status;
    Unlock();
    s.mode = mode.load();
    s.replying = replying.load();
    s.busy = busy.load();
    s.hearing = utter_open.load();
    s.listen_left_ms = 0;
    if ((s.mode == Mode::kListen || s.mode == Mode::kConversation) && !s.hearing && !s.busy && !s.replying) {
        const int64_t quiet = (esp_timer_get_time() - std::max(last_speech.load(), mode_since)) / 1000;
        s.listen_left_ms = static_cast<uint32_t>(std::clamp<int64_t>(kListenTimeoutMs - quiet, 0, kListenTimeoutMs));
    }
    return s;
}

void PrintStatus() {
    const Status s = Get();
    std::printf("HC voice status mode=%s speech=%d replying=%d busy=%d archive=%d level_db=%.1f elapsed_ms=%lu "
                "speech_ms=%lu segments=%d marks=%d dropped=%lu always=%d configured=%d note=\"%s\" intent=%s "
                "intent_p=%.3f intent_seq=%u heap_free=%u heap_largest=%u heap_min=%u\n",
                ModeName(s.mode), s.speech, s.replying, s.busy, s.archive, s.level_db,
                static_cast<unsigned long>(s.elapsed_ms), static_cast<unsigned long>(s.speech_ms), s.segments, s.marks,
                static_cast<unsigned long>(s.dropped_blocks), always_capture.load(), mm::Configured(), s.note,
                s.intent[0] ? s.intent : "-", s.intent_p, s.intent_seq, heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
}

void Prepare() {
    // Utterances go to ANet Local first when it is reachable: a warm cloud
    // connection would only hold memory (and the hub cycle's TLS room).
    if (mode.load() == Mode::kCapture || !mm::Configured() || turn::Available()) return;
    esp_wifi_set_ps(WIFI_PS_NONE);
    Job job{};
    job.kind = JobKind::kWarm;
    xQueueSend(jobs, &job, 0);
}

void Ask(const char* text) {
    dismissed = false;
    Job job{};
    job.kind = JobKind::kAsk;
    std::snprintf(job.text, sizeof(job.text), "%s", text);
    xQueueSend(jobs, &job, 0);
}

uint8_t* BorrowIdle(size_t* size) {
    if (recording.load() || replying.load() || busy.load() || ring_busy.load() || mode.load() != Mode::kIdle ||
        uxQueueMessagesWaiting(jobs) > 0) {
        return nullptr;
    }
    bool expected = false;
    if (!lent.compare_exchange_strong(expected, true)) return nullptr;
    lend_wanted = false;
    if (size) *size = kUpBytes;
    return up_storage;
}

void ReturnIdle() {
    lend_wanted = false;
    lent = false;
}

bool LendWanted() { return lend_wanted.load(); }

bool PlayFile(const char* path) {
    if (!jobs || recording.load() || replying.load()) return false;
    Job job{};
    job.kind = JobKind::kPlay;
    std::snprintf(job.text, sizeof(job.text), "%s", path);
    return xQueueSend(jobs, &job, 0) == pdTRUE;
}

void Say(const char* text) {
    dismissed = false;
    Job job{};
    job.kind = JobKind::kSay;
    std::snprintf(job.text, sizeof(job.text), "%s", text);
    xQueueSend(jobs, &job, 0);
}

void SetNotify(Notify notify) { notify_cb = notify; }
void SetChanged(Changed changed) { changed_cb = changed; }

}  // namespace voice
