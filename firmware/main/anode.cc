#include "anode.h"
#include "hub_ca.h"

#include "cardsync.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <new>

#include <esp_heap_caps.h>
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
constexpr int64_t kScreenOffPeriodUs = 180 * 1000000LL;
constexpr int64_t kRetryUs = 60 * 1000000LL;
constexpr uint32_t kMinHeap = 36 * 1024;   // below this a cycle waits
constexpr int kMaxSendAttempts = 8;

SemaphoreHandle_t lock = nullptr;
Status status{};
std::atomic<bool> running{false};
std::atomic<bool> kicked{true};
std::atomic<int64_t> kick_at{0};   // a kicked cycle waits for this (the voice session to settle)
std::atomic<bool> reset_request{false};
std::atomic<bool> allow_dirty{true};
std::atomic<bool> cycle_done{false};
StaticTask_t cycle_tcb;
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
        bool ok = inner_.exchange(r, response);
        if (!ok && inner_.ca_pem && inner_.verify_failed() && !voice::LendWanted()) {
            std::printf("HC anode tls hub root not accepted: using the certificate bundle\n");
            inner_.use_ca(nullptr);
            ok = inner_.exchange(r, response);
        }
        return ok;
    }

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

// Callbacks run while the poll's TLS connection is open, when memory is at
// its lowest: what arrives is kept in RAM and written to flash after the poll
// (an open FAT file alone costs a 4 KB buffer).
class Handler : public anetlite::Handler {
public:
    Reply replies[2];
    int reply_count = 0;
    int received = 0;
    // One poll takes one item (poll_limit) and is flushed before the next:
    // the cycle's stack is short, so these hold no more than that.
    store::Message inbox[1];
    int inbox_count = 0;
    struct Receipt {
        char from[64];
        char id[24];
        store::State state;
    } receipts[2];
    int receipt_count = 0;

    void Flush() {
        for (int i = 0; i < inbox_count; ++i) social::Received(inbox[i]);
        for (int i = 0; i < receipt_count; ++i) social::Receipt(receipts[i].from, receipts[i].id, receipts[i].state);
        inbox_count = receipt_count = 0;
    }

    const char* on_call(const anetlite::CallIn& c) override {
        if (std::strcmp(c.capability, kCapability) != 0) return "capability_not_public";
        if (store::FindContact(c.from) < 0) return "denied";
        if (inbox_count >= static_cast<int>(sizeof(inbox) / sizeof(inbox[0]))) return "busy";   // offered again next poll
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
        const json::Value v = json::Parse(reinterpret_cast<const char*>(r.deliverable), r.deliverable_len);
        char id[24] = "", state[16] = "";
        v.Get("id").Str(id, sizeof(id));
        v.Get("state").Str(state, sizeof(state));
        if (!id[0]) return;
        const store::State s = std::strcmp(state, "read") == 0 ? store::State::kRead : store::State::kDelivered;
        if (receipt_count < static_cast<int>(sizeof(receipts) / sizeof(receipts[0]))) {
            Receipt& rc = receipts[receipt_count++];
            std::snprintf(rc.from, sizeof(rc.from), "%s", r.from);
            std::snprintf(rc.id, sizeof(rc.id), "%s", id);
            rc.state = s;
        }
        std::printf("HC anode receipt id=%s state=%s verified=%d\n", id, state, r.receipt_verified);
    }

    void on_dropped(uint64_t mailbox_id, const char* reason) override {
        std::printf("HC anode dropped mailbox_id=%llu reason=%s\n", static_cast<unsigned long long>(mailbox_id), reason);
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
        case store::Kind::kText: break;
    }
    return "text";
}

// Sends queued messages; returns the number sent.
int SendPending(anetlite::Node& node) {
    // The messages and the request arguments live on the heap: the cycle's
    // stack is needed by the TLS handshake under the call.
    constexpr size_t kArgs = sizeof(store::Message::text) * 2 + 200;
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
        int len = std::snprintf(args, kArgs, "{\"id\":\"%s\",\"kind\":\"%s\",\"at\":%lu,\"text\":\"", m.id,
                                KindName(m.kind), static_cast<unsigned long>(m.at));
        len += json::Escape(m.text, args + len, kArgs - len);
        len += std::snprintf(args + len, kArgs - len, "\"");
        if (m.ref[0]) len += std::snprintf(args + len, kArgs - len, ",\"reply_to\":\"%s\"", m.ref);
        if (m.kind == store::Kind::kVoice) {
            len += std::snprintf(args + len, kArgs - len, ",\"voice\":{\"fmt\":\"mulaw\",\"rate\":16000,\"ms\":%u}",
                                 m.voice_ms);
        }
        std::snprintf(args + len, kArgs - len, "}");
        char clip[48], name[32];
        store::VoicePath(m.id, clip, sizeof(clip));
        std::snprintf(name, sizeof(name), "%s.ul", m.id);
        FileSource source(m.kind == store::Kind::kVoice ? clip : "");
        anetlite::FileOut file{name, "audio/basic", &source};
        const bool voice = m.kind == store::Kind::kVoice && source.size() > 0;
        char task[anetlite::kTaskIdMax];
        store::Release();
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

bool Cycle() {
    Storage storage;
    HubTransport transport(kHub);
    anetlite_idf::SystemClock clock;
    anetlite_idf::HwRandom random;
    Handler handler;
    Sinks sinks;
    anetlite::NodeOptions options;
    options.name = "ANet Card";
    options.poll_limit = 1;
    auto* node = new (std::nothrow) anetlite::Node(transport, storage, clock, random, handler, &sinks, options);
    if (!node) {
        SetState("内存不足");
        return false;
    }
    bool ok = true;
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
        const int sent = SendPending(*node);
        int handled = 0;
        bool more = true;
        for (int round = 0; round < 3 && more && !voice::LendWanted(); ++round) {
            store::Release();
            s = node->poll(&handled, &more);
            handler.Flush();   // each poll's connection is closed when it returns
            if (!s.ok()) {
                Fail("poll", s);
                ok = false;
                break;
            }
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
    return ok;
}

void CycleTask(void*) {
    const uint32_t before = esp_get_free_heap_size();
    const int64_t t0 = esp_timer_get_time();
    if (reset_request.exchange(false)) {
        store::BlobWipe();
        xSemaphoreTake(lock, portMAX_DELAY);
        status = Status{};
        status.pow_percent = -1;
        xSemaphoreGive(lock);
    }
    heap_caps_monitor_local_minimum_free_size_start();
    const bool ok = Cycle();
    const size_t cycle_min = heap_caps_get_minimum_free_size(MALLOC_CAP_DEFAULT);
    heap_caps_monitor_local_minimum_free_size_stop();
    uint32_t mounts = 0, mount_ms = 0;
    store::MountStats(&mounts, &mount_ms);
    std::printf("HC anode store mounts=%lu mount_ms=%lu\n", static_cast<unsigned long>(mounts),
                static_cast<unsigned long>(mount_ms));
    xSemaphoreTake(lock, portMAX_DELAY);
    ++status.cycles;
    xSemaphoreGive(lock);
    std::printf("HC anode cycle ok=%d ms=%lld heap_before=%lu heap_min=%lu stack_left=%u\n", ok,
                (esp_timer_get_time() - t0) / 1000, static_cast<unsigned long>(before),
                static_cast<unsigned long>(cycle_min), uxTaskGetStackHighWaterMark(nullptr));
    next_cycle = esp_timer_get_time() + (ok ? (power::ScreenOn() ? kScreenOnPeriodUs : kScreenOffPeriodUs) : kRetryUs);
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

void Tick(int64_t now) {
    if (running.load()) {
        if (cycle_done.load() && cycle_task && eTaskGetState(cycle_task) == eDeleted) {
            cycle_task = nullptr;
            if (borrowed) voice::ReturnIdle();
            borrowed = false;
            running = false;
        }
        return;
    }
    if (now < next_cycle && !kicked.load()) return;
    if (kicked.load() && now < kick_at.load()) return;
    if (!hw::NetConnected() || !hw::TimeValid() || !store::Ready()) return;
    if (hw::I2cNfcActive()) return;   // an NFC session runs: its timing and the TLS memory come first
    if (cardsync::Busy()) return;
    // Voice turns and recordings have the memory first.
    if (voice::Current() != voice::Mode::kIdle || voice::Get().busy || voice::Get().replying) return;
    if (esp_get_free_heap_size() < kMinHeap) return;
    size_t size = 0;
    uint8_t* stack = voice::BorrowIdle(&size);
    if (!stack || size < kStack) {
        if (stack) voice::ReturnIdle();
        return;
    }
    borrowed = true;
    kicked = false;
    cycle_done = false;
    running = true;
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

void Kick() {
    kick_at = esp_timer_get_time() + 2000000;   // after a recording, its buffers are released first
    kicked = true;
    allow_dirty = true;
}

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

}  // namespace anode
