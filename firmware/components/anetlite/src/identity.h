// Identity plane (ANetCore identity, KEL v2): key events, AIDs, replay of a
// key event log, witness notices, and the card's own key derivation.
#pragma once

#include <cstddef>
#include <cstdint>

#include "codec.h"
#include "util.h"

namespace anetlite {

constexpr int kMaxKelEvents = 16;  // a card or a peer node: icp, witness rot and rotations
constexpr uint64_t kToadHub = 0;
constexpr uint64_t kToadAgent = 1;
constexpr uint64_t kRotationGraceMs = 60ull * 60 * 1000;
constexpr uint64_t kNoticeMaxAgeMs = 6ull * 60 * 60 * 1000;
constexpr uint64_t kClockWindowMs = 5ull * 60 * 1000;

struct KeyState {
    uint64_t seq;
    uint8_t key[32];      // the signing key of this state (none for a dip)
    bool has_key;
    bool active;          // the KEL head and not deactivated
    bool deactivated;     // the dip's own state
    uint64_t superseded_at;
    bool urgent;          // retired by an emergency rot or a dip
};

struct KelInfo {
    char aid[kCidTextLen + 1];
    int n = 0;
    KeyState st[kMaxKelEvents];
    uint64_t toad = 0;
    char witness[kCidTextLen + 1];  // of the tip ("" when none)
    char head[kCidTextLen + 1];     // event id of the tip
    uint64_t last_ts = 0;
    uint8_t next_digest[32];        // committed by the last establishment event
    bool has_next = false;
};

// Replays a KEL (MarshalKEL bytes): structure, chain, pre-rotation
// commitments and every signature. On success fills info.
bool kel_replay(Span kel, KelInfo* info);
// Verifies sig over msg as aid's key state seq (identity.VerifyObject): the
// state exists and has a key; a retired state only for msg_time before its
// retirement.
bool kel_verify_object(const KelInfo& k, uint64_t seq, uint64_t msg_time, Span msg, const uint8_t sig[64]);
// identity.SenderKeyUsable / RetiredUsableAt.
bool key_usable_at(const KeyState& ks, uint64_t arrival, bool sender_rule);

// Event building (the card's own KEL).
struct EventSpec {
    char type;               // 'i' icp, 'r' rot
    const char* aid;         // rot
    uint64_t seq;
    const char* prev;        // rot
    uint8_t key[32];
    uint8_t next[32];
    uint64_t ts;
    const char* witness;     // rot of an agent
    uint64_t toad;
};
bool encode_event(const EventSpec& e, Buf& out);
// Appends one SignedEvent {1: event, 2: sig, 3: event_id} to a KEL array
// body; kel_wrap() adds the array head.
bool kel_append_signed(Buf& events, Span event, const uint8_t sig[64], const char* event_id);
bool kel_wrap(Span events, int count, Buf& out);

// Recovery derivation L19: the key a rot at seq reveals.
void recovery_seed(const uint8_t rs[32], const char* aid, uint64_t seq, uint8_t seed_out[32]);
void recovery_next_digest(const uint8_t rs[32], const char* aid, uint64_t seq, uint8_t digest[32]);

// Witness notices (anet.ksn/1). verify: the notice confirms the tip of
// subject (its AID, seq and head), names the tip's witness, is signed by
// that hub under hub_kel, and observed_at is within [arrival - 6 h,
// arrival + 5 min].
struct NoticeBody {
    char aid[kCidTextLen + 1];
    uint64_t seq;
    char head[kCidTextLen + 1];
    uint64_t observed_at;
    char witness[kCidTextLen + 1];
};
// The tip of a replayed KEL: what a notice is checked against.
struct KelTip {
    char aid[kCidTextLen + 1];
    int n;
    uint64_t toad;
    char witness[kCidTextLen + 1];
    char head[kCidTextLen + 1];
    uint64_t last_ts;
};
void kel_tip(const KelInfo& k, KelTip* t);
bool notice_decode(Span wire, NoticeBody* body);
bool notice_verify(Span wire, const KelTip& subject, const KelInfo& hub, uint64_t arrival, NoticeBody* out);
inline bool notice_verify(Span wire, const KelInfo& subject, const KelInfo& hub, uint64_t arrival, NoticeBody* out) {
    KelTip t;
    kel_tip(subject, &t);
    return notice_verify(wire, t, hub, arrival, out);
}

}  // namespace anetlite
