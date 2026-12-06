// Card-to-card pairing and pings on the local network (UDP broadcast, port
// 47210). Both cards enter pairing mode (PWR A + PWR B held); each announces
// itself, and when exactly one other card answers both show the same four-digit
// code, derived from both cards' random numbers. The user compares the codes
// and confirms on both cards; the peer is then stored (up to four).
//
// A paired card can be called: the other card lights green, vibrates three
// times and shows who is calling. Everything runs on the UI task (Poll), with
// a non-blocking socket, so pairing costs no task or stack of its own.
//
// The same pairing mode also connects the card to ANet Local on a Mac
// (macpair.h): when a Mac with an open pairing window answers, the Mac
// handshake takes over (kMac, then kMacDone).
//
// Limits: same network only; card-to-card pairing has no authentication
// beyond the visual code. The NFC tap and relay through ANet are planned
// transports.
#pragma once

#include <cstdint>

namespace pair {

enum class Phase { kOff, kSearching, kFound, kWaiting, kPaired, kFailed, kMac, kMacDone };

struct Status {
    Phase phase;
    char peer[8];          // the other card's id
    int code;              // 1000..9999 once found
    uint32_t remaining_ms; // until pairing mode ends
};

void Init();
// UI task, every loop iteration: socket I/O and timeouts.
void Poll(int64_t now);
void Start();
void Confirm();
void Cancel();
Status Get();
bool Active();

int PeerCount();
const char* Peer(int index);
void Forget(int index);
// Calls a paired card (index), returns false when there is no network.
bool Ping(int index);

// The card's ANet identity for the confirmation: returns the AID, and with
// a non-null `name` (40 bytes) also fills in the display name.
using Identity = const char* (*)(char* name);
void SetIdentity(Identity fn);
// Pairing finished: the other card's id, AID ("" when it has none) and name.
using PairedHandler = void (*)(const char* card, const char* aid, const char* name);
void SetPairedHandler(PairedHandler handler);
// A paired card called (UI task).
using PingHandler = void (*)(const char* from);
void SetPingHandler(PingHandler handler);

}  // namespace pair
