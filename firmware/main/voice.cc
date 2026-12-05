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

#include "app.h"
#include "hw.h"
#include "mm.h"
#include "power.h"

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
constexpr uint32_t kCaptureQuietEndMs = 10 * 60 * 1000;
constexpr int64_t kHistoryTtlUs = 5LL * 60 * 1000000;
constexpr size_t kCaptureText = 4096;
constexpr char kArchiveDir[] = "/sdcard/ANET";

struct Utterance {
    Mode mode;
    uint32_t session;
    uint16_t seq;
    uint32_t start_ms;
};

enum class JobKind : uint8_t { kUtterance, kSummary, kAsk, kSay, kWarm };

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
std::atomic<bool> utter_open{false};
std::atomic<bool> replying{false};
std::atomic<bool> busy{false};
std::atomic<bool> abort_reply{false};
std::atomic<bool> always_capture{false};
SemaphoreHandle_t start_signal = nullptr;
QueueHandle_t jobs = nullptr;
StreamBufferHandle_t up_stream = nullptr;
StreamBufferHandle_t archive_stream = nullptr;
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
int utter_blocks = 0;
uint8_t* preroll = nullptr;   // mu-law ring
int preroll_pos = 0;
bool preroll_full = false;

// TF archive (archive task).
std::atomic<bool> archive_on{false};
std::atomic<bool> archive_open_request{false};
std::atomic<bool> archive_close_request{false};
FILE* archive_file = nullptr;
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
    if (m == Mode::kCapture && before != Mode::kCapture && recording.load()) archive_open_request = true;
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
    const bool active = recording.load() || busy.load() || replying.load() || asr.Active();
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
    busy = true;
    xQueueSend(jobs, &job, 0);
    std::printf("HC voice utterance open mode=%s seq=%u\n", ModeName(m), job.u.seq);
}

void CloseUtterance() {
    if (!utter_open) return;
    utter_open = false;
    std::printf("HC voice utterance close ms=%d\n", utter_blocks * kBlockMs);
    if (file_lock && xSemaphoreTake(file_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        if (index_file) std::fprintf(index_file, "seg %lu %d\n", static_cast<unsigned long>(ModeMs()), utter_blocks * kBlockMs);
        xSemaphoreGive(file_lock);
    }
}

bool OnBlock(const int16_t* samples, size_t count, float peak_dbfs, void*) {
    if (stop_request.load()) return false;
    int64_t sum = 0;
    for (size_t i = 0; i < count; ++i) sum += static_cast<int32_t>(samples[i]) * samples[i];
    const float mean = static_cast<float>(sum) / std::max<size_t>(1, count);
    const float db = 10.0f * std::log10(mean / (32768.0f * 32768.0f) + 1e-10f);
    floor_db = db < floor_db ? db : floor_db + 0.003f * (db - floor_db);
    const bool loud = db > std::max(floor_db + 12.0f, -52.0f);
    speech_run = loud ? speech_run + 1 : 0;
    silence_run = loud ? 0 : silence_run + 1;
    const Mode m = mode.load();
    const int64_t now = esp_timer_get_time();

    if (archive_on.load()) xStreamBufferSend(archive_stream, samples, count * sizeof(int16_t), 0);

    const bool speech = speech_run >= kStartBlocks || (utter_open && silence_run < 5);
    if (speech) last_speech = now;
    Lock();
    status.level_db = peak_dbfs;
    status.speech = speech;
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
    // Half duplex: the card does not listen to its own answer, nor open a
    // conversation turn while the last one is still being answered.
    if (replying.load() || (m == Mode::kConversation && busy.load() && !utter_open)) {
        speech_run = 0;
        Preroll(samples, count);
        return true;
    }
    const int end_blocks = m == Mode::kCapture ? kEndBlocksCapture : kEndBlocksTalk;
    if (!utter_open) {
        // Listen: speech that goes on while the first utterance is being
        // classified is kept (it becomes capture, or a follow-up).
        if (speech_run >= kStartBlocks) {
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
        std::printf("HC voice archive unavailable\n");
        return;
    }
    mkdir(kArchiveDir, 0775);
    char path[48];
    std::snprintf(path, sizeof(path), "%s/S%06lu.WAV", kArchiveDir, static_cast<unsigned long>(session % 1000000));
    archive_file = std::fopen(path, "wb");
    if (!archive_file) {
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
        std::printf("HC voice archive close bytes=%lu seconds=%lu\n", static_cast<unsigned long>(archive_bytes),
                    static_cast<unsigned long>(archive_bytes / (2 * kRate)));
        xSemaphoreTake(file_lock, portMAX_DELAY);
        if (index_file) {
            std::fclose(index_file);
            index_file = nullptr;
        }
        xSemaphoreGive(file_lock);
        hw::StorageUnmount();
    }
    Lock();
    status.archive = false;
    Unlock();
}

void ArchiveTask(void*) {
    static uint8_t buffer[2048];
    while (true) {
        if (archive_open_request.exchange(false) && !archive_file) OpenArchive();
        if (!archive_stream) {
            if (archive_close_request.exchange(false)) CloseArchive();
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        const size_t n = xStreamBufferReceive(archive_stream, buffer, sizeof(buffer), pdMS_TO_TICKS(200));
        if (n && archive_file) {
            std::fwrite(buffer, 1, n, archive_file);
            archive_bytes += n;
        }
        if (archive_close_request.load() && xStreamBufferIsEmpty(archive_stream)) {
            archive_close_request = false;
            CloseArchive();
        }
    }
}

// ----------------------------------------------------------- sessions ----

void RecorderTask(void*) {
    while (true) {
        xSemaphoreTake(start_signal, portMAX_DELAY);
        session = NextSession();
        seq = 0;
        speech_run = silence_run = 0;
        preroll_pos = 0;
        preroll_full = false;
        listen_heard = false;
        last_speech = 0;
        stop_request = false;
        if (!up_stream || !preroll) {
            std::printf("HC voice no memory for a session heap_free=%u\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
            SetNote("内存不足");
            SetMode(Mode::kIdle);
            continue;
        }
        recording = true;
        UpdateWifiPower();
        const Mode started = mode.load();
        if (started == Mode::kCapture) archive_open_request = true;
        if (started == Mode::kTalk) OpenUtterance(Mode::kTalk, false);
        const esp_err_t result = hw::AudioRecordStream(OnBlock, nullptr);
        CloseUtterance();
        if (archive_on.exchange(false)) archive_close_request = true;
        archive_open_request = false;
        recording = false;
        const Mode ended = mode.load();
        // Let the worker finish the last utterance and its answer, unless a
        // new session (talk over an answer) is already waiting.
        auto pending = [] { return uxSemaphoreGetCount(start_signal) > 0; };
        while ((busy.load() || replying.load() || uxQueueMessagesWaiting(jobs)) && !pending()) vTaskDelay(pdMS_TO_TICKS(50));
        std::printf("HC voice stop result=%s mode=%s\n", esp_err_to_name(result), ModeName(ended));
        if (ended == Mode::kCapture) {
            Job job{};
            job.kind = JobKind::kSummary;
            job.u.session = session;
            xQueueSend(jobs, &job, pdMS_TO_TICKS(100));
        }
        if (pending()) continue;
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

bool SpeakSink(const int16_t* samples, size_t count, void*) {
    if (abort_reply.load()) return false;
    hw::AudioPlayStream(samples, count);
    return true;
}

void SpeakText(const char* text) {
    if (!text[0]) return;
    abort_reply = false;
    replying = true;
    NotifyChanged();
    const bool was_powered = hw::AudioPowered();
    hw::AudioPower(true);
    const esp_err_t result = mm::Speak(text, SpeakSink, nullptr);
    hw::AudioPlayStop();
    if (!was_powered && !recording.load()) hw::AudioPower(false);
    replying = false;
    last_speech = esp_timer_get_time();   // the follow-up window starts after the answer
    if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) SetNote("语音播放失败");
    NotifyChanged();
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

void AddTodo(const char* title, const char* detail, uint32_t due) {
    tasks::Task task{};
    std::snprintf(task.id, sizeof(task.id), "T%lu", static_cast<unsigned long>(esp_random() % 100000000));
    std::snprintf(task.title, sizeof(task.title), "%s", title[0] ? title : "待办");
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
    "第一行只写一个词：conversation、todo、capture 或 ignore。\n"
    "conversation：用户在向你提问或与你交谈。从第二行起直接写回答：口语化、简洁，一般一到两句，最多三句；"
    "不要使用列表、标题、Markdown、表情或括号注释。不知道的事情如实说明。\n"
    "todo：用户要你记下一件事，或在某个时间提醒他。第二行写 TITLE: 不超过十二个字的标题；"
    "第三行写 DETAIL: 一句话说明；第四行写 DUE: 提醒时间，格式 YYYY-MM-DD HH:MM，没有明确时间写 -；"
    "第五行写 SAY: 一句简短的口头确认，包含时间。\n"
    "capture：用户不是在对你说话，而是在口述笔记、开会、讲课或与别人交谈，应当安静记录。%s\n"
    "ignore：噪声、残句或无法理解的内容。\n"
    "当前模式：%s。";

void Route(const char* transcript, Mode m, uint16_t seq_no) {
    if (history_count && esp_timer_get_time() - history_at > kHistoryTtlUs) history_count = 0;
    char now[40];
    FormatNow(now, sizeof(now));
    const bool listen = m == Mode::kListen;
    const char* mode_text = m == Mode::kTalk ? "talk（用户按住按键对你说话）"
                            : listen          ? "listen（用户轻触后开始说话，尚不确定是否在对你说话）"
                                              : "conversation（上一轮回答之后的追问）";
    constexpr size_t kSize = 1600;
    auto* system = static_cast<char*>(std::malloc(kSize));
    auto* answer = static_cast<char*>(std::malloc(kSize));
    if (!system || !answer) {
        std::free(system);
        std::free(answer);
        SetNote("内存不足");
        return;
    }
    std::snprintf(system, kSize, kRouterPrompt, now, listen ? "" : "当前模式下不要输出 capture。", mode_text);
    mm::Turn turns[8];
    int n = 0;
    for (int i = 0; i < history_count; ++i) turns[n++] = {history[i].user, history[i].text};
    turns[n++] = {true, transcript};
    SetNote("思考中");
    const esp_err_t result = mm::Chat(system, turns, n, 400, answer, kSize);
    std::free(system);
    if (result != ESP_OK) {
        std::free(answer);
        SetNote(hw::NetConnected() ? "语音服务暂时不可用" : "网络未连接");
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
        hw::MotorPulse(20);
    } else if (std::strcmp(decision, "todo") == 0) {
        char title[72], detail[160], due[40], say[200];
        Field(body, "TITLE", title, sizeof(title));
        Field(body, "DETAIL", detail, sizeof(detail));
        Field(body, "DUE", due, sizeof(due));
        Field(body, "SAY", say, sizeof(say));
        AddTodo(title, detail[0] ? detail : transcript, ParseDue(due));
        if (!say[0]) std::snprintf(say, sizeof(say), "%s", "好的，记下了。");
        Lock();
        std::snprintf(status.reply, sizeof(status.reply), "%s", say);
        Unlock();
        Remember(true, transcript);
        Remember(false, say);
        if (m == Mode::kListen) SetMode(Mode::kConversation);
        SpeakText(say);
    } else if (std::strcmp(decision, "ignore") == 0 || std::strcmp(decision, "capture") == 0) {
        if (m == Mode::kTalk) SetNote("没有听清");
        if (m == Mode::kListen) {
            listen_heard = false;
            last_speech = esp_timer_get_time();
        }
    } else {
        // conversation, or an answer that skipped the decision line.
        const char* reply = std::strcmp(decision, "conversation") == 0 ? body : answer;
        Lock();
        std::snprintf(status.reply, sizeof(status.reply), "%s", reply);
        Unlock();
        std::printf("HC voice reply text=\"%s\"\n", reply);
        Remember(true, transcript);
        Remember(false, reply);
        if (m == Mode::kListen) SetMode(Mode::kConversation);
        SpeakText(reply);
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

void ProcessUtterance(const Utterance& u) {
    static uint8_t buffer[2048];
    SetNote("正在识别");
    if (asr.Active() && esp_timer_get_time() - asr_warm_at > kWarmUs) asr.Abort();
    mm::Transcriber& transcriber = asr;
    esp_err_t result = !mm::Configured()     ? ESP_ERR_INVALID_STATE
                       : !hw::NetConnected() ? ESP_ERR_INVALID_RESPONSE
                       : asr.Active()        ? ESP_OK
                                             : transcriber.Begin();
    while (true) {
        const size_t n = xStreamBufferReceive(up_stream, buffer, sizeof(buffer), pdMS_TO_TICKS(60));
        if (n && result == ESP_OK) result = transcriber.Write(buffer, n);
        if (!utter_open.load() && xStreamBufferIsEmpty(up_stream)) break;
    }
    char text[400] = "";
    if (result == ESP_OK) result = transcriber.End(text, sizeof(text));
    else transcriber.Abort();
    const bool capture = u.mode == Mode::kCapture || mode.load() == Mode::kCapture;
    if (capture && capture_session != u.session) BeginCaptureText(u.session);
    if (result != ESP_OK) {
        SetNote(!mm::Configured() ? "未配置语音服务" : !hw::NetConnected() ? "网络未连接" : "识别失败");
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
        if (u.mode == Mode::kTalk) SetNote("没有听清");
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
        std::snprintf(item.title, sizeof(item.title), "随身记录 %s", started);
        std::snprintf(item.detail, sizeof(item.detail), "%s",
                      capture_session == ended_session && capture_segments ? "录音已保存，转写未成功。" : "没有识别到语音。");
        std::free(capture_text);
        capture_text = nullptr;
        capture_len = 0;
        Publish(item, false);
        return;
    }
    SetNote("正在整理记录");
    char now[40];
    FormatNow(now, sizeof(now));
    auto* system = static_cast<char*>(std::malloc(900));
    auto* answer = static_cast<char*>(std::malloc(1200));
    esp_err_t result = ESP_ERR_NO_MEM;
    if (system && answer) {
        std::snprintf(system, 900, kSummaryPrompt, now);
        const mm::Turn turn{true, capture_text};
        result = mm::Chat(system, &turn, 1, 500, answer, 1200);
    }
    if (result == ESP_OK) {
        char title[72], summary[160];
        Field(answer, "TITLE", title, sizeof(title));
        Field(answer, "SUMMARY", summary, sizeof(summary));
        std::snprintf(item.title, sizeof(item.title), "%s", title[0] ? title : "随身记录");
        std::snprintf(item.detail, sizeof(item.detail), "%s%s%d 段 · %s", started, started[0] ? " · " : "", capture_segments,
                      summary[0] ? summary : "已转写");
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
                    std::snprintf(detail, sizeof(detail), "来自记录：%s", item.title);
                    AddTodo(text, detail, due);
                    ++todos;
                }
            }
            line = std::strchr(line, '\n');
        }
    } else {
        std::snprintf(item.title, sizeof(item.title), "随身记录 %s", started);
        const char* first = std::strchr(capture_text, ']');
        std::snprintf(item.detail, sizeof(item.detail), "%d 段 · %s", capture_segments, first ? first + 2 : "");
    }
    std::free(system);
    std::free(answer);
    capture_len = 0;
    std::free(capture_text);
    capture_text = nullptr;
    SetNote("");
    Publish(item, false);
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

void WorkerTask(void*) {
    while (true) {
        Job job;
        if (xQueueReceive(jobs, &job, pdMS_TO_TICKS(asr.Active() ? 1000 : 5000)) == pdTRUE) {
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
                    Route(job.text, Mode::kTalk, 0);
                    break;
                case JobKind::kSay:
                    SpeakText(job.text);
                    break;
            }
            busy = utter_open.load() || uxQueueMessagesWaiting(jobs) > 0;
            if (job.kind != JobKind::kWarm) NotifyChanged();
            if (!recording.load() && !busy.load()) UpdateWifiPower();
        } else if (asr.Active() && !utter_open.load() && esp_timer_get_time() - asr_warm_at > kWarmUs) {
            asr.Abort();
            std::printf("HC voice warm-up unused\n");
            if (!recording.load()) UpdateWifiPower();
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
    }
    return "?";
}

void Init() {
    if (mutex) return;
    mm::Init();
    mutex = xSemaphoreCreateMutex();
    file_lock = xSemaphoreCreateMutex();
    start_signal = xSemaphoreCreateBinary();
    jobs = xQueueCreate(4, sizeof(Job));
    up_stream = xStreamBufferCreate(kUpBytes, 1);
    preroll = static_cast<uint8_t*>(std::malloc(kPrerollSamples));
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READONLY, &handle) == ESP_OK) {
        uint8_t always = 0;
        nvs_get_u8(handle, "capture_on", &always);
        always_capture = always;
        nvs_close(handle);
    }
    xTaskCreate(RecorderTask, "voice_rec", 4096, nullptr, 6, nullptr);
    xTaskCreate(WorkerTask, "voice_work", 8192, nullptr, 5, nullptr);
    xTaskCreate(ArchiveTask, "voice_tf", 4096, nullptr, 4, nullptr);
    std::printf("HC voice init configured=%d always_capture=%d heap_free=%u heap_largest=%u\n", mm::Configured(),
                always_capture.load(), heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    if (always_capture.load()) Start(Mode::kCapture);
}

bool Configured() { return mm::Configured(); }

void TalkBegin() {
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

void Listen() {
    if (recording.load()) return;
    Start(Mode::kListen);
}

void ToggleCapture(bool silent) {
    if (mode.load() == Mode::kCapture && recording.load()) {
        std::printf("HC voice capture end silent=%d\n", silent);
        stop_request = true;
        if (silent) {
            hw::MotorPulse(25);
            vTaskDelay(pdMS_TO_TICKS(120));
            hw::MotorPulse(25);
        }
        return;
    }
    std::printf("HC voice capture start silent=%d\n", silent);
    if (silent) hw::MotorPulse(30);
    Start(Mode::kCapture);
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
    hw::MotorPulse(20);
    NotifyChanged();
}

void Stop() {
    abort_reply = true;
    if (recording.load()) stop_request = true;
}

Mode Current() { return mode.load(); }

Status Get() {
    Lock();
    Status s = status;
    Unlock();
    s.mode = mode.load();
    s.replying = replying.load();
    s.busy = busy.load();
    return s;
}

void PrintStatus() {
    const Status s = Get();
    std::printf("HC voice status mode=%s speech=%d replying=%d busy=%d archive=%d level_db=%.1f elapsed_ms=%lu "
                "speech_ms=%lu segments=%d marks=%d dropped=%lu always=%d configured=%d note=\"%s\" heap_free=%u "
                "heap_largest=%u heap_min=%u\n",
                ModeName(s.mode), s.speech, s.replying, s.busy, s.archive, s.level_db,
                static_cast<unsigned long>(s.elapsed_ms), static_cast<unsigned long>(s.speech_ms), s.segments, s.marks,
                static_cast<unsigned long>(s.dropped_blocks), always_capture.load(), mm::Configured(), s.note,
                heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
}

void Prepare() {
    if (mode.load() == Mode::kCapture || !mm::Configured()) return;
    esp_wifi_set_ps(WIFI_PS_NONE);
    Job job{};
    job.kind = JobKind::kWarm;
    xQueueSend(jobs, &job, 0);
}

void Ask(const char* text) {
    Job job{};
    job.kind = JobKind::kAsk;
    std::snprintf(job.text, sizeof(job.text), "%s", text);
    xQueueSend(jobs, &job, 0);
}

void Say(const char* text) {
    Job job{};
    job.kind = JobKind::kSay;
    std::snprintf(job.text, sizeof(job.text), "%s", text);
    xQueueSend(jobs, &job, 0);
}

void SetNotify(Notify notify) { notify_cb = notify; }
void SetChanged(Changed changed) { changed_cb = changed; }

}  // namespace voice
