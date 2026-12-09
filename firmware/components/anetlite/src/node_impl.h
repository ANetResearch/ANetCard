// Internal state and helpers of anetlite::Node.
#pragma once

#include <cstring>

#include "access.h"
#include "anetlite/anetlite.h"
#include "cbor.h"
#include "crypto.h"
#include "deleg.h"
#include "identity.h"
#include "json.h"
#include "relay.h"
#include "seal.h"
#include "util.h"

namespace anetlite {

constexpr uint64_t kMessageLifeMs = 14ull * 24 * 3600 * 1000;
constexpr uint64_t kGrantLifeMs = 7ull * 24 * 3600 * 1000;
constexpr uint64_t kNoticeRefreshMs = 5ull * 3600 * 1000;
constexpr int kMaxAllow = 32;
constexpr int kKidSlots = 40;
constexpr int kSeenSlots = 32;
constexpr int kAheadEpochs = 14;     // keys published ahead of the current epoch
constexpr int kKeepEpochs = 16;      // epochs of private keys kept behind the current one
constexpr int kRepublishBelow = 7;   // republish when fewer future epochs remain

// Storage keys (at most 15 characters).
extern const char kStId[];
extern const char kStKel[];
extern const char kStHub[];
extern const char kStKeys[];
extern const char kStKids[];
extern const char kStNotice[];
extern const char kStAllow[];
extern const char kStSeen[];
// "al.p." + 8 hex digits of SHA-256(aid); "al.t." + 8 hex of SHA-256(task).
void peer_key(const char* aid, char out[16]);
void task_key(const char* ix, char out[16]);

// One HTTP request with owned header values.
struct Req {
    HttpRequest r;
    Buf vals[10];
    Buf body;
    char path[96];
    void init(const char* method, const char* p);
    void header(const char* name, Span value);
};

// Collects a small response (JSON) and the headers the node reads.
class Collect : public HttpResponse {
public:
    explicit Collect(size_t cap = 16384) : cap_(cap) {}
    void status(int code) override { code_ = code; }
    void header(const char* name, const char* value) override;
    bool body(const uint8_t* p, size_t n) override;
    int code() const { return code_; }
    Span data() const { return body_.span(); }
    void reset() { code_ = 0; retry_ = 0; body_.clear(); }
    uint32_t retry_after() const { return retry_; }

private:
    size_t cap_;
    int code_ = 0;
    uint32_t retry_ = 0;
    Buf body_;
};

// A Pull exposed as a sequential ByteSource for the Transport.
class PullSource : public ByteSource {
public:
    PullSource(Pull& p, uint64_t len) : p_(p), len_(len) {}
    uint64_t size() const override { return len_; }
    bool read(uint64_t offset, uint8_t* buf, size_t n) override;

private:
    Pull& p_;
    uint64_t len_;
    uint64_t pos_ = 0;
};

struct PeerRec {
    char aid[kCidTextLen + 1];
    char home[kCidTextLen + 1];
    Buf keys;          // signed key set (verified)
    bool keys_loaded = true;
    uint64_t keys_seq = 0;
    uint64_t kel_seq = 0;
    char kel_head[kCidTextLen + 1];
    Buf grant_cap;     // peer-scope capability from the peer, or empty
    uint8_t grant_seed[32];
    uint64_t grant_exp = 0;
    char grant_home[kCidTextLen + 1];
};

struct TaskRec {
    char ix[kTaskIdMax];
    char peer[kCidTextLen + 1];
    uint8_t role = 0;  // 0 requester, 1 provider
    char cap[64];
    char request_cid[kCidTextLen + 1];
    uint64_t created = 0;
    uint8_t state = 0;  // 0 open, 1 ended
    Buf grant_cap;      // one-shot capability from the peer for this task
    uint8_t grant_seed[32];
    uint64_t grant_exp = 0;
    char grant_home[kCidTextLen + 1];
    char nonce[64];             // provider: the requester's anet.nonce
    uint8_t requester_commit[32];
    uint8_t review_key[32];
    // The last message this node sent on the task: what /relay/status needs.
    bool have_sent = false;
    uint8_t sent_rid[16];
    uint8_t sent_ack[32];
    char sent_via[kCidTextLen + 1];
};

struct Node::Impl : public OpenerKeys {
    Impl(Transport& t, Storage& s, Clock& c, Random& r, Handler& h, SinkProvider* sk, const NodeOptions& o)
        : t(t), st(s), clk(c), rnd(r), h(h), sinks(sk), opt(o) {}
    ~Impl() override;

    Transport& t;
    Storage& st;
    Clock& clk;
    Random& rnd;
    Handler& h;
    SinkProvider* sinks;
    NodeOptions opt;

    // identity
    bool have_id = false;
    bool registered = false;
    char aid[kCidTextLen + 1] = {0};
    uint8_t k0[32], k1[32], rs[32], mbox[32], chain[32], secret[32];
    bool have_k0 = false;
    uint64_t mbox_epoch = 1, chain_base = 0, keys_seq = 0, key_seq = 0, last_ts = 0;
    Buf kel;
    KelTip self;

    // hub
    bool have_hub = false;
    char hub[kCidTextLen + 1] = {0};
    Buf hub_kel;
    KelInfo hub_info;
    uint32_t dir_max_bits = 0;
    uint64_t poll_after = 0;  // mailbox cursor while messages are left for later

    // published state
    Buf keys;       // our signed key set
    Buf notice;     // our latest witness notice
    uint64_t notice_at = 0;
    struct Kid { uint64_t epoch; uint8_t kid[16]; } kids[kKidSlots];
    int n_kids = 0;

    // allow list and replay ring
    char allow[kMaxAllow][kCidTextLen + 1];
    int n_allow = 0;
    uint8_t seen[kSeenSlots][8];
    int seen_pos = 0;

    // first-contact session
    bool sess = false;
    uint8_t sid[16], k_sess[32];
    uint64_t sess_exp = 0;

    // ---- helpers (node.cc)
    uint64_t now() { return clk.now_ms(); }
    uint64_t next_ts();
    void signing_key(uint64_t seq, uint8_t sk64[64]);
    bool save_id();
    bool load_id();
    bool save_blob(const char* key, Span v);
    bool load_blob(const char* key, Buf& out, size_t max);
    Status exchange(Req& q, HttpResponse& resp);
    Status collect(Req& q, Collect& c);
    Status signed_post(const char* action, const char* path, Buf& body, Collect& c, uint64_t seq, const uint8_t sk64[64]);
    Status http_error(const Collect& c);
    bool take_notice(Span b64);

    // keys (node.cc)
    void epoch_secret(uint64_t epoch, uint8_t sk[32]);
    bool build_keyset(uint64_t now, Buf& signed_out, uint64_t seq);
    Status publish_keys(bool force);
    bool epoch_key(const uint8_t kid[16], uint8_t sk[32]) override;
    bool ix_key(const uint8_t ikid[16], uint8_t sk[32], char* ix, size_t ixc, char* peer, size_t pc) override;

    // records (node.cc)
    // with_keys false: the stored key set is left out (save_peer then keeps
    // it unless keys is given).
    bool load_peer(const char* aid, PeerRec* p, bool with_keys = true);
    bool save_peer(const PeerRec& p, Span keys = Span());
    bool load_task(const char* ix, TaskRec* t);
    bool save_task(const TaskRec& t);
    bool save_allow();
    bool seen_check_add(Span from, Span mid);
    void seen_forget(Span from, Span mid);
    // A message left for a later poll for want of memory: at most
    // kMaxDeferrals times in a row, then it is answered as it stands.
    static constexpr uint8_t kMaxDeferrals = 8;
    uint64_t deferred_id = 0;
    uint8_t deferred_n = 0;
    bool defer(uint64_t id) {
        if (id != deferred_id) {
            deferred_id = id;
            deferred_n = 0;
        }
        return ++deferred_n <= kMaxDeferrals;
    }

    // directory and sending (node.cc)
    Status resolve(const char* peer, PeerRec* out);
    Status ensure_notice();
    Status open_session();
    Status send(const char* peer, const char* type, const char* ix, Pull& body, TaskRec* task);
    bool make_grant(const char* ix, Buf& out);

    // receiving (node_rx.cc)
    Status poll(int* handled, bool* more);
};

}  // namespace anetlite
