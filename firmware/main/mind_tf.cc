#include "mind_tf.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "monocypher.h"

namespace mind {
using namespace parts;
namespace {

constexpr char kMagic[] = "ANETMEM1";
constexpr uint32_t kSector = 512, kLogHead = kSector, kGrow = 64 * 1024;       // each record begins a sector: a write that goes wrong harms no neighbour
constexpr uint32_t Whole(uint32_t n) { return (n + kSector - 1) / kSector * kSector; }
constexpr int kFrame = 4 + 24 + 16;
constexpr uint8_t kText = 'T', kSealedText = 'S';

template <class T> struct Block {
    explicit Block(size_t n = 1) : p(static_cast<T*>(std::calloc(n, sizeof(T)))), size(n * sizeof(T)) {}
    ~Block() { if (p) crypto_wipe(p, size); std::free(p); }
    Block(const Block&) = delete;
    Block& operator=(const Block&) = delete;
    explicit operator bool() const { return p != nullptr; }
    T* operator->() const { return p; }
    T& operator[](size_t i) const { return p[i]; }
    T* p;
    size_t size;
};

}  // namespace

void Archive::Keys(const uint8_t key[32]) {
    crypto_blake2b_keyed(key_, 32, key, 32, reinterpret_cast<const uint8_t*>("anet memory: handed on"), 22);
    crypto_blake2b_keyed(own_, 32, key, 32, reinterpret_cast<const uint8_t*>("anet memory: sealed"), 19);
}

// ---- pages: 24 bytes nonce, 16 bytes tag, 472 bytes; bound to the folder, the file and the place ----------------------------------------------
void Archive::Name(What what, uint32_t number, char out[16]) {
    if (what == kRunFile) std::snprintf(out, 16, "R%07lX", static_cast<unsigned long>(number));
    else std::snprintf(out, 16, "%s", what == kMeta ? "META" : "DEAD");
}

void* Archive::File(What what, uint32_t number, bool make) {
    if (file_ && file_what_ == what && file_number_ == number) return file_;
    if (file_) { disk_->Close(file_); file_ = nullptr; }
    char name[16];
    Name(what, number, name);
    file_ = disk_->Open(name, make);
    file_what_ = what;
    file_number_ = number;
    return file_;
}

static void Bind(uint8_t ad[28], const uint8_t id[16], uint8_t what, uint32_t number, uint32_t page) {
    std::memcpy(ad, id, 16);
    Put32(ad + 16, what);
    Put32(ad + 20, number);
    Put32(ad + 24, page);
}

bool Archive::ReadPage(void* file, What what, uint32_t number, uint32_t page, uint8_t* to) {
    uint8_t ad[28];
    if (!file || !disk_->Read(file, page * kPage, raw_, kPage)) return false;
    Bind(ad, id_, what, number, page);
    return crypto_aead_unlock(to, raw_ + 24, key_, raw_, ad, sizeof(ad), raw_ + 40, kRoom) == 0;
}

bool Archive::LoadPage(What what, uint32_t number, uint32_t page) {
    if (page_what_ == what && page_number_ == number && page_at_ == page) return true;
    page_what_ = kNothing;
    if (!ReadPage(File(what, number, false), what, number, page, page_)) { bad_ = true; return false; }
    page_what_ = what;
    page_number_ = number;
    page_at_ = page;
    return true;
}

bool Archive::SavePage(What what, uint32_t number, uint32_t page, const uint8_t* plain, void* file) {
    uint8_t ad[28];
    if (page_what_ == what && page_number_ == number && page_at_ == page) page_what_ = kNothing;
    random_(raw_, 24);
    Bind(ad, id_, what, number, page);
    crypto_aead_lock(raw_ + 40, raw_ + 24, key_, raw_, ad, sizeof(ad), plain, kRoom);
    if (!file) file = File(what, number, true);
    return file && disk_->Write(file, page * kPage, raw_, kPage);
}

// ---- what is known of each record -------------------------------------------------------------------------------------------------------------
bool Archive::Entry_(uint32_t n, Entry* out) {
    if (n >= s_->records) return false;
    const uint32_t full = s_->records - s_->tail_n;
    if (n >= full) { *out = s_->tail[n - full]; return true; }
    if (!LoadPage(kMeta, 0, n / kPerPage)) return false;
    std::memcpy(out, page_ + n % kPerPage * sizeof(Entry), sizeof(Entry));
    return true;
}

// The bits are not secret, but a page that was half written has to be noticed: 504 bytes of bits, then a check sum.
static void Sum(const uint8_t key[32], const uint8_t* bits, uint32_t page, uint8_t out[8]) {
    crypto_blake2b_ctx c;
    uint8_t n[4];
    Put32(n, page);
    crypto_blake2b_keyed_init(&c, 8, key, 32);
    crypto_blake2b_update(&c, n, 4);
    crypto_blake2b_update(&c, bits, 504);
    crypto_blake2b_final(&c, out);
}

// Each page of bits is there twice, written one after the other: one of them is always whole.
bool Archive::LoadBits(uint32_t page) {
    if (bits_at_ == static_cast<int64_t>(page)) return true;
    bits_at_ = -1;
    void* f = File(kDead, 0, false);
    for (int copy = 0; f && copy < 2; ++copy) {
        uint8_t sum[8];
        if (!disk_->Read(f, (2 * page + copy) * kPage, bits_, kPage)) continue;
        Sum(key_, bits_, page, sum);
        if (std::memcmp(sum, bits_ + 504, 8)) continue;
        bits_at_ = page;
        return true;
    }
    bad_ = true;
    return false;
}
bool Archive::SaveBits(uint32_t page) {
    Sum(key_, bits_, page, bits_ + 504);
    void* f = File(kDead, 0, true);
    bits_at_ = page;
    touched_ = true;
    return f && disk_->Write(f, 2 * page * kPage, bits_, kPage) && disk_->Flush(f) && disk_->Write(f, (2 * page + 1) * kPage, bits_, kPage);
}
bool Archive::Dead(uint32_t n) { return !LoadBits(n / kDeadBits) || (bits_[n % kDeadBits >> 3] >> (n % kDeadBits & 7) & 1); }
bool Archive::Mark(uint32_t n, bool dead) {
    if (!LoadBits(n / kDeadBits)) return false;
    const uint32_t bit = n % kDeadBits;
    if ((bits_[bit >> 3] >> (bit & 7) & 1) == dead) return true;
    bits_[bit >> 3] ^= 1 << (bit & 7);
    return SaveBits(n / kDeadBits);
}

int64_t Archive::Where(uint32_t id) {
    uint32_t lo = 0, hi = s_->records;
    Entry e;
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (!Entry_(mid, &e)) return -1;
        if (e.id == id) return mid;
        if (e.id < id) lo = mid + 1; else hi = mid;
    }
    return -1;
}

// ---- the records ------------------------------------------------------------------------------------------------------------------------------
bool Archive::Record(uint32_t place, Memory* out, uint32_t* size) {
    struct Room { uint8_t h[kFrame], ad[20], sealed[kMostPlain], plain[kMostPlain]; };
    Block<Room> r;
    if (!r || !disk_->Read(log_, place, r->h, kFrame) || r->h[0] != 0xA1) return false;
    const uint32_t n = Get16(r->h + 2);
    if (n < static_cast<uint32_t>(kFixed) || n > static_cast<uint32_t>(kMostPlain)) return false;
    if (size) *size = n;
    if ((r->h[1] != kText && r->h[1] != kSealedText) || !disk_->Read(log_, place + kFrame, r->sealed, n)) return false;
    std::memcpy(r->ad, id_, 16);
    Put32(r->ad + 16, place);
    if (crypto_aead_unlock(r->plain, r->h + 28, r->h[1] == kSealedText ? own_ : key_, r->h + 4, r->ad, sizeof(r->ad), r->sealed, n) || !Unpack(r->plain, n, out)) return false;
    out->place = place;
    return true;
}

bool Archive::At(uint32_t place, Memory* out) {
    if (place < kLogHead || place >= s_->log_end) return false;
    if (!Record(place, out)) return false;
    return !out->gone;
}

bool Archive::Get(uint32_t id, Memory* out) {
    const int64_t n = Where(id);
    Entry e;
    return n >= 0 && !Dead(n) && Entry_(n, &e) && At(e.place, out);
}

// Seals a record for one place in LOG: whole sectors.
bool Archive::Lay(const Memory& m, uint32_t place, uint16_t* size) {
    struct Room { uint8_t plain[kMostPlain], out[Whole(kFrame + kMostPlain)], ad[20]; };
    Block<Room> r;
    if (!r) return false;
    const int n = Pack(m, r->plain);
    std::memcpy(r->ad, id_, 16);
    Put32(r->ad + 16, place);
    const bool own = m.sens == Sens::kSealed && !m.gone;
    r->out[0] = 0xA1; r->out[1] = own ? kSealedText : kText;
    Put16(r->out + 2, n);
    random_(r->out + 4, 24);
    crypto_aead_lock(r->out + kFrame, r->out + 28, own ? own_ : key_, r->out + 4, r->ad, sizeof(r->ad), r->plain, n);
    *size = n;
    return disk_->Write(log_, place, r->out, Whole(kFrame + n));
}

// What is forgotten goes from the card, and with it the older ones it stood for. A record without text stays in its place, so that LOG alone still
// tells which one replaced which.
bool Archive::Wipe(int64_t n) {
    Block<Memory> m;
    Block<uint8_t> zero(kSector);
    if (!m || !zero) return false;
    while (n >= 0) {
        Entry e;
        if (!Entry_(n, &e)) return false;
        if (!Record(e.place, m.p) || m->gone) return true;                     // done before
        Block<Memory> t;
        if (!t) return false;
        t->id = m->id; t->at = m->at; t->replaces = m->replaces; t->gone = true;
        const uint32_t was = Whole(kFrame + e.size);
        uint16_t size;
        if (!Lay(*t.p, e.place, &size)) return false;
        for (uint32_t at = Whole(kFrame + size); at < was; at += kSector) if (!disk_->Write(log_, e.place + at, zero.p, kSector)) return false;
        n = m->replaces && m->replaces < m->id ? Where(m->replaces) : -1;
        if (bad_) return false;
    }
    return true;
}

bool Archive::Note(const Memory& m, uint32_t place, uint16_t size) {
    // What this one stands for is over; what is forgotten goes from the card as well.
    const uint32_t n = s_->records;
    if (n % kDeadBits == 0) {
        std::memset(bits_, 0, kPage);
        if (!SaveBits(n / kDeadBits)) return false;
    }
    if (m.replaces && m.replaces < m.id) {
        const int64_t old = Where(m.replaces);
        if (bad_) return false;
        if (old >= 0) {
            const bool was = Dead(old);
            if (bad_) return false;
            if (!was) { if (!Mark(old, true)) return false; --s_->living; }
            if (m.gone && !Wipe(old)) return false;
        }
    }
    Block<Units> u;
    if (!u) return false;
    const bool sealed = m.sens == Sens::kSealed;
    s_->sealed += sealed && !m.gone;
    Take(m.text, u.p); Take(m.why, u.p); Take(m.topic, u.p);
    if (s_->tail_n == kPerPage) {
        Block<uint8_t> p(kRoom);
        if (!p) return false;
        std::memcpy(p.p, s_->tail, sizeof(s_->tail));
        if (!SavePage(kMeta, 0, n / kPerPage - 1, p.p)) return false;
        s_->tail_n = 0;
        touched_ = true;
    }
    s_->tail[s_->tail_n++] = {m.id, m.at, place, size, m.topic[0] && !sealed ? TopicHash(m.topic) : static_cast<uint16_t>(0), static_cast<uint8_t>(m.kind), static_cast<uint8_t>(m.sens), static_cast<uint8_t>(std::min(u->n, 255)), 0};
    ++s_->records;
    s_->last = m.id;
    // The bit may be left from a write that no STATE named; and what is marked here and not named is marked again when it is copied again.
    if (!Mark(n, m.gone)) return false;
    if (m.gone) return true;
    ++s_->living;
    s_->newest = std::max(s_->newest, m.at);
    return true;
}

bool Archive::Append(const Memory& m) {
    if (!Ready() || bad_ || m.id <= s_->last) return false;
    const uint32_t place = s_->log_end;
    if (place > 0x7FF00000u) return false;
    // Room is taken in large steps, so that the table of the file system changes rarely.
    constexpr uint32_t kMost = Whole(kFrame + kMostPlain);
    if (place / kGrow != (place + kMost) / kGrow || place == kLogHead) {
        const uint8_t zero = 0;
        if (!disk_->Write(log_, ((place + kMost) / kGrow + 1) * kGrow - 1, &zero, 1)) return false;
    }
    uint16_t size;
    if (!Lay(m, place, &size)) return false;
    s_->log_end = place + Whole(kFrame + size);
    return Note(m, place, size);
}

// ---- STATE ------------------------------------------------------------------------------------------------------------------------------------
// [magic 8][folder 16][generation 4][size 4][nonce 24][tag 16][sealed]
bool Archive::SaveState() {
    constexpr int kHead = 72;
    Block<uint8_t> b(kHead + sizeof(State));
    if (!b) return false;
    std::memcpy(b.p, kMagic, 8);
    std::memcpy(b.p + 8, id_, 16);
    Put32(b.p + 24, gen_ + 1);
    Put32(b.p + 28, sizeof(State));
    random_(b.p + 32, 24);
    crypto_aead_lock(b.p + kHead, b.p + 56, key_, b.p + 32, b.p, 32, reinterpret_cast<const uint8_t*>(s_), sizeof(State));
    void* f = disk_->Open((gen_ + 1) & 1 ? "STATE.A" : "STATE.B", true);
    const bool ok = f && disk_->Write(f, 0, b.p, b.size) && disk_->Flush(f);
    if (f) disk_->Close(f);
    if (ok) ++gen_;
    return ok;
}

bool Archive::Commit() {
    if (!Ready() || bad_) return false;
    if (!disk_->Flush(log_)) return false;
    if (touched_ && file_ && !disk_->Flush(file_)) return false;
    if (!SaveState()) return false;
    touched_ = false;
    for (int i = 0; i < old_n_; ++i) {
        char name[16];
        Name(kRunFile, old_[i], name);
        if (file_what_ == kRunFile && file_number_ == old_[i] && file_) { disk_->Close(file_); file_ = nullptr; }
        disk_->Remove(name);
    }
    old_n_ = 0;
    return true;
}

// No record behind the head. The head is on the card before the first record is written.
bool Archive::Empty() {
    if (!disk_->Read(log_, kLogHead, raw_, kPage)) return true;
    for (int i = 0; i < kPage; ++i) if (raw_[i]) return false;
    return true;
}

bool Archive::OpenLog(bool make) {
    log_ = disk_->Open("LOG", make);
    return log_ != nullptr;
}

Archive::Found Archive::Open(Disk* disk, const uint8_t key[32], Random random) {
    Close();
    disk_ = disk;
    random_ = random;
    Keys(key);
    page_ = static_cast<uint8_t*>(std::malloc(kPage));
    bits_ = static_cast<uint8_t*>(std::malloc(kPage));
    raw_ = static_cast<uint8_t*>(std::malloc(kPage));
    s_ = static_cast<State*>(std::calloc(1, sizeof(State)));
    if (!page_ || !bits_ || !raw_ || !s_) { Close(); return Found::kNoMemory; }
    uint8_t h[32];
    if (!OpenLog(false)) { Close(); return Found::kNone; }
    const bool head = disk_->Read(log_, 0, h, sizeof(h)) && !std::memcmp(h, kMagic, 8);
    if (!head && Empty()) { Close(); return Found::kNone; }       // a folder that was never finished
    if (head) std::memcpy(id_, h + 8, 16);
    // The newer of the two that is whole.
    constexpr int kHead = 72;
    bool any = false;
    {
        Block<uint8_t> b(kHead + sizeof(State));
        Block<State> t;
        if (!b || !t) { Close(); return Found::kNoMemory; }
        for (const char* name : {"STATE.A", "STATE.B"}) {
            void* f = disk_->Open(name, false);
            if (!f) continue;
            const bool ok = disk_->Read(f, 0, b.p, b.size);
            disk_->Close(f);
            if (!ok || std::memcmp(b.p, kMagic, 8) || Get32(b.p + 28) != sizeof(State)) continue;
            if (crypto_aead_unlock(reinterpret_cast<uint8_t*>(t.p), b.p + 56, key_, b.p + 32, b.p, 32, b.p + kHead, sizeof(State))) continue;
            if (!head || std::memcmp(b.p + 8, id_, 16)) {
                // The head of LOG is damaged, or this STATE is of another folder: the first record tells.
                uint8_t was[16];
                std::memcpy(was, id_, 16);
                std::memcpy(id_, b.p + 8, 16);
                Block<Memory> first;
                if (!first || !Record(kLogHead, first.p)) { std::memcpy(id_, was, 16); continue; }
                std::memcpy(h, kMagic, 8);
                std::memcpy(h + 8, id_, 16);
                std::memset(raw_, 0, kPage);
                std::memcpy(raw_, h, 24);
                if (!disk_->Write(log_, 0, raw_, kPage) || !disk_->Flush(log_)) continue;
            }
            if (!any || static_cast<int32_t>(Get32(b.p + 24) - gen_) > 0) { *s_ = *t.p; gen_ = Get32(b.p + 24); }
            any = true;
        }
    }
    if (any) {
        // A bit may be ahead of STATE: the living are counted, not believed.
        uint32_t dead = 0;
        for (uint32_t n = 0; n < s_->records; ++n) dead += Dead(n);
        if (bad_) return Found::kDamaged;
        s_->living = s_->records - dead;
        return Found::kOk;
    }
    // No STATE can be opened: with the right key the records can.
    Memory* m = static_cast<Memory*>(std::malloc(sizeof(Memory)));
    const bool mine = m && Record(kLogHead, m);
    std::free(m);
    if (!mine) { Close(); return Found::kOtherKey; }
    bad_ = true;
    return Found::kDamaged;
}

bool Archive::Create(Disk* disk, const uint8_t key[32], Random random) {
    Close();
    disk_ = disk;
    random_ = random;
    Keys(key);
    page_ = static_cast<uint8_t*>(std::malloc(kPage));
    bits_ = static_cast<uint8_t*>(std::malloc(kPage));
    raw_ = static_cast<uint8_t*>(std::malloc(kPage));
    s_ = static_cast<State*>(std::calloc(1, sizeof(State)));
    if (!page_ || !bits_ || !raw_ || !s_) { Close(); return false; }
    // Never over a folder that holds something.
    if (OpenLog(false)) {
        const bool head = disk_->Read(log_, 0, page_, kPage) && !std::memcmp(page_, kMagic, 8);
        if (head || !Empty()) { Close(); return false; }
        disk_->Close(log_);
        log_ = nullptr;
    }
    random_(id_, 16);
    s_->log_end = kLogHead;
    s_->next_run = 1;
    Block<uint8_t> h(kLogHead);
    if (!h) { Close(); return false; }
    std::memcpy(h.p, kMagic, 8);
    std::memcpy(h.p + 8, id_, 16);
    // STATE first: a head without a STATE would look like the folder of somebody else.
    gen_ = 0;
    if (!SaveState() || !SaveState() || !OpenLog(true) || !disk_->Write(log_, 0, h.p, h.size) || !disk_->Flush(log_)) { Close(); return false; }
    return true;
}

void Archive::Close() {
    if (file_) disk_->Close(file_);
    if (log_) disk_->Close(log_);
    file_ = log_ = nullptr;
    if (s_) crypto_wipe(s_, sizeof(State));
    if (page_) crypto_wipe(page_, kPage);
    std::free(s_); std::free(page_); std::free(bits_); std::free(raw_);
    s_ = nullptr; page_ = bits_ = raw_ = nullptr;
    bits_at_ = -1;
    crypto_wipe(key_, sizeof(key_));
    crypto_wipe(own_, sizeof(own_));
    crypto_wipe(id_, sizeof(id_));
    file_what_ = page_what_ = kNothing;
    gen_ = 0;
    old_n_ = 0;
    bad_ = touched_ = false;
}

// Reads LOG from its beginning and makes the rest anew. The files get new contents only under new names or behind the count of STATE.
bool Archive::Rebuild() {
    if (!s_) return false;
    const uint32_t end = s_->log_end > kLogHead ? s_->log_end : 0xFFFFFFFFu;      // unknown: as far as records can be read
    Block<State> kept;
    if (!kept) return false;
    *kept.p = *s_;
    const State& old = *kept.p;
    bad_ = false;
    page_what_ = kNothing;
    std::memset(static_cast<void*>(s_), 0, sizeof(State));
    s_->next_run = old.next_run + 1000;                       // no name is used again
    s_->log_end = kLogHead;
    Block<Memory> m;
    if (!m) { bad_ = true; return false; }
    uint32_t at = kLogHead;
    bits_at_ = -1;
    Block<uint8_t> probe(kSector);
    if (!probe) { bad_ = true; return false; }
    while (at < end) {
        uint32_t size = 0;
        // A sector that begins no record: the empty rest of one, or damage. Those behind it are read all the same.
        if (!Record(at, m.p, &size)) {
            if (!disk_->Read(log_, at, probe.p, kSector)) break;
            at += kSector;
            continue;
        }
        const uint32_t next = at + Whole(kFrame + size);
        s_->log_end = next;
        if (m->id > s_->last && !Note(*m.p, at, size)) { bad_ = true; return false; }
        at = next;
    }
    if (end != 0xFFFFFFFFu) s_->log_end = std::max(s_->log_end, end);
    for (int i = 0; i < old.runs_n && old_n_ < static_cast<int>(sizeof(old_) / 4); ++i) old_[old_n_++] = old.runs[i].number;
    if (!Commit()) return false;
    while (Tend()) {}
    return !bad_;
}

// ---- the sorted index -------------------------------------------------------------------------------------------------------------------------
// Pages of pairs (hash << 16 | record - first), sorted; behind them pages with the first hash of each page.
bool Archive::Make(uint32_t first, int count) {
    int room = 0, have = 0;
    Entry e;
    for (int i = 0; i < count; ++i) { if (!Entry_(first + i, &e)) return false; room += e.units; }
    Block<uint32_t> pair(std::max(room, 1));
    Block<Memory> m;
    Block<Units> u;
    if (!pair || !m || !u) return false;
    for (int i = 0; i < count; ++i) {
        if (!Entry_(first + i, &e)) return false;
        if (Dead(first + i) || e.sens == static_cast<uint8_t>(Sens::kSealed)) continue;
        if (!At(e.place, m.p)) { bad_ = true; return false; }
        u->n = 0;
        Take(m->text, u.p); Take(m->why, u.p); Take(m->topic, u.p);
        for (int k = 0; k < u->n && have < room; ++k) pair[have++] = static_cast<uint32_t>(u->h[k]) << 16 | i;
    }
    std::sort(pair.p, pair.p + have);
    const int pages = (have + kPairs - 1) / kPairs;
    const uint32_t number = s_->next_run++;
    Block<uint8_t> p(kPage);
    if (!p) return false;
    for (int i = 0; i < pages; ++i) {
        std::memset(p.p, 0xFF, kPage);
        std::memcpy(p.p, pair.p + i * kPairs, 4 * std::min(kPairs, have - i * kPairs));
        if (!SavePage(kRunFile, number, i, p.p)) return false;
    }
    for (int i = 0; i * kRoom / 2 < pages; ++i) {
        std::memset(p.p, 0xFF, kPage);
        for (int k = 0; k < kRoom / 2 && i * kRoom / 2 + k < pages; ++k) Put16(p.p + 2 * k, pair[(i * kRoom / 2 + k) * kPairs] >> 16);
        if (!SavePage(kRunFile, number, pages + i, p.p)) return false;
    }
    if (pages && !disk_->Flush(file_)) return false;
    s_->runs[s_->runs_n++] = {number, first, static_cast<uint16_t>(count), static_cast<uint16_t>(pages)};
    s_->indexed = first + count;
    return true;
}

bool Archive::Join(int at) {
    struct In { void* f; int page, pages, i; uint32_t shift; uint32_t pair[kPage / 4]; };
    Block<In> in(kWay);
    Block<uint8_t> p(kPage);
    int most = 0;
    for (int w = 0; w < kWay; ++w) most += s_->runs[at + w].pages;
    Block<uint8_t> fence(2 * (most + 2) + kPage);
    if (!in || !p || !fence) return false;
    const uint32_t number = s_->next_run++, first = s_->runs[at].first;
    char name[16];
    bool ok = true;
    const auto next = [&](int w) {      // the pair this one offers, or the end
        In& r = in[w];
        if (r.i == kPairs) { if (++r.page < r.pages) { ok = ok && ReadPage(r.f, kRunFile, s_->runs[at + w].number, r.page, reinterpret_cast<uint8_t*>(r.pair)); if (!ok) bad_ = true; } r.i = 0; }
        return ok && r.page < r.pages ? r.pair[r.i] : 0xFFFFFFFFu;
    };
    for (int w = 0; w < kWay; ++w) {
        const Run& r = s_->runs[at + w];
        in[w].pages = r.pages;
        in[w].page = -1;
        in[w].i = kPairs;
        in[w].shift = r.first - first;
        if (!r.pages) continue;
        Name(kRunFile, r.number, name);
        in[w].f = disk_->Open(name, false);
        ok = ok && in[w].f;
        if (!in[w].f) bad_ = true;
    }
    Name(kRunFile, number, name);
    void* out = ok ? disk_->Open(name, true) : nullptr;
    ok = ok && out;
    auto* to = reinterpret_cast<uint32_t*>(p.p);
    int have = 0, pages = 0, count = 0;
    for (int w = 0; w < kWay; ++w) count += s_->runs[at + w].count;
    while (ok) {
        int best = -1;
        uint32_t least = 0xFFFFFFFFu;
        for (int w = 0; w < kWay; ++w) {
            const uint32_t v = next(w);
            if (v == 0xFFFFFFFFu) continue;
            const uint32_t moved = v + in[w].shift;            // the lower half has room: at most 2048 records
            if (best < 0 || moved < least) { best = w; least = moved; }
        }
        if (!ok || (best < 0 && !have)) break;
        if (best >= 0) { ++in[best].i; to[have++] = least; }
        if (have == kPairs || best < 0) {
            for (int i = have; i < kPairs; ++i) to[i] = 0xFFFFFFFFu;
            Put16(fence.p + 2 * pages, to[0] >> 16);
            ok = SavePage(kRunFile, number, pages++, p.p, out);
            have = 0;
        }
    }
    for (int i = 0; ok && i * kRoom / 2 < pages; ++i) {
        std::memset(p.p, 0xFF, kPage);
        std::memcpy(p.p, fence.p + i * kRoom, std::min(kRoom, 2 * (pages - i * kRoom / 2)));
        ok = SavePage(kRunFile, number, pages + i, p.p, out);
    }
    ok = ok && disk_->Flush(out);
    if (out) disk_->Close(out);
    for (int w = 0; w < kWay; ++w) if (in[w].f) disk_->Close(in[w].f);
    if (!ok) return false;
    for (int w = 0; w < kWay; ++w) old_[old_n_++] = s_->runs[at + w].number;
    s_->runs[at] = {number, first, static_cast<uint16_t>(count), static_cast<uint16_t>(pages)};
    std::memmove(s_->runs + at + 1, s_->runs + at + kWay, sizeof(Run) * (s_->runs_n - at - kWay));
    s_->runs_n -= kWay - 1;
    return true;
}

bool Archive::Tend() {
    if (!Ready() || bad_ || old_n_) return false;
    const int n = s_->runs_n;
    if (n >= kWay && s_->runs[n - 1].count < kLargest) {
        bool same = true;
        for (int w = 1; w < kWay; ++w) same = same && s_->runs[n - 1 - w].count == s_->runs[n - 1].count;
        if (same) return Join(n - kWay) && Commit();
    }
    if (s_->records - s_->indexed < static_cast<uint32_t>(kStep) || n >= kRuns) return false;
    Block<State> was;
    if (!was) return false;
    *was.p = *s_;
    if (Make(s_->indexed, kStep)) return Commit();
    const bool ok = bad_;
    *s_ = *was.p;                                                // not enough memory just now: the search reads those records one by one
    bad_ = ok;
    return false;
}

// ---- searching --------------------------------------------------------------------------------------------------------------------------------
bool Archive::Offer(uint32_t n, int shared, Sens most, Hit* out, int capacity, int* have) {
    // Not even with the shortest text could it come in.
    if (*have == capacity && Score(shared, 0) < out[capacity - 1].score) return true;
    if (Dead(n)) return !bad_;
    Entry e;
    if (!Entry_(n, &e)) return false;
    if (e.sens > static_cast<uint8_t>(most)) return true;
    const int score = Score(shared, e.units);
    int at = *have;
    while (at > 0 && (out[at - 1].score < score || (out[at - 1].score == score && out[at - 1].id < e.id))) --at;
    if (at >= capacity) return true;
    const int last = std::min(*have, capacity - 1);
    for (int i = last; i > at; --i) out[i] = out[i - 1];
    out[at] = {score, shared, e.id, e.place};
    *have = last + 1;
    return true;
}

// One record, read and compared.
bool Archive::Weigh(uint32_t n, const Units& q, Sens most, Hit* out, int capacity, int* have, Memory* m, Units* u) {
    Entry e;
    if (Dead(n)) return !bad_;
    if (!Entry_(n, &e)) return false;
    if (e.sens > static_cast<uint8_t>(most)) return true;
    if (!At(e.place, m)) { bad_ = true; return false; }
    u->n = 0;
    Take(m->text, u); Take(m->why, u); Take(m->topic, u);
    const int shared = Shared(q, *u);
    return !shared || Offer(n, shared, most, out, capacity, have);
}

int Archive::Find(const Units& q, Sens most, Hit* out, int capacity) {
    if (!Ready() || bad_ || !q.n) return 0;
    Block<uint8_t> count(kLargest);
    int most_pages = 0;
    for (int r = 0; r < s_->runs_n; ++r) most_pages = std::max<int>(most_pages, s_->runs[r].pages);
    Block<uint16_t> fence(most_pages + 1), h(kUnits);
    if (!count || !fence || !h) return 0;
    int have = 0;
    std::memcpy(h.p, q.h, 2 * q.n);
    std::sort(h.p, h.p + q.n);
    // The newest are read one by one, then the runs, the newest first: good matches early save work later.
    {
        Block<Memory> m;
        Block<Units> u;
        if (!m || !u) return 0;
        for (uint32_t n = s_->records; n-- > s_->indexed;) {
            Entry e;
            if (!Entry_(n, &e)) return 0;
            if (e.sens != static_cast<uint8_t>(Sens::kSealed) && !Weigh(n, q, most, out, capacity, &have, m.p, u.p)) return 0;
        }
        if (most == Sens::kSealed && s_->sealed) for (uint32_t n = s_->records; n-- > 0;) {
            Entry e;
            if (!Entry_(n, &e)) return 0;
            if (e.sens == static_cast<uint8_t>(Sens::kSealed) && !Weigh(n, q, most, out, capacity, &have, m.p, u.p)) return 0;
        }
    }
    for (int r = s_->runs_n; r-- > 0;) {
        const Run run = s_->runs[r];
        if (!run.pages) continue;
        for (int i = 0; i * kRoom / 2 < run.pages; ++i) {
            if (!LoadPage(kRunFile, run.number, run.pages + i)) return 0;
            for (int k = 0; k < kRoom / 2 && i * kRoom / 2 + k < run.pages; ++k) fence[i * kRoom / 2 + k] = Get16(page_ + 2 * k);
        }
        std::memset(count.p, 0, kLargest);
        int highest = 0;
        for (int i = 0; i < q.n; ++i) {
            // Pairs with this hash may begin in the page before the first one that starts with it.
            int page = static_cast<int>(std::lower_bound(fence.p, fence.p + run.pages, h[i]) - fence.p);
            if (page > 0) --page;
            for (; page < run.pages && fence[page] <= h[i]; ++page) {
                if (!LoadPage(kRunFile, run.number, page)) return 0;
                const auto* pair = reinterpret_cast<const uint32_t*>(page_);
                const uint32_t* p = std::lower_bound(pair, pair + kPairs, static_cast<uint32_t>(h[i]) << 16);
                for (; p < pair + kPairs && *p >> 16 == h[i] && *p != 0xFFFFFFFFu; ++p) { uint8_t& c = count[*p & (kLargest - 1)]; if (c < 255) ++c; highest = std::max<int>(highest, c); }
            }
        }
        for (int c = highest; c > 0; --c) {
            if (have == capacity && Score(c, 0) < out[capacity - 1].score) break;
            for (int i = run.count; i-- > 0;) if (count[i] == c && !Offer(run.first + i, c, most, out, capacity, &have)) return 0;
        }
    }
    return have;
}

bool Archive::Metas(bool (*sink)(const Meta&, void*), void* arg) {
    if (!Ready() || bad_) return false;
    for (uint32_t n = 0; n < s_->records; ++n) {
        if (Dead(n)) { if (bad_) return false; continue; }
        Entry e;
        if (!Entry_(n, &e)) return false;
        if (!sink({e.id, e.at, e.place, e.topic, static_cast<Kind>(e.kind), static_cast<Sens>(e.sens)}, arg)) return true;
    }
    return true;
}

}  // namespace mind
