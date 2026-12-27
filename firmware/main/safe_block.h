// Flash is rewritten in blocks of 4 KB: erased, then written. A loss of power in between destroys what stood in the block before, however small the change was:
// the end of a file that was only added to, or the list of all files. So the new content goes to a spare block first and is noted there; then the block itself is
// written; then the note is ticked off. A note that is not ticked off is carried out at the next start.
//
//   spare: [notes A][notes B][content 0][content 1]…     blocks of 4 KB
//   note, 32 bytes: "SAFE", its number, content block, target block, check sum of the content, check sum of the note, done (0xFFFFFFFF: no), unused
#pragma once

#include <cstddef>
#include <cstdint>

class SafeBlock {
public:
    static constexpr uint32_t kBlock = 4096, kNotes = kBlock / 32;
    class Flash {        // erased bytes are 0xFF; writing only takes bits away
    public:
        virtual ~Flash() = default;
        virtual bool SpareRead(uint32_t at, void* to, uint32_t n) = 0;
        virtual bool SpareWrite(uint32_t at, const void* from, uint32_t n) = 0;
        virtual bool SpareErase(uint32_t block) = 0;
        virtual bool Read(uint32_t block, uint32_t at, void* to, uint32_t n) = 0;
        virtual bool Rewrite(uint32_t block, const void* from) = 0;       // erases and writes the block itself
        virtual bool Copy(uint32_t block, uint32_t spare_at) = 0;         // the same, from the spare
    };
    enum class Start : uint8_t { kClean, kRepaired, kFailed };
    Start Begin(Flash* flash, uint32_t spare_blocks, uint32_t blocks);    // before anything reads the volume
    bool Write(uint32_t block, const void* content);
    static uint32_t Crc(const void* p, size_t n, uint32_t c = 0);

private:
    struct Note { char mark[4]; uint32_t number, content, target, sum, self, done, zero; };
    static_assert(sizeof(Note) == 32);
    bool Valid(const Note& n) const;
    Flash* flash_ = nullptr;
    uint32_t contents_ = 0, blocks_ = 0, number_ = 0, next_content_ = 0, next_note_ = 0;      // next_note_: 0..2*kNotes
    bool fresh_ = false;      // the next note begins a block of notes: erase it first
};
