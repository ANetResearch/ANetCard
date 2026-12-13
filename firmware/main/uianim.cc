#include "uianim.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_partition.h>

namespace uianim {

// Every field is checked by Init: the offsets table has frames + 1 entries,
// in order, and every frame lies inside the entry, which lies inside the
// mapping. Decoding reads nothing outside [base, base + size).
struct Anim {
    char name[17];
    int width;
    int height;
    int frames;        // at least 1
    int duration_ms;   // at least 1
    bool keyframes;
    bool loop;         // a "_loop" entry: repeats
    const uint16_t* palette;
    const uint32_t* offsets;
    const uint8_t* base;
    uint32_t size;     // bytes of the entry
};

namespace {

constexpr char kTag[] = "uianim";
constexpr esp_partition_subtype_t kSubtype = static_cast<esp_partition_subtype_t>(0x41);
constexpr int kMaxAnims = 64;   // the asset blob holds 60
constexpr uint32_t kHeaderBytes = 20 + 512;   // header and palette, then the offsets
constexpr int kMaxFrames = 4096;
constexpr int kMaxSide = 255;

Anim anims[kMaxAnims];
int anim_count = 0;
esp_partition_mmap_handle_t mapping = 0;

uint16_t U16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t U32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }

const Anim* FindState(const char* size, const char* state, const char* part) {
    char name[24];
    std::snprintf(name, sizeof(name), "%s_%s_%s", size, state, part);
    return Find(name);
}

// Whether the entry of `size` bytes at `a` (inside the mapping) is usable:
// sane dimensions, timing and frame count, and an offsets table whose frames
// all lie inside the entry, in order.
bool EntryValid(const uint8_t* a, uint32_t size) {
    if (size < kHeaderBytes + 8 || std::memcmp(a, "ANIM", 4) != 0) return false;
    const int width = U16(a + 4), height = U16(a + 6), frames = U16(a + 8), duration = U16(a + 10);
    if (width < 1 || width > kMaxSide || height < 1 || height > kMaxSide) return false;
    if (frames < 1 || frames > kMaxFrames || duration < 1) return false;
    const uint32_t table_end = kHeaderBytes + 4u * (static_cast<uint32_t>(frames) + 1);
    if (table_end > size) return false;
    uint32_t previous = table_end;
    for (int f = 0; f <= frames; ++f) {
        const uint32_t offset = U32(a + kHeaderBytes + 4 * f);
        if (offset < previous || offset > size) return false;
        previous = offset;
    }
    return true;
}

}  // namespace

esp_err_t Init() {
    if (anim_count) return ESP_OK;
    const esp_partition_t* partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, kSubtype, "uianim");
    if (!partition) return ESP_ERR_NOT_FOUND;
    // Only the pack is mapped (its end is the furthest entry), not the whole
    // partition: the flash address space is shared with the fonts.
    uint8_t head[8];
    if (esp_partition_read(partition, 0, head, sizeof(head)) != ESP_OK || std::memcmp(head, "ANBP", 4) != 0) {
        return ESP_ERR_INVALID_VERSION;
    }
    const int listed = std::min<int>(U16(head + 6), kMaxAnims);
    const uint32_t directory_end = 8 + 24u * static_cast<uint32_t>(listed);
    uint32_t end = directory_end;
    for (int i = 0; i < listed; ++i) {
        uint8_t entry[24];
        if (esp_partition_read(partition, 8 + 24 * i, entry, sizeof(entry)) != ESP_OK) return ESP_FAIL;
        const uint32_t offset = U32(entry + 16), size = U32(entry + 20);
        if (offset > partition->size || size > partition->size - offset) continue;   // checked again below
        end = std::max(end, offset + size);
    }
    if (end > partition->size) return ESP_ERR_INVALID_SIZE;
    const void* data = nullptr;
    esp_err_t result = esp_partition_mmap(partition, 0, end, ESP_PARTITION_MMAP_DATA, &data, &mapping);
    if (result != ESP_OK) return result;
    const auto* p = static_cast<const uint8_t*>(data);
    for (int i = 0; i < listed; ++i) {
        const uint8_t* entry = p + 8 + 24 * i;
        const uint32_t offset = U32(entry + 16), size = U32(entry + 20);
        // Inside the mapping, past the directory, 4-byte aligned (the
        // palette and offsets are read as 16- and 32-bit words).
        if (offset < directory_end || offset > end || size > end - offset || (offset & 3) != 0 ||
            !EntryValid(p + offset, size)) {
            ESP_LOGW(kTag, "entry %d skipped (offset %lu, size %lu)", i, static_cast<unsigned long>(offset),
                     static_cast<unsigned long>(size));
            continue;
        }
        const uint8_t* a = p + offset;
        Anim& anim = anims[anim_count++];
        std::memcpy(anim.name, entry, 16);
        anim.name[16] = '\0';
        anim.width = U16(a + 4);
        anim.height = U16(a + 6);
        anim.frames = U16(a + 8);
        anim.duration_ms = U16(a + 10);
        anim.keyframes = U16(a + 14) & 1;
        anim.loop = std::strstr(anim.name, "_loop") != nullptr;
        anim.palette = reinterpret_cast<const uint16_t*>(a + 20);
        anim.offsets = reinterpret_cast<const uint32_t*>(a + kHeaderBytes);
        anim.base = a;
        anim.size = size;
    }
    std::printf("HC uianim count=%d\n", anim_count);
    return anim_count ? ESP_OK : ESP_ERR_NOT_FOUND;
}

const Anim* Find(const char* name) {
    for (int i = 0; i < anim_count; ++i) {
        if (std::strcmp(anims[i].name, name) == 0) return &anims[i];
    }
    return nullptr;
}

int Size(const Anim* anim) { return anim ? anim->width : 0; }

Player::Player(const char* size) {
    std::snprintf(size_, sizeof(size_), "%s", size);
    px_ = std::strcmp(size, "lg") == 0 ? 76 : std::strcmp(size, "md") == 0 ? 48 : 28;
    // Allocated up front, at boot, before Wi-Fi and TLS fragment the heap.
    pixels_ = static_cast<uint8_t*>(heap_caps_malloc(px_ * px_, MALLOC_CAP_INTERNAL));
}

Player::~Player() { heap_caps_free(pixels_); }

int Player::Frames() const { return current_ ? current_->frames : 0; }

void Player::Start(const Anim* anim) {
    current_ = anim;
    frame_ = -1;
    clock_us_ = 0;
    if (!pixels_) {
        pixels_ = static_cast<uint8_t*>(heap_caps_malloc(px_ * px_, MALLOC_CAP_INTERNAL));
    }
    if (pixels_) std::memset(pixels_, 0, px_ * px_);
    DecodeTo(0);
}

void Player::Play(const char* state, bool force) {
    if (!force && std::strcmp(state, state_) == 0 && current_) return;
    std::snprintf(state_, sizeof(state_), "%s", state);
    const Anim* in = FindState(size_, state, "in");
    const Anim* loop = FindState(size_, state, "loop");
    next_ = in ? loop : nullptr;
    const Anim* first = in ? in : loop;
    if (!first) {
        ESP_LOGW(kTag, "no animation for %s_%s", size_, state);
        return;
    }
    Start(first);
}

void Player::Progress(const char* state, float progress) {
    const Anim* anim = FindState(size_, state, "p");
    if (!anim) return;
    std::snprintf(state_, sizeof(state_), "%s", state);
    if (current_ != anim) {
        current_ = anim;
        next_ = nullptr;
        frame_ = -1;
        if (!pixels_) {
            pixels_ = static_cast<uint8_t*>(heap_caps_malloc(px_ * px_, MALLOC_CAP_INTERNAL));
        }
        // Frame 0 of a delta animation is encoded against black.
        if (pixels_) std::memset(pixels_, 0, px_ * px_);
    }
    const float clamped = std::isfinite(progress) ? std::clamp(progress, 0.0f, 1.0f) : 0.0f;
    const int frame = std::clamp(static_cast<int>(std::lround(clamped * (anim->frames - 1))), 0, anim->frames - 1);
    if (frame != frame_) DecodeTo(frame);
}

bool Player::DecodeTo(int frame) {
    if (!current_ || !pixels_) return false;
    const Anim& a = *current_;
    // A frame outside the animation is refused: frame f is decoded from
    // offsets[f] to offsets[f + 1], and offsets[frames + 1] is not part of
    // the table (0.6.0 read it after its frame clock reached `frames`, then
    // decoded megabytes of whatever followed until an unmapped page).
    if (frame < 0 || frame >= a.frames) return false;
    // Key-frame animations decode one frame from black; delta animations
    // decode forward from the last decoded frame (or from the start).
    int from = frame_ + 1;
    if (a.keyframes || frame < from) {
        if (!a.keyframes) std::memset(pixels_, 0, px_ * px_);
        from = a.keyframes ? frame : 0;
    }
    for (int f = from; f <= frame; ++f) {
        if (a.keyframes) std::memset(pixels_, 0, px_ * px_);
        // Both offsets were checked by Init: inside the entry, in order.
        const uint8_t* p = a.base + a.offsets[f];
        const uint8_t* const end = a.base + a.offsets[f + 1];
        if (end - p < 4) continue;   // no record header
        const int rects = p[3];
        p += 4;
        for (int r = 0; r < rects && end - p >= 8; ++r) {
            const uint32_t rx = U16(p), ry = U16(p + 2), rw = U16(p + 4), rh = U16(p + 6);
            p += 8;
            const uint32_t total = rw * rh;
            uint32_t done = 0;
            auto put = [&](uint32_t index, uint8_t value) {
                const uint32_t x = rx + index % rw;
                const uint32_t y = ry + index / rw;
                if (x < static_cast<uint32_t>(px_) && y < static_cast<uint32_t>(px_)) pixels_[y * px_ + x] = value;
            };
            // Every code and its operands are read only while inside the frame.
            while (done < total && p < end) {
                const uint8_t code = *p++;
                if (code < 0x80) {   // literal: code + 1 values
                    const uint32_t n = std::min<uint32_t>(code + 1u, static_cast<uint32_t>(end - p));
                    for (uint32_t k = 0; k < n && done < total; ++k) put(done++, p[k]);
                    p += n;
                } else if (code < 0xC0) {   // run: code - 0x7F copies of one value
                    if (p >= end) break;
                    const uint32_t n = code - 0x7Fu;
                    const uint8_t v = *p++;
                    for (uint32_t k = 0; k < n && done < total; ++k) put(done++, v);
                } else {   // skip: code - 0xBF unchanged pixels
                    done += code - 0xBFu;
                }
            }
        }
    }
    frame_ = frame;
    return true;
}

bool Player::Update(float dt) {
    if (!current_ || current_->keyframes) return false;
    // The clock counts whole microseconds and the frame is computed in
    // integers: frame k is shown from k * duration / frames, and every clock
    // value below the duration maps to a frame below `frames`. (0.6.0 kept a
    // float clock in milliseconds: at 3999.99976 ms of the 4000 ms, 120-frame
    // idle loop, clock / period rounded to 120 and wrapping left it there.)
    if (dt > 0.0f) clock_us_ += static_cast<uint32_t>(std::lround(std::min(dt, 60.0f) * 1e6f));
    const Anim& a = *current_;
    const uint32_t length = static_cast<uint32_t>(a.duration_ms) * 1000u;
    if (clock_us_ >= length) {
        if (next_) {
            const Anim* loop = next_;
            next_ = nullptr;
            const uint32_t carry = clock_us_ - length;
            Start(loop);
            clock_us_ = carry;   // a carry beyond the loop wraps at the next update
            return true;
        }
        if (a.loop) {
            clock_us_ %= length;
            std::memset(pixels_, 0, px_ * px_);
            frame_ = -1;
        } else {
            clock_us_ = length;   // hold the last frame (and keep the clock bounded)
        }
    }
    const uint64_t scaled = static_cast<uint64_t>(clock_us_) * static_cast<uint64_t>(a.frames) / length;
    const int target = static_cast<int>(std::min<uint64_t>(scaled, static_cast<uint64_t>(a.frames - 1)));
    if (target == frame_) return false;
    return DecodeTo(target);
}

void Player::Draw(int x, int y) const {
    if (pixels_ && current_) gfx::BlitIndexed(x, y, px_, px_, pixels_, current_->palette);
}

void Player::DrawScaled(int x, int y, int size) const {
    if (pixels_ && current_) gfx::BlitScaledIndexed(x, y, size, size, pixels_, current_->palette, px_, px_);
}

bool Player::Settled() const {
    return current_ && !next_ && !current_->loop && frame_ == current_->frames - 1;
}

}  // namespace uianim
