#include "mind_home.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <new>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "anode.h"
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
constexpr uint32_t kAskAgainMs = 60000, kRestMs = 6000;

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
std::atomic<bool> yielded{false};
std::atomic<bool> claimed{false};
#ifdef ANET_TEST_STORE
bool blocked = false;
#else
constexpr bool blocked = false;
#endif
bool doubted = false;                      // a page could not be read once already; the next time it is not the slot
esp_timer_handle_t rest = nullptr;

// The file system, the driver of the TF card and the ciphers below the archive need about 3 KB of stack, more than the tasks have left that ask.
// So this work runs in a task of its own, for as long as it takes; the one who asks waits. They hold the lock of the store all the while.
constexpr uint32_t kDeepStack = 6144;
uint32_t deep_left = kDeepStack;
template <class F> bool Deep(F f) {
    struct Job { F* f; SemaphoreHandle_t done; } job{&f, xSemaphoreCreateBinary()};
    if (!job.done) return false;
    const bool ok = xTaskCreate([](void* p) {
        auto* j = static_cast<Job*>(p);
        (*j->f)();
        deep_left = std::min<uint32_t>(deep_left, uxTaskGetStackHighWaterMark(nullptr));
        xSemaphoreGive(j->done);
        vTaskDelete(nullptr);
    }, "mind_tf", kDeepStack, &job, uxTaskPriorityGet(nullptr), nullptr) == pdPASS;
    if (ok) xSemaphoreTake(job.done, portMAX_DELAY);
    vSemaphoreDelete(job.done);
    return ok;
}

void Go(Vault* v) {
    v->Detach();
    if (archive) archive->Close();
    if (mounted) hw::StorageUnmount();
    mounted = false;
    claimed = false;
}

// The fetch over the network needs some 36 KB for one to seven seconds, the TF card 14 while it is mounted: never both. Each side raises its flag first and
// then looks at the other one (anode.cc: running, then Claimed), so that they cannot both go on.
bool Claim() {
    claimed = true;
    if (!anode::Busy()) return true;
    claimed = false;
    return false;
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
bool Claimed() { return claimed; }
bool Yielded() { return yielded; }
void Want(bool to) { yielded = to; }
void Yield(Vault* v, bool to) { yielded = to; asked = 0; if (to && v && mounted) Go(v); }
void Retry() { asked = 0; }
Figures Take() { const Figures f = fig; fig = {}; return f; }

static void Arrive(Vault* v, bool (*key)(uint8_t out[32]), Vault::Random random, size_t room, bool damaged);

void Come(Vault* v, bool (*key)(uint8_t out[32]), Vault::Random random) {
    if (v->Attached() && !archive->Damaged()) {
        Awake();
        if (v->FileBytes() <= 2 * kFront) return;
        v->Detach();                       // everything in it is on the TF card: attaching cuts it back to the newest part
        bool ok = false;
        if (Deep([&] { ok = v->Attach(archive); }) && ok) return;
    }
    const bool lost = archive && archive->Ready();          // was attached and failed: look at once whether the card is still there
    const bool damaged = lost && archive->Damaged();
    if (lost) Go(v);
    else if (asked && Ms() - asked < kAskAgainMs) return;
    if (yielded) return;
    if (!Claim()) return;                   // the next use asks again
    asked = Ms();
    // The file system takes about 6 KB while mounted, the archive 3, a search 8 for its moment. A game or a call may need the rest: then the newest part answers.
    const size_t room = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    if (room < 28 * 1024 || heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < 10 * 1024) { std::printf("HC mind tf: no room now, free=%u\n", static_cast<unsigned>(room)); claimed = false; return; }
    if (!Deep([&] { Arrive(v, key, random, room, damaged); })) std::printf("HC mind tf: no room for its task\n");
    if (!mounted) claimed = false;
}

void Arrive(Vault* v, bool (*key)(uint8_t out[32]), Vault::Random random, size_t room, bool damaged) {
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

#ifdef ANET_TEST_STORE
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
    Opens r = Opens::kFailed;
    if (!Claim()) return r;
    Deep([&] {
        if (hw::StorageMount() != ESP_OK) { r = Opens::kNoCard; return; }
        auto* a = new (std::nothrow) Archive;
        if (!a) { hw::StorageUnmount(); return; }
        const auto f = a->Open(&disk, key, random);
        r = f == Archive::Found::kOk || f == Archive::Found::kDamaged ? Opens::kYes : f == Archive::Found::kNone ? Opens::kNoFolder : f == Archive::Found::kOtherKey ? Opens::kOther : Opens::kFailed;
        delete a;
        hw::StorageUnmount();
    });
    claimed = false;
    return r;
}

bool Tend(Vault* v) {
    bool more = false;
    return v->Attached() && Deep([&] { more = archive->Tend(); }) && more;
}
uint32_t StackLeft() { return deep_left; }

bool Idle(Vault* v, bool now) {
    if (!mounted || (!now && Ms() - used < kRestMs)) return false;
    Go(v);
    asked = 0;                             // it is here: the next use may take it again without waiting
    return true;
}

}  // namespace mind::home
