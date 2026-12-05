#include "bootanim.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <esp_heap_caps.h>
#include <esp_partition.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs.h>

#include "gfx.h"
#include "hw.h"

namespace bootanim {
namespace {

constexpr auto kSubtype = static_cast<esp_partition_subtype_t>(0x40);
constexpr int kMaxAnimations = 16;
constexpr uint8_t kNvsNone = 0xFF;
constexpr uint32_t kMaxFrameBytes = 96 * 1024;

struct __attribute__((packed)) PackHeader {
    char magic[4];
    uint16_t version;
    uint16_t count;
};

struct __attribute__((packed)) Entry {
    char name[16];
    uint32_t offset;
    uint32_t size;
};

struct __attribute__((packed)) AnimHeader {
    char magic[4];
    uint16_t width;
    uint16_t height;
    uint16_t frames;
    uint16_t duration_ms;
    uint16_t palette_size;
    uint16_t flags;
    uint32_t max_frame_bytes;
};

struct __attribute__((packed)) FrameHeader {
    uint16_t pts_ms;
    uint8_t scale;
    uint8_t rects;
};

struct __attribute__((packed)) RectHeader {
    uint16_t x;
    uint16_t y;
    uint16_t w;
    uint16_t h;
};

const esp_partition_t* partition = nullptr;
bool scanned = false;
int count = 0;
Entry entries[kMaxAnimations];

SemaphoreHandle_t boot_done = nullptr;
bool boot_started = false;
bool boot_complete = false;

void Scan() {
    if (scanned) return;
    scanned = true;
    partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, kSubtype, "bootanim");
    if (!partition) return;
    PackHeader header;
    if (esp_partition_read(partition, 0, &header, sizeof(header)) != ESP_OK) return;
    if (std::memcmp(header.magic, "ANBP", 4) != 0 || header.version != 1) return;
    const int n = std::min<int>(header.count, kMaxAnimations);
    if (esp_partition_read(partition, sizeof(header), entries, n * sizeof(Entry)) != ESP_OK) return;
    for (int i = 0; i < n; ++i) {
        if (entries[i].offset + entries[i].size > partition->size) return;
    }
    count = n;
}

inline void PutBlock(gfx::Color* fb, int px, int py, int scale, gfx::Color c) {
    gfx::Color* row = fb + py * gfx::kWidth + px;
    for (int dy = 0; dy < scale; ++dy, row += gfx::kWidth) {
        for (int dx = 0; dx < scale; ++dx) row[dx] = c;
    }
}

// Decodes one rectangle's codes into the framebuffer; advances `p`.
bool DecodeRect(const uint8_t*& p, const uint8_t* end, const RectHeader& r, int scale, const uint16_t* palette,
                gfx::Color* fb) {
    const int blocks = r.w * r.h;
    int col = 0;
    int px = r.x * scale;
    int py = r.y * scale;
    auto advance = [&](int n) {
        col += n;
        while (col >= r.w) {
            col -= r.w;
            py += scale;
        }
        px = (r.x + col) * scale;
    };
    int done = 0;
    while (done < blocks) {
        if (p >= end) return false;
        const uint8_t code = *p++;
        if (code < 0x80) {
            const int n = code + 1;
            if (p + n > end || done + n > blocks) return false;
            for (int k = 0; k < n; ++k) {
                PutBlock(fb, px, py, scale, palette[p[k]]);
                advance(1);
            }
            p += n;
            done += n;
        } else if (code < 0xC0) {
            const int n = code - 0x7F;
            if (p >= end || done + n > blocks) return false;
            const gfx::Color c = palette[*p++];
            for (int k = 0; k < n; ++k) {
                PutBlock(fb, px, py, scale, c);
                advance(1);
            }
            done += n;
        } else {
            const int n = code - 0xBF;
            if (done + n > blocks) return false;
            advance(n);
            done += n;
        }
    }
    return true;
}

void BootTask(void* arg) {
    const int index = reinterpret_cast<intptr_t>(arg);
    Stats stats;
    Play(index, true, &stats);
    PrintStats("boot", index, stats);
    boot_complete = stats.result == ESP_OK && !stats.skipped && stats.frames == stats.total;
    xSemaphoreGive(boot_done);
    vTaskDelete(nullptr);
}

}  // namespace

int Count() {
    Scan();
    return count;
}

bool Describe(int index, Info* info) {
    Scan();
    if (index < 0 || index >= count) return false;
    std::memcpy(info->name, entries[index].name, 16);
    info->name[16] = '\0';
    AnimHeader header;
    if (esp_partition_read(partition, entries[index].offset, &header, sizeof(header)) != ESP_OK) return false;
    info->frames = header.frames;
    info->duration_ms = header.duration_ms;
    return true;
}

esp_err_t Play(int index, bool skippable, Stats* out) {
    Stats local;
    Stats& stats = out ? *out : local;
    stats = Stats{};
    Scan();
    if (index < 0 || index >= count) return stats.result = ESP_ERR_NOT_FOUND;
    const Entry& entry = entries[index];
    AnimHeader header;
    esp_err_t result = esp_partition_read(partition, entry.offset, &header, sizeof(header));
    if (result != ESP_OK) return stats.result = result;
    if (std::memcmp(header.magic, "ANIM", 4) != 0 || header.width != gfx::kWidth || header.height != gfx::kHeight ||
        header.palette_size == 0 || header.palette_size > 256 || header.max_frame_bytes > kMaxFrameBytes ||
        header.frames == 0) {
        return stats.result = ESP_ERR_INVALID_VERSION;
    }
    stats.total = header.frames;
    uint16_t palette[256] = {};
    size_t offset = entry.offset + sizeof(header);
    result = esp_partition_read(partition, offset, palette, sizeof(palette));
    if (result != ESP_OK) return stats.result = result;
    offset += sizeof(palette);
    const size_t table_bytes = (header.frames + 1) * sizeof(uint32_t);
    auto* offsets = static_cast<uint32_t*>(heap_caps_malloc(table_bytes, MALLOC_CAP_INTERNAL));
    auto* buffer = static_cast<uint8_t*>(heap_caps_malloc(header.max_frame_bytes, MALLOC_CAP_INTERNAL));
    result = offsets && buffer ? ESP_OK : ESP_ERR_NO_MEM;
    if (result == ESP_OK) result = esp_partition_read(partition, offset, offsets, table_bytes);

    gfx::Color* fb = gfx::Framebuffer();
    gfx::ResetView();
    std::fill(fb, fb + gfx::kWidth * gfx::kHeight, gfx::kBlack);
    const int64_t start = esp_timer_get_time();
    int64_t busy_us = 0;
    int64_t last_shown = start;
    for (int f = 0; f < header.frames && result == ESP_OK; ++f) {
        const uint32_t size = offsets[f + 1] - offsets[f];
        if (size < sizeof(FrameHeader) || size > header.max_frame_bytes || offsets[f + 1] > entry.size) {
            result = ESP_ERR_INVALID_SIZE;
            break;
        }
        FrameHeader frame;
        result = esp_partition_read(partition, entry.offset + offsets[f], buffer, size);
        if (result != ESP_OK) break;
        std::memcpy(&frame, buffer, sizeof(frame));
        if (frame.scale != 1 && frame.scale != 2 && frame.scale != 4) {
            result = ESP_ERR_INVALID_ARG;
            break;
        }
        // Wait for the frame's time; a key press ends playback when allowed.
        const int64_t due = start + static_cast<int64_t>(frame.pts_ms) * 1000;
        while (true) {
            const int64_t wait = due - esp_timer_get_time();
            hw::KeyEvent event;
            if (skippable && hw::InputNextEvent(&event, 0) && event.pressed) {
                stats.skipped = true;
                break;
            }
            if (wait < 1500) break;
            vTaskDelay(pdMS_TO_TICKS(std::min<int64_t>(wait / 1000, 10)));
        }
        if (stats.skipped) break;
        const int64_t t0 = esp_timer_get_time();
        if (t0 > due + 4000) ++stats.late;
        const uint8_t* p = buffer + sizeof(frame);
        const uint8_t* end = buffer + size;
        for (int r = 0; r < frame.rects && result == ESP_OK; ++r) {
            RectHeader rect;
            if (p + sizeof(rect) > end) {
                result = ESP_ERR_INVALID_SIZE;
                break;
            }
            std::memcpy(&rect, p, sizeof(rect));
            p += sizeof(rect);
            const int s = frame.scale;
            if (rect.w == 0 || rect.h == 0 || (rect.x + rect.w) * s > gfx::kWidth ||
                (rect.y + rect.h) * s > gfx::kHeight) {
                result = ESP_ERR_INVALID_SIZE;
                break;
            }
            if (!DecodeRect(p, end, rect, s, palette, fb)) {
                result = ESP_ERR_INVALID_CRC;
                break;
            }
            result = gfx::FlushRect({rect.x * s, rect.y * s, rect.w * s, rect.h * s});
        }
        if (f == 0) hw::DisplayBacklight(true);
        const int64_t t1 = esp_timer_get_time();
        busy_us += t1 - t0;
        stats.worst_ms = std::max(stats.worst_ms, (t1 - t0) / 1000.0f);
        last_shown = t0;
        ++stats.frames;
    }
    stats.duration_ms = static_cast<int>((esp_timer_get_time() - start) / 1000);
    if (stats.frames > 1) stats.fps = (stats.frames - 1) * 1e6f / std::max<int64_t>(1, last_shown - start);
    if (stats.frames > 0) stats.mean_ms = busy_us / 1000.0f / stats.frames;
    stats.result = result;
    heap_caps_free(offsets);
    heap_caps_free(buffer);
    return result;
}

void PrintStats(const char* label, int index, const Stats& s) {
    Info info{};
    Describe(index, &info);
    std::printf("HC bootanim %s index=%d name=%s frames=%d/%d late=%d fps=%.1f mean_ms=%.2f worst_ms=%.2f "
                "duration_ms=%d skipped=%d result=%s\n",
                label, index, info.name, s.frames, s.total, s.late, s.fps, s.mean_ms, s.worst_ms, s.duration_ms,
                s.skipped, esp_err_to_name(s.result));
}

int Selected() {
    Scan();
    if (count == 0) return kNone;
    uint8_t value = 0;
    nvs_handle_t handle;
    if (nvs_open("anetcard", NVS_READONLY, &handle) == ESP_OK) {
        nvs_get_u8(handle, "boot_anim", &value);
        nvs_close(handle);
    }
    if (value == kNvsNone) return kNone;
    return std::min<int>(value, count - 1);
}

void Select(int index) {
    nvs_handle_t handle;
    if (nvs_open("anetcard", NVS_READWRITE, &handle) == ESP_OK) {
        nvs_set_u8(handle, "boot_anim", index < 0 ? kNvsNone : static_cast<uint8_t>(index));
        nvs_commit(handle);
        nvs_close(handle);
    }
}

bool StartBoot() {
    const int index = Selected();
    if (index == kNone) return false;
    boot_done = xSemaphoreCreateBinary();
    if (!boot_done) return false;
    if (xTaskCreate(BootTask, "bootanim", 4096, reinterpret_cast<void*>(static_cast<intptr_t>(index)), 5,
                    nullptr) != pdPASS) {
        return false;
    }
    boot_started = true;
    return true;
}

bool WaitBoot() {
    if (!boot_started) return false;
    xSemaphoreTake(boot_done, portMAX_DELAY);
    boot_started = false;
    return boot_complete;
}

}  // namespace bootanim
