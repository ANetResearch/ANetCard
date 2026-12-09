#include "tasks.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <nvs.h>

#include "i18n.h"

namespace tasks {
namespace {

constexpr char kNamespace[] = "anetcard";
constexpr char kKey[] = "tasks";
constexpr uint32_t kVersion = 2;

struct Stored {
    uint32_t version;
    uint32_t count;
    Task items[kMaxTasks];
};

Stored store{};
SemaphoreHandle_t mutex = nullptr;
std::atomic<bool> changed{true};

void Lock() {
    if (!mutex) mutex = xSemaphoreCreateMutex();
    xSemaphoreTake(mutex, portMAX_DELAY);
}
void Unlock() { xSemaphoreGive(mutex); }

void Save() {
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) return;
    const size_t bytes = offsetof(Stored, items) + store.count * sizeof(Task);
    nvs_set_blob(handle, kKey, &store, bytes);
    nvs_commit(handle);
    nvs_close(handle);
}

// Newest first by update time; equal times keep their order.
void Sort() {
    std::stable_sort(store.items, store.items + store.count,
                     [](const Task& a, const Task& b) { return a.updated > b.updated; });
}

}  // namespace

void Load() {
    Lock();
    store = {};
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READONLY, &handle) == ESP_OK) {
        size_t bytes = sizeof(store);
        if (nvs_get_blob(handle, kKey, &store, &bytes) != ESP_OK || store.version != kVersion ||
            store.count > kMaxTasks) {
            store = {};
        }
        nvs_close(handle);
    }
    store.version = kVersion;
    changed = true;
    Unlock();
}

int Upsert(const Task& task) {
    Lock();
    int index = -1;
    for (uint32_t i = 0; i < store.count; ++i) {
        if (std::strcmp(store.items[i].id, task.id) == 0) index = static_cast<int>(i);
    }
    if (index < 0) {
        if (store.count == kMaxTasks) --store.count;  // the oldest entry goes
        index = static_cast<int>(store.count++);
    }
    store.items[index] = task;
    if (!store.items[index].updated) store.items[index].updated = static_cast<uint32_t>(time(nullptr));
    Sort();
    Save();
    changed = true;
    const int result = Find(task.id);
    Unlock();
    return result;
}

bool Remove(const char* id) {
    Lock();
    bool removed = false;
    for (uint32_t i = 0; i < store.count; ++i) {
        if (std::strcmp(store.items[i].id, id) == 0) {
            std::memmove(&store.items[i], &store.items[i + 1], (store.count - i - 1) * sizeof(Task));
            --store.count;
            removed = true;
            break;
        }
    }
    if (removed) {
        Save();
        changed = true;
    }
    Unlock();
    return removed;
}

void Clear() {
    Lock();
    store.count = 0;
    Save();
    changed = true;
    Unlock();
}

int Count() { return static_cast<int>(store.count); }

const Task& At(int index) { return store.items[std::clamp(index, 0, kMaxTasks - 1)]; }

int Find(const char* id) {
    for (uint32_t i = 0; i < store.count; ++i) {
        if (std::strcmp(store.items[i].id, id) == 0) return static_cast<int>(i);
    }
    return -1;
}

void MarkRead(const char* id) {
    Lock();
    const int i = Find(id);
    if (i >= 0 && store.items[i].unread) {
        store.items[i].unread = false;
        Save();
        changed = true;
    }
    Unlock();
}

Summary Summarize() {
    Summary s{};
    Lock();
    for (uint32_t i = 0; i < store.count; ++i) {
        const Task& t = store.items[i];
        if (t.status == Status::kWorking) ++s.working;
        if (t.status == Status::kAsk) ++s.ask;
        if (t.status == Status::kDone && t.unread) ++s.done_unread;
        if (t.status == Status::kTodo) {
            ++s.todo;
            if (t.due && !t.fired && (!s.next_due || t.due < s.next_due)) s.next_due = t.due;
            if (t.fired && t.unread) ++s.fired;
        }
    }
    Unlock();
    return s;
}

int Headline() {
    for (uint32_t i = 0; i < store.count; ++i) {
        if (store.items[i].status == Status::kAsk) return static_cast<int>(i);
    }
    for (uint32_t i = 0; i < store.count; ++i) {
        const Task& t = store.items[i];
        if (t.status == Status::kTodo && t.fired && t.unread) return static_cast<int>(i);
    }
    for (uint32_t i = 0; i < store.count; ++i) {
        if (store.items[i].status == Status::kDone && store.items[i].unread) return static_cast<int>(i);
    }
    int next = -1;
    for (uint32_t i = 0; i < store.count; ++i) {
        const Task& t = store.items[i];
        if (t.status == Status::kTodo && t.due && !t.fired && (next < 0 || t.due < store.items[next].due)) next = i;
    }
    if (next >= 0) return next;
    for (uint32_t i = 0; i < store.count; ++i) {
        if (store.items[i].status == Status::kWorking || store.items[i].status == Status::kError) return static_cast<int>(i);
    }
    return -1;
}

const char* StatusName(Status status) {
    switch (status) {
        case Status::kTodo: return "todo";
        case Status::kWorking: return "working";
        case Status::kAsk: return "ask";
        case Status::kDone: return "done";
        case Status::kError: return "error";
    }
    return "?";
}

const char* StatusLabel(Status status) {
    switch (status) {
        case Status::kTodo: return T("To-do", "待办");
        case Status::kWorking: return T("Processing", "处理中");
        case Status::kAsk: return T("Awaiting reply", "待回复");
        case Status::kDone: return T("Done", "已完成");
        case Status::kError: return T("Failed", "未完成");
    }
    return "";
}

bool TakeChanged() { return changed.exchange(false); }

void Print() {
    for (uint32_t i = 0; i < store.count; ++i) {
        const Task& t = store.items[i];
        std::printf("HC task id=%s status=%s unread=%d updated=%lu due=%lu fired=%d title=\"%s\" detail=\"%s\"\n", t.id,
                    StatusName(t.status), t.unread, static_cast<unsigned long>(t.updated), static_cast<unsigned long>(t.due),
                    t.fired, t.title, t.detail);
    }
    std::printf("HC task count=%lu\n", static_cast<unsigned long>(store.count));
}

}  // namespace tasks
