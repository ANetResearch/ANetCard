// Wake on the local network: ANet Local (the gateway this card is paired
// with) sends a short UDP datagram when something waits for the card on the
// hub, for example a request from an agent. The card checks it and fetches
// at once instead of at its next scheduled poll. The datagram carries no
// content; the content still arrives end to end through the hub.
//
//   ANET1 NUDGE <card> <unix seconds> <nonce, 16-64 hex> <HMAC-SHA256, 64 hex>
//
// The HMAC is keyed with the card's gateway secret (from pairing) over
// "ANETCARD-NUDGE\n<card>\n<seconds>\n<nonce>". The card accepts a nudge
// whose time is within 300 s of the gateway's clock and whose nonce it has
// not seen, at most one every 2 s. Port 47212. Deep standby cannot hear it.
// The listener is an lwIP callback (no task of its own: the fetch cycle needs
// the memory); the check runs on the UI task.
#pragma once

#include <cstdint>

namespace wake {

constexpr uint16_t kPort = 47212;

void Init();
// On the UI task (command "wake"): checks the datagram that arrived and
// starts a fetch.
void Process();

struct Stats {
    uint32_t accepted;
    uint32_t refused;
};
Stats Get();

}  // namespace wake
