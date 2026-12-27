// The complete memory on a TF card, encrypted, in one folder that can be copied. docs/context.rst: layout, rules, what a pulled card does.
//
//   LOG        every record, one after the other, only added to; the truth. All other files can be made again from it.
//   META       for each record 20 bytes (number, time, kind, where it lies), 23 to a page of 512 bytes, encrypted
//   DEAD       one bit for each record: replaced or forgotten; every page twice
//   R…         sorted index: for each piece of a text the records that have it. Never changed once written; small ones are joined to larger ones
//   STATE.A/B  written in turn: how far everything is valid. What is behind that is not there. This is the only place where something is decided.
//
// Two keys come from the key of the memory (the recovery code): one for everything that may be handed on, one for the texts of sealed memories only.
// Whoever gets the first one later reads all but those; that there are sealed ones, their kind and day, is seen. They are not in the index either: a search that may see them reads them one by one.
//
// Every change is in the internal flash first (Vault) and stays there until a STATE names it. So a card that is pulled out at any moment loses nothing.
#pragma once

#include <cstddef>
#include <cstdint>

#include "mind_core.h"
#include "mind_parts.h"

namespace mind {

// The folder. Names are of the 8.3 kind. Offsets and sizes in bytes.
class Disk {
public:
    virtual ~Disk() = default;
    virtual void* Open(const char* name, bool make) = 0;       // nullptr when it is not there, or cannot be made
    virtual bool Read(void* f, uint32_t at, void* to, size_t n) = 0;
    virtual bool Write(void* f, uint32_t at, const void* from, size_t n) = 0;
    virtual bool Flush(void* f) = 0;                            // on the card, not in a buffer
    virtual void Close(void* f) = 0;
    virtual void Remove(const char* name) = 0;
};

class Archive {
public:
    using Random = void (*)(uint8_t* out, size_t n);
    Archive() = default;
    ~Archive() { Close(); }
    Archive(const Archive&) = delete;
    Archive& operator=(const Archive&) = delete;

    enum class Found : uint8_t { kOk, kNone, kOtherKey, kDamaged, kNoMemory };
    Found Open(Disk* disk, const uint8_t key[32], Random random);
    bool Create(Disk* disk, const uint8_t key[32], Random random);       // only where Open() said kNone
    bool Rebuild();                                                       // everything but LOG anew
    void Close();
    bool Ready() const { return s_ != nullptr; }
    bool Damaged() const { return bad_; }                                 // a page could not be read: Rebuild()

    uint32_t Last() const { return s_->last; }                            // the highest number that is here
    int Living() const { return s_->living; }
    int Records() const { return s_->records; }
    uint32_t Newest() const { return s_->newest; }
    uint32_t Bytes() const { return s_->log_end; }

    bool Append(const Memory& m);                                         // m.id above Last(); here for good only after Commit()
    bool Commit();
    bool Tend();                                                          // one step of index work, committed; true when there is more

    bool At(uint32_t place, Memory* out);
    bool Get(uint32_t id, Memory* out);
    bool Metas(bool (*sink)(const Meta&, void*), void* arg);              // the living, oldest first
    struct Hit { int score, shared; uint32_t id, place; };
    int Find(const parts::Units& q, Sens most, Hit* out, int capacity);   // best first

private:
    static constexpr int kPage = 512, kRoom = kPage - 40, kPairs = kRoom / 4, kPerPage = kRoom / 20, kDeadBits = (kPage - 8) * 8;
    static constexpr int kStep = 32, kWay = 4, kLargest = kStep * kWay * kWay * kWay, kRuns = 48;
    struct Entry { uint32_t id, at, place; uint16_t size, topic; uint8_t kind, sens, units, flags; };
    static_assert(sizeof(Entry) == 20);
    struct Run { uint32_t number, first; uint16_t count, pages; };
    struct State { uint32_t last, records, log_end, living, newest, next_run, indexed, sealed; uint8_t runs_n, tail_n, spare[2]; Run runs[kRuns]; Entry tail[kPerPage]; };
    enum What : uint8_t { kNothing, kMeta, kDead, kRunFile };

    static void Name(What what, uint32_t number, char out[16]);
    void* File(What what, uint32_t number, bool make);
    bool LoadPage(What what, uint32_t number, uint32_t page);             // into page_
    bool SavePage(What what, uint32_t number, uint32_t page, const uint8_t* plain, void* file = nullptr);
    bool ReadPage(void* file, What what, uint32_t number, uint32_t page, uint8_t* to);
    bool Entry_(uint32_t n, Entry* out);
    bool Dead(uint32_t n);
    bool Mark(uint32_t n, bool dead);
    bool LoadBits(uint32_t page);
    bool SaveBits(uint32_t page);
    int64_t Where(uint32_t id);                                           // its place in the order, -1
    bool Record(uint32_t place, Memory* out, uint32_t* size = nullptr);
    bool Lay(const Memory& m, uint32_t place, uint16_t* size);
    bool Wipe(int64_t n);
    bool Note(const Memory& m, uint32_t place, uint16_t size);            // everything but the text itself
    bool Make(uint32_t first, int count);                                 // a run from records
    bool Join(int at);                                                    // kWay runs to one
    bool Weigh(uint32_t n, const parts::Units& q, Sens most, Hit* out, int capacity, int* have, Memory* m, parts::Units* u);
    bool Offer(uint32_t n, int shared, Sens most, Hit* out, int capacity, int* have);
    bool SaveState();
    bool OpenLog(bool make);
    bool Empty();

    Disk* disk_ = nullptr;
    Random random_ = nullptr;
    uint8_t key_[32], own_[32];                                           // own_: sealed texts
    void Keys(const uint8_t key[32]);
    uint8_t id_[16];
    State* s_ = nullptr;
    uint32_t gen_ = 0;
    void* log_ = nullptr;
    void* file_ = nullptr; What file_what_ = kNothing; uint32_t file_number_ = 0;
    uint8_t* page_ = nullptr; What page_what_ = kNothing; uint32_t page_number_ = 0, page_at_ = 0;
    uint8_t* raw_ = nullptr;
    uint8_t* bits_ = nullptr; int64_t bits_at_ = -1;
    uint32_t old_[kWay * 2]; int old_n_ = 0;                             // runs nobody needs after the next Commit()
    bool bad_ = false, touched_ = false;
};

}  // namespace mind
