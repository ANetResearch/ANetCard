// Delivery credentials, grants, delivery tokens and encryption key sets
// (ANetCore seal: access.go, grant.go, dack.go, enckeys.go).
#pragma once

#include <cstddef>
#include <cstdint>

#include "codec.h"
#include "identity.h"
#include "util.h"

namespace anetlite {

constexpr uint64_t kCapClassContact = 1;
constexpr uint64_t kCapClassStranger = 2;
constexpr uint64_t kCapExpGraceMs = 5ull * 60 * 1000;
constexpr uint64_t kCapExpMaxAheadMs = 31ull * 24 * 3600 * 1000;
constexpr uint64_t kEpochMs = 24ull * 3600 * 1000;
constexpr uint64_t kPublishAheadMs = 14 * kEpochMs;
constexpr uint64_t kDeliveryDeadlineMs = 3600ull * 1000;
constexpr uint64_t kMaxKeyValidityMs = 2 * kEpochMs;
constexpr int kMaxKeysPerSet = 32;

// ---- capabilities and access ---------------------------------------------------------

struct CapBody {
    char owner[kCidTextLen + 1];
    uint64_t epoch;
    uint8_t cap_id[16];
    uint64_t cls;
    uint64_t cap_exp;
    uint8_t holder[32];
};

bool capbody_encode(const CapBody& b, Buf& out);
// Strict decode (decodeCapBody). Returns false for any deviation.
bool capbody_decode(Span raw, CapBody* b);
// Cap {1: body, 2: Ed25519(mbox, body)} into out.
bool cap_issue(const uint8_t mbox_seed[32], const CapBody& b, Buf& out);
// Cap decode: body and sig slices.
bool cap_decode(Span raw, Span* body, Span* sig);
// Outer key 7: kind 0 ({1: 0}) or kind 1 ({1: 1, 2: cap, 3: proof}).
bool access_kind0(Buf& out);
bool access_kind1(Span cap, const uint8_t holder_seed[32], const uint8_t env_digest[32], Buf& out);

// ---- grants (inner key 14) -----------------------------------------------------------

struct GrantView {
    Span cap;          // the Cap, as outer key 7 carries it
    CapBody body;
    uint8_t holder_seed[32];
    char home[kCidTextLen + 1];
    bool has_ix = false;
    Span ix;
};

struct KeySetInfo;  // below

// CheckGrant (SSR-W7). Returns nullptr when the grant may be kept, else the
// failed step ("decode", "body", "type", "owner", "keys", "epoch", "sig",
// "holder", "class", "exp", "ix", "p2p", "pay").
const char* grant_check(Span grant, const char* from, Span ix, const KeySetInfo* keys, uint64_t now, GrantView* out);
// A Grant {1 cap, 2 holder_seed, 3 home[, 4 ix]}.
bool grant_build(Span cap, const uint8_t holder_seed[32], const char* home, const char* ix, Buf& out);

// ---- delivery tokens (dack) ----------------------------------------------------------

constexpr size_t kDackLen = 80;
constexpr uint8_t kOutcomeProcessed = 1;
constexpr uint8_t kOutcomeRefused = 2;

void dack_handle(const uint8_t ack_key[32], uint8_t handle[16]);
void dack_token(const uint8_t ack_key[32], uint8_t outcome, uint8_t tok[16]);
bool dack_valid_reason(const char* r, size_t n);
bool dack_make(const uint8_t ack_key[32], uint8_t outcome, const char* reason, uint32_t retry_after_s,
               const uint8_t nonce[12], uint8_t out[kDackLen]);
struct DackNote {
    bool ok = false;  // the note opened and is well formed
    char reason[31];
    uint32_t retry_after = 0;
};
// Returns the outcome (1 or 2) when the token is ack_key's, else 0.
uint8_t dack_verify(const uint8_t ack_key[32], const uint8_t* dack, size_t n, DackNote* note);
uint32_t retry_bucket(uint32_t seconds, bool day_window, uint64_t now_ms);

// ---- encryption key sets (anet.enckeys/2) --------------------------------------------

struct EncKeyView {
    uint8_t kid[16];
    uint64_t suite;
    uint8_t pub[32];
    uint64_t not_before, not_after;
};

struct KeySetInfo {
    char aid[kCidTextLen + 1];
    uint64_t seq;
    uint64_t issued_at;
    uint64_t mbox_epoch;
    uint8_t mbox_pub[32];
    int n_keys;
};

// Strict decode and structure check of a set's bytes (decodeEncKeySet,
// checkStructure). Not the validity at a time.
bool keyset_decode(Span set, KeySetInfo* info);
// The i-th key of a decoded set.
bool keyset_key(Span set, int i, EncKeyView* k);
// SelectKey at now: the supported key valid at now with the latest
// not_before, else the earliest valid at now + clock skew.
bool keyset_select(Span set, uint64_t now, EncKeyView* k);
// VerifyEncKeySet against a replayed KEL; set_out receives the set's bytes
// (a slice of signed). Returns nullptr or a reason.
const char* keyset_verify(Span signed_set, const char* aid, const KelInfo& kel, uint64_t now, Span* set_out,
                          KeySetInfo* info);

// Building the card's set.
struct KeySetSpec {
    const char* aid;
    uint64_t seq, issued_at;
    uint64_t mbox_epoch;
    uint8_t mbox_pub[32];
    int n;
    const EncKeyView* keys;
};
bool keyset_encode(const KeySetSpec& s, Buf& out);
// SignedEncKeySet {1 set, 2 key_state_seq, 3 sig}.
bool keyset_sign(Span set, uint64_t key_state_seq, const uint8_t sk64[64], Buf& out);

}  // namespace anetlite
