// NFC for the product: the PN532 (nfc_pn532.h) behind one owner, kept powered
// down between uses, and the card-to-card exchange used to add a contact.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include <esp_err.h>

namespace nfc {

esp_err_t Init();          // probes the PN532 and powers it down; safe to call once at boot
bool Ready();
uint32_t FirmwareVersion();

struct Tag {
    uint8_t uid[10];
    uint8_t uid_length;
    uint8_t sak;
    uint16_t atqa;
    char type[24];         // e.g. "NTAG215", "ISO 14443-4"
};

// Waits up to timeout_ms for a tag; on success the field stays on for Read/WriteText.
esp_err_t Poll(Tag* tag, uint32_t timeout_ms, const std::atomic_bool& cancel);
// The first NDEF record of the polled tag as text (a text record's text, or a preview).
esp_err_t ReadText(const Tag& tag, char* out, size_t size, char* kind = nullptr, size_t kind_size = 0);
esp_err_t WriteText(const Tag& tag, const char* text);
// NDEF access with the driver's own outcome (the YaKa NFC test reports each).
enum class Ndef : uint8_t {
    kOk, kEmpty, kUnformatted, kUnsupported, kReadOnly, kOccupied, kTooLarge, kIoError, kIncomplete, kBusy
};
struct NdefInfo {
    char card_type[24];
    char content_type[24];
    char content[96];
    uint8_t records;
};
Ndef ReadNdef(const Tag& tag, NdefInfo* info);
// Writes `text` as the tag's only record; a tag that already holds content is
// left alone (kOccupied).
Ndef WriteNdef(const Tag& tag, const char* text);
// A MIFARE Classic 1K still in its factory state (transport keys, no NDEF):
// it can be formatted for NDEF with InitializeClassic once the user confirms.
bool IsFactoryBlankClassic(const Tag& tag);
Ndef InitializeClassic(const Tag& tag, const char* text);

// Reader diagnostics: chip status, the RF transmitter register and one
// InListPassiveTarget per 13.56 MHz card family.
struct ScanReport {
    bool status_ok;
    uint8_t error;           // the PN532's last error code
    bool external_field;
    bool rf_on;
    uint8_t tx_control;      // CIU_TxControl after RF on: 0x83 = both antenna drivers on
    bool regs_ok;
    uint8_t found[4];        // targets found: 14443A, 14443B, FeliCa 212, FeliCa 424
};
esp_err_t Scan(ScanReport* report = nullptr);
// Presents a read-only Type 4 tag holding `text` until a reader has read it,
// the time runs out (ESP_ERR_TIMEOUT) or `cancel` is set (ESP_ERR_INVALID_STATE).
// Tag emulation and the card-to-card exchange need target mode, which is off
// by default (it can leave the bus held low on this board); ESP_ERR_NOT_SUPPORTED then.
void AllowTargetMode(bool allowed);
bool TargetModeAllowed();
esp_err_t Emulate(const char* text, uint32_t timeout_ms, const std::atomic_bool& cancel);
// Ends a session: RF off, PowerDown.
void Sleep();

// Card-to-card exchange. Both cards run it at the same time, back to back:
// each alternates between presenting `mine` and reading the other, in slots of
// random length so the two fall out of step. Returns ESP_OK once the other
// card's text has been read and ours has been read too (*mine_read) or a short
// grace period has passed; the caller then has the peer's text in `peer`.
struct ExchangeResult {
    bool peer_read;        // we have the other card's text
    bool mine_read;        // the other card read ours
    uint32_t elapsed_ms;
};
esp_err_t Exchange(const char* mine, char* peer, size_t peer_size, uint32_t timeout_ms,
                   const std::atomic_bool& cancel, ExchangeResult* result);

}  // namespace nfc
