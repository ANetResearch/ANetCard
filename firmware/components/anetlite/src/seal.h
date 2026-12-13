// Sealed envelopes v2 (ANetCore seal): one or two HPKE layers, the signed
// inner message, Padme padding of the Wrap, and the delivery credential in
// outer key 7.
//
// Sealing is pull-based: Sealer computes every length in advance and then
// produces the envelope bytes on demand, as often as asked, identically each
// time (the ephemeral keys are fixed when the sealer is set up). Large bodies
// are read from a ByteSource and never held in memory.
//
// Opening is push-based: Opener takes the envelope bytes in pieces (for
// example as they are decoded from a mailbox answer), decrypts both layers
// incrementally and passes the body to an OpenerClient as it is decrypted.
// Nothing it hands over may be trusted before finish() and the signature
// check succeed.
#pragma once

#include <cstddef>
#include <cstdint>

#include "anetlite/io.h"
#include "cborpush.h"
#include "crypto.h"
#include "hpke.h"
#include "util.h"

namespace anetlite {

constexpr uint8_t kSuiteX25519 = 1;
constexpr size_t kKidLen = 16;
constexpr uint64_t kMaxMessageLifetimeMs = 15ull * 24 * 3600 * 1000;
constexpr uint64_t kClockSkewMs = 5ull * 60 * 1000;

extern const char kTypeDelegate[];
extern const char kTypeMessage[];
extern const char kTypeStatus[];
extern const char kTypeResult[];
// Grant-only message of connectivity v2 (a peer key rotation): received and
// acknowledged, never sent by this library.
extern const char kTypePeerCred[];

void enc_kid(const uint8_t pub[32], uint8_t kid[16]);
bool hpke_info(const char* label, const char* to, const uint8_t kid[16], Buf& out);
size_t padme(size_t n);

// ---- pull readers -----------------------------------------------------------------

class Pull {
public:
    virtual ~Pull() = default;
    // Fills up to n bytes; returns the count (0 at the end or on error).
    virtual size_t read(uint8_t* out, size_t n) = 0;
    virtual void rewind() = 0;
    virtual bool failed() const = 0;
    virtual uint64_t length() const = 0;
};

// A byte sequence made of memory pieces, zero runs and ranges of sources.
class SegList : public Pull {
public:
    static constexpr int kMax = 12;
    bool mem(const uint8_t* p, size_t n);
    bool zeros(size_t n);
    bool src(ByteSource* s, uint64_t off, uint64_t n);
    bool sub(Pull* p);
    size_t read(uint8_t* out, size_t n) override;
    void rewind() override;
    bool failed() const override { return fail_; }
    uint64_t length() const override { return total_; }
    void clear() { n_ = 0; total_ = 0; rewind(); }

private:
    struct Seg { uint8_t kind; const uint8_t* p; ByteSource* s; Pull* sub; uint64_t off, len; };
    Seg seg_[kMax];
    int n_ = 0;
    int cur_ = 0;
    uint64_t pos_ = 0;  // within the current segment
    uint64_t total_ = 0;
    bool fail_ = false;
};

// ChaCha20-Poly1305 over an inner pull, with the tag appended.
class AeadPull : public Pull {
public:
    void init(Pull* inner, const uint8_t key[32], const uint8_t nonce[12]);
    size_t read(uint8_t* out, size_t n) override;
    void rewind() override;
    bool failed() const override { return inner_->failed(); }
    uint64_t length() const override { return inner_->length() + 16; }
    ~AeadPull() override { wipe(key_, sizeof key_); }

private:
    Pull* inner_ = nullptr;
    uint8_t key_[32];
    uint8_t nonce_[12];
    ChaChaPoly c_;
    uint64_t pos_ = 0;
    uint8_t tag_[16];
};

// ---- sealing ------------------------------------------------------------------------

struct InnerSpec {
    const char* from = nullptr;
    uint64_t seq = 0;          // the key state the signer signs under
    const char* to = nullptr;
    const char* type = nullptr;
    const char* ix = "";
    uint8_t mid[16];
    uint64_t ts = 0, exp = 0;
    Span kel, notice, keys;    // all three, or none (a bare message)
    Span grant;                // a CBOR map, or empty
    const uint8_t* rk = nullptr;  // this node's interaction key on the task (32 bytes), or null
};

class PreimageSigner {
public:
    virtual ~PreimageSigner() = default;
    virtual void sign(const MsgWriter& m, uint8_t sig[64]) = 0;
};

class Sealer {
public:
    Sealer() = default;
    ~Sealer();
    // body: the body bytes (memory and source segments). skE and skE2 are the
    // ephemeral keys of the two layers (32 random bytes each; skE2 ignored for
    // one layer). peer_rk: the recipient's interaction key, or null.
    bool init(const InnerSpec& in, Pull* body, const uint8_t recipient_pub[32], const uint8_t* peer_rk,
              const uint8_t skE[32], const uint8_t skE2[32], uint64_t outer_exp, PreimageSigner& signer);
    // env_digest (core L4): SHA-256("anet-env/v2" 0x00 || outer without key 7).
    bool env_digest(uint8_t out[32]);
    // Sets outer key 7 (its CoreDet encoding).
    bool set_access(Span access);
    uint64_t length() const { return total_; }
    // Zero bytes of padding in the Wrap (0 when it already had a Padme length).
    uint64_t pad_len() const { return pad_; }
    Pull& reader() { return outer_; }
    const uint8_t* ack_key() const { return ack_; }
    const char* error() const { return err_; }

private:
    bool fail(const char* e) { err_ = e; return false; }
    Buf inner_head_, inner_tail_, wrap_head_, wrap_tail_, outer_head_, outer_tail_;
    Buf access_;
    SegList inner_, wrap_, outer_;
    AeadPull aead1_, aead2_;
    HpkeCtx c1_, c2_;
    bool two_ = false;
    uint8_t ack_[32];
    uint64_t total_ = 0;
    uint64_t exp_ = 0;
    uint64_t pad_ = 0;
    const char* err_ = "";
};

// ---- opening ------------------------------------------------------------------------

class OpenerKeys {
public:
    virtual ~OpenerKeys() = default;
    // The private key of this node's epoch key kid.
    virtual bool epoch_key(const uint8_t kid[16], uint8_t sk[32]) = 0;
    // The private key of this node's interaction key ikid, with its task and peer.
    virtual bool ix_key(const uint8_t ikid[16], uint8_t sk[32], char* ix, size_t ix_cap, char* peer, size_t peer_cap) = 0;
};

class OpenerClient {
public:
    virtual ~OpenerClient() = default;
    virtual bool body_begin(Span type, uint64_t len) = 0;
    virtual bool body_bytes(const uint8_t* p, size_t n) = 0;
    virtual bool body_end() = 0;
};

// What an opened inner message holds (slices of the inner skeleton).
struct InnerView {
    Span from, to, type, ix, mid, kel, notice, keys, grant, rk_raw, sig;
    uint64_t seq = 0, ts = 0, exp = 0;
    uint8_t rk_pub[32];
    bool has_rk = false;
    uint8_t body_digest[32];
    uint64_t body_len = 0;
};

class Opener : public CborPushHandler {
public:
    Opener(const char* self_aid, OpenerKeys& keys, OpenerClient& client, size_t inner_cap);
    ~Opener() override;
    bool feed(const uint8_t* p, size_t n);
    // After the last byte: both tags verified and every structure complete.
    bool finish();
    const char* reason() const { return reason_; }
    // Whether the first layer opened (an ack key exists).
    bool layer1_open() const { return have_ack_; }
    const uint8_t* ack_key() const { return ack_; }
    int layers() const { return two_ ? 2 : 1; }
    const InnerView& inner() const { return iv_; }
    bool outer_exp(uint64_t* e) const { if (has_exp_) *e = exp_; return has_exp_; }
    // The signature preimage v2 (core section 3.3), produced on demand.
    const MsgWriter& preimage() const { return pre_; }
    // A text field of the inner message seen so far (from, ix, type: they
    // precede the body), for naming sinks before the message is verified.
    bool inner_text(uint64_t key, Span* out) const;
    // Interaction and peer of the interaction key that opened layer 2.
    const char* ix_of_key() const { return key_ix_; }
    const char* peer_of_key() const { return key_peer_; }

    // CborPushHandler (three nested parsers share it; level tells them apart).
    StrAction on_string(const CborPath* path, int depth, uint8_t major, uint64_t len) override;
    bool on_stream(const CborPath* path, int depth, const uint8_t* p, size_t n) override;
    bool on_stream_end(const CborPath* path, int depth) override;
    bool on_item(const CborPath* path, int depth, size_t start, size_t end) override;
    bool raw_value(const CborPath* path, int depth) override;

private:
    class Pre : public MsgWriter {
    public:
        explicit Pre(const Opener& o) : o_(o) {}
        void write(Sha512& h) const override;

    private:
        const Opener& o_;
    };
    bool fail(const char* r) { reason_ = r; failed_ = true; return false; }
    bool outer_value(uint64_t key, Span raw);
    bool start_layer1();
    bool wrap_value(uint64_t key, Span raw);
    bool start_layer2();
    bool inner_value(uint64_t key, Span raw);
    bool ct1_bytes(const uint8_t* p, size_t n);
    bool wrap_body_bytes(const uint8_t* p, size_t n);
    bool inner_bytes(const uint8_t* p, size_t n);

    const char* self_;
    OpenerKeys& keys_;
    OpenerClient& client_;
    CborPush outer_p_, wrap_p_, inner_p_;
    int level_ = 0;  // which parser is calling back: 0 outer, 1 wrap, 2 inner
    // outer
    char to_[64];
    uint8_t kid_[16], enc_[32];
    uint64_t suite_ = 0, exp_ = 0;
    bool has_to_ = false, has_kid_ = false, has_enc_ = false, has_suite_ = false, has_exp_ = false, has_v_ = false;
    bool has_access_ = false;
    uint64_t ct1_len_ = 0, ct1_pos_ = 0;
    ChaChaPoly a1_;
    uint8_t tag1_[16];
    bool tag1_ok_ = false;
    HpkeCtx c1_;
    uint8_t ack_[32];
    bool have_ack_ = false;
    // wrap
    uint8_t ikid_[16], enc2_[32];
    bool has_ikid_ = false, has_enc2_ = false, pad_ok_ = true, has_pad_ = false, has_wbody_ = false;
    bool two_ = false;
    uint64_t ct2_len_ = 0, ct2_pos_ = 0;
    ChaChaPoly a2_;
    uint8_t tag2_[16];
    bool tag2_ok_ = false;
    char key_ix_[80], key_peer_[64];
    // inner
    InnerView iv_;
    Sha256 body_hash_;
    bool body_started_ = false, body_done_ = false;
    struct Field { uint64_t key; uint32_t start, end; };
    Field fields_[20];
    int nf_ = 0;
    Pre pre_;
    const char* reason_ = "";
    bool failed_ = false;
};

}  // namespace anetlite
