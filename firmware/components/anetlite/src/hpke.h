// HPKE (RFC 9180) base mode for ANet suite 1: DHKEM(X25519, HKDF-SHA256),
// HKDF-SHA256, ChaCha20-Poly1305. Every ANet use seals exactly one message
// per context (sequence number 0), so the context is the key, the base nonce
// and the exporter secret.
#pragma once

#include <cstdint>

#include "util.h"

namespace anetlite {

struct HpkeCtx {
    uint8_t key[32];
    uint8_t nonce[12];
    uint8_t exporter[32];
    void clear();
};

// Sender side. skE is the ephemeral private key (32 random bytes, supplied by
// the caller so that a sealing can be repeated byte for byte). Writes the
// encapsulated key enc (= pkE).
bool hpke_setup_sender(const uint8_t pkR[32], const uint8_t skE[32], Span info, uint8_t enc[32], HpkeCtx* out);
// Recipient side.
bool hpke_setup_recipient(const uint8_t enc[32], const uint8_t skR[32], Span info, HpkeCtx* out);
// Secret export (RFC 9180 section 5.3).
void hpke_export(const HpkeCtx& c, Span exporter_context, uint8_t* out, size_t len);
// DeriveKeyPair of DHKEM(X25519) (RFC 9180 section 7.1.3).
void hpke_derive_keypair(Span ikm, uint8_t sk[32], uint8_t pk[32]);

}  // namespace anetlite
