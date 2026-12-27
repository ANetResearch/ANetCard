// The power goes at random moments while the real store code writes through the real FatFs of ESP-IDF onto flash that is erased and written in blocks of 4 KB.
// Three users: the memory (mind_core.cc as it is), a list of contacts, a conversation that is added to. What was confirmed must be there after the next start.
//   test_flash plain|safe  old|new  ROUNDS      plain: as ESP-IDF writes; old: the list as release 0.6.2 writes it
// Not in this model: the wear levelling below the volume.
#include "fat_files.h"
#include <map>
#include <memory>
#include <random>
#include "ff.h"
#include "diskio.h"
#include "../../firmware/main/mind_core.h"
#include "../../firmware/main/safe_block.h"
static std::mt19937 rng(11); constexpr uint32_t B = 4096, kVolume = 160, kSpare = 32;
struct Chip : SafeBlock::Flash {
    std::vector<uint8_t> spare = std::vector<uint8_t>(kSpare * B, 0xFF), vol = std::vector<uint8_t>(kVolume * B, 0xFF); long ops = 0, cut = -1; bool off = false;
    bool Go(std::vector<uint8_t>& m, uint32_t at, const uint8_t* f, uint32_t n) {
        if (off) return false;
        const bool last = ++ops == cut; const uint32_t to = last ? rng() % (n + 1) : n;
        if (!last) { if (!f) std::memset(&m[at], 0xFF, n); else for (uint32_t i = 0; i < n; ++i) m[at + i] &= f[i]; return true; }
        for (uint32_t i = 0; i < n; ++i) if (!f) { if (i < to) m[at + i] = 0xFF; else if (last) m[at + i] |= rng(); } else if (i < to) m[at + i] &= f[i]; else if (last && i == to) m[at + i] &= f[i] | rng();
        if (last) off = true;
        return !last;
    }
    bool SpareRead(uint32_t at, void* to, uint32_t n) override { if (off) return false; std::memcpy(to, &spare[at], n); return true; }
    bool SpareWrite(uint32_t at, const void* f, uint32_t n) override { return Go(spare, at, static_cast<const uint8_t*>(f), n); }
    bool SpareErase(uint32_t b) override { return Go(spare, b * B, nullptr, B); }
    bool Read(uint32_t b, uint32_t at, void* to, uint32_t n) override { if (off) return false; std::memcpy(to, &vol[b * B + at], n); return true; }
    bool Rewrite(uint32_t b, const void* f) override { return Go(vol, b * B, nullptr, B) && Go(vol, b * B, static_cast<const uint8_t*>(f), B); }
    bool Copy(uint32_t b, uint32_t at) override { std::vector<uint8_t> c(spare.begin() + at, spare.begin() + at + B); return Rewrite(b, c.data()); }
};
static Chip* chip; static SafeBlock* safe; static FATFS* fs; static long writes = 0;
extern "C" {
DSTATUS ff_disk_initialize(BYTE) { return 0; } DSTATUS ff_disk_status(BYTE) { return 0; }
DRESULT ff_disk_read(BYTE, BYTE* p, DWORD s, UINT n) { for (UINT i = 0; i < n; ++i) if (!chip->Read(s + i, 0, p + i * B, B)) return RES_ERROR; return RES_OK; }
DRESULT ff_disk_write(BYTE, const BYTE* p, DWORD s, UINT n) { for (UINT i = 0; i < n; ++i) { ++writes; if (!(safe && n == 1 ? safe->Write(s + i, p + i * B) : chip->Rewrite(s + i, p + i * B))) return RES_ERROR; } return RES_OK; }
DRESULT ff_disk_ioctl(BYTE, BYTE c, void* p) { if (c == CTRL_SYNC) return RES_OK; if (c == GET_SECTOR_COUNT) { *static_cast<LBA_t*>(p) = kVolume; return RES_OK; } if (c == GET_SECTOR_SIZE) { *static_cast<WORD*>(p) = B; return RES_OK; } if (c == GET_BLOCK_SIZE) { *static_cast<DWORD*>(p) = 1; return RES_OK; } return RES_PARERR; }
PARTITION VolToPart[FF_VOLUMES] = {{0, 0}, {1, 0}};
DWORD get_fattime() { return 0x5A000000; } void* ff_memalloc(size_t n) { return std::malloc(n); } void ff_memfree(void* p) { std::free(p); }
int ff_mutex_create(int) { return 1; } void ff_mutex_delete(int) {} int ff_mutex_take(int) { return 1; } void ff_mutex_give(int) {}
}
#undef fileno
static FIL* last = nullptr; static bool failed = false;
FILE* fat_fopen(const char* path, const char* mode) {
    auto* f = new FIL{}; const bool plus = std::strchr(mode, '+'); BYTE m = *mode == 'r' ? FA_READ | (plus ? FA_WRITE : 0) : *mode == 'w' ? FA_CREATE_ALWAYS | FA_WRITE | FA_READ : FA_OPEN_APPEND | FA_WRITE | FA_READ;
    if (f_open(f, path, m) != FR_OK) { delete f; return nullptr; }
    cookie_io_functions_t io{};
    io.read = [](void* c, char* b, size_t n) -> ssize_t { UINT k; return f_read(static_cast<FIL*>(c), b, n, &k) == FR_OK ? k : -1; };
    io.write = [](void* c, const char* b, size_t n) -> ssize_t { UINT k; if (f_write(static_cast<FIL*>(c), b, n, &k) == FR_OK && k == n) return k; failed = true; return 0; };
    io.seek = [](void* c, off64_t* o, int w) { auto* f = static_cast<FIL*>(c); const FSIZE_t at = w == SEEK_SET ? *o : w == SEEK_CUR ? f_tell(f) + *o : f_size(f) + *o; if (f_lseek(f, at) != FR_OK) return -1; *o = f_tell(f); return 0; };
    io.close = [](void* c) { auto* f = static_cast<FIL*>(c); if (last == f) last = nullptr; const bool ok = f_close(f) == FR_OK; delete f; return ok ? 0 : -1; };
    last = f; return fopencookie(f, *mode == 'r' ? (plus ? "r+" : "r") : *mode == 'w' ? "w+" : "a+", io);
}
int fat_rename(const char* a, const char* b) { return f_rename(a, b) == FR_OK ? 0 : -1; }
int fat_unlink(const char* p) { return f_unlink(p) == FR_OK ? 0 : -1; }
int fat_truncate(const char* p, long n) { FIL f; if (f_open(&f, p, FA_WRITE) != FR_OK) return -1; const bool ok = f_lseek(&f, n) == FR_OK && f_truncate(&f) == FR_OK; return f_close(&f) == FR_OK && ok ? 0 : -1; }
int fat_fsync(int) { return !last || f_sync(last) == FR_OK ? 0 : -1; }

struct Contact { char name[172]; uint32_t at; };      // as large as on the card
using List = std::vector<Contact>;
static bool SaveList(const List& l, bool old) {
    if (old) { FILE* f = std::fopen("0:CONTACTS.BIN", "wb"); if (!f) return false; const bool ok = std::fwrite(l.data(), sizeof(Contact), l.size(), f) == l.size(); return !std::fclose(f) && ok; }
    static size_t there = 0; const size_t size = l.size() * sizeof(Contact);
    if (FILE* f = std::fopen("0:CONTACTS.BIN", "rb")) { std::fseek(f, 0, SEEK_END); there = std::ftell(f); std::fclose(f); } else there = 0;
    if (size && size <= 4096 && there == size) { FILE* f = std::fopen("0:CONTACTS.BIN", "r+b"); if (!f) return false; const bool ok = std::fwrite(l.data(), 1, size, f) == size; return !std::fclose(f) && ok; }
    FILE* f = std::fopen("0:CONTACTS.NEW", "wb"); if (!f) return false; const bool ok = std::fwrite(l.data(), sizeof(Contact), l.size(), f) == l.size(); if (std::fclose(f) || !ok) return false;
    unlink("0:CONTACTS.BIN"); return !std::rename("0:CONTACTS.NEW", "0:CONTACTS.BIN");
}
static List LoadList() { FILE* f = std::fopen("0:CONTACTS.BIN", "rb"); if (!f && !std::rename("0:CONTACTS.NEW", "0:CONTACTS.BIN")) f = std::fopen("0:CONTACTS.BIN", "rb"); List l; Contact c; while (f && std::fread(&c, sizeof(c), 1, f) == 1) l.push_back(c); if (f) std::fclose(f); return l; }
static std::string LoadTalk() { FILE* f = std::fopen("0:TALK.MSG", "rb"); std::string s; char b[500]; size_t n; while (f && (n = std::fread(b, 1, sizeof(b), f)) > 0) s.append(b, n); if (f) std::fclose(f); return s; }
static bool Same(const List& a, const List& b) { return a.size() == b.size() && !std::memcmp(a.data(), b.data(), a.size() * sizeof(Contact)); }

int main(int argc, char** argv) {
    const bool use = argc > 1 && !std::strcmp(argv[1], "safe"), old = argc > 2 && !std::strcmp(argv[2], "old"); const int rounds = argc > 3 ? std::atoi(argv[3]) : 300;
    chip = new Chip; if (use) { safe = new SafeBlock; safe->Begin(chip, kSpare, kVolume, 1); }
    std::vector<BYTE> work(B * 2); MKFS_PARM how{FM_ANY | FM_SFD, 1, 0, 0, B}; if (f_mkfs("0:", &how, work.data(), work.size()) != FR_OK) { std::printf("no volume\n"); return 1; }
    if (argc > 4) {      // what one incoming message costs: added to its conversation, the list of contacts written anew
        fs = new FATFS{}; f_mount(fs, "0:", 1); List l(argc > 5 ? std::atoi(argv[5]) : 20); SaveList(l, old);
        for (int n = 0; n < 12; ++n) { const long w = writes; FILE* f = std::fopen("0:TALK.MSG", "ab"); std::string add(700, 'x'); std::fwrite(add.data(), 1, 700, f); std::fclose(f); const long t = writes; SaveList(l, old); if (n > 8) std::printf("message %ld blocks, contacts %ld blocks\n", t - w, writes - t); }
        return 0;
    }
    uint8_t key[32]; for (auto& k : key) k = rng(); auto chance = [](uint8_t* p, size_t n) { while (n--) *p++ = rng(); };
    std::map<uint32_t, std::string> known; List list, list_next; std::string talk, talk_next; int serial = 0, no_mount = 0, no_open = 0, lost_memory = 0, lost_list = 0, lost_talk = 0, whole = 0; long blocks = 0, ops = 0, adds = 0, starts_cut = 0;
    auto fresh = [&] { auto* n = new Chip; delete chip; chip = n; if (safe) { delete safe; safe = new SafeBlock; safe->Begin(chip, kSpare, kVolume, 1); } f_mkfs("0:", &how, work.data(), work.size()); known.clear(); list.clear(); talk.clear(); };
    for (int r = 0; r < rounds; ++r) {
        fs = new FATFS{}; auto* v = new mind::Vault; bool in_list = false, in_talk = false; std::string pending; uint32_t gone = 0; list_next = list; talk_next = talk;
        if (f_mount(fs, "0:", 1) == FR_OK && v->Open("0:MIND.LOG", key, chance)) {
            chip->cut = chip->ops + 1 + rng() % 260;
            while (!chip->off) {
                const int what = rng() % 10;
                if (what < 5) {
                    auto m = std::make_unique<mind::Memory>(); std::memset(m.get(), 0, sizeof(*m)); m->at = 1790000000 + serial; std::snprintf(m->source, sizeof(m->source), "voice C%d", serial % 90);
                    std::snprintf(m->text, sizeof(m->text), "matter%08x supplier%08x number %d", static_cast<unsigned>(rng()), static_cast<unsigned>(rng()), serial++); pending = m->text;
                    const long w = writes, o = chip->ops; if (v->Add(m.get()) == mind::Vault::Added::kFailed) break;
                    known[m->id] = pending; pending.clear(); if (!chip->off) { blocks += writes - w; ops += chip->ops - o; ++adds; }
                } else if (what == 5 && !known.empty()) { auto k = std::next(known.begin(), rng() % known.size()); gone = k->first; if (!v->Forget(gone)) break; known.erase(gone); gone = 0; }
                else if (what == 6 && v->GetStats().gone > 20) { if (!v->Tidy()) break; }
                else if (what < 8) { if (list_next.size() < 40 && rng() % 2) { Contact c{}; std::snprintf(c.name, sizeof(c.name), "%08x", static_cast<unsigned>(rng())); list_next.push_back(c); } else if (!list_next.empty()) list_next[rng() % list_next.size()].at = rng(); in_list = true; if (!SaveList(list_next, old)) break; list = list_next; in_list = false; }
                else { std::string add(300, 0); for (char& c : add) c = rng(); talk_next = talk + add; in_talk = true; FILE* f = std::fopen("0:TALK.MSG", "ab"); if (!f) break; const bool ok = std::fwrite(add.data(), 1, add.size(), f) == add.size(); if (std::fclose(f) || !ok) break; talk = talk_next; in_talk = false; if (talk.size() > 60000) { talk.clear(); talk_next.clear(); in_talk = true; if (unlink("0:TALK.MSG")) break; in_talk = false; } }
            }
        }
        delete v; f_mount(nullptr, "0:", 0); delete fs;
        // The next start; now and then the power goes again while it begins.
        for (int t = 0;; ++t) { chip->off = false; chip->cut = t < 2 && rng() % 3 == 0 ? chip->ops + 1 + rng() % 4 : -1; if (!safe) break; delete safe; safe = new SafeBlock; if (safe->Begin(chip, kSpare, kVolume, 1) != SafeBlock::Start::kFailed) break; if (!chip->off) { std::printf("no start\n"); return 1; } ++starts_cut; }
        chip->cut = -1; chip->off = false;
        fs = new FATFS{}; v = new mind::Vault; bool good = true;
        if (f_mount(fs, "0:", 1) != FR_OK) { ++no_mount; good = false; }
        else {
            if (!v->Open("0:MIND.LOG", key, chance)) { ++no_open; good = false; }
            else {
                std::map<uint32_t, std::string> seen; v->Each([](const mind::Memory& m, void* a) { (*static_cast<std::map<uint32_t, std::string>*>(a))[m.id] = m.text; return true; }, &seen);
                bool all = true; for (auto& [id, t] : known) if (id != gone && (!seen.count(id) || seen[id] != t)) all = false; for (auto& [id, t] : seen) if (!known.count(id) && t != pending) all = false;
                if (!all) { ++lost_memory; good = false; } known = seen;
            }
            const List l = LoadList(); if (!Same(l, list) && !(in_list && Same(l, list_next))) { ++lost_list; good = false; } list = l;
            const std::string t = LoadTalk(); if (t != talk && !(in_talk && (t == talk_next || (t.size() >= talk.size() && talk_next.compare(0, t.size(), t) == 0) || talk.empty()))) { ++lost_talk; good = false; } talk = t;
        }
        delete v; f_mount(nullptr, "0:", 0); delete fs; whole += good; if (!good || known.size() > 250) fresh();
    }
    std::printf("%s, list %s: %d losses of power (%ld more at a start): whole %d · volume gone %d · memory does not open %d · memory incomplete %d · contacts lost %d · conversation lost %d · per memory %.1f blocks, %.1f steps of the flash\n",
        use ? "safe" : "plain", old ? "as in 0.6.2" : "new", rounds, starts_cut, whole, no_mount, no_open, lost_memory, lost_list, lost_talk, double(blocks) / adds, double(ops) / adds);
    return use && !old && whole != rounds;
}
