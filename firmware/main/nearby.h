// Nearby: card to card over the card's own radio, without a Wi-Fi network
// (ESP-NOW on the 2.4 GHz radio; docs/nearby.rst).
//
//   tap to add  both cards on Friends → Add → Tap. Each broadcasts a hello
//               every 100 ms with a fresh X25519 key and the time of the last
//               bump its accelerometer felt. A tap is a bump felt by both
//               cards within 0.3 s at a strong signal, or a signal only
//               touching cards reach, held for a second. The cards then swap
//               their identity lines encrypted with the agreed key and both
//               show a four-digit code derived from it. The link (radio
//               address, key, channel) is kept per card in NVS ("nearby").
//   messages    text and voice to a friend within range go directly,
//               encrypted with the link key (XChaCha20-Poly1305) and
//               acknowledged frame by frame. When the friend cannot be reached
//               the ANet relay carries the message as before.
//
// Channel. ESP-NOW uses the radio's current channel. A card on Wi-Fi stays on
// its access point's channel; a card without a network waits on the channel
// where it last reached a friend (1 at first) and looks on every channel when
// it sends.
//
// The radio task and its buffers (about 9 KB) exist only while a tap or a
// transfer runs; a frame that arrives while it is stopped starts it, and the
// sender repeats until it answers.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include <esp_err.h>

#include "store.h"

namespace nearby {

// After the network is initialised (Wi-Fi started).
void Init();
// Whether the radio listens for other cards all the time, or, while the screen is dark, in short windows only. Listening all the time keeps the chip from
// ever going to light sleep. Whoever looks for a card repeats the question for longer than one interval (kListenEveryMs).
constexpr uint16_t kListenEveryMs = 500, kListenMs = 25;
void Listen(bool on);

// Tap to add. `mine` is this card's identity line ("anet-card:1;aid=…").
struct Exchange {
    char line[176];   // the other card's identity line
    char card[8];     // the other card's id
    int code;         // 0..9999, the same on both cards
};
// Blocks until a tap completes (ESP_OK), `timeout_ms` passes (ESP_ERR_TIMEOUT)
// or `cancel` turns true (ESP_ERR_INVALID_STATE when the radio is not ready).
esp_err_t TapExchange(const char* mine, Exchange* out, uint32_t timeout_ms, const std::atomic_bool& cancel);
// Pairing (A+B held on both cards): like TapExchange without the tap; the
// other card must be in pairing mode, the strongest at -88 dBm or better.
// After either exchange a session starts: small encrypted control messages
// between the two cards (the pairing sequence and the sound check agree
// their turns with them); it ends with EndSession() or 30 s after the last
// control call.
esp_err_t PairExchange(const char* mine, Exchange* out, uint32_t timeout_ms, const std::atomic_bool& cancel);
bool SendControl(const uint8_t* data, size_t n);                      // n <= 32; true when acknowledged
int ReceiveControl(uint8_t* out, size_t cap, uint32_t timeout_ms);    // length, or -1
void EndSession();
// `n` bytes derived from the agreed key and `label` (proofs for each channel).
void Proof(const char* label, uint8_t* out, size_t n);
const char* PeerCard();
bool IsLeader();   // this card's id sorts first: it leads the sequence

// After an exchange: the cards take turns playing a short proof derived from
// the agreed key over the near-ultrasonic link (ultra.h; the card with the
// lower id first), agreeing each turn over the radio, and tell each other
// what they heard. True when a proof was heard in either direction: the two
// cards are in one room (radio passes walls, sound hardly does). About two
// seconds. Ends the exchange's control session.
bool SoundCheck(const std::atomic_bool& cancel);
// The user confirmed the other card of the last exchange: keeps its link.
void KeepLink(const char* card, const char* aid);
// A contact that can be reached directly.
bool HasLink(const char* aid);

// Messages. Takes a queued outgoing message for direct delivery (returns
// false when the contact has no link or the direct path is busy); when the
// friend cannot be reached the message stays queued and the relay is kicked.
bool Offer(const store::Message& message);
// The direct path is delivering this message: the relay leaves it alone.
bool Claimed(const char* id);
// A tap or transfer runs (the radio stays awake).
bool Busy();
// Ready, and neither a tap nor a transfer uses the radio (passing.h).
bool RadioFree();
// Keeps a link that was agreed elsewhere (passing.h).
void StoreLink(const char* card, const uint8_t mac[6], const uint8_t key[32], uint8_t channel, const char* aid);

// Console: "nearby" (links, channel, cards seen), "nearby bump" (a bump for
// tests), "nearby forget <card>".
void Console(const char* args);

}  // namespace nearby
