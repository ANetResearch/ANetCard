#include <cerrno>
#include "store.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <dirent.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_vfs_fat.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wear_levelling.h>

#include "i18n.h"

namespace store {
namespace {

constexpr char kMount[] = "/store";
constexpr char kContacts[] = "/store/contacts.bin";
constexpr char kContactsNew[] = "/store/contacts.new";
static_assert(sizeof(Contact) == 176, "contacts.bin record size");
constexpr char kMessages[] = "/store/m";
constexpr char kVoice[] = "/store/v";
constexpr char kBlobs[] = "/store/a";
constexpr char kTaskRing[] = "/store/a/tasks.bin";
constexpr size_t kSlotSize = 1024;
struct SlotHead {
    char key[16];
    uint16_t len;      // 0: free
    uint16_t reserved;
    uint32_t seq;      // write order, for reuse of the oldest slot
};
constexpr size_t kSlotData = kSlotSize - sizeof(SlotHead);

// The volume is mounted on demand and unmounted after idle_us without use:
// mounted it holds about 9 KB of buffers, which voice turns need more.
// The delay follows the operating mode (memmode).
std::atomic<int64_t> idle_us{45 * 1000000LL};   // memmode

wl_handle_t wl = WL_INVALID_HANDLE;
bool ready = false;     // the partition exists and mounts
bool mounted = false;
int pins = 0;           // long file users (voice clips) keep it mounted
SemaphoreHandle_t lock = nullptr;
esp_timer_handle_t idle_timer = nullptr;
Contact* contacts = nullptr;   // loaded while mounted, most recent conversation first
int contact_count = 0;         // kept while unmounted
int unread_total = 0;
std::atomic<bool> changed{true};

void Unmount();

uint32_t mounts = 0;
int64_t mount_us = 0;
int failed_mounts = 0;   // FAT mounts that failed after the wear-levelling layer mounted

bool Mount() {
    if (mounted) return true;
    const int64_t t0 = esp_timer_get_time();
    esp_vfs_fat_mount_config_t config{};
    config.format_if_mount_failed = true;
    config.max_files = 5;   // the node can hold a record, an attachment and a conversation open at once
    config.allocation_unit_size = 4096;
    wl = WL_INVALID_HANDLE;
    if (esp_vfs_fat_spiflash_mount_rw_wl(kMount, "store", &config, &wl) != ESP_OK) {
        // When the FAT mount fails after the wear-levelling layer mounted
        // (for want of memory during a fetch cycle), ESP-IDF leaves that layer
        // mounted; after eight such failures no mount succeeds until a reset.
        if (wl != WL_INVALID_HANDLE) {
            wl_unmount(wl);
            wl = WL_INVALID_HANDLE;
            ++failed_mounts;
        }
        return false;
    }
    mounted = true;
    ++mounts;
    mount_us += esp_timer_get_time() - t0;
    return true;
}

void LoadContacts();

// Holds the lock and the mount for one operation.
struct Session {
    Session() {
        xSemaphoreTakeRecursive(lock, portMAX_DELAY);
        ok = ready && Mount();
        if (ok && !contacts) LoadContacts();
        ok = ok && contacts;
    }
    ~Session() {
        if (ok) esp_timer_stop(idle_timer), esp_timer_start_once(idle_timer, idle_us.load());
        xSemaphoreGiveRecursive(lock);
    }
    bool ok = false;
};

void Unmount() {
    if (!mounted) return;
    heap_caps_free(contacts);
    contacts = nullptr;
    esp_vfs_fat_spiflash_unmount_rw_wl(kMount, wl);
    wl = WL_INVALID_HANDLE;
    mounted = false;
}

void IdleUnmount(void*) {
    if (xSemaphoreTakeRecursive(lock, 0) != pdTRUE) {
        esp_timer_start_once(idle_timer, idle_us.load());
        return;
    }
    if (pins == 0) Unmount();
    else esp_timer_start_once(idle_timer, idle_us.load());
    xSemaphoreGiveRecursive(lock);
}

uint32_t Fnv(const char* s);

// Who is a contact, kept while the store is unmounted: a call that arrives
// during a fetch cycle (when the mount may fail for want of memory) is
// checked against this, not against the file.
uint32_t known[kMaxContacts];
uint8_t known_agent[kMaxContacts];   // the contact is an agent's Inbox
std::atomic<int> known_count{-1};    // -1: never loaded

void Recount() {
    unread_total = 0;
    for (int i = 0; i < contact_count; ++i) unread_total += contacts[i].unread;
    known_count = -1;
    for (int i = 0; i < contact_count && i < kMaxContacts; ++i) {
        known[i] = Fnv(contacts[i].aid);
        known_agent[i] = (contacts[i].flags & kContactAgent) ? 1 : 0;
    }
    known_count = std::min(contact_count, kMaxContacts);
}

// Room for one more contact.
bool Reserve(int count) {
    auto* grown = static_cast<Contact*>(heap_caps_realloc(contacts, std::max(1, count) * sizeof(Contact), MALLOC_CAP_8BIT));
    if (!grown) return false;
    contacts = grown;
    return true;
}

uint32_t Fnv(const char* s) {
    uint32_t h = 2166136261u;
    for (; *s; ++s) h = (h ^ static_cast<uint8_t>(*s)) * 16777619u;
    return h;
}

void ConversationPath(const char* peer, char* out, size_t size) {
    std::snprintf(out, size, "%s/%08lx.bin", kMessages, static_cast<unsigned long>(Fnv(peer)));
}

void SortContacts() {
    std::stable_sort(contacts, contacts + contact_count, [](const Contact& a, const Contact& b) {
        const uint32_t ta = a.last_at ? a.last_at : a.added, tb = b.last_at ? b.last_at : b.added;
        return ta > tb;
    });
}

esp_err_t WriteContacts() {
    Recount();
    // A short list lies in one block of the flash, and a block changes as a whole (safe_store.cc): as long as its length stays, it is written where it is.
    struct stat st;
    const size_t size = contact_count * sizeof(Contact);
    if (size && size <= 4096 && stat(kContacts, &st) == 0 && static_cast<size_t>(st.st_size) == size) {
        FILE* f = std::fopen(kContacts, "r+b");
        if (!f) return ESP_FAIL;
        const bool ok = std::fwrite(contacts, 1, size, f) == size;
        changed = true;
        return std::fclose(f) == 0 && ok ? ESP_OK : ESP_FAIL;
    }
    // Otherwise a new file, then in place of the old one: emptied and filled again it would be lost with the power.
    FILE* f = std::fopen(kContactsNew, "wb");
    if (!f) return ESP_FAIL;
    const size_t n = std::fwrite(contacts, sizeof(Contact), contact_count, f);
    const bool closed = std::fclose(f) == 0;
    if (n != static_cast<size_t>(contact_count) || !closed) { unlink(kContactsNew); return ESP_FAIL; }
    unlink(kContacts);
    if (rename(kContactsNew, kContacts) != 0) return ESP_FAIL;      // LoadContacts finds it
    changed = true;
    return n == static_cast<size_t>(contact_count) ? ESP_OK : ESP_FAIL;
}

void LoadContacts() {
    struct stat st;
    if (stat(kContacts, &st) != 0) rename(kContactsNew, kContacts);      // the power went between the two steps
    const int stored = stat(kContacts, &st) == 0 ? std::min<int>(kMaxContacts, st.st_size / sizeof(Contact)) : 0;
    if (!Reserve(stored)) return;
    FILE* f = std::fopen(kContacts, "rb");
    const int read = f ? static_cast<int>(std::fread(contacts, sizeof(Contact), stored, f)) : 0;
    if (f) std::fclose(f);
    if (read < stored) {
        // The file is there but could not be read now (an open needs memory):
        // no list rather than an empty one, which the next save would write.
        heap_caps_free(contacts);
        contacts = nullptr;
        return;
    }
    contact_count = read;
    for (int i = 0; i < contact_count; ++i) {
        contacts[i].aid[sizeof(contacts[i].aid) - 1] = '\0';
        contacts[i].name[sizeof(contacts[i].name) - 1] = '\0';
        char* last = contacts[i].last;
        last[sizeof(contacts[i].last) - 1] = '\0';
        // A pre-0.5 preview may end inside a character where the avatar now starts.
        size_t n = std::strlen(last);
        size_t start = n;
        while (start > 0 && (static_cast<uint8_t>(last[start - 1]) & 0xC0) == 0x80) --start;
        if (start > 0) {
            const uint8_t lead = static_cast<uint8_t>(last[start - 1]);
            const size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
            if (n - (start - 1) < need) last[start - 1] = '\0';
        }
    }
    SortContacts();
    Recount();
}

int Find(const char* aid) {
    for (int i = 0; i < contact_count; ++i) {
        if (std::strcmp(contacts[i].aid, aid) == 0) return i;
    }
    return -1;
}

// A preview cut at a UTF-8 character boundary.
void Preview(const Message& m, char* out, size_t size) {
    // Written into the contact record, in the language of the moment.
    const char* prefix = m.kind == Kind::kVoice        ? T("Voice ", "语音 ")
                         : m.kind == Kind::kTaskRequest ? T("Request: ", "请求：")
                         : m.kind == Kind::kTaskAnswer  ? T("Answer: ", "回答：")
                         : m.kind == Kind::kAsk         ? T("Approval: ", "待确认：")
                                                        : "";
    char text[sizeof(m.text) + 16];
    if (m.kind == Kind::kAsk) {
        // Only the summary: the options follow a unit separator.
        const char* end = std::strchr(m.text, '\x1f');
        const int n = end ? static_cast<int>(end - m.text) : static_cast<int>(std::strlen(m.text));
        std::snprintf(text, sizeof(text), "%s%.*s", prefix, n, m.text);
    } else if (m.kind == Kind::kVoice) {
        std::snprintf(text, sizeof(text), "%s%u:%02u%s%s", prefix, m.voice_ms / 60000, (m.voice_ms / 1000) % 60,
                      m.text[0] ? " " : "", m.text);
    } else {
        std::snprintf(text, sizeof(text), "%s%s", prefix, m.text);
    }
    size_t n = std::min(std::strlen(text), size - 1);
    while (n > 0 && (static_cast<uint8_t>(text[n]) & 0xC0) == 0x80) --n;
    std::memcpy(out, text, n);
    out[n] = '\0';
}

}  // namespace

esp_err_t Init() {
    if (ready) return ESP_OK;
    lock = xSemaphoreCreateRecursiveMutex();
    esp_timer_create_args_t args{};
    args.callback = IdleUnmount;
    args.name = "store_idle";
    if (!lock || esp_timer_create(&args, &idle_timer) != ESP_OK) return ESP_ERR_NO_MEM;
    xSemaphoreTakeRecursive(lock, portMAX_DELAY);
    // The first mount formats the volume; the counts stay in RAM afterwards.
    ready = Mount();
    if (ready) {
        mkdir(kMessages, 0775);
        mkdir(kVoice, 0775);
        mkdir(kBlobs, 0775);
    }
    xSemaphoreGiveRecursive(lock);
    if (!ready) return ESP_FAIL;
    Session s;
    return s.ok ? ESP_OK : ESP_ERR_NO_MEM;
}

bool Ready() { return ready; }

void SetIdleMs(uint32_t ms) { idle_us = static_cast<int64_t>(ms) * 1000; }
bool Mounted() { return mounted; }

void MountStats(uint32_t* count, uint32_t* total_ms, uint32_t* failed) {
    *count = mounts;
    *total_ms = static_cast<uint32_t>(mount_us / 1000);
    if (failed) *failed = static_cast<uint32_t>(failed_mounts);
}

void Release() {
    if (!lock || xSemaphoreTakeRecursive(lock, pdMS_TO_TICKS(100)) != pdTRUE) return;
    if (pins == 0 && mounted) {
        esp_timer_stop(idle_timer);
        Unmount();
    }
    xSemaphoreGiveRecursive(lock);
}

void Pin(bool hold) {
    if (!ready) return;
    Session s;
    pins += hold ? 1 : (pins > 0 ? -1 : 0);
}

void Usage(uint32_t* used_kb, uint32_t* total_kb) {
    uint64_t total = 0, free_bytes = 0;
    Session s;
    if (s.ok && esp_vfs_fat_info(kMount, &total, &free_bytes) == ESP_OK) {
        if (used_kb) *used_kb = static_cast<uint32_t>((total - free_bytes) / 1024);
        if (total_kb) *total_kb = static_cast<uint32_t>(total / 1024);
    } else {
        if (used_kb) *used_kb = 0;
        if (total_kb) *total_kb = 0;
    }
}

int ContactCount() { return ready ? contact_count : 0; }

bool ContactAt(int index, Contact* out) {
    Session s;
    if (!s.ok) return false;
    if (index < 0 || index >= contact_count) return false;
    *out = contacts[index];
    return true;
}

int FindContact(const char* aid) {
    if (!aid) return -1;
    Session s;
    return s.ok ? Find(aid) : kUnavailable;
}

bool Available() {
    Session s;
    return s.ok;
}

// aid's place in the index: 1 with *agent set, 0 when absent, kUnavailable
// when the contacts were never read and cannot be now.
int KnownLookup(const char* aid, bool* agent) {
    *agent = false;
    if (!aid || !aid[0]) return 0;
    if (known_count.load() < 0 && !Available()) return kUnavailable;   // reading the contacts builds the index
    const uint32_t h = Fnv(aid);
    int found = 0;
    xSemaphoreTakeRecursive(lock, portMAX_DELAY);   // not the mount: the index is being rebuilt under it
    const int n = known_count.load();
    for (int i = 0; i < n && !found; ++i) {
        if (known[i] == h) {
            found = 1;
            *agent = known_agent[i] != 0;
        }
    }
    xSemaphoreGiveRecursive(lock);
    return found;
}

int KnownContact(const char* aid) {
    bool agent;
    return KnownLookup(aid, &agent);
}

int KnownAgent(const char* aid) {
    bool agent;
    const int r = KnownLookup(aid, &agent);
    return r == 1 ? (agent ? 1 : 0) : r;
}

esp_err_t SaveContact(const Contact& contact) {
    if (!contact.aid[0]) return ESP_ERR_INVALID_ARG;
    Session s;
    if (!s.ok) return ESP_ERR_INVALID_STATE;
    const int i = Find(contact.aid);
    if (i >= 0) {
        // Keep the conversation fields unless the caller set them.
        Contact merged = contact;
        if (!merged.last_at) {
            merged.last_at = contacts[i].last_at;
            std::memcpy(merged.last, contacts[i].last, sizeof(merged.last));
            merged.unread = contacts[i].unread;
        }
        if (!merged.added) merged.added = contacts[i].added;
        merged.flags |= contacts[i].flags & kContactAgent;   // an Inbox stays one
        if (!(merged.flags & kContactAvatar) && (contacts[i].flags & kContactAvatar)) {
            std::memcpy(merged.avatar, contacts[i].avatar, sizeof(merged.avatar));
            merged.flags |= kContactAvatar;
        }
        contacts[i] = merged;
    } else {
        if (contact_count >= kMaxContacts || !Reserve(contact_count + 1)) return ESP_ERR_NO_MEM;
        contacts[contact_count++] = contact;
    }
    SortContacts();
    return WriteContacts();
}

esp_err_t RemoveContact(const char* aid) {
    Session s;
    if (!s.ok) return ESP_ERR_INVALID_STATE;
    const int i = Find(aid);
    if (i < 0) return ESP_ERR_NOT_FOUND;
    // The conversation and its voice clips go with the contact.
    char path[40];
    ConversationPath(aid, path, sizeof(path));
    if (FILE* f = std::fopen(path, "rb")) {
        Message m;
        while (std::fread(&m, sizeof(m), 1, f) == 1) {
            if (m.kind == Kind::kVoice) {
                char clip[40];
                VoicePath(m.id, clip, sizeof(clip));
                unlink(clip);
            }
        }
        std::fclose(f);
    }
    unlink(path);
    std::memmove(contacts + i, contacts + i + 1, (contact_count - i - 1) * sizeof(Contact));
    --contact_count;
    return WriteContacts();
}

int UnreadTotal() { return ready ? unread_total : 0; }

bool TakeChanged() { return changed.exchange(false); }

esp_err_t Append(const Message& message) {
    Session s;
    if (!s.ok) return ESP_ERR_INVALID_STATE;
    char path[40];
    ConversationPath(message.peer, path, sizeof(path));
    FILE* f = std::fopen(path, "ab");
    if (!f) return ESP_FAIL;
    const bool ok = std::fwrite(&message, sizeof(message), 1, f) == 1;
    std::fclose(f);
    if (!ok) return ESP_FAIL;
    const int i = Find(message.peer);
    if (i >= 0) {
        contacts[i].last_at = message.at;
        Preview(message, contacts[i].last, sizeof(contacts[i].last));
        if (message.dir == Dir::kIn) ++contacts[i].unread;
        SortContacts();
        WriteContacts();
    }
    changed = true;
    return ESP_OK;
}

int MessageCount(const char* peer) {
    Session s;
    if (!s.ok) return 0;
    char path[40];
    ConversationPath(peer, path, sizeof(path));
    struct stat st;
    return stat(path, &st) == 0 ? static_cast<int>(st.st_size / sizeof(Message)) : 0;
}

int Recent(const char* peer, Message* out, int max) {
    if (max <= 0) return 0;
    Session s;
    if (!s.ok) return 0;
    char path[40];
    ConversationPath(peer, path, sizeof(path));
    FILE* f = std::fopen(path, "rb");
    if (!f) return 0;
    std::fseek(f, 0, SEEK_END);
    const long count = std::ftell(f) / static_cast<long>(sizeof(Message));
    const long first = std::max<long>(0, count - max);
    std::fseek(f, first * static_cast<long>(sizeof(Message)), SEEK_SET);
    const int n = static_cast<int>(std::fread(out, sizeof(Message), count - first, f));
    std::fclose(f);
    return n;
}

esp_err_t SetState(const char* peer, const char* id, State state) {
    Session s;
    if (!s.ok) return ESP_ERR_INVALID_STATE;
    char path[40];
    ConversationPath(peer, path, sizeof(path));
    FILE* f = std::fopen(path, "r+b");
    if (!f) return ESP_ERR_NOT_FOUND;
    std::fseek(f, 0, SEEK_END);
    long index = std::ftell(f) / static_cast<long>(sizeof(Message));
    Message m;
    esp_err_t result = ESP_ERR_NOT_FOUND;
    // Newest first: receipts are for recent messages.
    while (--index >= 0) {
        std::fseek(f, index * static_cast<long>(sizeof(Message)), SEEK_SET);
        if (std::fread(&m, sizeof(m), 1, f) != 1) break;
        if (std::strcmp(m.id, id) == 0) {
            m.state = state;
            if (state == State::kQueued || state == State::kSent) ++m.attempts;
            std::fseek(f, index * static_cast<long>(sizeof(Message)), SEEK_SET);
            result = std::fwrite(&m, sizeof(m), 1, f) == 1 ? ESP_OK : ESP_FAIL;
            break;
        }
    }
    std::fclose(f);
    changed = true;
    return result;
}

esp_err_t SetOutcome(const char* peer, const char* id, State state, uint16_t reserved) {
    Session s;
    if (!s.ok) return ESP_ERR_INVALID_STATE;
    char path[40];
    ConversationPath(peer, path, sizeof(path));
    FILE* f = std::fopen(path, "r+b");
    if (!f) return ESP_ERR_NOT_FOUND;
    std::fseek(f, 0, SEEK_END);
    long index = std::ftell(f) / static_cast<long>(sizeof(Message));
    Message m;
    esp_err_t result = ESP_ERR_NOT_FOUND;
    while (--index >= 0) {
        std::fseek(f, index * static_cast<long>(sizeof(Message)), SEEK_SET);
        if (std::fread(&m, sizeof(m), 1, f) != 1) break;
        if (std::strcmp(m.id, id) == 0) {
            m.state = state;
            m.reserved = reserved;
            std::fseek(f, index * static_cast<long>(sizeof(Message)), SEEK_SET);
            result = std::fwrite(&m, sizeof(m), 1, f) == 1 ? ESP_OK : ESP_FAIL;
            break;
        }
    }
    std::fclose(f);
    changed = true;
    return result;
}

bool Get(const char* peer, const char* id, Message* out) {
    Session s;
    if (!s.ok) return false;
    char path[40];
    ConversationPath(peer, path, sizeof(path));
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long index = std::ftell(f) / static_cast<long>(sizeof(Message));
    bool found = false;
    while (!found && --index >= 0) {
        std::fseek(f, index * static_cast<long>(sizeof(Message)), SEEK_SET);
        if (std::fread(out, sizeof(*out), 1, f) != 1) break;
        found = std::strcmp(out->id, id) == 0;
    }
    std::fclose(f);
    return found;
}

void MarkRead(const char* peer) {
    Session s;
    if (!s.ok) return;
    const int i = Find(peer);
    if (i >= 0 && contacts[i].unread) {
        contacts[i].unread = 0;
        WriteContacts();
    }
}

// The oldest queued messages of all conversations. Messages already sent
// and waiting for their receipt are not returned: they must not take the
// places of the messages still to send.
int Pending(Message* out, int max) {
    Session s;
    if (!s.ok || max <= 0) return 0;
    int n = 0;
    for (int c = 0; c < contact_count; ++c) {
        char path[40];
        ConversationPath(contacts[c].aid, path, sizeof(path));
        FILE* f = std::fopen(path, "rb");
        if (!f) continue;
        Message m;
        while (std::fread(&m, sizeof(m), 1, f) == 1) {
            if (m.dir != Dir::kOut || m.state != State::kQueued) continue;
            // Keep out[0..n) sorted by time, holding the oldest max.
            if (n == max && m.at >= out[n - 1].at) continue;
            int i = n < max ? n++ : n - 1;
            while (i > 0 && out[i - 1].at > m.at) {
                out[i] = out[i - 1];
                --i;
            }
            out[i] = m;
        }
        std::fclose(f);
    }
    return n;
}

void VoicePath(const char* id, char* out, size_t size) {
    std::snprintf(out, size, "%s/%08lx.ul", kVoice, static_cast<unsigned long>(Fnv(id)));
}

void Prune(uint32_t now, int days) {
    if (now < 1700000000u) return;   // only with a valid clock
    Session s;
    if (!s.ok) return;
    const uint32_t cutoff = now - static_cast<uint32_t>(days) * 86400u;
    for (int c = 0; c < contact_count; ++c) {
        char path[40], temp[40];
        ConversationPath(contacts[c].aid, path, sizeof(path));
        std::snprintf(temp, sizeof(temp), "%s/prune.tmp", kMessages);
        FILE* in = std::fopen(path, "rb");
        if (!in) continue;
        FILE* out = std::fopen(temp, "wb");
        if (!out) {
            std::fclose(in);
            continue;
        }
        Message m;
        int kept = 0, dropped = 0;
        while (std::fread(&m, sizeof(m), 1, in) == 1) {
            // Undelivered outgoing messages stay until they are delivered or fail.
            if (m.at >= cutoff || (m.dir == Dir::kOut && m.state == State::kQueued)) {
                std::fwrite(&m, sizeof(m), 1, out);
                ++kept;
            } else {
                if (m.kind == Kind::kVoice) {
                    char clip[40];
                    VoicePath(m.id, clip, sizeof(clip));
                    unlink(clip);
                }
                ++dropped;
            }
        }
        std::fclose(in);
        std::fclose(out);
        if (dropped) {
            unlink(path);
            if (kept) rename(temp, path);
            else unlink(temp);
            changed = true;
        } else {
            unlink(temp);
        }
    }
}

// ----------------------------------------------------------- node blobs ----

namespace {

bool IsTaskKey(const char* key) { return std::strncmp(key, "al.t.", 5) == 0; }

void BlobPath(const char* key, char* out, size_t size) { std::snprintf(out, size, "%s/%s", kBlobs, key); }

// Finds the slot holding key (or -1) and the slot to use for a new record.
int FindSlot(FILE* f, const char* key, int* reuse, uint32_t* next_seq) {
    int found = -1, oldest = -1, free_slot = -1;
    uint32_t oldest_seq = UINT32_MAX, max_seq = 0;
    SlotHead head;
    for (int i = 0; i < kTaskSlots; ++i) {
        if (std::fseek(f, static_cast<long>(i * kSlotSize), SEEK_SET) != 0 ||
            std::fread(&head, sizeof(head), 1, f) != 1) {
            if (free_slot < 0) free_slot = i;
            continue;
        }
        // Free unless it holds a plausible record: FAT leaves the gap of a
        // write past the end unwritten (erased flash reads as 0xFF), and such
        // a slot must count neither as used nor for the sequence.
        if (head.len == 0 || head.len > kSlotData || !IsTaskKey(head.key) || head.seq == UINT32_MAX) {
            if (free_slot < 0) free_slot = i;
            continue;
        }
        max_seq = std::max(max_seq, head.seq);
        if (std::strncmp(head.key, key, sizeof(head.key)) == 0) found = i;
        if (head.seq < oldest_seq) {
            oldest_seq = head.seq;
            oldest = i;
        }
    }
    if (reuse) *reuse = found >= 0 ? found : free_slot >= 0 ? free_slot : oldest;
    if (next_seq) *next_seq = max_seq + 1;
    return found;
}

}  // namespace

int BlobGet(const char* key, uint8_t* buf, size_t cap) {
    constexpr int kUnavailable = -2;
    Session s;
    if (!s.ok) return kUnavailable;
    if (IsTaskKey(key)) {
        FILE* f = std::fopen(kTaskRing, "rb");
        if (!f && errno != ENOENT) return kUnavailable;
        if (f) {
            const int slot = FindSlot(f, key, nullptr, nullptr);
            int result = -1;
            if (slot >= 0) {
                SlotHead head;
                std::fseek(f, static_cast<long>(slot * kSlotSize), SEEK_SET);
                if (std::fread(&head, sizeof(head), 1, f) == 1) {
                    result = head.len;
                    if (buf && head.len <= cap && std::fread(buf, 1, head.len, f) != head.len) result = -1;
                }
            }
            std::fclose(f);
            if (result >= 0) return result;
        }
        // Larger task records live in their own files (below).
    }
    char path[48];
    BlobPath(key, path, sizeof(path));
    struct stat st;
    if (stat(path, &st) != 0) {
        if (errno != ENOENT) return kUnavailable;
        // An interrupted replacement leaves only the new copy.
        std::strncat(path, "~", sizeof(path) - std::strlen(path) - 1);
        if (stat(path, &st) != 0) return errno == ENOENT ? -1 : kUnavailable;
    }
    if (!buf || static_cast<size_t>(st.st_size) > cap) return static_cast<int>(st.st_size);
    FILE* f = std::fopen(path, "rb");
    if (!f) return kUnavailable;   // it exists: the open failed for want of memory or file handles
    const size_t n = std::fread(buf, 1, st.st_size, f);
    std::fclose(f);
    return n == static_cast<size_t>(st.st_size) ? static_cast<int>(n) : kUnavailable;
}

bool BlobSet(const char* key, const uint8_t* data, size_t n) {
    Session s;
    if (!s.ok) return false;
    if (IsTaskKey(key) && n <= kSlotData) {
        // Created only when missing: a failed open (memory, open files) must
        // never truncate the other records.
        FILE* f = std::fopen(kTaskRing, "r+b");
        if (!f) {
            struct stat st;
            if (stat(kTaskRing, &st) == 0) {
                std::printf("HC store ring open failed errno=%d heap=%lu\n", errno,
                            static_cast<unsigned long>(esp_get_free_heap_size()));
                return false;
            }
            f = std::fopen(kTaskRing, "w+b");
        }
        if (!f) return false;
        int slot = 0;
        uint32_t seq = 1;
        FindSlot(f, key, &slot, &seq);
        // Zeros up to the slot, so the file never has an unwritten gap.
        if (std::fseek(f, 0, SEEK_END) == 0) {
            static const uint8_t zeros[128] = {};
            long end = std::ftell(f);
            const long want = static_cast<long>(slot * kSlotSize);
            while (end >= 0 && end < want) {
                const size_t chunk = std::min(sizeof(zeros), static_cast<size_t>(want - end));
                if (std::fwrite(zeros, 1, chunk, f) != chunk) break;
                end += static_cast<long>(chunk);
            }
        }
        SlotHead head{};
        std::snprintf(head.key, sizeof(head.key), "%s", key);
        head.len = static_cast<uint16_t>(n);
        head.seq = seq;
        bool ok = std::fseek(f, static_cast<long>(slot * kSlotSize), SEEK_SET) == 0 &&
                  std::fwrite(&head, sizeof(head), 1, f) == 1 && std::fwrite(data, 1, n, f) == n;
        ok = std::fclose(f) == 0 && ok;
        return ok;
    }
    // Written beside the old copy, then swapped, so a power cut keeps one of them.
    char path[48], next[50];
    BlobPath(key, path, sizeof(path));
    std::snprintf(next, sizeof(next), "%s~", path);
    FILE* f = std::fopen(next, "wb");
    if (!f) return false;
    bool ok = std::fwrite(data, 1, n, f) == n;
    ok = std::fclose(f) == 0 && ok;
    if (!ok) {
        unlink(next);
        return false;
    }
    unlink(path);
    return rename(next, path) == 0;
}

void PrintRing() {
    Session s;
    if (!s.ok) return;
    FILE* f = std::fopen(kTaskRing, "rb");
    if (!f) {
        std::printf("HC store ring missing\n");
        return;
    }
    int used = 0;
    SlotHead head;
    for (int i = 0; i < kTaskSlots; ++i) {
        if (std::fseek(f, static_cast<long>(i * kSlotSize), SEEK_SET) != 0 || std::fread(&head, sizeof(head), 1, f) != 1) break;
        head.key[sizeof(head.key) - 1] = '\0';
        if (head.len == 0) continue;
        if (head.len > kSlotData || !IsTaskKey(head.key) || head.seq == UINT32_MAX) {
            std::printf("HC store ring slot=%d invalid\n", i);
            continue;
        }
        ++used;
        std::printf("HC store ring slot=%d key=%s len=%u seq=%lu\n", i, head.key, head.len, static_cast<unsigned long>(head.seq));
    }
    std::fclose(f);
    std::printf("HC store ring used=%d slots=%d\n", used, kTaskSlots);
}

bool BlobErase(const char* key) {
    Session s;
    if (!s.ok) return false;
    if (IsTaskKey(key)) {
        if (FILE* f = std::fopen(kTaskRing, "r+b")) {
            const int slot = FindSlot(f, key, nullptr, nullptr);
            if (slot >= 0) {
                SlotHead head{};
                std::fseek(f, static_cast<long>(slot * kSlotSize), SEEK_SET);
                std::fwrite(&head, sizeof(head), 1, f);
            }
            std::fclose(f);
        }
    }
    char path[48];
    BlobPath(key, path, sizeof(path));
    unlink(path);
    return true;
}

void BlobWipe() {
    Session s;
    if (!s.ok) return;
    DIR* dir = opendir(kBlobs);
    if (!dir) return;
    char path[300];
    while (struct dirent* e = readdir(dir)) {
        if (e->d_name[0] == '.') continue;
        std::snprintf(path, sizeof(path), "%s/%s", kBlobs, e->d_name);
        unlink(path);
    }
    closedir(dir);
}

}  // namespace store
