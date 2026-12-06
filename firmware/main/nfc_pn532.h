// PN532 NFC driver: ISO 14443-A polling, NDEF read and write (Type 2, Type 4,
// MIFARE Classic) and Type 4 tag emulation.
// Ported from ChatChatTech/yaka sync/hi-yaka-v3 (hi_yaka_pn532.h/.cc, commit 0d4552f),
// Copyright (c) 2026 ChatChatTech, MIT licence. Changes for ANet Card: a larger
// emulated text (an ANet identity does not fit 48 bytes), PowerDown() for standby.
#ifndef HI_YAKA_PN532_H_
#define HI_YAKA_PN532_H_

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

#include <driver/i2c_master.h>
#include <esp_err.h>
#include <pn532.h>

enum class HiYaKaNfcPollResult : uint8_t {
    kFound,
    kNoTarget,
    kTimeout,
    kTransportError,
    kProtocolError,
    kNoMemory,
    kInvalidState,
};

struct HiYaKaNfcTag {
    std::array<uint8_t, 10> uid{};
    uint8_t uid_length = 0;
    uint8_t target_count = 0;
    uint8_t sak = 0;
    uint16_t atqa = 0;
    uint8_t target_number = 0;
};

enum class HiYaKaNdefStatus : uint8_t {
    kOk,
    kEmpty,
    kUnformatted,
    kUnsupported,
    kReadOnly,
    kOccupied,
    kTooLarge,
    kIoError,
    kInitializationIncomplete,
};

struct HiYaKaNdefDetails {
    std::string card_type;
    std::string content_type;
    std::string content;
    uint8_t record_count = 0;
};

struct HiYaKaScanReport {
    bool status_ok = false;
    uint8_t error = 0;
    bool external_field = false;
    bool rf_on = false;
    uint8_t tx_control = 0;
    bool regs_ok = false;
    uint8_t found[4] = {};   // 14443A, 14443B, FeliCa 212, FeliCa 424
};

enum class HiYaKaNfcEmulationResult : uint8_t {
    kRead,
    kTimeout,
    kCancelled,
    kIoError,
};

class HiYaKaPn532 final {
public:
    explicit HiYaKaPn532(i2c_master_bus_handle_t bus);
    ~HiYaKaPn532();

    esp_err_t Initialize();
    HiYaKaNfcPollResult PollIso14443A(HiYaKaNfcTag* tag, uint16_t timeout_ms = 250);
    static std::string DescribeTag(const HiYaKaNfcTag& tag);
    // Use the same NFC worker that polled the tag. Keep the RF field on until done.
    HiYaKaNdefStatus ReadNdef(const HiYaKaNfcTag& tag, HiYaKaNdefDetails* details);
    HiYaKaNdefStatus WriteNdefText(const HiYaKaNfcTag& tag, std::string_view text);
    bool IsFactoryBlankClassic(const HiYaKaNfcTag& tag);
    HiYaKaNdefStatus InitializeClassicNdefText(const HiYaKaNfcTag& tag, std::string_view text);
    // Presents this device's own read-only Type 4 tag. Polling must wait for it to exit.
    HiYaKaNfcEmulationResult EmulateNdefText(std::string_view text,
                                             const std::atomic_bool& cancelled,
                                             uint16_t timeout_ms = 15000);
    esp_err_t SetRfOff();
    // RF off and PowerDown (wake on the next I2C transaction); call Recover() before use.
    esp_err_t PowerDown();
    // Restores SAM and reader parameters, verifying that the PN532 answers.
    esp_err_t Recover();
    // Prints and reports the chip status, the RF transmitter registers and one
    // raw InListPassiveTarget per 13.56 MHz card family (14443A, 14443B, FeliCa).
    void Diagnose(struct HiYaKaScanReport* report);
    // Largest text EmulateNdefText() accepts.
    static constexpr size_t kMaxEmulatedText = 160;

    bool ready() const { return device_ != nullptr; }
    uint32_t firmware_version() const { return firmware_version_; }

private:
    i2c_master_bus_handle_t bus_handle_ = nullptr;
    pn532_bus_t* bus_ = nullptr;
    pn532_t* device_ = nullptr;
    uint32_t firmware_version_ = 0;
    std::mutex command_mutex_;
};

#endif  // HI_YAKA_PN532_H_
