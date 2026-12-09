// Recordings on the TF card and the analysis queue; see rec.h.
#include "rec.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <dirent.h>
#include <strings.h>
#include <utility>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <sys/stat.h>

#include "hw.h"
#include "i18n.h"
#include "json.h"

namespace rec {
namespace {

// Whether a recording may wait for analysis. The voice worker asks before it
// mounts the TF card: a scan that finds none clears it, a recording saved as
// queued sets it, and a card swapped in is scanned within kRescanUs.
std::atomic<bool> maybe_queued{true};
int64_t scanned_at = 0;
constexpr int64_t kRescanUs = 30 * 60 * 1000000LL;

SemaphoreHandle_t lock = nullptr;
std::atomic<bool> changed{false};
std::atomic<bool> paused{false};
Progress progress{};

struct Guard {
    Guard() {
        if (!lock) lock = xSemaphoreCreateRecursiveMutex();
        xSemaphoreTakeRecursive(lock, portMAX_DELAY);
    }
    ~Guard() { xSemaphoreGiveRecursive(lock); }
};

State ParseState(const char* s) {
    if (std::strcmp(s, "queued") == 0) return State::kQueued;
    if (std::strcmp(s, "analyzing") == 0) return State::kAnalyzing;
    if (std::strcmp(s, "done") == 0) return State::kDone;
    if (std::strcmp(s, "failed") == 0) return State::kFailed;
    return State::kRecorded;
}

// Reads a whole small file into a heap buffer (NUL-terminated).
char* ReadSmall(const char* path, size_t limit, size_t* length) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return nullptr;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size <= 0 || static_cast<size_t>(size) > limit) {
        std::fclose(f);
        return nullptr;
    }
    char* buf = static_cast<char*>(std::malloc(size + 1));
    if (buf) {
        const size_t got = std::fread(buf, 1, size, f);
        buf[got] = '\0';
        if (length) *length = got;
    }
    std::fclose(f);
    return buf;
}

uint32_t WavSeconds(uint32_t bytes) { return bytes > 44 ? (bytes - 44) / 32000 : 0; }

// The start time written by the recorder ("session N card X start YYYY-MM-DD HH:MM:SS").
// The start time: the "epoch" line (0.5 and later), else the header's
// "start YYYY-MM-DD [周X ]HH:MM[:SS]".
uint32_t IndexStart(const char* id) {
    char path[48];
    PathOf(id, "TXT", path, sizeof(path));
    FILE* f = std::fopen(path, "r");
    if (!f) return 0;
    char line[160];
    uint32_t started = 0, epoch = 0;
    for (int n = 0; n < 6 && !epoch && std::fgets(line, sizeof(line), f); ++n) {
        if (std::strncmp(line, "epoch ", 6) == 0) {
            epoch = static_cast<uint32_t>(std::strtoul(line + 6, nullptr, 10));
            continue;
        }
        const char* p = n == 0 ? std::strstr(line, " start ") : nullptr;
        struct tm t {};
        int used = 0;
        if (!p || std::sscanf(p + 7, "%d-%d-%d %n", &t.tm_year, &t.tm_mon, &t.tm_mday, &used) != 3 || used == 0) continue;
        const char* clock = p + 7 + used;
        if (static_cast<unsigned char>(*clock) >= 0x80) {   // a weekday such as "周三 "
            clock = std::strchr(clock, ' ');
            if (!clock) continue;
            ++clock;
        }
        if (std::sscanf(clock, "%d:%d:%d", &t.tm_hour, &t.tm_min, &t.tm_sec) < 2 || t.tm_year <= 2020) continue;
        t.tm_year -= 1900;
        t.tm_mon -= 1;
        t.tm_isdst = -1;
        started = static_cast<uint32_t>(mktime(&t));
    }
    std::fclose(f);
    return epoch ? epoch : started;
}

bool LoadMeta(const char* id, Item* out) {
    std::memset(out, 0, sizeof(*out));
    std::snprintf(out->id, sizeof(out->id), "%s", id);
    char path[48];
    PathOf(id, "WAV", path, sizeof(path));
    struct stat st {};
    if (stat(path, &st) != 0) return false;
    out->bytes = static_cast<uint32_t>(st.st_size);
    out->duration_s = WavSeconds(out->bytes);
    PathOf(id, "JSN", path, sizeof(path));
    size_t len = 0;
    char* doc = ReadSmall(path, 8192, &len);
    if (doc) {
        const json::Value v = json::Parse(doc, len);
        char state[16] = "";
        if (v.Get("state").Str(state, sizeof(state))) out->state = ParseState(state);
        double n = 0;
        if (v.Get("started").Num(&n)) out->started = static_cast<uint32_t>(n);
        if (v.Get("duration_s").Num(&n) && n > 0) out->duration_s = static_cast<uint32_t>(n);
        v.Get("title").Str(out->title, sizeof(out->title));
        if (!v.Get("summary").Str(out->summary, sizeof(out->summary))) {
            // Longer than the list field: cut at a character boundary.
            char* full = static_cast<char*>(std::malloc(2048));
            if (full && v.Get("summary").Str(full, 2048)) {
                size_t cut = sizeof(out->summary) - 4;
                while (cut > 0 && (static_cast<unsigned char>(full[cut]) & 0xC0) == 0x80) --cut;
                std::snprintf(out->summary, sizeof(out->summary), "%.*s…", static_cast<int>(cut), full);
            }
            std::free(full);
        }
        std::free(doc);
    }
    if (!out->started) out->started = IndexStart(id);
    return true;
}

// Rewrites the metadata file from an item plus raw JSON for the to-dos.
bool SaveMeta(const Item& item, const char* todos_json, const char* error) {
    if (item.state == State::kQueued || item.state == State::kAnalyzing) maybe_queued = true;
    char path[48];
    PathOf(item.id, "JSN", path, sizeof(path));
    char tmp[48];
    std::snprintf(tmp, sizeof(tmp), "%s/%s.TMP", kDir, item.id);
    FILE* f = std::fopen(tmp, "w");
    if (!f) return false;
    auto str = [&](const char* s) {
        std::fputc('"', f);
        for (; *s; ++s) {
            const unsigned char c = static_cast<unsigned char>(*s);
            if (c == '"' || c == '\\') std::fprintf(f, "\\%c", c);
            else if (c == '\n') std::fputs("\\n", f);
            else if (c < 0x20) std::fprintf(f, "\\u%04x", c);
            else std::fputc(c, f);
        }
        std::fputc('"', f);
    };
    std::fprintf(f, "{\"v\":1,\"state\":\"%s\",\"started\":%lu,\"duration_s\":%lu,\"title\":", StateName(item.state),
                 static_cast<unsigned long>(item.started), static_cast<unsigned long>(item.duration_s));
    str(item.title);
    std::fputs(",\"summary\":", f);
    str(item.summary);
    std::fprintf(f, ",\"todos\":%s,\"error\":", todos_json && todos_json[0] ? todos_json : "[]");
    str(error ? error : "");
    std::fputs("}\n", f);
    const bool ok = std::fclose(f) == 0;
    if (!ok) return false;
    std::remove(path);
    return std::rename(tmp, path) == 0;
}

}  // namespace

const char* StateName(State state) {
    switch (state) {
        case State::kQueued: return "queued";
        case State::kAnalyzing: return "analyzing";
        case State::kDone: return "done";
        case State::kFailed: return "failed";
        default: return "recorded";
    }
}

const char* StateLabel(State state) {
    switch (state) {
        case State::kQueued: return T("Queued", "等待分析");
        case State::kAnalyzing: return T("Analyzing", "正在分析");
        case State::kDone: return T("Done", "已完成");
        case State::kFailed: return T("Failed", "分析失败");
        default: return T("Recorded", "已录制");
    }
}

bool ValidId(const char* id) {
    if (!id || id[0] != 'S' || std::strlen(id) != 7) return false;
    for (int i = 1; i < 7; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(id[i]))) return false;
    }
    return true;
}

void PathOf(const char* id, const char* kind, char* out, size_t size) {
    std::snprintf(out, size, "%s/%s.%s", kDir, id, kind);
}

int List(Item* out, int capacity) {
    Guard g;
    DIR* dir = opendir(kDir);
    if (!dir) return 0;
    // Collect the ids first (directory order), then sort newest first by number.
    int count = 0;
    while (dirent* e = readdir(dir)) {
        const char* name = e->d_name;
        if (std::strlen(name) != 11 || strcasecmp(name + 7, ".WAV") != 0) continue;
        char id[8];
        std::memcpy(id, name, 7);
        id[7] = '\0';
        id[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(id[0])));
        if (!ValidId(id)) continue;
        if (count < capacity) {
            std::memset(&out[count], 0, sizeof(Item));
            std::snprintf(out[count].id, sizeof(out[count].id), "%s", id);
            ++count;
        } else {
            // Keep the newest: replace the smallest id when this one is larger.
            int smallest = 0;
            for (int i = 1; i < count; ++i) {
                if (std::strcmp(out[i].id, out[smallest].id) < 0) smallest = i;
            }
            if (std::strcmp(id, out[smallest].id) > 0) std::snprintf(out[smallest].id, sizeof(out[smallest].id), "%s", id);
        }
    }
    closedir(dir);
    std::sort(out, out + count, [](const Item& a, const Item& b) { return std::strcmp(a.id, b.id) > 0; });
    int kept = 0;
    for (int i = 0; i < count; ++i) {
        char id[8];
        std::snprintf(id, sizeof(id), "%s", out[i].id);
        if (LoadMeta(id, &out[kept])) ++kept;
    }
    return kept;
}

bool Load(const char* id, Item* out) {
    if (!ValidId(id)) return false;
    Guard g;
    return LoadMeta(id, out);
}

bool Delete(const char* id) {
    if (!ValidId(id)) return false;
    Guard g;
    if (progress.id[0] && std::strcmp(progress.id, id) == 0) return false;   // being analysed
    char path[48];
    bool any = false;
    for (const char* kind : {"WAV", "TXT", "JSN"}) {
        PathOf(id, kind, path, sizeof(path));
        any |= std::remove(path) == 0;
    }
    if (any) changed = true;
    return any;
}

bool Transcript(const char* id, LineSink sink, void* arg) {
    if (!ValidId(id)) return false;
    char path[48];
    PathOf(id, "TXT", path, sizeof(path));
    FILE* f = std::fopen(path, "r");
    if (!f) return false;
    char* line = static_cast<char*>(std::malloc(1024));
    if (!line) {
        std::fclose(f);
        return false;
    }
    while (std::fgets(line, 1024, f)) {
        if (std::strncmp(line, "text ", 5) != 0) continue;
        char* end = line + std::strlen(line);
        while (end > line && (end[-1] == '\n' || end[-1] == '\r')) *--end = '\0';
        char* text = nullptr;
        const unsigned long at = std::strtoul(line + 5, &text, 10);
        if (text && *text == ' ') ++text;
        if (text && *text && !sink(static_cast<uint32_t>(at), text, arg)) break;
    }
    std::free(line);
    std::fclose(f);
    return true;
}

int Marks(const char* id, uint32_t* out_ms, int capacity) {
    if (!ValidId(id)) return 0;
    char path[48];
    PathOf(id, "TXT", path, sizeof(path));
    FILE* f = std::fopen(path, "r");
    if (!f) return 0;
    char line[160];
    int n = 0;
    while (n < capacity && std::fgets(line, sizeof(line), f)) {
        if (std::strncmp(line, "mark ", 5) == 0) out_ms[n++] = static_cast<uint32_t>(std::strtoul(line + 5, nullptr, 10));
    }
    std::fclose(f);
    return n;
}

bool Todos(const char* id, char* out, size_t size) {
    if (!ValidId(id) || size < 3) return false;
    char path[48];
    PathOf(id, "JSN", path, sizeof(path));
    size_t len = 0;
    char* doc = ReadSmall(path, 8192, &len);
    if (!doc) return false;
    const json::Value todos = json::Parse(doc, len).Get("todos");
    bool ok = false;
    if (todos.IsArray() && todos.Length() < size) {
        std::snprintf(out, size, "%.*s", static_cast<int>(todos.Length()), todos.begin());
        ok = true;
    }
    std::free(doc);
    return ok;
}

void Finished(const char* id, uint32_t started, uint32_t duration_s) {
    if (!ValidId(id)) return;
    if (hw::StorageMount() != ESP_OK) return;
    {
        Guard g;
        Item item{};
        LoadMeta(id, &item);
        item.started = started ? started : item.started;
        if (duration_s) item.duration_s = duration_s;
        item.state = State::kQueued;
        SaveMeta(item, "[]", "");
        changed = true;
    }
    hw::StorageUnmount();
    std::printf("HC rec finished id=%s duration_s=%lu queued\n", id, static_cast<unsigned long>(duration_s));
}

void Init() {
    Guard g;
}

void SetPaused(bool value) { paused = value; }
bool Paused() { return paused.load(); }

bool MaybeQueued() {
    return maybe_queued.load() || esp_timer_get_time() - scanned_at > kRescanUs;
}

bool NextQueued(char* id, size_t size) {
    Guard g;
    DIR* dir = opendir(kDir);
    if (!dir) return false;
    char best[8] = "";
    while (dirent* e = readdir(dir)) {
        const char* name = e->d_name;
        if (std::strlen(name) != 11 || strcasecmp(name + 7, ".JSN") != 0) continue;
        char candidate[8];
        std::memcpy(candidate, name, 7);
        candidate[7] = '\0';
        candidate[0] = 'S';
        if (!ValidId(candidate)) continue;
        if (best[0] && std::strcmp(candidate, best) >= 0) continue;   // oldest first
        Item item{};
        if (LoadMeta(candidate, &item) && (item.state == State::kQueued || item.state == State::kAnalyzing)) {
            std::snprintf(best, sizeof(best), "%s", candidate);
        }
    }
    closedir(dir);
    scanned_at = esp_timer_get_time();
    if (!best[0]) {
        maybe_queued = false;
        return false;
    }
    std::snprintf(id, size, "%s", best);
    return true;
}

void SetState(const char* id, State state, const char* error) {
    Guard g;
    Item item{};
    if (!LoadMeta(id, &item)) return;
    char* todos = static_cast<char*>(std::malloc(1024));
    if (!todos) return;
    if (!Todos(id, todos, 1024)) std::snprintf(todos, 1024, "[]");
    item.state = state;
    SaveMeta(item, todos, error);
    std::free(todos);
    changed = true;
}

namespace {

// Scans the index: calls fn for every line; stops when fn returns false.
template <typename Fn>
void ScanIndex(const char* id, Fn fn) {
    char path[48];
    PathOf(id, "TXT", path, sizeof(path));
    FILE* f = std::fopen(path, "r");
    if (!f) return;
    char* line = static_cast<char*>(std::malloc(1024));
    if (line) {
        while (std::fgets(line, 1024, f)) {
            if (!fn(line)) break;
        }
        std::free(line);
    }
    std::fclose(f);
}

uint32_t WavStart(const char* id) {
    uint32_t start = 0;
    ScanIndex(id, [&](const char* line) {
        if (std::strncmp(line, "wav_start ", 10) == 0) {
            start = static_cast<uint32_t>(std::strtoul(line + 10, nullptr, 10));
            return false;
        }
        return true;
    });
    return start;
}

}  // namespace

int SegmentCount(const char* id) {
    int n = 0;
    ScanIndex(id, [&](const char* line) {
        if (std::strncmp(line, "seg ", 4) == 0) ++n;
        return true;
    });
    return n;
}

bool SegmentAt(const char* id, int index, uint32_t* start_ms, uint32_t* length_ms) {
    const uint32_t wav_start = WavStart(id);
    int n = 0;
    bool found = false;
    ScanIndex(id, [&](const char* line) {
        if (std::strncmp(line, "seg ", 4) != 0) return true;
        if (n++ != index) return true;
        char* rest = nullptr;
        const uint32_t end = static_cast<uint32_t>(std::strtoul(line + 4, &rest, 10));
        const uint32_t len = static_cast<uint32_t>(std::strtoul(rest, nullptr, 10));
        // The segment, with 300 ms before (the speech onset) and 200 ms after.
        const uint32_t begin = end > len + 300 ? end - len - 300 : 0;
        *start_ms = begin > wav_start ? begin - wav_start : 0;
        *length_ms = len + 500;
        found = true;
        return false;
    });
    return found;
}

int SegmentsDone(const char* id) {
    int n = 0;
    ScanIndex(id, [&](const char* line) {
        if (std::strncmp(line, "asr ", 4) == 0) ++n;
        return true;
    });
    return n;
}

bool AppendTranscript(const char* id, int index, uint32_t at_ms, const char* text) {
    char path[48];
    PathOf(id, "TXT", path, sizeof(path));
    FILE* f = std::fopen(path, "a");
    if (!f) return false;
    if (text && text[0]) std::fprintf(f, "text %lu %s\n", static_cast<unsigned long>(at_ms), text);
    std::fprintf(f, "asr %d\n", index);
    const bool ok = std::fclose(f) == 0;
    changed = true;
    return ok;
}

int TranscriptText(const char* id, char* out, size_t size) {
    size_t used = 0;
    out[0] = '\0';
    ScanIndex(id, [&](const char* line) {
        if (std::strncmp(line, "text ", 5) != 0) return true;
        char* text = nullptr;
        const unsigned long at = std::strtoul(line + 5, &text, 10);
        if (text && *text == ' ') ++text;
        if (!text || !*text) return true;
        const int n = std::snprintf(out + used, size - used, "[%02lu:%02lu] %s", at / 60000, (at / 1000) % 60, text);
        if (n < 0 || used + n >= size - 1) return false;   // full: the summary works from the first part
        used += n;
        if (used && out[used - 1] != '\n' && used + 1 < size) out[used++] = '\n';
        out[used] = '\0';
        return true;
    });
    return static_cast<int>(used);
}

bool SaveResult(const char* id, const char* title, const char* summary, const char* todos_json) {
    Guard g;
    Item item{};
    if (!LoadMeta(id, &item)) return false;
    std::snprintf(item.title, sizeof(item.title), "%s", title);
    item.state = State::kDone;
    Item full = item;
    std::snprintf(full.summary, sizeof(full.summary), "%s", summary);
    const bool ok = SaveMeta(full, todos_json, "");
    changed = true;
    return ok;
}

void SetProgress(const char* id, int done, int total) {
    Guard g;
    std::snprintf(progress.id, sizeof(progress.id), "%s", id ? id : "");
    progress.segments_done = done;
    progress.segments_total = total;
    changed = true;
}

int QueuePending() {
    if (hw::StorageMount() != ESP_OK) return 0;
    int queued = 0;
    {
        Guard g;
        constexpr int kMax = 40;
        auto* items = static_cast<Item*>(std::calloc(kMax, sizeof(Item)));
        if (items) {
            const int n = List(items, kMax);
            for (int i = 0; i < n; ++i) {
                if (items[i].state == State::kRecorded || items[i].state == State::kFailed ||
                    items[i].state == State::kAnalyzing) {
                    items[i].state = State::kQueued;
                    char todos[8] = "[]";
                    SaveMeta(items[i], todos, "");
                    ++queued;
                }
            }
            std::free(items);
        }
        if (queued) changed = true;
    }
    hw::StorageUnmount();
    return queued;
}

Progress GetProgress() {
    Guard g;
    return progress;
}

bool TakeChanged() { return changed.exchange(false); }

}  // namespace rec
