// Operation journal and incident capture; see diag.h.
#include "diag.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/time.h>

#include <esp_app_desc.h>
#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "fx.h"
#include "gfx.h"
#include "i18n.h"
#include "ui.h"

namespace diag {
namespace {

constexpr uint32_t kMagic = 0x44494147;   // "DIAG"
constexpr int kEntries = 128;
constexpr int kBoots = 4;
constexpr char kDir[] = "/sdcard/ANETCARD/DIAG";
constexpr uint32_t kFlushBacklog = 96;    // unwritten entries that start a write while the screen is on

struct Entry {
    uint32_t ms;     // since that boot
    uint8_t type;
    uint8_t a;
    uint16_t b;
    uint32_t c;
    const char* s;   // static text of that boot's firmware
};

struct BootInfo {
    uint32_t number;
    uint32_t build;
    int64_t epoch_ms;   // wall clock at boot, 0 while unknown
};

// In LP RAM, not initialised at reset: the entries before a panic or the
// watchdog's restart are still here afterwards.
struct Journal {
    uint32_t magic;
    uint32_t check;
    uint32_t head;      // entries written in all (index head % kEntries)
    uint32_t flushed;   // of which written to the TF card
    uint32_t boot;      // this boot's number
    uint32_t incidents;
    BootInfo boots[kBoots];   // by number % kBoots
    Entry e[kEntries];
};
RTC_NOINIT_ATTR Journal journal;

portMUX_TYPE spin = portMUX_INITIALIZER_UNLOCKED;
uint32_t build_id = 0;
bool (*write_allowed)() = nullptr;

std::atomic<uint32_t> alloc_failures{0};
std::atomic<uint32_t> alloc_unreported{0};
std::atomic<uint32_t> alloc_last_size{0};
int64_t alloc_reported_at = 0;

uint32_t glyphs_seen[16] = {};
int glyphs_count = 0;

// The Start + Select chord.
int64_t start_down = 0, select_down = 0;
bool chord = false;          // both went down together: their releases are swallowed
bool chord_fired = false;

// Work for the writer task.
std::atomic<bool> want_flush{false};
std::atomic<bool> want_incident{false};
std::atomic<bool> want_frame{false};
std::atomic<bool> capturing{false};
std::atomic<uint8_t> incident_kind{0};
TaskHandle_t writer = nullptr;
int64_t last_incident_us = -1000000000LL;
int64_t last_heap_check = 0, last_heap_report = 0;
int64_t last_try_us = 0;
bool tf_missing = false;

uint32_t Check() { return journal.magic ^ journal.head ^ journal.boot ^ 0x5A5AA5A5u; }

uint32_t NowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

void OnAllocFailed(size_t size, uint32_t, const char*) {
    ++alloc_failures;
    ++alloc_unreported;
    alloc_last_size = static_cast<uint32_t>(size);
}

const char* EventName(uint8_t type) {
    static const char* const kNames[] = {"boot",  "key",   "push",  "pop",  "screen", "slow_frame", "slow_key",
                                         "lag",   "gap",   "flush_error", "stale", "glyph", "alloc", "heap_low",
                                         "stall", "mark",  "incident", "note"};
    return type < sizeof(kNames) / sizeof(kNames[0]) ? kNames[type] : "?";
}

const char* KeyName(uint8_t bit) {
    // Product names (the input layer swaps the main keys in the product).
    switch (1u << bit) {
        case hw::kKeyActA: return "A";
        case hw::kKeyActB: return "B";
        case hw::kKeyPwrA: return "Start";
        case hw::kKeyPwrB: return "Select";
        case hw::kKeyUp: return "Up";
        case hw::kKeyDown: return "Down";
        case hw::kKeyLeft: return "Left";
        case hw::kKeyRight: return "Right";
    }
    return "?";
}

const BootInfo* BootOf(uint32_t number) {
    const BootInfo& b = journal.boots[number % kBoots];
    return b.number == number ? &b : nullptr;
}

// Formats one entry. boot is the boot the entry belongs to; prev_key_ms the
// press time of the previous key of that boot (updated).
int Format(const Entry& e, uint32_t boot, uint32_t* prev_key_ms, char* out, size_t size) {
    const BootInfo* info = BootOf(boot);
    char when[32];
    if (info && info->epoch_ms) {
        const int64_t wall = info->epoch_ms + e.ms;
        const time_t secs = static_cast<time_t>(wall / 1000);
        struct tm t;
        localtime_r(&secs, &t);
        std::snprintf(when, sizeof(when), "%04d-%02d-%02d %02d:%02d:%02d.%03d", t.tm_year + 1900, t.tm_mon + 1,
                      t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, static_cast<int>(wall % 1000));
    } else {
        std::snprintf(when, sizeof(when), "boot%lu+%lu.%03lus", static_cast<unsigned long>(boot),
                      static_cast<unsigned long>(e.ms / 1000), static_cast<unsigned long>(e.ms % 1000));
    }
    // Text pointers are only valid for the firmware that wrote them.
    const char* s = e.s && info && info->build == build_id ? e.s : nullptr;
    char detail[96];
    switch (static_cast<Event>(e.type)) {
        case Event::kBoot:
            std::snprintf(detail, sizeof(detail), "boot=%lu reset=%u", static_cast<unsigned long>(boot), e.a);
            break;
        case Event::kKey: {
            const uint32_t pressed_at = e.ms - std::min(e.ms, e.c);
            char gap[24] = "";
            if (*prev_key_ms) {
                const uint32_t d = pressed_at - std::min(pressed_at, *prev_key_ms);
                std::snprintf(gap, sizeof(gap), " after=%lu.%03lus", static_cast<unsigned long>(d / 1000),
                              static_cast<unsigned long>(d % 1000));
            }
            *prev_key_ms = pressed_at;
            std::snprintf(detail, sizeof(detail), "%s held=%lums%s%s", KeyName(e.a), static_cast<unsigned long>(e.c),
                          gap, e.b ? " (console)" : "");
            break;
        }
        case Event::kPush:
        case Event::kPop:
            std::snprintf(detail, sizeof(detail), "%s depth=%u", s ? s : "?", e.a);
            break;
        case Event::kScreen:
            std::snprintf(detail, sizeof(detail), "%s reason=%u", e.a ? "on" : "off", e.b);
            break;
        case Event::kSlowFrame:
            std::snprintf(detail, sizeof(detail), "page=%s draw=%ums flush=%lums", s ? s : "?", e.b,
                          static_cast<unsigned long>(e.c));
            break;
        case Event::kSlowKey:
        case Event::kLag:
        case Event::kGap:
        case Event::kStall:
            std::snprintf(detail, sizeof(detail), "page=%s ms=%lu", s ? s : "?", static_cast<unsigned long>(e.c));
            break;
        case Event::kFlushError:
            std::snprintf(detail, sizeof(detail), "err=%s", esp_err_to_name(static_cast<esp_err_t>(e.c)));
            break;
        case Event::kStale:
            std::snprintf(detail, sizeof(detail), "page=%s tiles=%u box=%lu,%lu-%lu,%lu", s ? s : "?", e.b,
                          static_cast<unsigned long>((e.c & 0xFF) * 16), static_cast<unsigned long>(((e.c >> 8) & 0xFF) * 16),
                          static_cast<unsigned long>(((e.c >> 16) & 0xFF) * 16 + 16),
                          static_cast<unsigned long>(((e.c >> 24) & 0xFF) * 16 + 16));
            break;
        case Event::kGlyph:
            std::snprintf(detail, sizeof(detail), "U+%04lX", static_cast<unsigned long>(e.c));
            break;
        case Event::kAlloc:
            std::snprintf(detail, sizeof(detail), "size=%lu failures=%u", static_cast<unsigned long>(e.c), e.b);
            break;
        case Event::kHeapLow:
            std::snprintf(detail, sizeof(detail), "free=%lu largest=%u", static_cast<unsigned long>(e.c), e.b * 16u);
            break;
        case Event::kMark:
            std::snprintf(detail, sizeof(detail), "user mark");
            break;
        case Event::kIncident:
            std::snprintf(detail, sizeof(detail), "kind=%u number=%lu", e.a, static_cast<unsigned long>(e.c));
            break;
        case Event::kNote:
            std::snprintf(detail, sizeof(detail), "%s", s ? s : "?");
            break;
    }
    return std::snprintf(out, size, "%s %s %s\n", when, EventName(e.type), detail);
}

// Walks entries [from, to) (journal positions), tracking boots: an entry
// belongs to the boot of the last kBoot entry before it.
template <typename Fn>
void Walk(uint32_t from, uint32_t to, Fn&& fn) {
    if (to - from > kEntries) from = to - kEntries;
    // The boot of the first entry: the next kBoot's number minus one, or this boot.
    uint32_t boot = journal.boot;
    for (uint32_t i = from; i < to; ++i) {
        const Entry& e = journal.e[i % kEntries];
        if (e.type == static_cast<uint8_t>(Event::kBoot)) {
            boot = e.c - 1;
            break;
        }
    }
    uint32_t prev_key = 0;
    for (uint32_t i = from; i < to; ++i) {
        const Entry e = journal.e[i % kEntries];
        if (e.type == static_cast<uint8_t>(Event::kBoot)) {
            boot = e.c;
            prev_key = 0;
        }
        fn(e, boot, &prev_key);
    }
}

void HeapLine(FILE* f) {
    std::fprintf(f, "heap internal free=%u min=%u largest=%u dma free=%u largest=%u lp free=%u alloc_failures=%lu\n",
                 heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                 heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), heap_caps_get_free_size(MALLOC_CAP_DMA),
                 heap_caps_get_largest_free_block(MALLOC_CAP_DMA), heap_caps_get_free_size(MALLOC_CAP_RTCRAM),
                 static_cast<unsigned long>(alloc_failures.load()));
}

bool WriteJournal() {
    uint32_t from, to;
    taskENTER_CRITICAL(&spin);
    from = journal.flushed;
    to = journal.head;
    taskEXIT_CRITICAL(&spin);
    if (from == to) return true;
    char path[48];
    std::snprintf(path, sizeof(path), "%s/journal.log", kDir);
    FILE* f = std::fopen(path, "a");
    if (!f) return false;
    if (to - from > kEntries) std::fprintf(f, "-- %lu entries lost (not written in time)\n",
                                           static_cast<unsigned long>(to - from - kEntries));
    char line[160];
    Walk(from, to, [&](const Entry& e, uint32_t boot, uint32_t* prev_key) {
        Format(e, boot, prev_key, line, sizeof(line));
        std::fputs(line, f);
    });
    const bool ok = std::fclose(f) == 0;
    if (ok) {
        taskENTER_CRITICAL(&spin);
        journal.flushed = to;
        journal.check = Check();
        taskEXIT_CRITICAL(&spin);
    }
    return ok;
}

// 16-bit BMP (BI_BITFIELDS, RGB565 little-endian, bottom-up): the frame as is.
bool WriteFrame(const char* path) {
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    const uint32_t row = gfx::kWidth * 2;
    const uint32_t image = row * gfx::kHeight;
    uint8_t h[66] = {'B', 'M'};
    auto put32 = [&](int at, uint32_t v) {
        for (int i = 0; i < 4; ++i) h[at + i] = static_cast<uint8_t>(v >> (8 * i));
    };
    put32(2, sizeof(h) + image);
    put32(10, sizeof(h));
    put32(14, 40);
    put32(18, gfx::kWidth);
    put32(22, gfx::kHeight);
    h[26] = 1;
    h[28] = 16;
    put32(30, 3);   // BI_BITFIELDS
    put32(34, image);
    put32(38, 2835);
    put32(42, 2835);
    put32(54, 0xF800);
    put32(58, 0x07E0);
    put32(62, 0x001F);
    bool ok = std::fwrite(h, 1, sizeof(h), f) == sizeof(h);
    const gfx::Color* fb = gfx::Framebuffer();
    for (int y = gfx::kHeight - 1; ok && y >= 0; --y) ok = std::fwrite(fb + y * gfx::kWidth, 1, row, f) == row;
    return std::fclose(f) == 0 && ok;
}

bool WriteIncident(uint8_t kind, bool frame) {
    uint32_t number;
    taskENTER_CRITICAL(&spin);
    number = ++journal.incidents;
    journal.check = Check();
    taskEXIT_CRITICAL(&spin);
    char path[56];
    std::snprintf(path, sizeof(path), "%s/incident-%04lu.txt", kDir, static_cast<unsigned long>(number));
    FILE* f = std::fopen(path, "w");
    if (!f) return false;
    static const char* const kKinds[] = {"mark", "stale", "stall", "flush"};
    char stack[96];
    ui::DescribeStack(stack, sizeof(stack));
    const ui::FrameStats st = ui::Stats();
    std::fprintf(f, "incident %lu kind=%s boot=%lu uptime_ms=%lu\npages %s\n", static_cast<unsigned long>(number),
                 kind < 4 ? kKinds[kind] : "?", static_cast<unsigned long>(journal.boot),
                 static_cast<unsigned long>(NowMs()), stack);
    HeapLine(f);
    std::fprintf(f, "frames=%lu flushed_kpx=%lu last_flush_us=%lu\n-- recent entries\n",
                 static_cast<unsigned long>(st.frames), static_cast<unsigned long>(st.flushed_pixels / 1000),
                 static_cast<unsigned long>(st.last_flush_us));
    char line[160];
    const uint32_t to = journal.head;
    Walk(to - std::min<uint32_t>(to, 64), to, [&](const Entry& e, uint32_t boot, uint32_t* prev_key) {
        Format(e, boot, prev_key, line, sizeof(line));
        std::fputs(line, f);
    });
    std::fclose(f);
    if (frame) {
        std::snprintf(path, sizeof(path), "%s/incident-%04lu.bmp", kDir, static_cast<unsigned long>(number));
        capturing = true;
        vTaskDelay(pdMS_TO_TICKS(30));   // the UI loop notices and stops drawing
        WriteFrame(path);
        capturing = false;
        ui::RequestFullRedraw();
        ui::Wake();
    }
    Record(Event::kIncident, kind, 0, number);
    std::printf("HC diag incident=%lu kind=%u frame=%d\n", static_cast<unsigned long>(number), kind, frame);
    return true;
}

void WriterTask(void*) {
    if (hw::StorageMount() == ESP_OK) {
        tf_missing = false;
        mkdir("/sdcard/ANETCARD", 0775);
        mkdir(kDir, 0775);
        if (want_incident.exchange(false)) WriteIncident(incident_kind.load(), want_frame.exchange(false));
        want_flush = false;
        if (!WriteJournal()) std::printf("HC diag journal write failed errno=%d\n", errno);
        hw::StorageUnmount();
    } else {
        tf_missing = true;
        want_flush = false;
        want_incident = false;
        want_frame = false;
    }
    writer = nullptr;
    vTaskDelete(nullptr);
}

void StartWriter(int64_t now) {
    if (writer || (!want_flush.load() && !want_incident.load())) return;
    if (now - last_try_us < 3000000) return;   // at most one attempt every 3 s
    if (write_allowed && !write_allowed()) return;
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 20000) return;   // mounting costs about 8 KB
    last_try_us = now;
    if (xTaskCreate(WriterTask, "diag", 4096, nullptr, 2, &writer) != pdPASS) writer = nullptr;
}

}  // namespace

void Init() {
    const esp_app_desc_t* app = esp_app_get_description();
    build_id = static_cast<uint32_t>(app->app_elf_sha256[0]) | (app->app_elf_sha256[1] << 8) |
               (app->app_elf_sha256[2] << 16) | (static_cast<uint32_t>(app->app_elf_sha256[3]) << 24);
    if (journal.magic != kMagic || journal.check != Check() || journal.flushed > journal.head) {
        std::memset(&journal, 0, sizeof(journal));
        journal.magic = kMagic;
    }
    journal.boot += 1;
    BootInfo& b = journal.boots[journal.boot % kBoots];
    b.number = journal.boot;
    b.build = build_id;
    b.epoch_ms = 0;
    journal.check = Check();
    Record(Event::kBoot, static_cast<uint8_t>(esp_reset_reason()), 0, journal.boot);
    heap_caps_register_failed_alloc_callback(OnAllocFailed);
    // Entries the TF card has not seen yet (the previous boot's last minutes).
    if (journal.head - journal.flushed > 1) want_flush = true;
    std::printf("HC diag init boot=%lu unwritten=%lu incidents=%lu\n", static_cast<unsigned long>(journal.boot),
                static_cast<unsigned long>(journal.head - journal.flushed), static_cast<unsigned long>(journal.incidents));
}

void Record(Event event, uint8_t a, uint16_t b, uint32_t c, const char* s) {
    if (journal.magic != kMagic) return;
    const Entry e{NowMs(), static_cast<uint8_t>(event), a, b, c, s};
    taskENTER_CRITICAL(&spin);
    journal.e[journal.head % kEntries] = e;
    ++journal.head;
    journal.check = Check();
    taskEXIT_CRITICAL(&spin);
}

void Note(const char* text) { Record(Event::kNote, 0, 0, 0, text); }

void Key(const hw::KeyEvent& event) {
    const int64_t now = esp_timer_get_time();
    if (event.key == hw::kKeyPwrA) start_down = event.pressed ? now : 0;
    if (event.key == hw::kKeyPwrB) select_down = event.pressed ? now : 0;
    if (event.pressed && start_down && select_down &&
        (start_down > select_down ? start_down - select_down : select_down - start_down) < 400000) {
        chord = true;
        chord_fired = false;
    }
    if (!event.pressed) {
        uint8_t bit = 0;
        while (bit < 31 && !(event.key & (1u << bit))) ++bit;
        Record(Event::kKey, bit, event.injected ? 1 : 0, event.held_ms);
    }
}

bool SwallowKey(const hw::KeyEvent& event) {
    if (!chord || (event.key != hw::kKeyPwrA && event.key != hw::kKeyPwrB)) return false;
    if (!event.pressed && !start_down && !select_down) chord = false;   // the last of the two went up
    return !event.pressed;
}

void Glyph(uint32_t code) {
    for (int i = 0; i < glyphs_count; ++i) {
        if (glyphs_seen[i] == code) return;
    }
    if (glyphs_count < 16) glyphs_seen[glyphs_count++] = code;
    Record(Event::kGlyph, 0, 0, code);
}

bool Tick(int64_t now) {
    // The wall clock at boot, once the time is known.
    BootInfo& b = journal.boots[journal.boot % kBoots];
    if (!b.epoch_ms && hw::TimeValid()) {
        struct timeval tv;
        gettimeofday(&tv, nullptr);
        b.epoch_ms = static_cast<int64_t>(tv.tv_sec) * 1000 + tv.tv_usec / 1000 - now / 1000;
    }
    // The chord: both held for half a second.
    if (chord && !chord_fired && start_down && select_down && now - std::max(start_down, select_down) > 500000) {
        chord_fired = true;
        Record(Event::kMark);
        fx::Play(fx::Cue::kMark);
        ui::Toast(T("Marked", "已记录"));
        Capture(Incident::kMark, true);
    }
    // Allocation failures, at most one entry a second.
    if (alloc_unreported.load() && now - alloc_reported_at > 1000000) {
        alloc_reported_at = now;
        Record(Event::kAlloc, 0, static_cast<uint16_t>(std::min<uint32_t>(alloc_unreported.exchange(0), 0xFFFF)),
               alloc_last_size.load());
    }
    if (now - last_heap_check > 1000000) {
        last_heap_check = now;
        const size_t free_now = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        if (free_now < 6000 && now - last_heap_report > 10000000) {
            last_heap_report = now;
            Record(Event::kHeapLow, 0,
                   static_cast<uint16_t>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 16), free_now);
        }
    }
    if (journal.head - journal.flushed >= kFlushBacklog && !tf_missing) want_flush = true;
    StartWriter(now);
    return capturing.load();
}

bool Capturing() { return capturing.load(); }

void Flush() {
    tf_missing = false;   // the card may have been inserted since
    want_flush = true;
}

void Capture(Incident kind, bool with_frame) {
    const int64_t now = esp_timer_get_time();
    if (kind != Incident::kMark && now - last_incident_us < 60000000) return;
    if (want_incident.load()) return;
    last_incident_us = now;
    incident_kind = static_cast<uint8_t>(kind);
    want_frame = with_frame;
    want_incident = true;
    want_flush = true;
    tf_missing = false;
    last_try_us = 0;
}

uint32_t AllocFailures() { return alloc_failures.load(); }

void SetWriteAllowed(bool (*allowed)()) { write_allowed = allowed; }

void PrintStatus() {
    std::printf("HC diag boot=%lu entries=%lu unwritten=%lu incidents=%lu alloc_failures=%lu tf_missing=%d writer=%d\n",
                static_cast<unsigned long>(journal.boot), static_cast<unsigned long>(journal.head),
                static_cast<unsigned long>(journal.head - journal.flushed),
                static_cast<unsigned long>(journal.incidents), static_cast<unsigned long>(alloc_failures.load()),
                tf_missing, writer != nullptr);
}

void PrintJournal(int count) {
    const uint32_t to = journal.head;
    const uint32_t n = static_cast<uint32_t>(std::clamp(count, 1, kEntries));
    char line[160];
    Walk(to - std::min(to, n), to, [&](const Entry& e, uint32_t boot, uint32_t* prev_key) {
        Format(e, boot, prev_key, line, sizeof(line));
        std::printf("HC diag| %s", line);
    });
}

void ListFiles() {
    if (hw::StorageMount() != ESP_OK) {
        std::printf("HC diag files: no TF card\n");
        return;
    }
    DIR* d = opendir(kDir);
    if (d) {
        char path[300];
        while (dirent* e = readdir(d)) {
            std::snprintf(path, sizeof(path), "%s/%s", kDir, e->d_name);
            struct stat st{};
            stat(path, &st);
            std::printf("HC diag file %s %ld\n", e->d_name, static_cast<long>(st.st_size));
        }
        closedir(d);
    }
    hw::StorageUnmount();
}

void PrintFile(const char* name) {
    if (!name || !name[0] || std::strchr(name, '/')) return;
    if (hw::StorageMount() != ESP_OK) {
        std::printf("HC diag cat: no TF card\n");
        return;
    }
    char path[96];
    std::snprintf(path, sizeof(path), "%s/%s", kDir, name);
    FILE* f = std::fopen(path, "r");
    if (f) {
        // The last 24 KB at most.
        std::fseek(f, 0, SEEK_END);
        const long size = std::ftell(f);
        std::fseek(f, std::max(0L, size - 24 * 1024), SEEK_SET);
        char line[200];
        while (std::fgets(line, sizeof(line), f)) std::printf("HC diag| %s", line);
        std::fclose(f);
    } else {
        std::printf("HC diag cat: %s not found\n", name);
    }
    hw::StorageUnmount();
}

}  // namespace diag
