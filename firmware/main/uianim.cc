#include "uianim.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_partition.h>

namespace uianim {

struct Anim {
    char name[17];
    int width;
    int height;
    int frames;
    int duration_ms;
    bool keyframes;
    const uint16_t* palette;
    const uint32_t* offsets;
    const uint8_t* base;
};

namespace {

constexpr char kTag[] = "uianim";
constexpr esp_partition_subtype_t kSubtype = static_cast<esp_partition_subtype_t>(0x41);
constexpr int kMaxAnims = 64;   // the asset blob holds 60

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
    uint32_t end = 8;
    for (int i = 0; i < std::min<int>(U16(head + 6), kMaxAnims); ++i) {
        uint8_t entry[24];
        if (esp_partition_read(partition, 8 + 24 * i, entry, sizeof(entry)) != ESP_OK) return ESP_FAIL;
        end = std::max(end, U32(entry + 16) + U32(entry + 20));
    }
    if (end > partition->size) return ESP_ERR_INVALID_SIZE;
    const void* data = nullptr;
    esp_err_t result = esp_partition_mmap(partition, 0, end, ESP_PARTITION_MMAP_DATA, &data, &mapping);
    if (result != ESP_OK) return result;
    const auto* p = static_cast<const uint8_t*>(data);
    const int count = std::min<int>(U16(p + 6), kMaxAnims);
    for (int i = 0; i < count; ++i) {
        const uint8_t* entry = p + 8 + 24 * i;
        const uint32_t offset = U32(entry + 16);
        const uint8_t* a = p + offset;
        if (offset >= partition->size || std::memcmp(a, "ANIM", 4) != 0) continue;
        Anim& anim = anims[anim_count++];
        std::memcpy(anim.name, entry, 16);
        anim.name[16] = '\0';
        anim.width = U16(a + 4);
        anim.height = U16(a + 6);
        anim.frames = U16(a + 8);
        anim.duration_ms = U16(a + 10);
        anim.keyframes = U16(a + 14) & 1;
        anim.palette = reinterpret_cast<const uint16_t*>(a + 20);
        anim.offsets = reinterpret_cast<const uint32_t*>(a + 20 + 512);
        anim.base = a;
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

void Player::Start(const Anim* anim) {
    current_ = anim;
    frame_ = -1;
    clock_ms_ = 0.0f;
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
    const int frame = std::clamp(static_cast<int>(std::lround(progress * (anim->frames - 1))), 0, anim->frames - 1);
    if (frame != frame_) DecodeTo(frame);
}

bool Player::DecodeTo(int frame) {
    if (!current_ || !pixels_) return false;
    const Anim& a = *current_;
    // Key-frame animations decode one frame from black; delta animations
    // decode forward from the last decoded frame (or from the start).
    int from = frame_ + 1;
    if (a.keyframes || frame < from) {
        if (!a.keyframes) std::memset(pixels_, 0, px_ * px_);
        from = a.keyframes ? frame : 0;
    }
    for (int f = from; f <= frame; ++f) {
        if (a.keyframes) std::memset(pixels_, 0, px_ * px_);
        const uint8_t* p = a.base + a.offsets[f];
        const uint8_t* end = a.base + a.offsets[f + 1];
        const int rects = p[3];
        p += 4;
        for (int r = 0; r < rects && p + 8 <= end; ++r) {
            const int rx = U16(p), ry = U16(p + 2), rw = U16(p + 4), rh = U16(p + 6);
            p += 8;
            const int total = rw * rh;
            int done = 0;
            auto put = [&](int index, uint8_t value, bool skip) {
                const int x = rx + index % rw;
                const int y = ry + index / rw;
                if (!skip && x < px_ && y < px_) pixels_[y * px_ + x] = value;
            };
            while (done < total && p < end) {
                const uint8_t code = *p++;
                if (code < 0x80) {
                    const int n = code + 1;
                    for (int k = 0; k < n && done < total; ++k) put(done++, p[k], false);
                    p += n;
                } else if (code < 0xC0) {
                    const int n = code - 0x7F;
                    const uint8_t v = *p++;
                    for (int k = 0; k < n && done < total; ++k) put(done++, v, false);
                } else {
                    done += code - 0xBF;
                }
            }
        }
    }
    frame_ = frame;
    return true;
}

bool Player::Update(float dt) {
    if (!current_ || current_->keyframes) return false;
    clock_ms_ += dt * 1000.0f;
    const Anim& a = *current_;
    // Frame k is shown from k * period.
    const float period = static_cast<float>(a.duration_ms) / a.frames;
    int target = static_cast<int>(clock_ms_ / period);
    if (target >= a.frames) {
        if (next_) {
            const Anim* loop = next_;
            next_ = nullptr;
            const float carry = clock_ms_ - a.duration_ms;
            Start(loop);
            clock_ms_ = std::max(0.0f, carry);
            return true;
        }
        if (std::strstr(a.name, "_loop")) {
            clock_ms_ = std::fmod(clock_ms_, static_cast<float>(a.duration_ms));
            std::memset(pixels_, 0, px_ * px_);
            frame_ = -1;
            target = static_cast<int>(clock_ms_ / period);
        } else {
            target = a.frames - 1;
        }
    }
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
    return current_ && !next_ && !std::strstr(current_->name, "_loop") && frame_ == current_->frames - 1;
}

}  // namespace uianim
