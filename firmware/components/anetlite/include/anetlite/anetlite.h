// anetlite: an ANet light node for small devices.
//
// The node holds its own ANet identity (an AID with a key event log
// witnessed by its hub), publishes encryption keys, and exchanges sealed,
// signed messages with other ANet nodes through the hub mailbox relay:
// it delegates capability calls (as requester), accepts them from allowed
// peers (as provider), and sends and receives the messages of a task.
//
// The library opens no sockets and touches no files: the host supplies a
// Transport (one HTTPS exchange at a time), Storage (small records), a
// Clock, a Random source and, for large incoming fields, a SinkProvider.
// Large outgoing fields (audio) are read from ByteSource objects in several
// sequential passes and never held in memory as a whole.
//
// Wire formats follow ANet 0.3.9 / ANetCore 0.16.2 and hub wire 3.
#pragma once

#include <cstddef>
#include <cstdint>

#include "anetlite/io.h"

namespace anetlite {

constexpr size_t kAidMax = 59;      // text length of an AID
constexpr size_t kTaskIdMax = 40;   // "ix_" + 16 hex digits, with room

enum class Err : uint8_t {
    Ok = 0,
    Transport,      // no complete HTTP response
    Http,           // the hub refused: see Status::http and Status::reason
    Protocol,       // a response or message did not decode or verify
    Storage,        // a Storage call failed
    NoIdentity,     // create_identity() first
    NotRegistered,  // register_node() first
    NoHub,          // sync_hub() first
    PeerUnknown,    // the directory has no entry for the peer
    PeerKeys,       // the peer's keys or key history did not verify
    TaskUnknown,
    TooLarge,
    Aborted,        // a progress callback stopped the operation
    NoMemory,
    Invalid,        // an argument is not acceptable
};

struct Status {
    Err err = Err::Ok;
    int http = 0;             // HTTP status of the hub's answer, when there was one
    char reason[40] = {0};    // the hub's reason code, or a local reason
    uint32_t retry_after_s = 0;
    bool ok() const { return err == Err::Ok; }
};

const char* err_name(Err e);

// ---- inbound events ----------------------------------------------------------------------

struct FileIn {
    const char* name;
    const char* mime;
    uint64_t size;
    const char* cid;      // raw CID; the node checked the bytes against it
    bool in_sink;         // written to a ByteSink from the SinkProvider
    const uint8_t* data;  // otherwise inline (size bytes)
};

// anet.delegate/1: a peer asks this node to run a capability.
struct CallIn {
    const char* from;
    const char* task;
    const char* capability;
    const char* args;      // JSON object text (NUL-terminated)
    size_t args_len;
    int n_files;
    FileIn files[4];
};

// anet.message/1 within a task (either role). kind: "text", "end_request",
// "cancel".
struct MessageIn {
    const char* from;
    const char* task;
    const char* kind;
    const char* text;
    size_t text_len;
    int n_files;
    FileIn files[4];
};

// anet.status/1 from the provider of a task this node delegated.
struct StatusIn {
    const char* from;
    const char* task;
    const char* state;  // submitted, working, input-required, rejected, canceled, failed
    const char* text;
};

// anet.result/1 from the provider of a task this node delegated.
struct ResultIn {
    const char* from;
    const char* task;
    const char* capability;
    bool done;                    // "done" (true) or "failed"
    const uint8_t* deliverable;   // inline JSON (null when it went to a sink)
    size_t deliverable_len;
    bool deliverable_in_sink;
    const char* metadata;         // JSON text or ""
    bool receipt_verified;        // the provider's signed receipt matched this task
};

// A handler's answer to on_call meaning "not now": the call is left in the
// mailbox and offered again at a later poll (at most 8 times in
// a row, then it is refused as "busy"). For a shortage on the handler's side,
// such as a store that cannot be read, so that a call is not refused for it.
inline constexpr char kDefer[] = "defer";

// Callbacks run inside poll(), while the hub's answer is being read; they
// must not call the node's network methods. Replies are sent after poll()
// returns.
class Handler {
public:
    virtual ~Handler() = default;
    // Return nullptr to accept the call (reply later with respond_status()
    // and respond_result()), a reason code to refuse it ("denied", "busy",
    // "capability_not_public", ...), or kDefer to see it again later.
    virtual const char* on_call(const CallIn& c) = 0;
    virtual void on_message(const MessageIn& m) { (void)m; }
    virtual void on_status(const StatusIn& s) { (void)s; }
    virtual void on_result(const ResultIn& r) { (void)r; }
    // A mailbox message acknowledged without being handed over, for the log:
    // reason is the refusal sent back ("invalid", "key_state", "denied",
    // "task_not_found", ...), "duplicate" for a message already handled, or
    // "undecryptable" for one not sealed to this node's keys.
    virtual void on_dropped(uint64_t mailbox_id, const char* reason) { (void)mailbox_id; (void)reason; }
    // A message left unanswered for a later poll (an allocation failed while
    // it was opened); why is the opener's reason.
    virtual void on_deferred(uint64_t mailbox_id, const char* why) { (void)mailbox_id; (void)why; }
};

// Delivery of the last message sent on a task, as the recipient's node
// reported it to the hub (a signed delivery acknowledgement the sender
// opens; the hub cannot forge it).
enum class Delivery : uint8_t {
    Queued,     // in the recipient's mailbox, not yet taken
    Processed,  // taken and handled
    Refused,    // taken and refused; reason says why ("files_count", ...)
    Unknown,    // the hub no longer knows the message (acknowledged long ago or expired)
};
struct DeliveryInfo {
    Delivery state;
    char reason[32];
    uint32_t retry_after_s;
};

// Progress of the registration proof of work: return false to stop.
class PowProgress {
public:
    virtual ~PowProgress() = default;
    virtual bool step(uint64_t tried, uint64_t expected) = 0;
};

// A file to send with a call (data read through the source; read several
// times, sequentially).
struct FileOut {
    const char* name;
    const char* mime;   // lower case, without parameters (e.g. "audio/wav")
    ByteSource* src;
};

struct NodeOptions {
    const char* name = "ANet Card";  // registration name
    int poll_limit = 4;              // envelopes per poll (1 to 4)
    size_t inline_max = 1024;        // larger incoming byte fields go to sinks
    // Hub request signing needs strictly increasing timestamps; the node
    // also keeps them above the last one it used.
};

class Node {
public:
    Node(Transport& t, Storage& s, Clock& c, Random& r, Handler& h, SinkProvider* sinks = nullptr,
         const NodeOptions& opts = NodeOptions());
    ~Node();
    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    // Loads the stored state. Returns NoIdentity when none exists yet.
    Status begin();
    // Diagnostics: bytes of state a node holds besides its buffers.
    static size_t impl_size();
    bool has_identity() const;
    bool registered() const;
    const char* aid() const;            // "" without an identity
    const char* hub_aid() const;        // "" before sync_hub()

    // A new identity: key event log inception and every secret, stored. No
    // network. Refuses when one exists (erase storage to start over).
    Status create_identity();
    // GET /hub/identity: the hub's AID, key event log and directory width.
    Status sync_hub();
    // POST /register check_only: whether the hub would admit this AID.
    Status register_check(bool* open);
    // Registration: the witness designation, the proof of work the hub asks
    // for (progress may be null), and the first encryption key set.
    Status register_node(PowProgress* progress);
    // Publishes a new encryption key set when the published one runs short
    // of future keys or force is set.
    Status maintain_keys(bool force = false);

    // Looks a peer up in the hub's directory and keeps its verified keys.
    Status resolve(const char* peer);
    // Delegates capability to peer with args (a JSON object) and files.
    // task_out receives the task id.
    Status call(const char* peer, const char* capability, const char* args_json, const FileOut* files, int n_files,
                char task_out[kTaskIdMax]);
    // anet.message/1 in a task: kind "text" (with text), "end_request" or
    // "cancel".
    Status send_message(const char* task, const char* kind, const char* text);
    // Provider replies to a task accepted in Handler::on_call.
    Status respond_status(const char* task, const char* state, const char* text);
    Status respond_result(const char* task, bool done, const char* deliverable_json, const char* metadata_json);
    // Asks the hub how the last message sent on the task was received
    // (POST /relay/status, anonymous). A refused call is reported only this
    // way: a node that refuses a delegation sends no result.
    Status delivery(const char* task, DeliveryInfo* out);

    // Fetches up to NodeOptions::poll_limit envelopes, verifies and
    // dispatches them to the Handler, and acknowledges them with delivery
    // tokens. *handled receives the number processed; *more whether the
    // mailbox holds more.
    Status poll(int* handled, bool* more = nullptr);

    // The inbound allow list: delegations are accepted only from these AIDs.
    bool allow(const char* aid);
    bool disallow(const char* aid);
    bool allowed(const char* aid) const;

    // Age of the witness notice the node holds (UINT64_MAX when none). A
    // send needs one younger than 6 hours; the node refreshes it through a
    // poll when it is older than 5 hours.
    uint64_t notice_age_ms() const;

    struct Impl;

private:
    Impl* d_;
};

// Expected proof-of-work attempts for the hub's difficulty (2^bits) and a
// measurement helper: hashes per second of this build's search loop.
uint64_t pow_expected_attempts(int bits);
double pow_measure_rate(uint64_t attempts, uint64_t (*now_us)());

}  // namespace anetlite
