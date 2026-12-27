#include "mind_home.h"

#include <cerrno>
#include <cstdio>
#include <new>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <esp_heap_caps.h>
#include <esp_timer.h>

#include "hw.h"
#include "mind_tf.h"
#include "monocypher.h"
#include "ui.h"

namespace mind::home {
namespace {

#ifdef ANET_TEST_STORE                     // a bench image has a folder of its own and touches nothing else
constexpr const char* kFolders[] = {"/sdcard/MINDTEST"};
#else
constexpr const char* kFolders[] = {"/sdcard/ANET", "/sdcard/ANET/MEMORY"};
#endif
constexpr const char* kFolder = kFolders[sizeof(kFolders) / sizeof(kFolders[0]) - 1];
constexpr uint32_t kAskAgainMs = 60000, kRestMs = 15000;

Figures fig{};
int64_t Us() { return esp_timer_get_time(); }
uint32_t Ms() { return static_cast<uint32_t>(Us() / 1000) | 1; }

class TfDisk : public Disk {
public:
    void* Open(const char* name, bool make) override {
        Path(name);
        const int fd = open(path_, O_RDWR | (make ? O_CREAT : 0), 0666);
        return fd < 0 ? nullptr : reinterpret_cast<void*>(static_cast<intptr_t>(fd + 1));
    }
    bool Read(void* f, uint32_t at, void* to, size_t n) override {
        const int64_t t = Us();
        const bool ok = pread(Fd(f), to, n, at) == static_cast<ssize_t>(n);
        ++fig.reads; fig.read_us += Us() - t;
        return ok;
    }
    bool Write(void* f, uint32_t at, const void* from, size_t n) override {
        const int64_t t = Us();
        const bool ok = pwrite(Fd(f), from, n, at) == static_cast<ssize_t>(n);
        ++fig.writes; fig.write_us += Us() - t;
        return ok;
    }
    bool Flush(void* f) override {
        const int64_t t = Us();
        const bool ok = fsync(Fd(f)) == 0;
        ++fig.flushes; fig.flush_us += Us() - t;
        return ok;
    }
    void Close(void* f) override { close(Fd(f)); }
    void Remove(const char* name) override { Path(name); unlink(path_); }
private:
    static int Fd(void* f) { return static_cast<int>(reinterpret_cast<intptr_t>(f)) - 1; }
    void Path(const char* name) { std::snprintf(path_, sizeof(path_), "%s/%s", kFolder, name); }
    char path_[48];
};

TfDisk disk;
Archive* archive = nullptr;
bool mounted = false;
Tf state = Tf::kUnknown;
uint32_t asked = 0, used = 0;
#ifdef ANET_TEST_BUILD
bool blocked = false;
#else
constexpr bool blocked = false;
#endif
bool doubted = false;                      // a page could not be read once already; the next time it is not the slot
esp_timer_handle_t rest = nullptr;

void Go(Vault* v) {
    v->Detach();
    if (archive) archive->Close();
    if (mounted) hw::StorageUnmount();
    mounted = false;
}

void Awake() {
    used = Ms();
    if (!rest) {
        const esp_timer_create_args_t t = {.callback = [](void*) { ui::PostCommand("mindrest"); }, .arg = nullptr, .dispatch_method = ESP_TIMER_TASK, .name = "mindrest", .skip_unhandled_events = true};
        if (esp_timer_create(&t, &rest) != ESP_OK) return;
    }
    esp_timer_stop(rest);
    esp_timer_start_once(rest, (kRestMs + 500) * 1000ull);
}

}  // namespace

Tf State() { return state; }
void Retry() { asked = 0; }
Figures Take() { const Figures f = fig; fig = {}; return f; }

void Come(Vault* v, bool (*key)(uint8_t out[32]), Vault::Random random) {
    if (v->Attached() && !archive->Damaged()) {
        Awake();
        if (v->FileBytes() <= 2 * kFront) return;
        v->Detach();                       // everything in it is on the TF card: attaching cuts it back to the newest part
        if (v->Attach(archive)) return;
    }
    const bool lost = archive && archive->Ready();          // was attached and failed: look at once whether the card is still there
    const bool damaged = lost && archive->Damaged();
    if (lost) Go(v);
    else if (asked && Ms() - asked < kAskAgainMs) return;
    asked = Ms();
    // The file system takes about 6 KB while mounted, the archive 3, a search 8 for its moment. A game or a call may need the rest: then the newest part answers.
    const size_t room = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    if (room < 28 * 1024 || heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < 10 * 1024) { std::printf("HC mind tf: no room now, free=%u\n", static_cast<unsigned>(room)); return; }
    int64_t t = Us();
    if (blocked || hw::StorageMount() != ESP_OK) { state = Tf::kOut; doubted = false; return; }
    fig.mount_ms = (Us() - t) / 1000;
    mounted = true;
    for (const char* f : kFolders) mkdir(f, 0777);
    if (!archive) archive = new (std::nothrow) Archive;
    uint8_t k[32];
    if (!archive || !key(k)) { Go(v); return; }
    t = Us();
    auto r = archive->Open(&disk, k, random);
    if (r == Archive::Found::kNone) { r = archive->Create(&disk, k, random) ? Archive::Found::kOk : Archive::Found::kNoMemory; if (r != Archive::Found::kOk) state = Tf::kFull; }
    crypto_wipe(k, sizeof(k));
    fig.open_ms = (Us() - t) / 1000;
    if (r == Archive::Found::kDamaged || (r == Archive::Found::kOk && damaged && doubted)) {
        std::printf("HC mind tf: made anew ok=%d\n", archive->Rebuild());
        r = archive->Damaged() ? Archive::Found::kDamaged : Archive::Found::kOk;
        doubted = false;
    } else if (damaged) {
        doubted = true;
    }
    if (r == Archive::Found::kOtherKey) state = Tf::kOther;
    if (r != Archive::Found::kOk) { Go(v); return; }
    t = Us();
    const uint32_t last = archive->Last();
    if (!v->Attach(archive)) { state = archive->Damaged() ? Tf::kOut : v->Behind(*archive) ? Tf::kOld : Tf::kFull; Go(v); return; }
    fig.attach_ms = (Us() - t) / 1000;
    state = Tf::kHere;
    std::printf("HC mind tf: here, living=%d taken=%lu mount=%lums open=%lums attach=%lums heap before=%u after=%u\n", archive->Living(), static_cast<unsigned long>(archive->Last() - last), static_cast<unsigned long>(fig.mount_ms), static_cast<unsigned long>(fig.open_ms), static_cast<unsigned long>(fig.attach_ms), static_cast<unsigned>(room), static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_8BIT)));
    Awake();
}

#ifdef ANET_TEST_BUILD
void Block(Vault* v, bool out) { blocked = out; asked = 0; if (out) { Go(v); state = Tf::kOut; } }
void Wipe(Vault* v) {
    Go(v);
    asked = 0;
#ifdef ANET_TEST_STORE
    if (hw::StorageMount() != ESP_OK) return;
    char path[48];
    for (int i = 0; i < 5000; ++i) {
        DIR* d = opendir(kFolder);
        const dirent* e = d ? readdir(d) : nullptr;
        if (e) std::snprintf(path, sizeof(path), "%s/%.14s", kFolder, e->d_name);
        if (d) closedir(d);
        if (!e || unlink(path) != 0) break;
    }
    std::printf("HC mind wipe folder=%d\n", rmdir(kFolder));
    hw::StorageUnmount();
#endif
}
#endif

Opens Try(Vault* v, const uint8_t key[32], Vault::Random random) {
    Go(v);
    asked = 0;
    if (hw::StorageMount() != ESP_OK) return Opens::kNoCard;
    Opens r = Opens::kFailed;
    if (auto* a = new (std::nothrow) Archive) {
        const auto f = a->Open(&disk, key, random);
        r = f == Archive::Found::kOk || f == Archive::Found::kDamaged ? Opens::kYes : f == Archive::Found::kNone ? Opens::kNoFolder : f == Archive::Found::kOtherKey ? Opens::kOther : Opens::kFailed;
        delete a;
    }
    hw::StorageUnmount();
    return r;
}

bool Tend(Vault* v) { return v->Attached() && archive->Tend(); }

bool Idle(Vault* v, bool now) {
    if (!mounted || (!now && Ms() - used < kRestMs)) return false;
    Go(v);
    asked = 0;                             // it is here: the next use may take it again without waiting
    return true;
}

}  // namespace mind::home
