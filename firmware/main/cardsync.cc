#include "cardsync.h"

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>

#include "anet.h"
#include "anode.h"
#include "hw.h"
#include "json.h"
#include "power.h"
#include "store.h"
#include "voice.h"

namespace cardsync {
namespace {

constexpr int64_t kScreenOnUs = 60 * 1000000LL;
constexpr int64_t kScreenOffUs = 600 * 1000000LL;
constexpr int64_t kDirtyDelayUs = 2 * 1000000LL;
constexpr size_t kDocSize = 8192;
constexpr char kNamespace[] = "cardsync";

Hooks hooks{};
std::atomic<bool> running{false};
std::atomic<bool> dirty{false};
int64_t dirty_at = 0;
int64_t next_sync = 20 * 1000000LL;
uint32_t rev = 0;
int syncs = 0, failures = 0, last_status = 0;
char removed[4][64];
int removed_count = 0;

// What this firmware declares to the ANet Inbox on the Mac through ANet
// Local (docs/card-protocol.rst): the contract and the features it handles.
// kInboxDeclaration numbers the declaration: a card whose stored number
// differs (an update) writes its state once so that ANet Local learns it.
constexpr char kInboxContract[] = "1.0";
constexpr const char* kInboxFeatures[] = {"ask", "quiet", "question.voice"};
constexpr uint32_t kInboxDeclaration = 1;   // firmware 0.6.0
uint32_t declared = 0;

void SaveRev() {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u32(h, "rev", rev);
    if (declared == kInboxDeclaration) nvs_set_u32(h, "decl", declared);
    nvs_commit(h);
    nvs_close(h);
}

// Appends to a bounded buffer.
struct Out {
    char* p;
    size_t size;
    size_t n = 0;
    void Add(const char* fmt, ...) {
        if (n >= size) return;
        va_list args;
        va_start(args, fmt);
        const int w = std::vsnprintf(p + n, size - n, fmt, args);
        va_end(args);
        if (w > 0) n = std::min(size - 1, n + static_cast<size_t>(w));
    }
    void Str(const char* text) {
        Add("\"");
        if (n < size) n += json::Escape(text, p + n, size - n);
        Add("\"");
    }
};

// Applies a state document from the Mac: settings and layout through the
// hooks, contacts merged (none removed here; deletions on the Mac arrive as
// absence plus a tombstone the Mac keeps).
void Apply(const json::Value& doc) {
    double r = 0;
    if (doc.Get("rev").Num(&r)) rev = static_cast<uint32_t>(r);
    State s{};
    if (hooks.read) hooks.read(&s);
    doc.Get("name").Str(s.name, sizeof(s.name));
    const json::Value home = doc.Get("home");
    if (home.IsArray() && home.Size() == 4) {
        for (int i = 0; i < 4; ++i) home.At(i).Str(s.home[i], sizeof(s.home[i]));
    }
    const json::Value phrases = doc.Get("phrases");
    if (phrases.IsArray() && phrases.Size() > 0) {
        s.phrase_count = std::min(kMaxPhrases, phrases.Size());
        for (int i = 0; i < s.phrase_count; ++i) phrases.At(i).Str(s.phrases[i], sizeof(s.phrases[i]));
    }
    const json::Value settings = doc.Get("settings");
    if (settings.IsObject()) {
        settings.Get("readout").Str(s.readout, sizeof(s.readout));
        double v = 0;
        if (settings.Get("screen_off_s").Num(&v)) s.screen_off_s = static_cast<int>(v);
        if (settings.Get("auto_lock_s").Num(&v)) s.auto_lock_s = static_cast<int>(v);
        if (settings.Get("volume").Num(&v)) s.volume = static_cast<int>(v);
        settings.Get("network").Str(s.network, sizeof(s.network));
    }
    if (hooks.apply) hooks.apply(s);
    const json::Value contacts = doc.Get("contacts");
    for (int i = 0; contacts.IsArray() && i < contacts.Size(); ++i) {
        const json::Value c = contacts.At(i);
        store::Contact contact{};
        if (!c.Get("aid").Str(contact.aid, sizeof(contact.aid)) || !contact.aid[0]) continue;
        bool gone = false;
        for (int k = 0; k < removed_count; ++k) gone |= std::strcmp(removed[k], contact.aid) == 0;
        if (gone) continue;
        const bool agent = c.Get("role").Equals("agent");   // an ANet Inbox (an agent's node)
        const int known = store::FindContact(contact.aid);
        if (known >= 0) {
            // A contact the Mac marks as an Inbox becomes one; nothing else changes here.
            store::Contact stored{};
            if (agent && store::ContactAt(known, &stored) && !(stored.flags & store::kContactAgent)) {
                stored.flags |= store::kContactAgent;
                store::SaveContact(stored);
            }
            continue;
        }
        c.Get("name").Str(contact.name, sizeof(contact.name));
        c.Get("card").Str(contact.card, sizeof(contact.card));
        if (agent) contact.flags |= store::kContactAgent;
        double added = 0;
        contact.added = c.Get("added").Num(&added) ? static_cast<uint32_t>(added) : static_cast<uint32_t>(time(nullptr));
        store::SaveContact(contact);
        anode::Kick();
    }
}

size_t BuildPut(char* buf, size_t size) {
    State s{};
    if (hooks.read) hooks.read(&s);
    Out o{buf, size};
    o.Add("{\"rev\":%lu", static_cast<unsigned long>(rev));
    const char* aid = anode::Aid();
    if (aid[0]) {
        o.Add(",\"card_aid\":");
        o.Str(aid);
    }
    o.Add(",\"inbox\":{\"contract\":");
    o.Str(kInboxContract);
    o.Add(",\"features\":[");
    for (size_t i = 0; i < sizeof(kInboxFeatures) / sizeof(kInboxFeatures[0]); ++i) {
        if (i) o.Add(",");
        o.Str(kInboxFeatures[i]);
    }
    o.Add("]}");
    o.Add(",\"name\":");
    o.Str(s.name);
    o.Add(",\"home\":[");
    for (int i = 0; i < 4; ++i) {
        if (i) o.Add(",");
        o.Str(s.home[i]);
    }
    o.Add("]");
    if (s.phrase_count > 0) {   // none: the built-in phrases, not written
        o.Add(",\"phrases\":[");
        for (int i = 0; i < s.phrase_count; ++i) {
            if (i) o.Add(",");
            o.Str(s.phrases[i]);
        }
        o.Add("]");
    }
    o.Add(",\"settings\":{\"readout\":");
    o.Str(s.readout);
    o.Add(",\"screen_off_s\":%d,\"auto_lock_s\":%d,\"volume\":%d,\"network\":", s.screen_off_s, s.auto_lock_s, s.volume);
    o.Str(s.network[0] ? s.network : "ask");
    o.Add("},\"contacts\":[");
    for (int i = 0; i < store::ContactCount(); ++i) {
        store::Contact c{};
        if (!store::ContactAt(i, &c)) continue;
        if (i) o.Add(",");
        o.Add("{\"aid\":");
        o.Str(c.aid);
        o.Add(",\"name\":");
        o.Str(c.name);
        o.Add(",\"card\":");
        o.Str(c.card);
        if (c.flags & store::kContactAgent) o.Add(",\"role\":\"agent\"");
        o.Add(",\"added\":%lu}", static_cast<unsigned long>(c.added));
    }
    o.Add("]");
    if (removed_count) {
        o.Add(",\"removed\":[");
        for (int i = 0; i < removed_count; ++i) {
            if (i) o.Add(",");
            o.Str(removed[i]);
        }
        o.Add("]");
    }
    if (hooks.counts) {
        char counts[256] = "";
        hooks.counts(counts, sizeof(counts));
        o.Add(",\"counts\":{%s}", counts);
    }
    o.Add("}");
    return o.n;
}

bool Sync() {
    char* doc = static_cast<char*>(std::malloc(kDocSize));
    if (!doc) return false;
    char target[48];
    std::snprintf(target, sizeof(target), "/v2/card/state?rev=%lu", static_cast<unsigned long>(rev));
    size_t len = 0;
    int status = anet::Http("GET", target, nullptr, doc, kDocSize, &len, 8000);
    last_status = status;
    bool ok = status == 200;
    if (ok) {
        const json::Value v = json::Parse(doc, len);
        const json::Value unchanged = v.Get("unchanged");
        if (!(unchanged.ok() && std::strncmp(unchanged.begin(), "true", 4) == 0)) Apply(v);
    }
    // A new card (rev 0) writes its full state; afterwards only changes.
    if (ok && (dirty.exchange(false) || rev == 0 || removed_count)) {
        char* body = static_cast<char*>(std::malloc(kDocSize));
        if (body) {
            const size_t n = BuildPut(body, kDocSize);
            body[n] = '\0';
            status = anet::Http("PUT", "/v2/card/state", body, doc, kDocSize, &len, 8000);
            if (status != 200) {
                const char* settings = std::strstr(body, "\"settings\"");
                std::printf("HC cardsync put settings=%.160s\n", settings ? settings : body);
            }
            std::free(body);
            last_status = status;
            ok = status == 200;
            if (ok) {
                removed_count = 0;
                declared = kInboxDeclaration;
                Apply(json::Parse(doc, len));   // the merged document, with the new rev
            } else {
                // Kept for the next regular sync, not retried at once.
                std::printf("HC cardsync put status=%d answer=%.120s\n", status, doc);
                dirty = true;
                dirty_at = esp_timer_get_time() + kScreenOnUs;
            }
        }
    }
    std::free(doc);
    if (ok) SaveRev();
    return ok;
}

void SyncTask(void*) {
    const bool ok = Sync();
    ++syncs;
    if (!ok) ++failures;
    std::printf("HC cardsync ok=%d status=%d rev=%lu\n", ok, last_status, static_cast<unsigned long>(rev));
    next_sync = esp_timer_get_time() + (power::ScreenOn() ? kScreenOnUs : kScreenOffUs);
    running = false;
    vTaskDelete(nullptr);
}

}  // namespace

void Init(const Hooks& h) {
    hooks = h;
    nvs_handle_t handle;
    uint32_t decl = 0;
    if (nvs_open(kNamespace, NVS_READONLY, &handle) == ESP_OK) {
        nvs_get_u32(handle, "rev", &rev);
        nvs_get_u32(handle, "decl", &decl);
        nvs_close(handle);
    }
    // A new declaration (after an update) goes with the first sync.
    if (decl != kInboxDeclaration) dirty = true;
}

void Tick(int64_t now) {
    if (running.load()) return;
    const bool due = now >= next_sync || (dirty.load() && now - dirty_at >= kDirtyDelayUs);
    if (!due || !anet::Configured() || !hw::NetConnected()) return;
    if (hw::I2cNfcActive()) return;   // an NFC session runs: its timing and the TLS memory come first
    if (anode::Busy()) return;        // a hub cycle runs: one network task at a time
    if (voice::Current() != voice::Mode::kIdle || voice::Get().busy || esp_get_free_heap_size() < 34 * 1024) return;
    running = true;
    if (xTaskCreate(SyncTask, "cardsync", 6144, nullptr, 2, nullptr) != pdPASS) {
        running = false;
        next_sync = now + kScreenOnUs;
    }
}

void MarkDirty() {
    dirty = true;
    dirty_at = esp_timer_get_time();
}

void ContactRemoved(const char* aid) {
    // Only complete identities (CIDv1, 59 characters) are reported.
    if (std::strlen(aid) != 59 || std::strncmp(aid, "bafy", 4) != 0) return;
    if (removed_count < 4) std::snprintf(removed[removed_count++], sizeof(removed[0]), "%s", aid);
    MarkDirty();
}

bool Busy() { return running.load(); }

void PrintStatus() {
    std::printf("HC cardsync rev=%lu syncs=%d failures=%d last_status=%d dirty=%d running=%d\n",
                static_cast<unsigned long>(rev), syncs, failures, last_status, dirty.load(), running.load());
}

}  // namespace cardsync
