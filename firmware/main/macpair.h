// Pairing with ANet Local on a Mac, without a cable or a typed key.
//
// While the card is in pairing mode (A and B held) it also asks on UDP port
// 47211 for an ANet Local gateway ("ANET1 GW? <card>"). A Mac whose pairing
// window is open answers ("ANET1 GW <port> 1 <name>"); the card then runs the
// handshake in a short-lived task:
//
//   1. X25519 key exchange over POST /v1/pair/hello.
//   2. Both sides show a six-digit code: SHA-256 of "ANET-PAIR-SAS-V1", the
//      card's key, the Mac's key and the shared secret. A device in the middle
//      would make the codes differ; the user compares them and confirms on the
//      Mac.
//   3. The card proves it holds the derived secret (POST /v1/pair/confirm)
//      until the Mac confirms; the request secret is HKDF-SHA256(shared, salt =
//      card key | Mac key, info "ANET-CARD-SECRET-V1") and never travels.
//   4. The gateway URL and secret are stored (anet::SetUrl / SetKey), with the
//      gateway's id, so that the card can find the same Mac again when its
//      address changes: the Mac answers a card it knows even while pairing is
//      closed ("ANET1 GW <port> 0 <id> <name>").
#pragma once

#include <cstdint>

namespace macpair {

enum class State { kIdle, kLinking, kCode, kDone, kFailed };

struct Status {
    State state;
    char name[40];   // the Mac's name
    int code;        // 0..999999 from kCode on
    char error[48];
};

// Starts the handshake with the gateway at ip:port (network byte order ip).
// A quiet start (a probe of the gateway the card already uses) goes back to
// kIdle without a failure when that gateway is not pairing.
bool Begin(uint32_t ip, uint16_t port, const char* id, const char* name, bool quiet = false);
void Cancel();
void Reset();   // back to kIdle after a finished or failed attempt
Status Get();

// The name of the Mac this card is connected to ("" when none).
const char* GatewayName();
// The gateway did not answer; the pairing module looks for it again.
void NoteUnreachable();
bool WantRediscovery(int64_t now);
// A gateway answered discovery from ip:port; the URL follows it when it is
// the one this card paired with.
void OnRediscovered(uint32_t ip, uint16_t port, const char* id);

}  // namespace macpair
