#include "anode.h"
#include "emu_page.h"

#include "ask.h"
#include "hub_ca.h"

#include "cardsync.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <new>

#include <esp_attr.h>
#include <esp_heap_caps.h>
#ifdef CONFIG_HEAP_TRACING_STANDALONE
#include <esp_heap_trace.h>
#endif
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <sys/stat.h>
#include <unistd.h>

#include "anetlite/anetlite.h"
#include "anetlite_idf.h"
#include "hw.h"
#include "json.h"
#include "mind.h"
#include "nearby.h"
#include "power.h"
#include "social.h"
#include "store.h"
#include "voice.h"

namespace anode {
namespace {

constexpr char kHub[] = "https://hub.agentnetwork.org.cn";
constexpr char kCapability[] = "message.send/1";
constexpr uint32_t kStack = 16 * 1024;   // the voice upload storage (16 KB), lent while voice is idle
constexpr int64_t kScreenOnPeriodUs = 20 * 1000000LL;
constexpr int64_t kPlayingPeriodUs = 60 * 1000000LL;   // a cartridge runs: every cycle costs it a little time
constexpr int64_t kScreenOffPeriodUs = 180 * 1000000LL;
constexpr int64_t kRetryUs = 60 * 1000000LL;
constexpr int64_t kHurryPeriodUs = 6 * 1000000LL;   // between cycles while an answer is awaited
constexpr int kMaxPollRounds = 12;                    // items taken in one cycle, at most
constexpr int64_t kPollBudgetUs = 25 * 1000000LL;     // polling past the third item, at most
std::atomic<int64_t> fast_until{0};
constexpr uint32_t kMinHeap = 36 * 1024;   // below this a cycle waits (a cycle peaks near 30 KB)
constexpr int kMaxSendAttempts = 8;

SemaphoreHandle_t lock = nullptr;
Status status{};
std::atomic<bool> running{false};
std::atomic<bool> kicked{true};
std::atomic<int64_t> kick_at{0};   // a kicked cycle waits for this (the voice session to settle)
std::atomic<bool> reset_request{false};
std::atomic<bool> allow_dirty{true};
std::atomic<bool> cycle_done{false};
DRAM_ATTR StaticTask_t cycle_tcb;
TaskHandle_t cycle_task = nullptr;
bool borrowed = false;
int64_t next_cycle = 15 * 1000000LL;   // the first cycle after Wi-Fi and the clock settle

void SetState(const char* text) {
    xSemaphoreTake(lock, portMAX_DELAY);
    std::snprintf(status.state, sizeof(status.state), "%s", text);
    xSemaphoreGive(lock);
    std::printf("HC anode state=%s\n", text);
}

// ------------------------------------------------------------ host I/O ----

class FileSource;
FileSource* open_source = nullptr;   // a voice clip open for reading, closed before each exchange
void SuspendSource();

// The hub transport: one connection kept for the whole cycle (a single TLS
// handshake instead of one per exchange), and the store released before
// each exchange, since a handshake needs the 8 KB the mounted volume holds
// (and an open file 4 KB more). Accesses between exchanges, and the upload
// of a clip once the connection is up, mount it again as needed.
//
// The hub's certificate is checked against its own root (hub_ca.h), which
// keeps the verification to ECDSA; should the hub move to another CA, the
// cycle falls back to the IDF bundle.
//
// The user comes first: when voice asks for its buffer back (the cycle's
// stack), an upload stops at its next 1 KB and a response at its next read,
// so the cycle ends within about a second rather than after the exchange.
class HubTransport : public anetlite::Transport {
public:
    explicit HubTransport(const char* base) : inner_(base, 15000, true) { inner_.ca_pem = kHubRootPem; }
    bool exchange(const anetlite::HttpRequest& req, anetlite::HttpResponse& resp) override {
        if (voice::LendWanted()) return false;
        SuspendSource();
        store::Release();
        anetlite::HttpRequest r = req;
        Source source(req.source);
        if (req.source) r.source = &source;
        Response response(resp);
        // The heap as each exchange starts: a handshake that fails for want of
        // memory shows here first (a poll and a send compared).
        const size_t free0 = esp_get_free_heap_size(), largest0 = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
        const int64_t t0 = esp_timer_get_time();
        bool ok = inner_.exchange(r, response);
        std::printf("HC anode x %s free=%u largest=%u ok=%d ms=%lld\n", req.path, static_cast<unsigned>(free0),
                    static_cast<unsigned>(largest0), ok, (esp_timer_get_time() - t0) / 1000);
        if (!ok && inner_.ca_pem && inner_.verify_failed() && !voice::LendWanted()) {
            std::printf("HC anode tls hub root not accepted: using the certificate bundle\n");
            inner_.use_ca(nullptr);
            ok = inner_.exchange(r, response);
        }
        // A failed exchange forgets the saved session: a ticket the hub no
        // longer accepts must not fail the cycles that follow.
        if (!ok) inner_.reset();
        return ok;
    }
    // Each cycle starts with the pinned root (a fallback to the bundle lasts
    // one cycle).
    void Prepare() {
        if (inner_.ca_pem != kHubRootPem) inner_.use_ca(kHubRootPem);
    }
    // Closes the connection; the TLS session stays saved for resumption.
    void Close() { inner_.close(); }
    void Reset() { inner_.reset(); }

private:
    class Source : public anetlite::ByteSource {
    public:
        explicit Source(anetlite::ByteSource* inner) : inner_(inner) {}
        uint64_t size() const override { return inner_ ? inner_->size() : 0; }
        bool read(uint64_t offset, uint8_t* buf, size_t n) override {
            return inner_ && !voice::LendWanted() && inner_->read(offset, buf, n);
        }

    private:
        anetlite::ByteSource* inner_;
    };
    class Response : public anetlite::HttpResponse {
    public:
        explicit Response(anetlite::HttpResponse& inner) : inner_(inner) {}
        void status(int code) override { inner_.status(code); }
        void header(const char* name, const char* value) override { inner_.header(name, value); }
        bool body(const uint8_t* p, size_t n) override { return !voice::LendWanted() && inner_.body(p, n); }

    private:
        anetlite::HttpResponse& inner_;
    };

    anetlite_idf::HttpTransport inner_;
};

class Storage : public anetlite::Storage {
public:
    int get(const char* key, uint8_t* buf, size_t cap) override { return store::BlobGet(key, buf, cap); }
    bool set(const char* key, const uint8_t* data, size_t n) override { return store::BlobSet(key, data, n); }
    bool erase(const char* key) override { return store::BlobErase(key); }
};

class FileSource : public anetlite::ByteSource {
public:
    // The clip file is read directly: the store stays mounted while it is in use.
    // The size is read now. The file is opened (and the store held) on a
    // read; the transport closes it again before each exchange, so the
    // library's hashing pass does not keep it open through a handshake.
    explicit FileSource(const char* path) {
        std::snprintf(path_, sizeof(path_), "%s", path);
        if (!path_[0]) return;   // no clip: nothing is read and the store is not held
        store::Pin(true);
        struct stat st;
        size_ = stat(path_, &st) == 0 ? static_cast<uint64_t>(st.st_size) : 0;
        store::Pin(false);
    }
    ~FileSource() override { Suspend(); }
    void Suspend() {
        if (f_) std::fclose(f_);
        f_ = nullptr;
        if (pinned_) store::Pin(false);
        pinned_ = false;
        if (open_source == this) open_source = nullptr;
    }
    uint64_t size() const override { return size_; }
    bool read(uint64_t offset, uint8_t* buf, size_t n) override {
        if (!f_ && !pinned_) {
            pinned_ = true;
            store::Pin(true);
        }
        if (!f_) f_ = std::fopen(path_, "rb");
        if (f_) open_source = this;
        if (!f_ || std::fseek(f_, static_cast<long>(offset), SEEK_SET) != 0) return false;
        return std::fread(buf, 1, n, f_) == n;
    }

private:
    char path_[48];
    uint64_t size_ = 0;
    FILE* f_ = nullptr;
    bool pinned_ = false;
};

void SuspendSource() {
    if (open_source) open_source->Suspend();
}

// Voice attachments go to their clip file; anything else large is read and dropped.
class FileSink : public anetlite::ByteSink {
public:
    bool Open(const char* path) {
        std::snprintf(path_, sizeof(path_), "%s", path);
        if (!path_[0]) return false;
        store::Pin(true);
        f_ = std::fopen(path_, "wb");
        if (!f_) store::Pin(false);
        return f_ != nullptr;
    }
    bool write(const uint8_t* p, size_t n) override { return !f_ || std::fwrite(p, 1, n, f_) == n; }
    void close(bool commit) override {
        if (f_) {
            std::fclose(f_);
            f_ = nullptr;
            if (!commit) unlink(path_);
            store::Pin(false);
        }
    }

private:
    char path_[48] = "";
    FILE* f_ = nullptr;
};

class Sinks : public anetlite::SinkProvider {
public:
    anetlite::ByteSink* open(const anetlite::SinkInfo& info) override {
        // "<message id>.ul": a voice message clip.
        const size_t n = std::strlen(info.name ? info.name : "");
        if (std::strcmp(info.field, "attachment") == 0 && n > 3 && n < 28 && std::strcmp(info.name + n - 3, ".ul") == 0) {
            char id[28];
            std::memcpy(id, info.name, n - 3);
            id[n - 3] = '\0';
            char path[48];
            store::VoicePath(id, path, sizeof(path));
            if (sink_.Open(path)) return &sink_;
        }
        discard_.Open("");   // no file: bytes are dropped
        return &discard_;
    }

private:
    FileSink sink_;
    FileSink discard_;
};

// --------------------------------------------------------------- handler ----

struct Reply {
    char task[anetlite::kTaskIdMax];
    char id[24];
};

// Receipts wait for the next cycle: right after a poll the heap is too
// fragmented for another TLS handshake; a fresh cycle has room.
Reply pending_replies[4];
int pending_reply_count = 0;

void QueueReply(const Reply& r) {
    if (pending_reply_count < static_cast<int>(sizeof(pending_replies) / sizeof(pending_replies[0]))) {
        pending_replies[pending_reply_count++] = r;
    }
}

// ANet Inbox contract 1.0 ---------------------------------------------------

// Whether a contact is an Inbox (an agent's node): only an Inbox may ask the
// card for a decision.
// Appends text to dst (UTF-8), cut at a character boundary to fit `room`.
void AppendFit(char* dst, size_t size, const char* text, size_t room) {
    size_t used = std::strlen(dst);
    size_t n = std::min(std::strlen(text), std::min(room, size - 1 - used));
    while (n > 0 && n < std::strlen(text) && (static_cast<uint8_t>(text[n]) & 0xC0) == 0x80) --n;
    std::memcpy(dst + used, text, n);
    dst[used + n] = '\0';
}

// Reads an ask, a result or a close into m; false when malformed.
bool Contract(const char* kind, const json::Value& args, store::Message* m) {
    if (std::strcmp(kind, "result") == 0) {
        m->kind = store::Kind::kResult;
        return true;
    }
    if (std::strcmp(kind, "close") == 0) {
        // The text is the device that settled it; social::Received writes
        // the line. reserved: bits 0-1 reason, bits 8-10 choice + 1.
        const json::Value close = args.Get("close");
        if (!m->ref[0] || !close.ok()) return false;
        m->kind = store::Kind::kClose;
        m->text[0] = '\0';
        close.Get("by").Str(m->text, sizeof(m->text));
        const json::Value reason = close.Get("reason");
        const int code = reason.Equals("answered") ? 0 : reason.Equals("expired") ? 1 : 2;
        double choice = -1;
        close.Get("choice").Num(&choice);
        m->reserved = static_cast<uint16_t>(code | ((std::clamp(static_cast<int>(choice), -1, 6) + 1) << 8));
        return true;
    }
    const json::Value a = args.Get("ask");
    const json::Value options = a.Get("options");
    const int count = options.Size();
    double risk = 1, deny = -1, expires = 0, free = 0;
    a.Get("risk").Num(&risk);
    a.Get("deny").Num(&deny);
    a.Get("expires").Num(&expires);
    a.Get("free").Num(&free);
    // Firmware 0.6.0 (features quiet and question.voice): a request marked
    // quiet is shown without an alert; a question with free text is
    // answered by voice and may offer only the option that skips it.
    const json::Value q = a.Get("quiet");
    const bool quiet = q.ok() && q.begin()[0] == 't';
    const bool spoken = a.Get("form").Equals("question") && free > 0;
    if (!a.ok() || count < (spoken ? 1 : 2) || count > ask::kMaxOptions || deny < 0 || deny >= count || expires <= m->at) return false;
    if (a.Get("kind").Equals("p0raw")) risk = 2;
    char summary[sizeof(m->text)];
    std::snprintf(summary, sizeof(summary), "%s", m->text);
    m->text[0] = '\0';
    // Options first in the budget: a summary is cut before an option is.
    char opt[ask::kMaxOptions][24] = {};
    size_t opt_bytes = 0;
    for (int i = 0; i < count; ++i) {
        options.At(i).Str(opt[i], sizeof(opt[i]));
        opt_bytes += std::strlen(opt[i]) + 1;
    }
    AppendFit(m->text, sizeof(m->text), summary, sizeof(m->text) - 1 - opt_bytes);
    for (int i = 0; i < count; ++i) {
        const char sep[2] = {ask::kSep, '\0'};
        AppendFit(m->text, sizeof(m->text), sep, 1);
        AppendFit(m->text, sizeof(m->text), opt[i], sizeof(opt[i]));
    }
    m->kind = store::Kind::kAsk;
    m->voice_ms = static_cast<uint16_t>(std::min<double>(expires - m->at, 65535.0));
    m->reserved = static_cast<uint16_t>(ask::Pack(std::clamp(static_cast<int>(risk), 0, 2), static_cast<int>(deny), count, -1) |
                                        (quiet ? ask::kQuiet : 0) | (spoken ? ask::kSpoken : 0));
    // Until it expires, the card looks for the outcome every few seconds; a
    // quiet request waits for the regular cycles (nobody is expected to
    // answer it soon, and the radio stays quiet at night).
    if (!quiet) Hurry(static_cast<int>(std::min<double>(expires - static_cast<double>(time(nullptr)), 900.0)));
    return true;
}

// Callbacks run while the poll's TLS connection is open, when memory is at
// its lowest: what arrives is kept in RAM and written to flash after the poll
// (an open FAT file alone costs a 4 KB buffer).
class Handler : public anetlite::Handler {
public:
    Reply replies[2];
    int reply_count = 0;
    int received = 0;
    // One poll takes one item (poll_limit) and is flushed before the next:
    // the cycle's stack is short, so these hold no more than that. A message
    // the store could not take (its mount fails for want of memory while the
    // node is up) stays here, across cycles, until it does: the hub has been
    // acknowledged, so this is its only copy. While it waits, further calls
    // are deferred and stay in the mailbox.
    static inline store::Message inbox[1]{};
    static inline int inbox_count = 0;
    struct Receipt {
        char from[64];
        char id[24];
        store::State state;
        int accepted;      // an Inbox's verdict on an answer: 1, 0, or -1 when not an answer
        int choice;        // the option that settled the request, -1 when unknown
        char reason[20];
        char by[32];
    } receipts[2];
    int receipt_count = 0;

    void Flush() {
        int held = 0;
        for (int i = 0; i < inbox_count; ++i) {
            if (social::Received(inbox[i])) continue;
            if (held != i) inbox[held] = inbox[i];
            ++held;
        }
        if (held) std::printf("HC anode store unavailable: %d message(s) held\n", held);
        inbox_count = held;
        for (int i = 0; i < receipt_count; ++i) {
            const Receipt& r = receipts[i];
            if (r.accepted >= 0) social::Verdict(r.from, r.id, r.accepted == 1, r.choice, r.reason);
            else social::Receipt(r.from, r.id, r.state);
        }
        receipt_count = 0;
    }

    const char* on_call(const anetlite::CallIn& c) override {
        if (std::strcmp(c.capability, kCapability) != 0) return "capability_not_public";
        const int contact = store::KnownContact(c.from);
        if (contact == store::kUnavailable) {
            // The store could not be mounted (memory): not a reason to refuse.
            std::printf("HC anode store unavailable: call from=%.16s deferred\n", c.from);
            return anetlite::kDefer;
        }
        if (contact == 0) {
            std::printf("HC anode denied from=%.24s (not a contact)\n", c.from);
            return "denied";
        }
        if (inbox_count >= static_cast<int>(sizeof(inbox) / sizeof(inbox[0]))) return anetlite::kDefer;   // offered again next poll
        const json::Value args = json::Parse(c.args, c.args_len);
        store::Message m{};
        if (!args.Get("id").Str(m.id, sizeof(m.id)) || !m.id[0]) return "invalid";
        std::snprintf(m.peer, sizeof(m.peer), "%s", c.from);
        double at = 0;
        m.at = args.Get("at").Num(&at) && at > 0 ? static_cast<uint32_t>(at) : static_cast<uint32_t>(time(nullptr));
        m.dir = store::Dir::kIn;
        m.state = store::State::kReceived;
        char kind[12] = "text";
        args.Get("kind").Str(kind, sizeof(kind));
        m.kind = std::strcmp(kind, "voice") == 0    ? store::Kind::kVoice
                 : std::strcmp(kind, "quick") == 0  ? store::Kind::kQuick
                 : std::strcmp(kind, "task") == 0   ? store::Kind::kTaskRequest
                 : std::strcmp(kind, "answer") == 0 ? store::Kind::kTaskAnswer
                 : std::strcmp(kind, "notice") == 0 ? store::Kind::kNotice
                                                    : store::Kind::kText;
        args.Get("text").Str(m.text, sizeof(m.text));
        args.Get("reply_to").Str(m.ref, sizeof(m.ref));
        double ms = 0;
        if (args.Path("voice.ms").Num(&ms)) m.voice_ms = static_cast<uint16_t>(std::min(ms, 65535.0));
        // ANet Inbox contract 1.0: priority of a notice; asks, results and
        // closes from an Inbox (a contact marked as one). Anything else from
        // an Inbox, and an ask from anyone else, is shown as plain text.
        double pri = 1;
        if (m.kind == store::Kind::kNotice && args.Get("pri").Num(&pri)) {
            m.reserved = static_cast<uint16_t>(std::clamp(static_cast<int>(pri), 0, 2) + 1);
        }
        if (std::strcmp(kind, "ask") == 0 || std::strcmp(kind, "result") == 0 || std::strcmp(kind, "close") == 0) {
            // From the contact index: reading the contact from the store can
            // fail in the middle of a cycle, and an ask would then be shown
            // as a plain, quiet notice.
            if (store::KnownAgent(c.from) != 1 || !Contract(kind, args, &m)) {
                m.kind = store::Kind::kNotice;
                m.reserved = 0;
            }
        }
        inbox[inbox_count++] = m;
        ++received;
        if (reply_count < static_cast<int>(sizeof(replies) / sizeof(replies[0]))) {
            Reply& r = replies[reply_count++];
            std::snprintf(r.task, sizeof(r.task), "%s", c.task);
            std::snprintf(r.id, sizeof(r.id), "%s", m.id);
        }
        std::printf("HC anode received id=%s kind=%s from=%.16s\n", m.id, kind, c.from);
        return nullptr;
    }

    void on_result(const anetlite::ResultIn& r) override {
        if (!r.deliverable || !r.done) return;
        json::Value v = json::Parse(reinterpret_cast<const char*>(r.deliverable), r.deliverable_len);
        // A card answers with the acknowledgement itself; an anet daemon (an
        // ANet Inbox) carries the provider's answer as text in
        // evidence.observed_state.
        char observed[384];
        if (!v.Get("id").ok()) {
            const json::Value ev = v.Path("evidence.observed_state");
            if (ev.IsString() && ev.Str(observed, sizeof(observed))) v = json::Parse(observed, std::strlen(observed));
        }
        char id[24] = "", state[16] = "";
        v.Get("id").Str(id, sizeof(id));
        v.Get("state").Str(state, sizeof(state));
        if (!id[0]) {
            std::printf("HC anode result unread from=%.16s len=%u head=\"%.*s\"\n", r.from, static_cast<unsigned>(r.deliverable_len),
                        static_cast<int>(std::min<size_t>(r.deliverable_len, 60)), reinterpret_cast<const char*>(r.deliverable));
            return;
        }
        const store::State s = std::strcmp(state, "read") == 0 ? store::State::kRead : store::State::kDelivered;
        if (receipt_count < static_cast<int>(sizeof(receipts) / sizeof(receipts[0]))) {
            Receipt& rc = receipts[receipt_count++];
            std::snprintf(rc.from, sizeof(rc.from), "%s", r.from);
            std::snprintf(rc.id, sizeof(rc.id), "%s", id);
            rc.state = s;
            // An Inbox's verdict on an answer: the first answer to arrive wins.
            const json::Value accepted = v.Get("accepted");
            rc.accepted = accepted.ok() ? (accepted.begin()[0] == 't' ? 1 : 0) : -1;
            rc.reason[0] = rc.by[0] = '\0';
            v.Get("reason").Str(rc.reason, sizeof(rc.reason));
            v.Get("by").Str(rc.by, sizeof(rc.by));
            double choice = -1;
            rc.choice = v.Get("choice").Num(&choice) ? static_cast<int>(choice) : -1;
        }
        std::printf("HC anode receipt id=%s state=%s verified=%d\n", id, state, r.receipt_verified);
    }

    void on_dropped(uint64_t mailbox_id, const char* reason) override {
        std::printf("HC anode dropped mailbox_id=%llu reason=%s\n", static_cast<unsigned long long>(mailbox_id), reason);
    }
    void on_deferred(uint64_t mailbox_id, const char* why) override {
        std::printf("HC anode deferred mailbox_id=%llu why=%s heap_largest=%u\n", static_cast<unsigned long long>(mailbox_id), why,
                    static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
    }
};

class Progress : public anetlite::PowProgress {
public:
    bool step(uint64_t tried, uint64_t expected) override {
        const int pct = expected ? static_cast<int>(std::min<uint64_t>(99, tried * 100 / expected)) : 0;
        if (pct != last_) {
            last_ = pct;
            xSemaphoreTake(lock, portMAX_DELAY);
            status.pow_percent = pct;
            xSemaphoreGive(lock);
            if (pct % 10 == 0) std::printf("HC anode pow pct=%d tried=%llu\n", pct, static_cast<unsigned long long>(tried));
        }
        // Called every 16384 attempts (about 0.6 s): a short sleep lets the
        // idle task feed the watchdog; the task also runs at idle priority.
        vTaskDelay(pdMS_TO_TICKS(10));
        return !reset_request.load() && !voice::LendWanted();
    }

private:
    int last_ = -1;
};

// ----------------------------------------------------------------- cycle ----

void Fail(const char* what, const anetlite::Status& s) {
    std::printf("HC anode %s failed err=%s http=%d reason=%s\n", what, anetlite::err_name(s.err), s.http, s.reason);
    xSemaphoreTake(lock, portMAX_DELAY);
    ++status.failures;
    std::snprintf(status.state, sizeof(status.state), "%s失败", std::strcmp(what, "register") == 0 ? "注册" : "连接");
    xSemaphoreGive(lock);
}

const char* KindName(store::Kind k) {
    switch (k) {
        case store::Kind::kVoice: return "voice";
        case store::Kind::kQuick: return "quick";
        case store::Kind::kTaskRequest: return "task";
        case store::Kind::kTaskAnswer: return "answer";
        case store::Kind::kNotice: return "notice";
        case store::Kind::kAsk: return "ask";
        case store::Kind::kResult: return "result";
        case store::Kind::kClose: return "close";
        case store::Kind::kText: break;
    }
    return "text";
}

// Sends queued messages; returns the number sent.
int SendPending(anetlite::Node& node) {
    // The messages and the request arguments live on the heap: the cycle's
    // stack is needed by the TLS handshake under the call.
    constexpr size_t kArgs = sizeof(store::Message::text) * 3 + 200;   // the text twice for a spoken answer
    store::Message* pending =
        static_cast<store::Message*>(heap_caps_malloc(4 * sizeof(store::Message) + kArgs, MALLOC_CAP_8BIT));
    if (!pending) return 0;
    char* args = reinterpret_cast<char*>(pending + 4);
    const int n = store::Pending(pending, 4);
    int sent = 0;
    for (int i = 0; i < n && !voice::LendWanted(); ++i) {
        store::Message& m = pending[i];
        if (std::strncmp(m.peer, "bafy", 4) != 0) continue;   // a contact whose card had no identity yet
        if (m.state == store::State::kSent) continue;         // waiting for the receipt
        if (nearby::Claimed(m.id)) continue;                  // being delivered directly
        int len = std::snprintf(args, kArgs, "{\"id\":\"%s\",\"kind\":\"%s\",\"at\":%lu,\"text\":\"", m.id,
                                KindName(m.kind), static_cast<unsigned long>(m.at));
        len += json::Escape(m.text, args + len, kArgs - len);
        len += std::snprintf(args + len, kArgs - len, "\"");
        if (m.ref[0]) len += std::snprintf(args + len, kArgs - len, ",\"reply_to\":\"%s\"", m.ref);
        if (m.kind == store::Kind::kVoice) {
            len += std::snprintf(args + len, kArgs - len, ",\"voice\":{\"fmt\":\"mulaw\",\"rate\":16000,\"ms\":%u}",
                                 m.voice_ms);
        }
        if (m.kind == store::Kind::kTaskAnswer && m.reserved == ask::kSpokenAnswer) {
            // A spoken answer to an Inbox's question: the transcript, for this once.
            len += std::snprintf(args + len, kArgs - len, ",\"answer\":{\"text\":\"");
            len += json::Escape(m.text, args + len, kArgs - len);
            len += std::snprintf(args + len, kArgs - len, "\",\"scope\":\"once\"}");
        } else if (m.kind == store::Kind::kTaskAnswer && m.reserved) {
            // An answer to an Inbox's ask: the chosen option, for this once.
            len += std::snprintf(args + len, kArgs - len, ",\"answer\":{\"choice\":%u,\"scope\":\"once\"}", m.reserved - 1u);
        }
        std::snprintf(args + len, kArgs - len, "}");
        char clip[48], name[32];
        store::VoicePath(m.id, clip, sizeof(clip));
        std::snprintf(name, sizeof(name), "%s.ul", m.id);
        // To an ANet Inbox a voice message goes as its transcript: anet 0.3.9
        // takes a capability's files only in the number its rule fixes, and the
        // Inbox's message.send/1 takes none.
        const bool to_agent = m.kind == store::Kind::kVoice && store::KnownAgent(m.peer) == 1;
        FileSource source(m.kind == store::Kind::kVoice && !to_agent ? clip : "");
        anetlite::FileOut file{name, "audio/basic", &source};
        const bool voice = m.kind == store::Kind::kVoice && !to_agent && source.size() > 0;
        char task[anetlite::kTaskIdMax];
        store::Release();
        std::printf("HC anode mem stage=send heap_free=%lu largest=%u\n", static_cast<unsigned long>(esp_get_free_heap_size()),
                    heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        const anetlite::Status s = node.call(m.peer, kCapability, args, voice ? &file : nullptr, voice ? 1 : 0, task);
        if (s.ok()) {
            store::SetState(m.peer, m.id, store::State::kSent);
            ++sent;
            std::printf("HC anode sent id=%s kind=%s task=%s\n", m.id, KindName(m.kind), task);
        } else {
            Fail("send", s);
            std::printf("HC anode send peer=\"%s\" len=%u\n", m.peer, static_cast<unsigned>(std::strlen(m.peer)));
            const bool permanent = s.err == anetlite::Err::Invalid || s.err == anetlite::Err::PeerUnknown || s.err == anetlite::Err::PeerKeys ||
                                   s.err == anetlite::Err::TooLarge || m.attempts + 1 >= kMaxSendAttempts;
            store::SetState(m.peer, m.id, permanent ? store::State::kFailed : store::State::kQueued);
            if (permanent && m.kind == store::Kind::kTaskAnswer && m.reserved && m.ref[0]) social::AnswerFailed(m.peer, m.ref);
            if (s.err == anetlite::Err::Transport) break;   // the network is down: try later
        }
    }
    heap_caps_free(pending);
    return sent;
}

void AllowContacts(anetlite::Node& node) {
    for (int i = 0; i < store::ContactCount(); ++i) {
        store::Contact c{};
        if (store::ContactAt(i, &c) && std::strncmp(c.aid, "bafy", 4) == 0 && !node.allowed(c.aid)) node.allow(c.aid);
    }
}

// The hub transport outlives the cycle. Between cycles it holds no connection,
// only the HTTP client (about 4 KB) and the TLS session, so that the next
// cycle's first exchange resumes the session instead of making a full
// handshake (about 6 s: the pinned chain has two P-384 signatures, which the
// C6 checks in software).
HubTransport* hub_transport = nullptr;

bool Cycle() {
    Storage storage;
    if (!hub_transport) hub_transport = new (std::nothrow) HubTransport(kHub);
    if (!hub_transport) {
        SetState("内存不足");
        return false;
    }
    HubTransport& transport = *hub_transport;
    transport.Prepare();
    anetlite_idf::SystemClock clock;
    anetlite_idf::HwRandom random;
    Handler handler;
    Sinks sinks;
    anetlite::NodeOptions options;
    options.name = "ANet Card";
    options.poll_limit = 1;
    std::printf("HC anode mem stage=enter heap_free=%lu\n", static_cast<unsigned long>(esp_get_free_heap_size()));
    auto* node = new (std::nothrow) anetlite::Node(transport, storage, clock, random, handler, &sinks, options);
    std::printf("HC anode mem stage=node heap_free=%lu node_impl=%u\n", static_cast<unsigned long>(esp_get_free_heap_size()),
                static_cast<unsigned>(anetlite::Node::impl_size()));
    if (!node) {
        SetState("内存不足");
        return false;
    }
    bool ok = true;
    handler.Flush();   // a message held from the last cycle, while the most memory is free
    anetlite::Status s = node->begin();
    std::printf("HC anode begin heap_free=%lu largest=%u\n", static_cast<unsigned long>(esp_get_free_heap_size()),
                heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    if (s.err == anetlite::Err::NoIdentity) {
        SetState("生成身份");
        s = node->create_identity();
        if (!s.ok()) Fail("identity", s);
    }
    if (node->has_identity()) {
        xSemaphoreTake(lock, portMAX_DELAY);
        status.identity = true;
        std::snprintf(status.aid, sizeof(status.aid), "%s", node->aid());
        xSemaphoreGive(lock);
    }
    if (s.ok() && !node->registered()) {
        SetState("注册中");
        store::Release();
        s = node->sync_hub();
        if (s.ok()) {
            Progress progress;
            vTaskPrioritySet(nullptr, tskIDLE_PRIORITY);   // the proof of work takes minutes
            s = node->register_node(&progress);
            vTaskPrioritySet(nullptr, 2);
        }
        xSemaphoreTake(lock, portMAX_DELAY);
        status.pow_percent = -1;
        xSemaphoreGive(lock);
        if (!s.ok()) Fail("register", s);
    }
    if (s.ok() && node->registered()) {
        xSemaphoreTake(lock, portMAX_DELAY);
        status.registered = true;
        xSemaphoreGive(lock);
        if (allow_dirty.exchange(false)) AllowContacts(*node);
        // The first exchange opens the connection (the TLS session of the last
        // cycle resumed, or a full handshake: certificate chain and key
        // exchange, the heap's lowest point): a poll, which holds the least
        // memory of its own. Receipts and sends follow on the same connection.
        int handled = 0;
        bool more = true;
        int sent = 0;
        // A backlog drains on the open connection, about 2 s an item, for up
        // to kPollBudgetUs; the rest is left to the next cycle, which starts
        // at once (below) rather than after the screen-off period. A message
        // held for the store ends the round: further calls would only be
        // deferred, and each deferral counts towards refusing them.
        const int64_t poll_start = esp_timer_get_time();
        for (int round = 0; more && !voice::LendWanted() && round < kMaxPollRounds &&
                            (round < 3 || esp_timer_get_time() - poll_start < kPollBudgetUs);
             ++round) {
            store::Release();
            s = node->poll(&handled, &more);
            handler.Flush();
            if (!s.ok()) {
                Fail("poll", s);
                ok = false;
                break;
            }
            if (handler.inbox_count) break;
        }
        if (ok && more) {
            std::printf("HC anode mailbox not empty: next cycle now\n");
            kick_at = esp_timer_get_time();
            kicked = true;
        }
        std::printf("HC anode mem stage=polled heap_free=%lu largest=%u\n", static_cast<unsigned long>(esp_get_free_heap_size()),
                    heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        // The poll's connection stays open for the receipts and sends: the hub
        // keeps it alive, and a new handshake at this point (the node's and
        // the message's buffers allocated, a 6-7 KB largest block) stalled or
        // failed for want of memory. It closes at the end of the cycle.
        if (s.ok()) {
            while (pending_reply_count > 0 && !voice::LendWanted()) {
                const Reply& r = pending_replies[0];
                char result[64];
                std::snprintf(result, sizeof(result), "{\"id\":\"%s\",\"state\":\"delivered\"}", r.id);
                store::Release();
                const anetlite::Status rs = node->respond_result(r.task, true, result, "");
                if (!rs.ok()) {
                    Fail("receipt", rs);
                    if (rs.err == anetlite::Err::Transport) break;   // kept for the next cycle
                } else {
                    std::printf("HC anode receipt sent id=%s\n", r.id);
                }
                std::memmove(pending_replies, pending_replies + 1, (pending_reply_count - 1) * sizeof(Reply));
                --pending_reply_count;
            }
            sent += SendPending(*node);
        }
        handler.Flush();
        for (int i = 0; i < handler.reply_count; ++i) QueueReply(handler.replies[i]);
        if (handler.reply_count) kicked = true;   // the receipts go out in a fresh cycle
        store::Release();
        if (s.ok()) node->maintain_keys(false);
        xSemaphoreTake(lock, portMAX_DELAY);
        status.sent += sent;
        status.received += handler.received;
        if (ok) {
            status.last_ok = static_cast<uint32_t>(time(nullptr));
            std::snprintf(status.state, sizeof(status.state), "%s", "已连接");
        }
        xSemaphoreGive(lock);
    } else {
        ok = false;
    }
    delete node;
    transport.Close();   // the TLS context goes; the session stays for the next cycle
    handler.Flush();   // the node's memory is back: the store mounts
    return ok;
}

void CycleTask(void*) {
    const uint32_t before = esp_get_free_heap_size();
    const int64_t t0 = esp_timer_get_time();
    if (reset_request.exchange(false)) {
        if (hub_transport) hub_transport->Reset();
        store::BlobWipe();
        xSemaphoreTake(lock, portMAX_DELAY);
        status = Status{};
        status.pow_percent = -1;
        xSemaphoreGive(lock);
    }
    heap_caps_monitor_local_minimum_free_size_start();
#ifdef CONFIG_HEAP_TRACING_STANDALONE
    // Diagnostic builds: the allocations a cycle leaves behind (leak mode).
    static heap_trace_record_t trace_records[160];
    static bool trace_ready = heap_trace_init_standalone(trace_records, 160) == ESP_OK;
    if (trace_ready) heap_trace_start(HEAP_TRACE_LEAKS);
#endif
    const bool ok = Cycle();
#ifdef CONFIG_HEAP_TRACING_STANDALONE
    if (trace_ready) {
        heap_trace_stop();
        // Copied out one record at a time: heap_trace_dump() prints inside its
        // critical section and trips the interrupt watchdog.
        const size_t n = heap_trace_get_count();
        std::printf("HC anode trace begin count=%u\n", static_cast<unsigned>(n));
        for (size_t i = 0; i < n; ++i) {
            heap_trace_record_t r;
            if (heap_trace_get(i, &r) != ESP_OK) break;
            std::printf("HC anode trace %p %u", r.address, static_cast<unsigned>(r.size));
            for (int d = 0; d < CONFIG_HEAP_TRACING_STACK_DEPTH; ++d) std::printf(" %p", r.alloced_by[d]);
            std::printf("\n");
        }
        std::printf("HC anode trace end\n");
    }
#endif
    const size_t cycle_min = heap_caps_get_minimum_free_size(MALLOC_CAP_DEFAULT);
    heap_caps_monitor_local_minimum_free_size_stop();
    uint32_t mounts = 0, mount_ms = 0, failed = 0;
    store::MountStats(&mounts, &mount_ms, &failed);
    std::printf("HC anode store mounts=%lu mount_ms=%lu failed=%lu\n", static_cast<unsigned long>(mounts),
                static_cast<unsigned long>(mount_ms), static_cast<unsigned long>(failed));
    xSemaphoreTake(lock, portMAX_DELAY);
    ++status.cycles;
    xSemaphoreGive(lock);
    std::printf("HC anode cycle ok=%d ms=%lld heap_before=%lu heap_min=%lu stack_left=%u\n", ok,
                (esp_timer_get_time() - t0) / 1000, static_cast<unsigned long>(before),
                static_cast<unsigned long>(cycle_min), uxTaskGetStackHighWaterMark(nullptr));
    const int64_t done_at = esp_timer_get_time();
    // While an answer is awaited (an ask is open, a message to an agent just
    // went out), the next cycle comes sooner.
    const int64_t period = done_at < fast_until.load() ? kHurryPeriodUs : emu_page::Playing() ? kPlayingPeriodUs : power::ScreenOn() ? kScreenOnPeriodUs : kScreenOffPeriodUs;
    next_cycle = done_at + (ok ? period : kRetryUs);
    cycle_done = true;   // Tick returns the stack once this task is gone
    vTaskDelete(nullptr);
}

}  // namespace

void Init() {
    if (!lock) lock = xSemaphoreCreateMutex();
    status.pow_percent = -1;
    std::snprintf(status.state, sizeof(status.state), "%s", "未连接");
    // The identity is read from storage without the network (begin() only),
    // so that the AID is known before the first cycle (contact exchange).
    Storage storage;
    anetlite_idf::HttpTransport transport(kHub);
    anetlite_idf::SystemClock clock;
    anetlite_idf::HwRandom random;
    Handler handler;
    auto* node = new (std::nothrow) anetlite::Node(transport, storage, clock, random, handler);
    if (node && node->begin().ok()) {
        status.identity = true;
        status.registered = node->registered();
        std::snprintf(status.aid, sizeof(status.aid), "%s", node->aid());
        std::snprintf(status.state, sizeof(status.state), "%s", status.registered ? "待连接" : "待注册");
    }
    delete node;
}

void Tick(int64_t now, bool may_start) {
    if (running.load()) {
        if (cycle_done.load() && cycle_task && eTaskGetState(cycle_task) == eDeleted) {
            cycle_task = nullptr;
            if (borrowed) voice::ReturnIdle();
            borrowed = false;
            running = false;
        }
        return;
    }
    if (!may_start) return;
    if (now < next_cycle && !kicked.load()) return;
    if (kicked.load() && now < kick_at.load()) return;
    if (!hw::NetConnected() || !hw::TimeValid() || !store::Ready()) return;
    if (hw::I2cNfcActive()) return;   // an NFC session runs: its timing and the TLS memory come first
    if (cardsync::Busy()) return;
    if (nearby::Busy()) return;   // a direct transfer holds about 9 KB; the cycle waits for it
    // Voice turns and recordings have the memory first.
    if (voice::Current() != voice::Mode::kIdle || voice::Get().busy || voice::Get().replying) return;
    // The cycle unmounts the store before its exchanges anyway; a mount left
    // from a write (about 7.5 KB, released after 45 s idle) must not hold the
    // cycle back.
    if (esp_get_free_heap_size() < kMinHeap && store::Mounted()) store::Release();
    if (esp_get_free_heap_size() < kMinHeap) return;
    size_t size = 0;
    uint8_t* stack = voice::BorrowIdle(&size);
    if (!stack || size < kStack) {
        if (stack) voice::ReturnIdle();
        return;
    }
    borrowed = true;
    running = true;
    // The memory works on the TF card: both together leave less than 2 KB. The fetch waits, 20 s at most; then the card is let go between two uses.
    static int64_t waits_since = 0;
    if (mind::OnTf()) {
        voice::ReturnIdle();
        borrowed = false;
        running = false;
        if (!waits_since) waits_since = now;
        else if (now - waits_since > 20000000) mind::Rest(true);
        return;
    }
    waits_since = 0;
    kicked = false;
    cycle_done = false;
    cycle_task = xTaskCreateStatic(CycleTask, "anode", kStack / sizeof(StackType_t), nullptr, 2,
                                   reinterpret_cast<StackType_t*>(stack), &cycle_tcb);
    if (!cycle_task) {
        voice::ReturnIdle();
        borrowed = false;
        running = false;
        next_cycle = now + kRetryUs;
    }
}

bool Busy() { return running.load(); }

void Kick(int delay_ms) {
    // After a recording its buffers are released first (the default 2 s); a
    // wake from the local network has nothing to wait for.
    kick_at = esp_timer_get_time() + static_cast<int64_t>(std::clamp(delay_ms, 0, 10000)) * 1000;
    kicked = true;
    allow_dirty = true;
}

void AnswerQueued() { Kick(200); }

void Hurry(int seconds) {
    const int64_t until = esp_timer_get_time() + static_cast<int64_t>(std::clamp(seconds, 0, 900)) * 1000000LL;
    if (until > fast_until.load()) fast_until = until;   // read when the next cycle is scheduled
}

bool Waiting() { return esp_timer_get_time() < fast_until.load(); }

Status Get() {
    xSemaphoreTake(lock, portMAX_DELAY);
    Status s = status;
    xSemaphoreGive(lock);
    return s;
}

const char* Aid() {
    static char aid[64];
    xSemaphoreTake(lock, portMAX_DELAY);
    std::snprintf(aid, sizeof(aid), "%s", status.aid);
    xSemaphoreGive(lock);
    return aid;
}

void Reset() {
    reset_request = true;
    kicked = true;
}

void PrintStatus() {
    const Status s = Get();
    std::printf("HC anode identity=%d registered=%d pow=%d aid=%s state=%s cycles=%d sent=%d received=%d failures=%d "
                "last_ok=%lu running=%d\n",
                s.identity, s.registered, s.pow_percent, s.aid[0] ? s.aid : "-", s.state, s.cycles, s.sent, s.received,
                s.failures, static_cast<unsigned long>(s.last_ok), running.load());
}

// Console: what a new cycle is waiting for (the conditions in Tick).
void PrintWait() {
    const int64_t now = esp_timer_get_time();
    const voice::Status v = voice::Get();
    std::printf("HC anode wait next_in_s=%lld kicked=%d net=%d time=%d store=%d nfc=%d sync=%d voice_idle=%d heap=%u min=%u\n",
                (next_cycle - now) / 1000000, kicked.load(), hw::NetConnected(), hw::TimeValid(), store::Ready(),
                hw::I2cNfcActive(), cardsync::Busy(),
                v.mode == voice::Mode::kIdle && !v.busy && !v.replying, static_cast<unsigned>(esp_get_free_heap_size()),
                static_cast<unsigned>(kMinHeap));
}

}  // namespace anode
