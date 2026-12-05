// PN532 NFC controller over I2C (address 0x24, I1:I0 = 10). The board wires no
// IRQ and no reset line, so every command polls the ready bit with a deadline.
//
// Frame:  00 00 FF LEN LCS D4 CMD DATA... DCS 00     (host -> PN532)
// Read:   STATUS 00 00 FF LEN LCS D5 CMD+1 DATA... DCS 00
#include "hw.h"

#include <cstdio>

#include <algorithm>
#include <cstring>

#include <esp_check.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "config.h"

namespace hw {
namespace {

constexpr char kTag[] = "nfc";
constexpr uint8_t kHostToPn532 = 0xD4;
constexpr uint8_t kPn532ToHost = 0xD5;
constexpr size_t kMaxFrame = 96;

constexpr uint8_t kGetFirmwareVersion = 0x02;
constexpr uint8_t kSamConfiguration = 0x14;
constexpr uint8_t kRfConfiguration = 0x32;
constexpr uint8_t kInDataExchange = 0x40;
constexpr uint8_t kInListPassiveTarget = 0x4A;
constexpr uint8_t kInRelease = 0x52;
constexpr uint8_t kPowerDown = 0x16;
constexpr uint8_t kInJumpForDep = 0x56;
constexpr uint8_t kTgGetData = 0x86;
constexpr uint8_t kTgInitAsTarget = 0x8C;
constexpr uint8_t kTgSetData = 0x8E;

i2c_master_dev_handle_t device = nullptr;
bool ready = false;

bool NoCancel(void*) { return false; }

esp_err_t WaitReady(uint32_t timeout_ms, CancelFn cancel, void* context) {
    const int64_t deadline = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000;
    while (true) {
        uint8_t status = 0;
        if (i2c_master_receive(device, &status, 1, 20) == ESP_OK && (status & 0x01)) return ESP_OK;
        if (cancel(context)) return ESP_ERR_INVALID_STATE;
        if (esp_timer_get_time() > deadline) return ESP_ERR_TIMEOUT;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

esp_err_t SendAbort() {
    static const uint8_t ack[] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
    return i2c_master_transmit(device, ack, sizeof(ack), 50);
}

esp_err_t WriteFrame(uint8_t command, const uint8_t* data, size_t size) {
    if (size + 2 > 250) return ESP_ERR_INVALID_SIZE;
    uint8_t frame[kMaxFrame + 16];
    if (size + 10 > sizeof(frame)) return ESP_ERR_INVALID_SIZE;
    const uint8_t length = static_cast<uint8_t>(size + 2);
    size_t n = 0;
    frame[n++] = 0x00;
    frame[n++] = 0x00;
    frame[n++] = 0xFF;
    frame[n++] = length;
    frame[n++] = static_cast<uint8_t>(0x100 - length);
    frame[n++] = kHostToPn532;
    frame[n++] = command;
    uint8_t sum = kHostToPn532 + command;
    for (size_t i = 0; i < size; ++i) {
        frame[n++] = data[i];
        sum += data[i];
    }
    frame[n++] = static_cast<uint8_t>(0x100 - sum);
    frame[n++] = 0x00;
    return i2c_master_transmit(device, frame, n, 50);
}

esp_err_t ReadAck() {
    uint8_t buffer[7];
    ESP_RETURN_ON_ERROR(i2c_master_receive(device, buffer, sizeof(buffer), 50), kTag, "ack read");
    static const uint8_t expected[] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
    return std::memcmp(buffer + 1, expected, sizeof(expected)) == 0 ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

esp_err_t ReadResponse(uint8_t command, uint8_t* out, size_t* out_size) {
    uint8_t buffer[kMaxFrame + 8];
    ESP_RETURN_ON_ERROR(i2c_master_receive(device, buffer, sizeof(buffer), 100), kTag, "response read");
    // buffer[0] is the status byte; locate 00 FF.
    size_t i = 1;
    while (i + 1 < sizeof(buffer) && !(buffer[i] == 0x00 && buffer[i + 1] == 0xFF)) ++i;
    if (i + 4 >= sizeof(buffer)) return ESP_ERR_INVALID_RESPONSE;
    const uint8_t length = buffer[i + 2];
    const uint8_t lcs = buffer[i + 3];
    if (static_cast<uint8_t>(length + lcs) != 0 || length < 2) return ESP_ERR_INVALID_CRC;
    const size_t body = i + 4;
    if (body + length + 1 > sizeof(buffer)) return ESP_ERR_INVALID_SIZE;
    if (buffer[body] != kPn532ToHost || buffer[body + 1] != command + 1) return ESP_ERR_INVALID_RESPONSE;
    uint8_t sum = 0;
    for (size_t k = 0; k < length; ++k) sum += buffer[body + k];
    if (static_cast<uint8_t>(sum + buffer[body + length]) != 0) return ESP_ERR_INVALID_CRC;
    const size_t data_size = length - 2;
    if (data_size > *out_size) return ESP_ERR_INVALID_SIZE;
    std::memcpy(out, buffer + body + 2, data_size);
    *out_size = data_size;
    return ESP_OK;
}

esp_err_t Command(uint8_t command, const uint8_t* data, size_t size, uint8_t* out, size_t* out_size,
                  uint32_t timeout_ms, CancelFn cancel = NoCancel, void* context = nullptr) {
    if (device == nullptr) return ESP_ERR_INVALID_STATE;
    esp_err_t result = WriteFrame(command, data, size);
    if (result != ESP_OK) {
        // The PN532 may NACK the first transfer while it wakes from power-down.
        vTaskDelay(pdMS_TO_TICKS(5));
        ESP_RETURN_ON_ERROR(WriteFrame(command, data, size), kTag, "write 0x%02x", command);
    }
    ESP_RETURN_ON_ERROR(WaitReady(100, NoCancel, nullptr), kTag, "ack wait 0x%02x", command);
    ESP_RETURN_ON_ERROR(ReadAck(), kTag, "ack 0x%02x", command);
    result = WaitReady(timeout_ms, cancel, context);
    if (result != ESP_OK) {
        SendAbort();
        return result;
    }
    return ReadResponse(command, out, out_size);
}

}  // namespace

esp_err_t NfcInit(uint8_t* ic, uint8_t* version, uint8_t* revision) {
    if (device == nullptr) {
        i2c_device_config_t config{};
        config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        config.device_address = YAKA_PN532_I2C_ADDRESS;
        config.scl_speed_hz = YAKA_I2C_FREQUENCY_HZ;
        ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(I2cBus(), &config, &device), kTag, "add");
    }
    uint8_t out[8];
    size_t size = sizeof(out);
    esp_err_t result = Command(kGetFirmwareVersion, nullptr, 0, out, &size, 200);
    if (result != ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(20));
        size = sizeof(out);
        ESP_RETURN_ON_ERROR(Command(kGetFirmwareVersion, nullptr, 0, out, &size, 200), kTag, "version");
    }
    if (size < 4) return ESP_ERR_INVALID_RESPONSE;
    const uint8_t firmware[3] = {out[0], out[1], out[2]};
    if (ic) *ic = firmware[0];
    if (version) *version = firmware[1];
    if (revision) *revision = firmware[2];

    const uint8_t sam[] = {0x01, 0x14, 0x00};  // normal mode, 1 s virtual card timeout, no IRQ
    size = sizeof(out);
    ESP_RETURN_ON_ERROR(Command(kSamConfiguration, sam, sizeof(sam), out, &size, 200), kTag, "SAM");
    // Bounded retries so detection commands return instead of waiting forever.
    const uint8_t retries[] = {0x05, 0x02, 0x01, 0x02};
    size = sizeof(out);
    ESP_RETURN_ON_ERROR(Command(kRfConfiguration, retries, sizeof(retries), out, &size, 200), kTag, "retries");
    ready = true;
    ESP_LOGI(kTag, "PN532 ic=0x%02x firmware=%u.%u", firmware[0], firmware[1], firmware[2]);
    return ESP_OK;
}

esp_err_t NfcFindTag(NfcTarget* target, uint32_t timeout_ms) {
    if (!ready) return ESP_ERR_INVALID_STATE;
    const int64_t deadline = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000;
    const uint8_t request[] = {0x01, 0x00};  // one target, 106 kbps type A
    do {
        uint8_t out[32];
        size_t size = sizeof(out);
        esp_err_t result = Command(kInListPassiveTarget, request, sizeof(request), out, &size, 500);
        if (result == ESP_OK && size >= 6 && out[0] >= 1) {
            target->atqa = static_cast<uint16_t>((out[2] << 8) | out[3]);
            target->sak = out[4];
            target->uid_length = std::min<uint8_t>(out[5], sizeof(target->uid));
            if (size < 6u + target->uid_length) return ESP_ERR_INVALID_RESPONSE;
            std::memcpy(target->uid, out + 6, target->uid_length);
            return ESP_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    } while (esp_timer_get_time() < deadline);
    return ESP_ERR_NOT_FOUND;
}

esp_err_t NfcNtagRead(uint8_t page, uint8_t data[16]) {
    const uint8_t request[] = {0x01, 0x30, page};
    uint8_t out[24];
    size_t size = sizeof(out);
    ESP_RETURN_ON_ERROR(Command(kInDataExchange, request, sizeof(request), out, &size, 500), kTag, "read");
    if (size < 17 || (out[0] & 0x3F) != 0) return ESP_ERR_INVALID_RESPONSE;
    std::memcpy(data, out + 1, 16);
    return ESP_OK;
}

esp_err_t NfcNtagWrite(uint8_t page, const uint8_t data[4]) {
    const uint8_t request[] = {0x01, 0xA2, page, data[0], data[1], data[2], data[3]};
    uint8_t out[8];
    size_t size = sizeof(out);
    ESP_RETURN_ON_ERROR(Command(kInDataExchange, request, sizeof(request), out, &size, 500), kTag, "write");
    return size >= 1 && (out[0] & 0x3F) == 0 ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

esp_err_t NfcRelease() {
    const uint8_t request[] = {0x00};
    uint8_t out[4];
    size_t size = sizeof(out);
    return Command(kInRelease, request, sizeof(request), out, &size, 200);
}

esp_err_t NfcLinkInitiator(const uint8_t* request, size_t request_len, uint8_t* response,
                           size_t* response_len, uint32_t timeout_ms, CancelFn cancel, void* context) {
    if (!ready) return ESP_ERR_INVALID_STATE;
    if (request_len > 64) return ESP_ERR_INVALID_SIZE;
    const int64_t deadline = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000;
    int attempts = 0;
    int command_errors = 0;
    int last_status = -1;
    while (true) {
        if (cancel && cancel(context)) return ESP_ERR_INVALID_STATE;
        const uint8_t jump[] = {0x00, 0x00, 0x00};  // passive, 106 kbps, no optional fields
        uint8_t out[kMaxFrame];
        size_t size = sizeof(out);
        esp_err_t result = Command(kInJumpForDep, jump, sizeof(jump), out, &size, 1000);
        ++attempts;
        if (result != ESP_OK) ++command_errors;
        else if (size >= 1) last_status = out[0];
        if (attempts % 10 == 0) {
            std::printf("HC nfc_link_host attempts=%d command_errors=%d last_status=0x%02X\n", attempts, command_errors,
                        last_status & 0xFF);
        }
        if (result == ESP_OK && size >= 2 && (out[0] & 0x3F) == 0) {
            std::printf("HC nfc_link_host activated attempts=%d target=%d\n", attempts, out[1]);
            uint8_t exchange[1 + 64];
            exchange[0] = out[1];  // logical target number
            std::memcpy(exchange + 1, request, request_len);
            size = sizeof(out);
            result = Command(kInDataExchange, exchange, request_len + 1, out, &size, 1500);
            NfcRelease();
            if (result != ESP_OK) return result;
            if (size < 1 || (out[0] & 0x3F) != 0) return ESP_ERR_INVALID_RESPONSE;
            const size_t payload = std::min(size - 1, *response_len);
            std::memcpy(response, out + 1, payload);
            *response_len = payload;
            return ESP_OK;
        }
        if (esp_timer_get_time() > deadline) {
            std::printf("HC nfc_link_host timeout attempts=%d command_errors=%d last_status=0x%02X\n", attempts,
                        command_errors, last_status & 0xFF);
            return ESP_ERR_TIMEOUT;
        }
        vTaskDelay(pdMS_TO_TICKS(80));
    }
}

esp_err_t NfcLinkTarget(uint8_t* request, size_t* request_len, const uint8_t* response,
                        size_t response_len, uint32_t timeout_ms, CancelFn cancel, void* context) {
    if (!ready) return ESP_ERR_INVALID_STATE;
    if (response_len > 64) return ESP_ERR_INVALID_SIZE;
    uint8_t init[37] = {};
    size_t n = 0;
    init[n++] = 0x02;                          // DEP only
    init[n++] = 0x04; init[n++] = 0x00;        // SENS_RES
    init[n++] = 0x12; init[n++] = 0x34; init[n++] = 0x56;  // NFCID1t
    init[n++] = 0x40;                          // SEL_RES: DEP capable
    init[n++] = 0x01; init[n++] = 0xFE;        // FeliCa NFCID2t ...
    for (int i = 0; i < 6; ++i) init[n++] = static_cast<uint8_t>(0xA0 + i);
    for (int i = 0; i < 8; ++i) init[n++] = 0xC0;  // PAD
    init[n++] = 0xFF; init[n++] = 0xFF;        // system code
    for (int i = 0; i < 10; ++i) init[n++] = static_cast<uint8_t>(0xAA + i);  // NFCID3t
    init[n++] = 0x00;                          // no general bytes
    init[n++] = 0x00;                          // no historical bytes
    uint8_t out[kMaxFrame];
    size_t size = sizeof(out);
    const esp_err_t activation = Command(kTgInitAsTarget, init, n, out, &size, timeout_ms, cancel, context);
    std::printf("HC nfc_link_guest activation=%s mode=0x%02X\n", esp_err_to_name(activation),
                activation == ESP_OK && size >= 1 ? out[0] : 0);
    ESP_RETURN_ON_ERROR(activation, kTag, "target activation");
    size = sizeof(out);
    ESP_RETURN_ON_ERROR(Command(kTgGetData, nullptr, 0, out, &size, 1500), kTag, "target get");
    if (size < 1 || (out[0] & 0x3F) != 0) return ESP_ERR_INVALID_RESPONSE;
    const size_t payload = std::min(size - 1, *request_len);
    std::memcpy(request, out + 1, payload);
    *request_len = payload;
    size = sizeof(out);
    ESP_RETURN_ON_ERROR(Command(kTgSetData, response, response_len, out, &size, 1500), kTag, "target set");
    return size >= 1 && (out[0] & 0x3F) == 0 ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

esp_err_t NfcPowerDown() {
    // WakeUpEnable bit 7: the next I2C transaction addressed to the PN532 wakes it.
    const uint8_t request[] = {0x80};
    uint8_t out[4];
    size_t size = sizeof(out);
    return Command(kPowerDown, request, sizeof(request), out, &size, 200);
}

}  // namespace hw
