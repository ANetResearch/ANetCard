// Message bodies of ANetCore delegation and tsir: TaskDoc, DelegateReq,
// ChatMsg, StatusMsg, ResultResp, receipts (anet.receipt/2) and the task
// binding contexts. Encoders write CoreDet bytes; decoders read skeletons
// (bodies whose large byte strings were streamed out and left hole markers).
#pragma once

#include <cstddef>
#include <cstdint>

#include "anetlite/io.h"
#include "codec.h"
#include "identity.h"
#include "seal.h"
#include "util.h"

namespace anetlite {

constexpr int kMaxAttachments = 4;

// ---- task binding ----------------------------------------------------------------------

struct TaskBinding {
    char nonce[24];               // anet.nonce: base64url of 16 bytes
    uint8_t rsalt[32];
    uint8_t requester_commit[32];
    uint8_t review_seed[32];
    uint8_t review_key[32];
};
// Derives the binding of task ix from a node secret (the card keeps no
// per-task secrets).
void task_binding(const uint8_t secret[32], const char* self_aid, const char* ix, TaskBinding* b);
void ix_commit(const char* ix, Span nonce, uint8_t out[32]);

// ---- outbound bodies -------------------------------------------------------------------

// A TaskDoc for capability cap with args (a JSON object) and the binding.
// Without meta, links or critical keys and with minor 0 the TaskDoc is its
// own signing preimage.
bool taskdoc_capability(const char* cap, Span args_json, const TaskBinding& b, Buf& doc);
// aobj envelope {1 signer, 2 key_state_seq, 3 -8, 4 sig}.
bool aobj_envelope(const char* signer, uint64_t seq, const uint8_t sig[64], Buf& out);

struct AttachmentOut {
    const char* name;
    const char* mime;
    ByteSource* src;
    char cid[kCidTextLen + 1];  // filled by DelegateBody::init (raw CID of the data)
};

// The DelegateReq body as a pull sequence: memory pieces around attachment
// data read from sources.
class DelegateBody {
public:
    // args_json: the call's args object; "$files" is added when there are
    // attachments. doc_out receives the TaskDoc bytes (for request_cid).
    bool init(const char* cap, Span args_json, const TaskBinding& b, const char* ix, const char* context_id,
              AttachmentOut* atts, int n_atts, const char* signer, uint64_t seq, const uint8_t sk64[64]);
    Pull& pull() { return seg_; }
    const Buf& doc() const { return doc_; }

private:
    Buf doc_;
    Buf parts_[kMaxAttachments + 1];
    SegList seg_;
};

bool chat_text(Span text, const char* msg_id, Buf& out);
bool chat_kind(const char* kind, const char* msg_id, Buf& out);  // end_request, cancel
bool status_msg(const char* state, Span text, uint64_t at, Buf& out);
// ResultResp {1 status, 2 deliverable, 3 receipt, 5 metadata}.
bool result_resp(const char* status, Span deliverable, Span receipt, Span metadata, Buf& out);

struct ReceiptSpec {
    uint8_t ix_commit[32];
    uint8_t requester_commit[32];
    uint8_t review_key[32];
    const char* provider;
    const char* request_cid;
    const char* result_cid;
    uint64_t completed_day;
};
bool receipt_body(const ReceiptSpec& r, Buf& out);
bool receipt_wire(Span body, const char* signer, uint64_t seq, const uint8_t sig[64], Buf& out);

// ---- inbound bodies (skeletons) --------------------------------------------------------

// A byte string of a skeleton: inline bytes, or the number of the hole its
// bytes were streamed to.
struct BlobRef {
    bool present = false;
    bool hole = false;
    uint32_t hole_no = 0;
    Span inline_bytes;
};
bool blob_of(Span raw, BlobRef* b);

struct AttachmentIn {
    Span name, mime, cid;
    uint64_t size = 0;
    BlobRef data;
};

struct TaskDocView {
    Span capability;      // requires[] entry of type "capability" (necessity must)
    Span args;            // context "args"
    Span nonce;           // anet.nonce
    uint8_t requester_commit[32];
    uint8_t review_key[32];
    bool bound = false;   // the three binding contexts are present and well formed
    Span goal;            // intent body
};
bool taskdoc_read(Span doc, TaskDocView* v);
// The signing preimage of a TaskDoc: {1: {1: major}, [3: links], 4: tasks}.
bool taskdoc_preimage(Span doc, Buf& out);

struct DelegateView {
    BlobRef doc;
    Span env_signer, env_sig;
    uint64_t env_seq = 0;
    Span ix, context_id;
    int n_atts = 0;
    AttachmentIn atts[kMaxAttachments];
};
bool delegate_read(Span skel, DelegateView* v);

struct ChatView {
    Span kind, body, msg_id;
    int n_atts = 0;
    AttachmentIn atts[kMaxAttachments];
};
bool chat_read(Span skel, ChatView* v);

struct StatusView {
    Span state, text;
    uint64_t at = 0;
};
bool status_read(Span skel, StatusView* v);

struct ResultView {
    Span status;
    BlobRef deliverable;
    Span receipt, metadata;
    bool has_reply = false;
    Span reply_kind, reply_body;
};
bool result_read(Span skel, ResultView* v);

// Checks a receipt (ReceiptWire) against what the requester knows: the
// provider's KEL, the task, its binding, the request CID and the result CID.
bool receipt_check(Span wire, const KelInfo& provider_kel, const char* provider, const char* ix,
                   const TaskBinding& b, const char* request_cid, const char* result_cid, uint64_t at);

}  // namespace anetlite
