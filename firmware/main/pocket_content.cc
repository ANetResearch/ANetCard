#include <sdkconfig.h>
#if CONFIG_IDF_TARGET_ESP32C6
#include "pocket_content.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>

#include <esp_partition.h>
#include <esp_rom_crc.h>

#include "games/pocket.h"
#include "hw.h"

namespace pocket_content {
namespace {
#ifndef POCKET_CONTENT_FOLDER
#define POCKET_CONTENT_FOLDER "/sdcard/tidings"
#endif
constexpr uint32_t kSector = 4096; constexpr int kMostParts = 4; constexpr char kMark[17] = "TIDINGS  CONTENT";      // the last 16 bytes of the room, which no part reaches: it is ours, also when a copy was interrupted
struct Head { char magic[4]; uint32_t blocks, size, sum; };
struct Row { char name[16]; uint32_t at, size; };
struct Copy {      // of one part after the other
    int parts = 0, now = 0; FILE* file = nullptr; uint32_t done = 0, before = 0, all = 0, sum = 0; Head heads[kMostParts]; bool same[kMostParts] = {}; uint8_t first[kSector], piece[kSector];
};
Copy* copy = nullptr; bool looked = false, mounted = false;

const esp_partition_t* Find(const games::Pocket::Part& p) {
    const esp_partition_t* q = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(p.kind), p.partition); return q && p.at + p.room <= q->size && (q->address + p.at) % kSector == 0 ? q : nullptr;
}
FILE* Open(int i) { char path[sizeof POCKET_CONTENT_FOLDER + 24]; std::snprintf(path, sizeof path, POCKET_CONTENT_FOLDER "/tidepock.%d.pak", i); return std::fopen(path, "rb"); }
bool Block(FILE* f, const Head& h, const char* name, void* to, uint32_t size) {
    for (uint32_t i = 0; i < h.blocks && i < 64; ++i) { Row r; if (std::fseek(f, static_cast<long>(sizeof h + i * sizeof r), SEEK_SET) || std::fread(&r, 1, sizeof r, f) != sizeof r) return false; if (!std::strncmp(r.name, name, sizeof r.name)) return r.size == size && !std::fseek(f, static_cast<long>(r.at), SEEK_SET) && std::fread(to, 1, size, f) == size; }
    return false;
}
// What lies in the flash is what its head says: with a right head alone it may still be damaged further on.
bool Whole(const esp_partition_t* q, uint32_t at, const Head& h, uint8_t* piece) {
    uint32_t sum = 0; for (uint32_t done = sizeof h; done < h.size;) { const uint32_t n = h.size - done < kSector ? h.size - done : kSector; if (esp_partition_read(q, at + done, piece, n) != ESP_OK) return false; sum = esp_rom_crc32_le(sum, piece, n); done += n; }
    return sum == h.sum;
}
// The files belong to this program and to each other. False also where all of it is here already.
bool Look(Copy& c) {
    games::Pocket::Part p; uint32_t version = 0; bool news = false;
    for (; games::Pocket::PartAt(c.parts, &p); ++c.parts) {
        Head& h = c.heads[c.parts]; Head here{}; uint32_t key = 0, ver[3] = {}; const esp_partition_t* q = Find(p); FILE* f = q && c.parts < kMostParts ? Open(c.parts) : nullptr; if (!f) return false;
        const bool good = std::fread(&h, 1, sizeof h, f) == sizeof h && !std::memcmp(h.magic, "PACK", 4) && h.size > sizeof h && h.size <= p.room - 16 && Block(f, h, "id", &key, 4) && key == games::Pocket::Key() && Block(f, h, "ver", ver, sizeof ver) && static_cast<int>(ver[1]) == c.parts && (!c.parts || ver[0] == version); std::fclose(f);
        if (!good) { std::printf("HC content file=%d not for this program\n", c.parts); return false; }
        version = ver[0]; c.all += h.size; c.same[c.parts] = esp_partition_read(q, p.at, &here, sizeof here) == ESP_OK && !std::memcmp(&here, &h, sizeof h) && Whole(q, p.at, h, c.piece); news |= !c.same[c.parts];
        char mark[16]; if (esp_partition_read(q, p.at + p.room - 16, mark, 16) != ESP_OK) return false;
        if (std::memcmp(here.magic, "PACK", 4) && std::memcmp(mark, kMark, 16)) for (uint32_t at = 0; at < p.room; at += kSector) {      // whatever else may lie there is not touched
            if (esp_partition_read(q, p.at + at, c.piece, kSector) != ESP_OK) return false;
            for (uint8_t b : c.piece) if (b != 0xff) { std::printf("HC content part=%s at=%x not empty\n", p.partition, static_cast<unsigned>(p.at + at)); return false; }
        }
    }
    return news && c.parts;
}
}  // namespace

bool Wanted() {
    if (looked) return copy != nullptr;
    looked = true; if (hw::StorageMount() != ESP_OK) return false;
    mounted = true; copy = new (std::nothrow) Copy; if (copy && Look(*copy)) return true;
    End(); looked = true; return false;
}
int Step() {
    if (!copy) return -1;
    Copy& c = *copy; games::Pocket::Part p; const auto fail = [&](const char* why) { std::printf("HC content part=%d %s\n", c.now, why); End(); looked = true; return -1; };
    if (c.now >= c.parts) { std::printf("HC content copied parts=%d bytes=%u\n", c.parts, static_cast<unsigned>(c.all)); End(); looked = true; return 100; }
    games::Pocket::PartAt(c.now, &p); const esp_partition_t* q = Find(p); const Head& h = c.heads[c.now]; if (!q) return fail("no partition");
    if (c.same[c.now]) { c.before += h.size; ++c.now; return Step(); }
    const auto mark = [&](uint32_t sector) { if (sector + kSector == p.room) std::memcpy(c.piece + kSector - 16, kMark, 16); };
    if (!c.file) {
        if (!(c.file = Open(c.now))) return fail("no file");
        std::memset(c.piece, 0xff, kSector); mark(p.room - kSector);
        if (esp_partition_erase_range(q, p.at + p.room - kSector, kSector) != ESP_OK || esp_partition_write(q, p.at + p.room - kSector, c.piece, kSector) != ESP_OK) return fail("cannot be written");
    }
    for (int i = 0; i < 4 && c.done < h.size; ++i) {
        uint8_t* to = c.done ? c.piece : c.first; const uint32_t n = h.size - c.done < kSector ? h.size - c.done : kSector; std::memset(to, 0xff, kSector); if (std::fread(to, 1, n, c.file) != n) return fail("cannot be read");
        const uint32_t skip = c.done ? 0 : sizeof h; c.sum = esp_rom_crc32_le(c.sum, to + skip, n - skip); if (c.done) mark(c.done);
        if (esp_partition_erase_range(q, p.at + c.done, kSector) != ESP_OK || (c.done && esp_partition_write(q, p.at + c.done, to, kSector) != ESP_OK)) return fail("cannot be written");
        c.done += n;
    }
    if (c.done >= h.size) {      // the head comes last: a part that was interrupted has none
        std::fclose(c.file); c.file = nullptr; if (c.sum != h.sum) return fail("check sum differs");
        if (esp_partition_write(q, p.at, c.first, kSector) != ESP_OK) return fail("cannot be written");
        c.before += h.size; c.done = 0; c.sum = 0; ++c.now;
    }
    const uint32_t k = (c.before + c.done) / (c.all / 100 + 1); return k > 99 ? 99 : static_cast<int>(k);
}
bool Copying() { return copy != nullptr; }
void End() {
    if (copy) {
        looked = false; if (copy->file) std::fclose(copy->file);
        delete copy; copy = nullptr;
    }
    if (mounted) hw::StorageUnmount();
    mounted = false;
}
}  // namespace pocket_content
#endif
