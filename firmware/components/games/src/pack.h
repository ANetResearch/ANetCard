// The contents of a game that are too large for the program: one read-only file of named blocks. On the card it lies in a data partition of its own and is read
// in place; on a computer it is a file. Only pack.cc knows the difference. A block stays where it is for good, so what points into it may be kept.
//
// The file: "PACK", the number of blocks, the size of the file, its checksum (CRC-32 of all that follows the first 16 bytes); for every block 24 bytes: name (16, filled
// with zeros), where it begins, how long it is; then the blocks, each beginning at a multiple of eight. Numbers are little-endian, 32 bits.
#pragma once
#include <cstdint>

namespace games {
class Pack {
public:
    struct Block { const uint8_t* data = nullptr; uint32_t size = 0; explicit operator bool() const { return data; } };
    bool Open(const char* name);                            // the name of the partition; content/<name>.pak on a computer. false: not there, or damaged
    struct Place { const char* partition; uint8_t kind; uint32_t at, room; };      // a piece of a partition that holds something else as well
    bool OpenAt(const Place& where, const char* file);      // file: the name on a computer
    bool Take(const uint8_t* data, uint32_t size) { return all_ || Good(data, size); }      // one that is part of the program
    void Close();                                           // it is no longer read: what points into it is worth nothing from now on. For one of OpenAt() or Take()
    int Page() const { return static_cast<int>(page_); }    // on the card: the first page of 64 KB it is mapped into
    bool Ready() const { return all_; }
    Block Get(const char* name) const;                      // empty when there is none

private:
    bool Good(const uint8_t* data, uint32_t size);
    const uint8_t* all_ = nullptr; uint32_t size_ = 0, page_ = 0, pages_ = 0; bool own_ = false;      // on the card: the pages it is mapped into; on a computer: whether the memory is its own
};
}  // namespace games
