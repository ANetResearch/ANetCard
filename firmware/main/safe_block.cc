#include "safe_block.h"

#include <cstring>

uint32_t SafeBlock::Crc(const void* p, size_t n, uint32_t c) {
    static constexpr uint32_t kHalf[16] = {0, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C, 0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};
    c = ~c;
    for (const auto* b = static_cast<const uint8_t*>(p); n--; ++b) { c = c >> 4 ^ kHalf[(c ^ *b) & 15]; c = c >> 4 ^ kHalf[(c ^ *b >> 4) & 15]; }
    return ~c;
}

bool SafeBlock::Valid(const Note& n) const { return !std::memcmp(n.mark, "SAFE", 4) && n.self == Crc(&n, offsetof(Note, self)) && n.content < contents_ && n.target < blocks_; }

SafeBlock::Start SafeBlock::Begin(Flash* flash, uint32_t spare, uint32_t blocks) {
    flash_ = nullptr;
    if (spare < 4) return Start::kFailed;
    contents_ = spare - 2;
    blocks_ = blocks;
    number_ = next_content_ = next_note_ = 0;
    Note last{};
    uint32_t last_at = 0;
    bool any = false;
    for (uint32_t i = 0; i < 2 * kNotes; ++i) {
        Note n;
        if (!flash->SpareRead(i * 32, &n, 32)) return Start::kFailed;
        if (Valid(n) && (!any || static_cast<int32_t>(n.number - last.number) > 0)) { last = n; last_at = i; any = true; }
    }
    Start result = Start::kClean;
    if (any) {
        number_ = last.number;
        next_content_ = (last.content + 1) % contents_;
        if (last.done == 0xFFFFFFFFu) {
            // The note is written after its content, so the content is whole. Is the target?
            uint8_t piece[256];
            uint32_t spare_sum = 0, there = 0;
            for (uint32_t at = 0; at < kBlock; at += sizeof(piece)) {
                if (!flash->SpareRead((2 + last.content) * kBlock + at, piece, sizeof(piece))) return Start::kFailed;
                spare_sum = Crc(piece, sizeof(piece), spare_sum);
                if (flash->Read(last.target, at, piece, sizeof(piece))) there = Crc(piece, sizeof(piece), there); else there = ~last.sum;
            }
            if (spare_sum == last.sum && there != last.sum) {
                if (!flash->Copy(last.target, (2 + last.content) * kBlock)) return Start::kFailed;
                result = Start::kRepaired;
            }
            const uint32_t done = 0;
            if (!flash->SpareWrite(last_at * 32 + offsetof(Note, done), &done, 4)) return Start::kFailed;
        }
        // The rest of this block of notes may hold a note that was cut off: begin with the first place that is still empty.
        next_note_ = last_at + 1;
        for (; next_note_ % kNotes; ++next_note_) {
            uint8_t n[32];
            if (!flash->SpareRead(next_note_ * 32, n, 32)) return Start::kFailed;
            bool empty = true;
            for (uint8_t b : n) empty = empty && b == 0xFF;
            if (empty) break;
        }
        next_note_ %= 2 * kNotes;
    }
    if (!any && !flash->SpareErase(0)) return Start::kFailed;
    fresh_ = any && next_note_ % kNotes == 0;
    flash_ = flash;
    return result;
}

bool SafeBlock::Write(uint32_t block, const void* content) {
    if (!flash_ || block >= blocks_) return false;
    // The other block of notes is begun only when all notes of this one are ticked off, which they are here.
    if (fresh_ && !flash_->SpareErase(next_note_ / kNotes)) return false;
    fresh_ = false;
    if (!flash_->SpareErase(2 + next_content_) || !flash_->SpareWrite((2 + next_content_) * kBlock, content, kBlock)) return false;
    Note n{{'S', 'A', 'F', 'E'}, number_ + 1, next_content_, block, Crc(content, kBlock), 0, 0xFFFFFFFFu, 0xFFFFFFFFu};
    n.self = Crc(&n, offsetof(Note, self));
    const uint32_t at = next_note_ * 32;
    if (!flash_->SpareWrite(at, &n, 32)) return false;
    ++number_;
    next_content_ = (next_content_ + 1) % contents_;
    next_note_ = (next_note_ + 1) % (2 * kNotes);
    fresh_ = next_note_ % kNotes == 0;
    if (!flash_->Rewrite(block, content)) return false;
    const uint32_t done = 0;
    return flash_->SpareWrite(at + offsetof(Note, done), &done, 4);
}
