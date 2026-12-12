// Two anetlite nodes through the fake hub: identity, registration with a
// proof of work, key sets, directory lookups, a capability call each way
// (first contact, then under the granted capability), a 256 KiB attachment
// streamed from a source into a sink, refusals, and the library's heap use.
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "../../src/cbor.h"
#include "../../src/crypto.h"
#include "../../src/node_impl.h"
#include "alloc_track.h"
#include "anetlite/anetlite.h"
#include "cborb.h"
#include "fakehub.h"
#include "testutil.h"

using namespace anetlite;

namespace {

class MemStorage : public Storage {
public:
    std::map<std::string, std::vector<uint8_t>> m;
    // Reads of keys starting with this fail, as if the store could not be mounted.
    std::string unavailable;
    int get(const char* key, uint8_t* buf, size_t cap) override {
        alloc_track::Pause p;
        if (!unavailable.empty() && strncmp(key, unavailable.c_str(), unavailable.size()) == 0) return kStorageUnavailable;
        auto it = m.find(key);
        if (it == m.end()) return -1;
        if (buf && it->second.size() <= cap) memcpy(buf, it->second.data(), it->second.size());
        return static_cast<int>(it->second.size());
    }
    bool set(const char* key, const uint8_t* d, size_t n) override {
        alloc_track::Pause p;
        if (strlen(key) > 15) return false;
        m[key].assign(d, d + n);
        return true;
    }
    bool erase(const char* key) override {
        alloc_track::Pause p;
        return m.erase(key) > 0;
    }
};

class HubClock : public Clock {
public:
    explicit HubClock(fakehub::FakeHub& h) : h_(h) {}
    uint64_t now_ms() override { return h_.now; }

private:
    fakehub::FakeHub& h_;
};

class DetRandom : public Random {
public:
    explicit DetRandom(uint8_t tag) : tag_(tag) {}
    void fill(uint8_t* p, size_t n) override {
        while (n) {
            uint8_t in[9], d[32];
            in[0] = tag_;
            put_be64(in + 1, ctr_++);
            sha256(in, 9, d);
            size_t k = n < 32 ? n : 32;
            memcpy(p, d, k);
            p += k;
            n -= k;
        }
    }

private:
    uint8_t tag_;
    uint64_t ctr_ = 0;
};

struct MemSink : ByteSink {
    std::vector<uint8_t>* dst;
    bool* committed;
    std::vector<uint8_t> buf;
    bool write(const uint8_t* p, size_t n) override {
        alloc_track::Pause q;
        buf.insert(buf.end(), p, p + n);
        return true;
    }
    void close(bool commit) override {
        alloc_track::Pause q;
        if (commit) {
            *dst = buf;
            *committed = true;
        }
        delete this;
    }
};

struct MemSinks : SinkProvider {
    std::vector<uint8_t> last;
    bool committed = false;
    int opened = 0;
    bool refuse = false;
    std::string last_name, last_mime;
    ByteSink* open(const SinkInfo& i) override {
        alloc_track::Pause q;
        if (refuse) return nullptr;
        ++opened;
        last_name = i.name;
        last_mime = i.mime;
        MemSink* s = new MemSink;
        s->dst = &last;
        s->committed = &committed;
        return s;
    }
};

struct TestHandler : Handler {
    std::vector<std::string> calls, results, statuses, messages;
    std::string last_task, last_args, last_deliverable;
    bool last_receipt = false, last_done = false;
    int files = 0;
    uint64_t file_size = 0;
    bool file_in_sink = false;
    const char* refuse = nullptr;
    int dropped = 0, deferred = 0;
    std::string last_drop;
    void on_dropped(uint64_t, const char* r) override {
        alloc_track::Pause q;
        ++dropped;
        last_drop = r;
    }
    void on_deferred(uint64_t, const char*) override { ++deferred; }
    const char* on_call(const CallIn& c) override {
        alloc_track::Pause q;
        calls.push_back(c.capability);
        last_task = c.task;
        last_args.assign(c.args, c.args_len);
        files = c.n_files;
        if (c.n_files) {
            file_size = c.files[0].size;
            file_in_sink = c.files[0].in_sink;
        }
        return refuse;
    }
    void on_message(const MessageIn& m) override {
        alloc_track::Pause q;
        messages.push_back(std::string(m.kind) + ":" + std::string(m.text, m.text_len));
    }
    void on_status(const StatusIn& s) override {
        alloc_track::Pause q;
        statuses.push_back(s.state);
    }
    void on_result(const ResultIn& r) override {
        alloc_track::Pause q;
        results.push_back(r.task);
        last_receipt = r.receipt_verified;
        last_done = r.done;
        if (r.deliverable) last_deliverable.assign(reinterpret_cast<const char*>(r.deliverable), r.deliverable_len);
    }
};

struct Peak {
    const char* what;
    explicit Peak(const char* w) : what(w) {
        alloc_track::reset_peak();
        base = alloc_track::current;
    }
    ~Peak() {
        size_t p = alloc_track::peak - base;
        printf("heap peak %-34s %6zu bytes:", what, p);
        for (int i = 0; i < alloc_track::peak_n; ++i) printf(" %zu", alloc_track::peak_sizes[i]);
        printf("\n");
        if (p > worst) worst = p;
    }
    size_t base;
    static size_t worst;
};
size_t Peak::worst = 0;

// A node's internals, for messages that this library never sends itself.
// Node is a standard-layout class whose only data member is the Impl
// pointer, so the object and that member are pointer-interconvertible.
Node::Impl& impl_of(Node* n) { return **reinterpret_cast<Node::Impl**>(n); }

// A grant as a wire-4 node (connectivity v2) writes it: the sender's contact
// capability, valid a week, with Grant keys 7 and 8 or any other extra keys.
cb::Bytes v2_grant(Node::Impl& d, const char* ix, const cb::Entries& extra, cb::Bytes* cap_out) {
    alloc_track::Pause q;
    CapBody b;
    snprintf(b.owner, sizeof b.owner, "%s", d.aid);
    b.epoch = d.mbox_epoch;
    d.rnd.fill(b.cap_id, 16);
    b.cls = kCapClassContact;
    b.cap_exp = d.now() + 7 * cb::kDayMs;
    uint8_t seed[32];
    d.rnd.fill(seed, 32);
    ed25519_public(seed, b.holder);
    Buf cap;
    cap_issue(d.mbox, b, cap);
    cb::Bytes c(cap.data(), cap.data() + cap.size());
    if (cap_out) *cap_out = c;
    cb::Entries e = {{1, c}, {2, cb::bs(cb::Bytes(seed, seed + 32))}, {3, cb::tx(d.hub)}};
    if (ix) e.emplace_back(4, cb::tx(ix));
    for (const auto& kv : extra) e.push_back(kv);
    return cb::map_of(e);
}

// A PeerCred of the sender's (made-up) endpoint, expiring with the grant.
cb::Bytes v2_peercred(Node::Impl& d) { return cb::map_of(cb::peercred1(d.now() + 7 * cb::kDayMs)); }

struct DetSigner : PreimageSigner {
    uint8_t sk[64];
    ~DetSigner() override { wipe(sk, sizeof sk); }
    void sign(const MsgWriter& m, uint8_t sig[64]) override { ed25519_sign_stream(sk, m, sig); }
};

// Seals a message from node `from` to `to` as a wire-4 node would (the
// sender's KEL, notice and key set, the given grant, first-contact access)
// and puts it in the fake hub's mailbox. ack receives its ack key.
bool inject(fakehub::FakeHub& hub, Node* from, const char* to, const char* type, const char* ix, const cb::Bytes& body,
            const cb::Bytes& grant, uint8_t ack[32]) {
    alloc_track::Pause q;
    Node::Impl& d = impl_of(from);
    if (!d.ensure_notice().ok()) return false;
    PeerRec* p = new PeerRec;
    CborMap sm;
    Span set;
    EncKeyView k;
    bool ok = d.load_peer(to, p) && sm.parse(p->keys.span()) && sm.get_bytes(1, &set) && keyset_select(set, d.now(), &k);
    delete p;
    if (!ok) return false;
    InnerSpec in;
    in.from = d.aid;
    in.seq = d.key_seq;
    in.to = to;
    in.type = type;
    in.ix = ix;
    d.rnd.fill(in.mid, 16);
    in.ts = d.now();
    in.exp = in.ts + 14 * cb::kDayMs;
    in.kel = d.kel.span();
    in.notice = d.notice.span();
    in.keys = d.keys.span();
    in.grant = Span(grant.data(), grant.size());
    MemSource src(body.data(), body.size());
    SegList bl;
    bl.src(&src, 0, body.size());
    uint8_t skE[32];
    d.rnd.fill(skE, 32);
    DetSigner signer;
    d.signing_key(d.key_seq, signer.sk);
    Sealer s;
    Buf acc;
    if (!s.init(in, &bl, k.pub, nullptr, skE, skE, 0, signer) || !access_kind0(acc) || !s.set_access(acc.span())) return false;
    std::vector<uint8_t> env(s.length());
    Pull& r = s.reader();
    r.rewind();
    for (size_t off = 0; off < env.size();) {
        size_t n = r.read(env.data() + off, env.size() - off);
        if (n == 0) return false;
        off += n;
    }
    memcpy(ack, s.ack_key(), 32);
    hub.mailbox.push_back(fakehub::Stored{hub.next_id, "injected-" + std::to_string(hub.next_id), to, env, hub.now});
    ++hub.next_id;
    return true;
}

// The outcome of the delivery token the recipient acknowledged for the
// message with this ack key (0 when none).
uint8_t dack_outcome(const fakehub::FakeHub& hub, const uint8_t ack[32]) {
    alloc_track::Pause q;
    uint8_t handle[16];
    dack_handle(ack, handle);
    std::vector<uint8_t> dack;
    DackNote note;
    return hub.dack_of(handle, &dack) ? dack_verify(ack, dack.data(), dack.size(), &note) : 0;
}

// The capability (Cap) of the last envelope's access, empty for first contact.
cb::Bytes last_access_cap(const fakehub::FakeHub& hub) {
    alloc_track::Pause q;
    const std::vector<uint8_t>& env = hub.sent.back();
    CborMap om, am;
    uint64_t kind = 9;
    if (!om.parse(Span(env.data(), env.size())) || !om.get(7) || !am.parse(*om.get(7)) || !am.get_uint(1, &kind) || kind != 1)
        return {};
    const Span* cap = am.get(2);
    return cb::Bytes(cap->p, cap->p + cap->n);
}

}  // namespace

std::vector<std::vector<uint8_t>> g_node_envelopes;  // for the Go oracle dump
std::map<std::string, std::vector<uint8_t>> g_node_dump;

void run_node_tests() {
    // Every allocation of the nodes is accounted from here on; the fake hub,
    // the storage and the handlers pause the accounting for their own.
    alloc_track::on = true;
    fakehub::FakeHub hub;
    HubClock clk(hub);
    MemStorage sa, sb;
    DetRandom ra(1), rb(2);
    TestHandler ha, hb;
    MemSinks sinks_b;
    NodeOptions opt;
    Node* a = new Node(hub, sa, clk, ra, ha, nullptr, opt);
    Node* b = new Node(hub, sb, clk, rb, hb, &sinks_b, opt);
    CHECK(a->begin().err == Err::NoIdentity);
    {
        Peak p("create_identity");
        CHECK(a->create_identity().ok());
    }
    CHECK(b->create_identity().ok());
    {
        Peak p("sync_hub");
        CHECK(a->sync_hub().ok());
    }
    CHECK(b->sync_hub().ok());
    bool open = false;
    CHECK(a->register_check(&open).ok() && open);
    {
        Peak p("register_node (pow 8 bits)");
        Status s = a->register_node(nullptr);
        if (!s.ok()) printf("register a: %s %s\n", err_name(s.err), s.reason);
        CHECK(s.ok());
    }
    CHECK(b->register_node(nullptr).ok());
    CHECK(a->registered() && b->registered());
    CHECK(a->notice_age_ms() == 0);
    // Reload from storage: the same state.
    delete a;
    {
        // The resident footprint of a registered node: the object and the
        // state begin() loads from storage.
        size_t base = alloc_track::current;
        a = new Node(hub, sa, clk, ra, ha, nullptr, opt);
        CHECK(a->begin().ok() && a->registered());
        printf("resident after begin (node object and loaded state): %zu bytes\n", alloc_track::current - base);
    }
    std::string aid_a = a->aid(), aid_b = b->aid();
    CHECK(aid_a.size() == 59 && aid_b.size() == 59 && aid_a != aid_b);
    {
        Peak p("resolve (directory)");
        Status s = a->resolve(aid_b.c_str());
        if (!s.ok()) printf("resolve: %s %s\n", err_name(s.err), s.reason);
        CHECK(s.ok());
    }

    // A calls B (first contact); B is not allowed yet: refused, not handed over.
    char task[kTaskIdMax];
    Status s = a->call(aid_b.c_str(), "message.send/1", "{\"id\":\"m0\",\"kind\":\"text\",\"text\":\"x\"}", nullptr, 0, task);
    CHECK(s.ok());
    int handled = 0;
    CHECK(b->poll(&handled).ok());
    CHECK(handled == 1 && hb.calls.empty());
    CHECK(b->allow(aid_a.c_str()) && b->allowed(aid_a.c_str()));
    CHECK(a->allow(aid_b.c_str()));

    // A calls B; B accepts and answers.
    {
        Peak p("call (first contact)");
        s = a->call(aid_b.c_str(), "message.send/1", "{\"id\":\"m1\",\"kind\":\"text\",\"text\":\"hello\"}", nullptr, 0, task);
    }
    if (!s.ok()) printf("call: %s %s\n", err_name(s.err), s.reason);
    CHECK(s.ok());
    {
        Peak p("poll (provider, one call)");
        CHECK(b->poll(&handled).ok());
    }
    CHECK(handled == 1 && hb.calls.size() == 1 && hb.calls[0] == "message.send/1" && hb.last_task == task);
    CHECK(hb.last_args.find("hello") != std::string::npos);
    {
        Peak p("respond_status");
        CHECK(b->respond_status(task, "working", "").ok());
    }
    {
        Peak p("respond_result");
        s = b->respond_result(task, true, "{\"capability\":\"message.send/1\",\"status\":\"ok\"}", "{\"anet.state\":\"completed\"}");
    }
    if (!s.ok()) printf("respond: %s %s\n", err_name(s.err), s.reason);
    CHECK(s.ok());
    {
        Peak p("poll (requester, status + result)");
        CHECK(a->poll(&handled).ok());
    }
    CHECK(handled == 2);
    CHECK(ha.statuses.size() == 1 && ha.statuses[0] == "working");
    CHECK(ha.results.size() == 1 && ha.results[0] == task && ha.last_done && ha.last_receipt);
    CHECK(ha.last_deliverable.find("message.send/1") != std::string::npos);
    // A follow-up message in the task, now under the capability B granted.
    CHECK(a->send_message(task, "text", "thanks").ok());
    CHECK(b->poll(&handled).ok() && handled == 1);
    CHECK(hb.messages.size() == 1 && hb.messages[0] == "text:thanks");

    // A 256 KiB attachment, streamed from a source on one side into a sink on
    // the other.
    std::vector<uint8_t> audio(256 * 1024);
    memcpy(audio.data(), "RIFF", 4);
    for (size_t i = 4; i < audio.size(); ++i) audio[i] = static_cast<uint8_t>(i * 131 + (i >> 9));
    MemSource src(audio.data(), audio.size());
    FileOut f{"turn.wav", "audio/wav", &src};
    size_t before = hub.sent.size();
    {
        Peak p("call with 256 KiB file");
        s = a->call(aid_b.c_str(), "message.send/1", "{\"id\":\"m2\",\"kind\":\"voice\"}", &f, 1, task);
    }
    if (!s.ok()) printf("call 256k: %s %s\n", err_name(s.err), s.reason);
    CHECK(s.ok() && hub.sent.size() == before + 1);
    printf("envelope with 256 KiB file: %zu bytes on the wire\n", hub.sent.back().size());
    {
        Peak p("poll (provider, 256 KiB to sink)");
        CHECK(b->poll(&handled).ok());
    }
    CHECK(handled == 1 && hb.files == 1 && hb.file_in_sink && hb.file_size == audio.size());
    CHECK(sinks_b.committed && sinks_b.last == audio && sinks_b.last_name == "turn.wav" && sinks_b.last_mime == "audio/wav");
    CHECK(hb.last_args.find("\"$files\":[{\"name\":\"turn.wav\"") != std::string::npos);
    CHECK(b->respond_result(task, true, "{\"status\":\"ok\"}", nullptr).ok());
    CHECK(a->poll(&handled).ok() && handled == 1 && ha.last_receipt);

    // Delivery of the result B sent: processed.
    DeliveryInfo di;
    CHECK(b->delivery(task, &di).ok() && di.state == Delivery::Processed);

    // The handler refuses: the requester gets no result, and learns the
    // reason from the delivery status.
    hb.refuse = "busy";
    CHECK(a->call(aid_b.c_str(), "task.request/1", "{\"id\":\"t1\"}", nullptr, 0, task).ok());
    CHECK(a->delivery(task, &di).ok() && di.state == Delivery::Queued);
    size_t results_before = ha.results.size();
    CHECK(b->poll(&handled).ok() && handled == 1);
    CHECK(a->poll(&handled).ok() && ha.results.size() == results_before);
    {
        Status ds = a->delivery(task, &di);
        CHECK(ds.ok() && di.state == Delivery::Refused && strcmp(di.reason, "busy") == 0);
        if (di.state == Delivery::Refused) printf("delivery of a refused call: refused, reason %s\n", di.reason);
    }

    // Key rotation of the encryption key set a week later: B republishes, A
    // finds the new set and still reaches B.
    hub.now += 8ull * 24 * 3600 * 1000;
    hb.refuse = nullptr;
    {
        Peak p("maintain_keys (republish)");
        CHECK(b->maintain_keys(false).ok());
    }
    CHECK(a->maintain_keys(false).ok());
    CHECK(a->resolve(aid_b.c_str()).ok());
    CHECK(a->call(aid_b.c_str(), "message.send/1", "{\"id\":\"m3\"}", nullptr, 0, task).ok());
    CHECK(b->poll(&handled).ok() && handled == 1);

    // Messages whose files cannot be stored yet stay in the mailbox; the
    // poll reads past them, and returns to them once storage is available.
    {
        std::vector<uint8_t> small(2000, 0x5a);
        MemSource ss(small.data(), small.size());
        FileOut sf{"note.bin", "application/octet-stream", &ss};
        sinks_b.refuse = true;
        for (int i = 0; i < 4; ++i) CHECK(a->call(aid_b.c_str(), "message.send/1", "{\"kind\":\"voice\"}", &sf, 1, task).ok());
        CHECK(a->call(aid_b.c_str(), "message.send/1", "{\"kind\":\"text\",\"text\":\"behind\"}", nullptr, 0, task).ok());
        size_t calls_before = hb.calls.size();
        bool more = false;
        CHECK(b->poll(&handled, &more).ok() && handled == 0 && more);
        CHECK(b->poll(&handled, &more).ok() && handled == 1 && !more);
        CHECK(hb.calls.size() == calls_before + 1 && hb.last_args.find("behind") != std::string::npos);
        sinks_b.refuse = false;
        CHECK(b->poll(&handled, &more).ok() && handled == 4 && !more);
        CHECK(hb.calls.size() == calls_before + 5);
    }

    // A message that cannot be opened for want of memory is not refused: it
    // stays in the mailbox and is handled at a later poll. Each allocation
    // the poll makes fails in turn.
    {
        int deferred_runs = 0, failed_polls = 0;
        long k = 1, k_deferred = 0;
        for (; k <= 400; ++k) {
            CHECK(a->call(aid_b.c_str(), "message.send/1", "{\"id\":\"oom\",\"kind\":\"text\",\"text\":\"later\"}", nullptr, 0,
                          task).ok());
            const size_t calls_before = hb.calls.size();
            const int dropped_before = hb.dropped, deferred_before = hb.deferred;
            alloc_track::arm(k);
            Status ps = b->poll(&handled);
            const bool hit = alloc_track::reallocs >= k;
            alloc_track::arm(0);
            if (!ps.ok()) ++failed_polls;
            if (hb.deferred > deferred_before) {
                ++deferred_runs;
                if (!k_deferred) k_deferred = k;
            }
            for (int i = 0; i < 3 && hb.calls.size() == calls_before; ++i) CHECK(b->poll(&handled).ok());
            // Handled exactly once. A message handled but not yet acknowledged
            // comes again and is answered as a duplicate.
            const bool lost = hb.dropped != dropped_before && hb.last_drop != "duplicate";
            CHECK(hb.calls.size() == calls_before + 1 && !lost);
            DeliveryInfo dd;
            CHECK(a->delivery(task, &dd).ok() && dd.state != Delivery::Refused);
            if (hb.calls.size() != calls_before + 1 || lost || dd.state == Delivery::Refused)
                printf("  k=%ld poll=%s calls+%zu dropped+%d (%s) delivery=%d %s\n", k, ps.ok() ? "ok" : err_name(ps.err),
                       hb.calls.size() - calls_before, hb.dropped - dropped_before, hb.last_drop.c_str(), static_cast<int>(dd.state),
                       dd.reason);
            if (!hit) break;   // the poll made fewer than k allocations
        }
        printf("allocation failures in a poll: %ld positions, %d deferred, %d polls failed, none refused\n", k - 1, deferred_runs,
               failed_polls);
        CHECK(deferred_runs > 0);

        // A message that fails every time is answered after eight deferrals.
        CHECK(a->call(aid_b.c_str(), "message.send/1", "{\"id\":\"oom\",\"kind\":\"text\",\"text\":\"later\"}", nullptr, 0,
                      task).ok());
        const int deferred_before = hb.deferred, dropped_before = hb.dropped;
        const size_t calls_before = hb.calls.size();
        for (int i = 0; i < 9; ++i) {
            alloc_track::arm(k_deferred);
            CHECK(b->poll(&handled).ok());
            alloc_track::arm(0);
        }
        DeliveryInfo dd;
        CHECK(hb.deferred - deferred_before == 8 && hb.dropped - dropped_before == 1 && hb.calls.size() == calls_before);
        // Answered as before: refused, or dropped when its first layer could not be opened.
        CHECK(a->delivery(task, &dd).ok() && dd.state != Delivery::Queued);
        printf("a message that cannot be opened: deferred %d times, then answered (delivery %d, drop reason %s)\n",
               hb.deferred - deferred_before, static_cast<int>(dd.state), hb.last_drop.c_str());
    }

    // A store that cannot be read (its mount failed) is a shortage too: a
    // result whose task record cannot be read waits for a later poll
    // instead of being refused as task_not_found.
    {
        CHECK(a->call(aid_b.c_str(), "task.request/1", "{\"id\":\"t-store\"}", nullptr, 0, task).ok());
        CHECK(b->poll(&handled).ok() && handled == 1);
        CHECK(b->respond_result(task, true, "{\"status\":\"ok\"}", nullptr).ok());
        const size_t results_before = ha.results.size();
        const int deferred_before = ha.deferred, dropped_before = ha.dropped;
        sa.unavailable = "al.t.";
        CHECK(a->poll(&handled).ok() && handled == 0);
        sa.unavailable.clear();
        CHECK(ha.deferred == deferred_before + 1 && ha.dropped == dropped_before && ha.results.size() == results_before);
        CHECK(a->poll(&handled).ok() && handled == 1 && ha.results.size() == results_before + 1);
        printf("store unavailable on receipt of a result: deferred, then handled\n");
    }

    // The handler defers a call (its own store cannot be read): the call is
    // offered again at the next poll; one deferred every time is answered
    // "busy" after kMaxDeferrals.
    {
        CHECK(a->call(aid_b.c_str(), "message.send/1", "{\"id\":\"later-1\",\"kind\":\"text\",\"text\":\"x\"}", nullptr, 0,
                      task).ok());
        const size_t calls_before = hb.calls.size();
        const int deferred_before = hb.deferred;
        hb.refuse = kDefer;
        CHECK(b->poll(&handled).ok() && handled == 0);
        hb.refuse = nullptr;
        CHECK(hb.deferred == deferred_before + 1 && hb.calls.size() == calls_before + 1);
        CHECK(b->poll(&handled).ok() && handled == 1 && hb.calls.size() == calls_before + 2);
        DeliveryInfo dd;
        CHECK(a->delivery(task, &dd).ok() && dd.state != Delivery::Refused);

        CHECK(a->call(aid_b.c_str(), "message.send/1", "{\"id\":\"later-2\",\"kind\":\"text\",\"text\":\"y\"}", nullptr, 0,
                      task).ok());
        const int deferred2 = hb.deferred;
        hb.refuse = kDefer;
        for (int i = 0; i < 9; ++i) CHECK(b->poll(&handled).ok());
        hb.refuse = nullptr;
        CHECK(hb.deferred - deferred2 == 8);
        CHECK(a->poll(&handled).ok());
        CHECK(a->delivery(task, &dd).ok() && dd.state == Delivery::Refused && strcmp(dd.reason, "busy") == 0);
        printf("a call the handler defers: handled at the next poll; deferred every time, refused busy after %d\n",
               hb.deferred - deferred2);
    }

    // Connectivity v2 (firmware 0.6.2). A wire-4 node's grant-only message
    // anet.peercred/1 (empty body) whose grant carries Grant keys 7 and 8: the
    // message is acknowledged as processed without a handler, the grant is
    // kept, and the card replies under it.
    {
        Node::Impl& da = impl_of(a);
        cb::Bytes cap1, cap2, cap3;
        cb::Bytes g1 = v2_grant(da, nullptr, {{7, v2_peercred(da)}, {8, t::unhex(cb::kGrantKey8One)}}, &cap1);
        uint8_t ack[32];
        const size_t calls_b = hb.calls.size(), messages_b = hb.messages.size();
        const int dropped_b = hb.dropped;
        CHECK(inject(hub, a, aid_b.c_str(), "anet.peercred/1", "", {}, g1, ack));
        {
            Peak p("poll (grant-only, keys 7 and 8)");
            CHECK(b->poll(&handled).ok() && handled == 1);
        }
        CHECK(hb.calls.size() == calls_b && hb.messages.size() == messages_b && hb.dropped == dropped_b);
        CHECK(dack_outcome(hub, ack) == kOutcomeProcessed);
        CHECK(b->call(aid_a.c_str(), "message.send/1", "{\"id\":\"v2-1\",\"kind\":\"text\",\"text\":\"under the grant\"}", nullptr, 0,
                      task).ok());
        CHECK(!cap1.empty() && last_access_cap(hub) == cap1);
        const size_t calls_a = ha.calls.size();
        CHECK(a->poll(&handled).ok() && handled == 1 && ha.calls.size() == calls_a + 1);

        // The same with key 8 empty (GRANT-KEY8-2) and no key 7.
        cb::Bytes g2 = v2_grant(da, nullptr, {{8, t::unhex(cb::kGrantKey8Empty)}}, &cap2);
        CHECK(inject(hub, a, aid_b.c_str(), "anet.peercred/1", "", {}, g2, ack));
        CHECK(b->poll(&handled).ok() && handled == 1 && dack_outcome(hub, ack) == kOutcomeProcessed);
        CHECK(b->call(aid_a.c_str(), "message.send/1", "{\"id\":\"v2-2\"}", nullptr, 0, task).ok());
        CHECK(last_access_cap(hub) == cap2);
        CHECK(a->poll(&handled).ok() && handled == 1);

        // A grant with a key the card does not know (9) is not kept, as before;
        // the message is still processed and the earlier capability stays.
        cb::Bytes g3 = v2_grant(da, nullptr, {{8, t::unhex(cb::kGrantKey8Empty)}, {9, cb::u(0)}}, &cap3);
        CHECK(inject(hub, a, aid_b.c_str(), "anet.peercred/1", "", {}, g3, ack));
        CHECK(b->poll(&handled).ok() && handled == 1 && dack_outcome(hub, ack) == kOutcomeProcessed);
        CHECK(b->call(aid_a.c_str(), "message.send/1", "{\"id\":\"v2-3\"}", nullptr, 0, task).ok());
        CHECK(last_access_cap(hub) == cap2);
        CHECK(a->poll(&handled).ok() && handled == 1);

        // A body in a grant-only message is ignored, not parsed.
        cb::Bytes junk(3000, 0xff);
        CHECK(inject(hub, a, aid_b.c_str(), "anet.peercred/1", "", junk, v2_grant(da, nullptr, {}, nullptr), ack));
        CHECK(b->poll(&handled).ok() && handled == 1 && dack_outcome(hub, ack) == kOutcomeProcessed);
        // An empty body in another type is refused, as before.
        CHECK(inject(hub, a, aid_b.c_str(), "anet.message/1", task, {}, v2_grant(da, task, {}, nullptr), ack));
        CHECK(b->poll(&handled).ok() && dack_outcome(hub, ack) == kOutcomeRefused);

        // A one-shot grant in a task message with key 8 empty (what a wire-4
        // node writes to a peer it has not yet heard keys 7 or 8 from) is kept
        // for the task: the card's next message in the task goes under it.
        CHECK(a->call(aid_b.c_str(), "message.send/1", "{\"id\":\"v2-4\",\"kind\":\"text\",\"text\":\"x\"}", nullptr, 0, task)
                  .ok());
        CHECK(b->poll(&handled).ok() && handled == 1);
        cb::Bytes cap4;
        cb::Bytes g4 = v2_grant(da, task, {{8, t::unhex(cb::kGrantKey8Empty)}}, &cap4);
        Buf chat;
        CHECK(chat_text(Span("probe"), "m-v2-4", chat));
        const size_t messages_before = hb.messages.size();
        CHECK(inject(hub, a, aid_b.c_str(), "anet.message/1", task, cb::Bytes(chat.data(), chat.data() + chat.size()), g4, ack));
        CHECK(b->poll(&handled).ok() && handled == 1 && dack_outcome(hub, ack) == kOutcomeProcessed);
        CHECK(hb.messages.size() == messages_before + 1 && hb.messages.back() == "text:probe");
        CHECK(b->respond_status(task, "working", "").ok());
        CHECK(last_access_cap(hub) == cap4);
        CHECK(a->poll(&handled).ok() && handled == 1);

        // Heads longer than needed (refused by ANetCore's strict decoders since
        // 6d05de6). A chat body whose map head is written in two bytes is
        // refused and no handler runs. A grant whose key 8 array head is
        // written in two bytes opens, as in ANetCore, which keeps inner key 14
        // as received; it is no valid Grant, so it is ignored (CORE-K4): the
        // message is processed and the earlier capability stays. A grant that
        // is not even a map is ignored the same way.
        {
            Buf c5;
            CHECK(chat_text(Span("long head"), "m-v2-5", c5));
            const cb::Bytes chat5(c5.data(), c5.data() + c5.size());
            const std::vector<cb::Head> hs = cb::heads(chat5);
            CHECK(!hs.empty() && hs[0].len == 1);
            const size_t messages_before5 = hb.messages.size();
            const int dropped_before5 = hb.dropped;
            CHECK(inject(hub, a, aid_b.c_str(), "anet.message/1", task, cb::longer(chat5, hs[0], 2), v2_grant(da, task, {}, nullptr),
                         ack));
            CHECK(b->poll(&handled).ok() && dack_outcome(hub, ack) == kOutcomeRefused);
            CHECK(hb.messages.size() == messages_before5 && hb.dropped == dropped_before5 + 1);
            // The capability b replies under before the grants below.
            CHECK(b->call(aid_a.c_str(), "message.send/1", "{\"id\":\"v2-5\"}", nullptr, 0, task).ok());
            const cb::Bytes cap_before = last_access_cap(hub);
            CHECK(!cap_before.empty() && a->poll(&handled).ok() && handled == 1);
            cb::Bytes cap5;
            const cb::Bytes g5 = v2_grant(da, nullptr, {{8, cb::Bytes{0x98, 0x00}}}, &cap5);
            for (const cb::Bytes& g : {g5, cb::Bytes{0x05}}) {
                CHECK(inject(hub, a, aid_b.c_str(), "anet.peercred/1", "", {}, g, ack));
                CHECK(b->poll(&handled).ok() && handled == 1 && dack_outcome(hub, ack) == kOutcomeProcessed);
                CHECK(hb.dropped == dropped_before5 + 1);
                CHECK(b->call(aid_a.c_str(), "message.send/1", "{\"id\":\"v2-6\"}", nullptr, 0, task).ok());
                CHECK(last_access_cap(hub) == cap_before && cap5 != cap_before);
                CHECK(a->poll(&handled).ok() && handled == 1);
            }
            // The same grant in canonical form is kept: b replies under it.
            CHECK(inject(hub, a, aid_b.c_str(), "anet.peercred/1", "", {}, v2_grant(da, nullptr, {{8, cb::Bytes{0x80}}}, &cap5), ack));
            CHECK(b->poll(&handled).ok() && handled == 1 && dack_outcome(hub, ack) == kOutcomeProcessed);
            CHECK(b->call(aid_a.c_str(), "message.send/1", "{\"id\":\"v2-7\"}", nullptr, 0, task).ok());
            CHECK(last_access_cap(hub) == cap5);
            CHECK(a->poll(&handled).ok() && handled == 1);
        }
        printf("grant-only messages with Grant keys 7 and 8: processed without a handler; replies go under the grant\n");
    }

    printf("fake hub: %zu envelopes, largest request %zu bytes, acks without token %d\n", hub.sent.size(), hub.max_body,
           hub.acks_plain);
    printf("node heap worst peak: %zu bytes above the resident state\n", Peak::worst);
    CHECK(Peak::worst < 48 * 1024);
    g_node_envelopes = hub.sent;
    g_node_dump["a.aid"] = std::vector<uint8_t>(aid_a.begin(), aid_a.end());
    g_node_dump["b.aid"] = std::vector<uint8_t>(aid_b.begin(), aid_b.end());
    g_node_dump["b.id"] = sb.m["al.id"];
    g_node_dump["a.id"] = sa.m["al.id"];
    g_node_dump["a.kel"] = sa.m["al.kel"];
    g_node_dump["b.kel"] = sb.m["al.kel"];
    g_node_dump["a.keys"] = sa.m["al.keys"];
    g_node_dump["b.keys"] = sb.m["al.keys"];
    g_node_dump["hub.aid"] = std::vector<uint8_t>(hub.hub_aid.begin(), hub.hub_aid.end());
    delete a;
    delete b;
    alloc_track::on = false;
}
