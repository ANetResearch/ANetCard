#include "safe_block.h"

#include <cstring>

uint32_t SafeBlock::Crc(const void* p, size_t n, uint32_t c) {
    static constexpr uint32_t kHalf[16] = {0, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C, 0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};
    c = ~c;
    for (const auto* b = static_cast<const uint8_t*>(p); n--; ++b) { c = c >> 4 ^ kHalf[(c ^ *b) & 15]; c = c >> 4 ^ kHalf[(c ^ *b >> 4) & 15]; }
    return ~c;
}

uint32_t SafeBlock::Generation(Marks* marks, uint32_t chance) {
    struct Mark { char mark[4]; uint32_t number, self, rest; };
    static_assert(sizeof(Mark) == 16);
    uint32_t next[2] = {0, 0}, number[2] = {0, 0};
    bool good[2] = {false, false};
    for (int side = 0; side < 2; ++side)
        for (uint32_t at = 0; at < Marks::kRoom; at += sizeof(Mark)) {
            Mark m;
            if (!marks->Read(side, at, &m, sizeof(m))) return chance;
            bool blank = true;
            for (size_t i = 0; i < sizeof(m); ++i) blank = blank && reinterpret_cast<const uint8_t*>(&m)[i] == 0xFF;
            if (blank) continue;
            next[side] = at + sizeof(m);               // the last one counts, also when it is not whole
            good[side] = !std::memcmp(m.mark, "SAFG", 4) && m.self == Crc(&m, 8);
            number[side] = m.number;
        }
    if (good[0] && good[1] && number[0] == number[1]) return number[0];
    if (next[0] >= Marks::kRoom || next[1] >= Marks::kRoom) return chance;
    Mark m{{'S', 'A', 'F', 'G'}, chance, 0, 0};
    m.self = Crc(&m, 8);
    for (int side = 0; side < 2; ++side) marks->Write(side, next[side], &m, sizeof(m));
    return chance;
}

bool SafeBlock::Valid(const Note& n) const { return !std::memcmp(n.mark, "SAF2", 4) && n.self == Crc(&n, offsetof(Note, self)) && n.content < contents_ && n.target < blocks_; }

SafeBlock::Start SafeBlock::Begin(Flash* flash, uint32_t spare, uint32_t blocks, uint32_t generation) {
    flash_ = nullptr;
    if (spare < 4) return Start::kFailed;
    contents_ = spare - 2;
    blocks_ = blocks;
    generation_ = generation;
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
            constexpr uint32_t kPage = 256;      // the flash is written page by page
            uint8_t piece[kPage], old[kPage];
            uint32_t spare_sum = 0;
            bool same = true, torn = true;       // torn: pages of the new content, at most one that is half written, erased ones
            for (uint32_t at = 0; at < kBlock; at += kPage) {
                if (!flash->SpareRead((2 + last.content) * kBlock + at, piece, kPage) || !flash->Read(last.target, at, old, kPage)) return Start::kFailed;
                spare_sum = Crc(piece, kPage, spare_sum);
                const bool equal = !std::memcmp(piece, old, kPage);
                bool blank = true, half = true;
                for (uint32_t i = 0; i < kPage; ++i) { blank = blank && old[i] == 0xFF; half = half && (old[i] & piece[i]) == piece[i]; }
                torn = torn && (same ? equal || half : blank);
                same = same && equal;
            }
            if (spare_sum == last.sum && !same && !torn && last.generation != generation) result = Start::kKept;
            else if (spare_sum == last.sum && !same) {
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
    Note n{{'S', 'A', 'F', '2'}, number_ + 1, next_content_, block, Crc(content, kBlock), generation_, 0, 0xFFFFFFFFu};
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
