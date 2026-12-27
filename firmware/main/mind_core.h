// The memory of its owner: a file of small sealed records on the card's own flash, and what is done with them. No part of the system is used
// here but files, so the same code is tested on a computer (tools/mind/test.cc). docs/context.rst describes the format and the reasons.
//
//   header  "ANETMIND" version(1) 0(7) file id(16)
//   record  0xA1 0x4D length(u16) nonce(24) mac(16) sealed(length)          XChaCha20-Poly1305; the associated data are the file id and the
//           place of the record in the file, so records cannot be moved, exchanged or copied from another card
//   sealed  kind sens flags source-length(1 each) id(u32) at(u32) replaces(u32) text-length(u16) why-length(u16) source text why topic
//           flags: 1 the record only removes another one, 2 a topic follows (its length is what is left)
//
// The file only grows; a record can replace or remove an earlier one. Tidy() writes a new file without what is gone.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace mind {

// The order is stored: new kinds go at the end.
enum class Kind : uint8_t { kFact, kLike, kChoice, kPerson, kWork, kView, kEvent, kWords, kThread, kCount };
// kOpen: any tool the owner has let in. kPrivate: only when the owner said so for this visit. kSealed: never leaves the card but in its own backup.
enum class Sens : uint8_t { kOpen, kPrivate, kSealed };

constexpr int kMaxText = 480, kMaxWhy = 240, kMaxSource = 40, kMaxTopic = 40;
constexpr int kMaxId = 16383;                 // so many ids one file spans; ids are given out once, without an archive a new file starts again
constexpr uint32_t kFront = 192 * 1024;       // with an archive this file is cut back to half of this
constexpr uint32_t kMaxFile = 768 * 1024;     // about three thousand records

struct Memory {
    uint32_t id;
    uint32_t at;             // Unix seconds, 0 when the clock was not set
    uint32_t replaces;       // the record this one stands for, 0 none
    Kind kind;
    Sens sens;
    bool gone;               // this record only removes `replaces`
    char source[kMaxSource + 1];   // "voice C12", "rec S000012", "tool Claude Code", "hand"
    char text[kMaxText + 1];
    char why[kMaxWhy + 1];
    char topic[kMaxTopic + 1];     // the project it belongs to, "" none
    uint32_t place;                // where it lies in the file, filled in by reading: At() finds it again as long as nothing was tidied
};

// What is known of a memory without its text: enough to choose.
struct Meta { uint32_t id, at, place; uint16_t topic; Kind kind; Sens sens; };      // topic: TopicHash(), 0 none

class Archive;

uint16_t TopicMark(const char* topic);        // as in Meta
const char* KindName(Kind kind);               // "fact", "like", …
bool KindFrom(const char* word, Kind* out);    // English name or Chinese word
bool SensFrom(const char* word, Sens* out);
const char* SensName(Sens sens);

class Vault {
public:
    Vault() = default;
    ~Vault() { Close(); }
    Vault(const Vault&) = delete;
    Vault& operator=(const Vault&) = delete;
    using Random = void (*)(uint8_t* out, size_t n);
    // key: 32 bytes, kept by the caller. Makes the file when there is none. A half-written record at the end is cut off.
    bool Open(const char* path, const uint8_t* key, Random random);
    bool Ready() const { return path_[0] != 0; }
    void Close();
    // Adds a memory (id and, if a very similar one exists, `replaces` are filled in). kSame: known already, nothing written.
    enum class Added : uint8_t { kNew, kBetter, kSame, kFull, kFailed };
    Added Add(Memory* m);
    // Writes m with its id kept out: used to change a memory; m->replaces names the old one.
    bool Replace(Memory* m);
    bool Forget(uint32_t id);
    // Every living memory, oldest first; the sink returns false to stop. False when the file could not be read.
    using Sink = bool (*)(const Memory& m, void* arg);
    bool Each(Sink sink, void* arg);
    bool Get(uint32_t id, Memory* out);
    bool At(uint32_t place, Memory* out);
    // The best matches for a question, best first; up to `most` sensitivity. Returns the number.
    int Find(const char* question, Sens most, Memory* out, int capacity);
    // The same as places for At(): eight whole memories are 7 KB, more than a small card has to spare. At most 24.
    int Find(const char* question, Sens most, uint32_t* places, int capacity);
    // A new file without replaced and forgotten records. False: the old file stays.
    bool Tidy();
    // Every living memory without its text, oldest first; At() reads those that are wanted.
    bool Metas(bool (*sink)(const Meta&, void*), void* arg);
    struct Stats { int living, gone; uint32_t bytes; uint32_t newest; };
    Stats GetStats() const;

    // With the archive on the TF card attached, all of the above speaks of the complete memory; this file is then the journal: a change is written here
    // first, then there. Without it the newest part is here and new memories go on being kept. False: that archive does not belong to this file,
    // for it lacks some that are not here any more (an old copy of the folder), or it could not be written.
    bool Attach(Archive* archive);
    void Detach() { tf_ = nullptr; }
    uint32_t FileBytes() const { return end_; }    // of this file, whatever is attached
    int TakeOver(Vault* from);                         // what another one holds, without doubles; may be done again after a break. -1: not all of it
    bool Attached() const { return tf_ != nullptr; }
    bool Linked() const { return linked_; }        // was attached before: this file alone may not be complete
    bool Behind(const Archive& archive) const;    // it lacks memories that are not here any more
    uint32_t Waiting() const;                      // records the last attached archive has not

private:
    bool ReadAll(bool (*sink)(const Memory&, bool dead, void*), void* arg);
    bool Write(const Memory& m);
    bool Dead(uint32_t id) const { return dead_ && id >= origin_ && id - origin_ <= static_cast<uint32_t>(kMaxId) && (dead_[(id - origin_) >> 3] >> ((id - origin_) & 7) & 1); }
    void Kill(uint32_t id) { if (id >= origin_ && id - origin_ <= static_cast<uint32_t>(kMaxId)) dead_[(id - origin_) >> 3] |= 1 << ((id - origin_) & 7); }
    bool Anew(uint32_t least, uint32_t base, bool linked, bool all);      // the file written anew; all: with what replaces and removes
    bool Best(const char* text, int* alike, uint32_t* id, int* length, Sens* sens, uint32_t* turn);
    char path_[64] = "";
    uint8_t key_[32];
    uint8_t file_id_[16];
    Random random_ = nullptr;
    uint8_t* dead_ = nullptr;      // one bit for each id from origin_ on
    uint32_t origin_ = 0;          // a multiple of 8, not above the first id in the file
    uint32_t base_ = 0;            // an archive has to have everything below this
    uint32_t next_ = 1;
    uint32_t sent_ = 0;            // the last id the archive took
    bool linked_ = false;
    Archive* tf_ = nullptr;
    uint32_t end_ = 0;
    Stats stats_{};
};

// 0 … 100: how much two texts say the same (shared pairs of characters and words).
int Alike(const char* a, const char* b);

// The key as something that can be written down: 13 groups of 4 (Crockford base 32, 256 bits and a check of 4), "ABCD-EF01-…".
constexpr int kCodeChars = 13 * 5;             // with the final zero
void KeyToCode(const uint8_t key[32], char out[kCodeChars]);
bool CodeToKey(const char* code, uint8_t key[32]);

}  // namespace mind
