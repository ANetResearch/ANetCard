// QMI8658A 6-axis IMU on I2C (address 0x6B on the first-article board, SA0 to GND
// through R90). No interrupt line: the driver polls.
#include "hw.h"

#include <esp_check.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "config.h"

namespace hw {
namespace {

constexpr char kTag[] = "imu";
constexpr uint8_t kWhoAmI = 0x00;
constexpr uint8_t kRevision = 0x01;
constexpr uint8_t kCtrl1 = 0x02;
constexpr uint8_t kCtrl2 = 0x03;
constexpr uint8_t kCtrl3 = 0x04;
constexpr uint8_t kCtrl5 = 0x06;
// Low-pass filters on for normal use (accel and gyro, 13.37 % of ODR, about
// 31 Hz at 235 Hz ODR); off for vibration capture, which needs 150-250 Hz.
constexpr uint8_t kLpfOn = 0x77;
constexpr uint8_t kLpfOff = 0x00;
constexpr uint8_t kCtrl7 = 0x08;
constexpr uint8_t kTempL = 0x33;
constexpr uint8_t kReset = 0x60;
constexpr uint8_t kResetDone = 0x4D;
constexpr uint8_t kStatus0 = 0x2E;
constexpr float kAccelLsbPerG = 8192.0f;    // +/-4 g
constexpr float kGyroLsbPerDps = 64.0f;     // +/-512 dps

i2c_master_dev_handle_t device = nullptr;
ImuCalibration calibration = {{1, 2, 3}, {0, 0, 0}, 1.0f, false};

// Sensor frame -> device frame (see ImuCalibration in hw.h).
void ToDevice(const float in[3], float out[3]) {
    for (int i = 0; i < 3; ++i) {
        const int code = calibration.map[i];
        const int axis = (code < 0 ? -code : code) - 1;
        out[i] = code < 0 ? -in[axis] : in[axis];
    }
}

esp_err_t Write(uint8_t reg, uint8_t value) {
    const uint8_t frame[2] = {reg, value};
    if (!I2cLock(I2cNfcActive() ? 0 : 200)) return ESP_ERR_NOT_FINISHED;
    const esp_err_t result = i2c_master_transmit(device, frame, sizeof(frame), 50);
    I2cUnlock();
    I2cResult(result);
    return result;
}

esp_err_t Read(uint8_t reg, uint8_t* data, size_t size) {
    if (!I2cLock(I2cNfcActive() ? 0 : 200)) return ESP_ERR_NOT_FINISHED;
    const esp_err_t result = i2c_master_transmit_receive(device, &reg, 1, data, size, 50);
    I2cUnlock();
    I2cResult(result);
    return result;
}

}  // namespace

esp_err_t ImuInit(uint8_t* who_am_i, uint8_t* revision) {
    if (device == nullptr) {
        i2c_device_config_t config{};
        config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        config.device_address = YAKA_QMI8658A_I2C_ADDRESS;
        config.scl_speed_hz = 400000;  // QMI8658A supports 400 kHz; needed for 1 kHz capture
        ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(I2cBus(), &config, &device), kTag, "add");
    }
    uint8_t id = 0;
    uint8_t rev = 0;
    ESP_RETURN_ON_ERROR(Read(kWhoAmI, &id, 1), kTag, "who_am_i");
    Read(kRevision, &rev, 1);
    if (who_am_i) *who_am_i = id;
    if (revision) *revision = rev;
    if (id != 0x05) return ESP_ERR_NOT_FOUND;
    // Soft reset, then wait for the reset-done flag before configuring.
    Write(kReset, 0xB0);
    for (int i = 0; i < 20; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
        uint8_t done = 0;
        if (Read(kResetDone, &done, 1) == ESP_OK && done == 0x80) break;
    }
    ESP_RETURN_ON_ERROR(Write(kCtrl1, 0x40), kTag, "ctrl1");   // address auto-increment, little endian
    ESP_RETURN_ON_ERROR(Write(kCtrl2, 0x15), kTag, "ctrl2");   // accel +/-4 g, ODR ~235 Hz
    ESP_RETURN_ON_ERROR(Write(kCtrl3, 0x55), kTag, "ctrl3");   // gyro +/-512 dps, ODR ~235 Hz
    ESP_RETURN_ON_ERROR(Write(kCtrl5, kLpfOn), kTag, "ctrl5");
    ESP_RETURN_ON_ERROR(Write(kCtrl7, 0x03), kTag, "ctrl7");   // enable accel + gyro
    uint8_t ctrl7 = 0;
    ESP_RETURN_ON_ERROR(Read(kCtrl7, &ctrl7, 1), kTag, "ctrl7 readback");
    if ((ctrl7 & 0x03) != 0x03) return ESP_ERR_INVALID_STATE;
    // Wait for the first accelerometer and gyroscope samples.
    for (int i = 0; i < 20; ++i) {
        uint8_t status = 0;
        if (Read(kStatus0, &status, 1) == ESP_OK && (status & 0x03) == 0x03) break;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return ESP_OK;
}

esp_err_t ImuLowPowerMode(bool enable) {
    if (device == nullptr) return ESP_ERR_INVALID_STATE;
    ESP_RETURN_ON_ERROR(Write(kCtrl7, 0x00), kTag, "ctrl7 off");
    // Low power: accelerometer only, aODR 1101 (21 Hz low-power class), +/-4 g,
    // gyroscope off. Normal: both sensors at ~235 Hz with the low-pass filters.
    ESP_RETURN_ON_ERROR(Write(kCtrl2, enable ? 0x1D : 0x15), kTag, "ctrl2");
    ESP_RETURN_ON_ERROR(Write(kCtrl5, enable ? kLpfOff : kLpfOn), kTag, "ctrl5");
    ESP_RETURN_ON_ERROR(Write(kCtrl7, enable ? 0x01 : 0x03), kTag, "ctrl7 on");
    vTaskDelay(pdMS_TO_TICKS(enable ? 60 : 5));
    return ESP_OK;
}

esp_err_t ImuSuspend() {
    if (device == nullptr) return ESP_ERR_INVALID_STATE;
    return Write(kCtrl7, 0x00);   // accelerometer and gyroscope disabled
}

esp_err_t ImuFastMode(bool enable) {
    if (device == nullptr) return ESP_ERR_INVALID_STATE;
    // Filters and ODR are changed with the sensors disabled, as the datasheet requires.
    ESP_RETURN_ON_ERROR(Write(kCtrl7, 0x00), kTag, "ctrl7 off");
    // aODR 0011 = 1 kHz class, otherwise the default ~235 Hz.
    ESP_RETURN_ON_ERROR(Write(kCtrl2, enable ? 0x13 : 0x15), kTag, "ctrl2");
    ESP_RETURN_ON_ERROR(Write(kCtrl5, enable ? kLpfOff : kLpfOn), kTag, "ctrl5");
    ESP_RETURN_ON_ERROR(Write(kCtrl7, 0x03), kTag, "ctrl7 on");
    vTaskDelay(pdMS_TO_TICKS(5));
    return ESP_OK;
}

void ImuSetCalibration(const ImuCalibration& value) { calibration = value; }
ImuCalibration ImuGetCalibration() { return calibration; }

esp_err_t ImuReadRaw(ImuSample* sample) {
    if (I2cNfcActive()) return ESP_ERR_NOT_FINISHED;
    if (device == nullptr || sample == nullptr) return ESP_ERR_INVALID_STATE;
    uint8_t raw[14];
    const esp_err_t read = Read(kTempL, raw, sizeof(raw));
    if (read != ESP_OK) return read;
    auto word = [&](int index) { return static_cast<int16_t>(raw[index] | (raw[index + 1] << 8)); };
    sample->temperature_c = word(0) / 256.0f;
    sample->ax = word(2) / kAccelLsbPerG;
    sample->ay = word(4) / kAccelLsbPerG;
    sample->az = word(6) / kAccelLsbPerG;
    sample->gx = word(8) / kGyroLsbPerDps;
    sample->gy = word(10) / kGyroLsbPerDps;
    sample->gz = word(12) / kGyroLsbPerDps;
    return ESP_OK;
}

esp_err_t ImuReadAccel(float* ax, float* ay, float* az) {
    if (I2cNfcActive()) return ESP_ERR_NOT_FINISHED;   // the bus belongs to NFC for now
    if (device == nullptr) return ESP_ERR_INVALID_STATE;
    uint8_t raw[6];
    ESP_RETURN_ON_ERROR(Read(0x35, raw, sizeof(raw)), kTag, "accel");
    *ax = static_cast<int16_t>(raw[0] | (raw[1] << 8)) / kAccelLsbPerG;
    *ay = static_cast<int16_t>(raw[2] | (raw[3] << 8)) / kAccelLsbPerG;
    *az = static_cast<int16_t>(raw[4] | (raw[5] << 8)) / kAccelLsbPerG;
    return ESP_OK;
}

void ImuCorrect(const ImuSample& raw, ImuSample* sample) {
    const float accel[3] = {raw.ax * calibration.accel_scale, raw.ay * calibration.accel_scale,
                            raw.az * calibration.accel_scale};
    const float gyro[3] = {raw.gx - calibration.gyro_bias[0], raw.gy - calibration.gyro_bias[1],
                           raw.gz - calibration.gyro_bias[2]};
    float a[3];
    float g[3];
    ToDevice(accel, a);
    ToDevice(gyro, g);
    sample->ax = a[0];
    sample->ay = a[1];
    sample->az = a[2];
    sample->gx = g[0];
    sample->gy = g[1];
    sample->gz = g[2];
    sample->temperature_c = raw.temperature_c;
}

esp_err_t ImuRead(ImuSample* sample) {
    // No logging here: callers read at up to 1 kHz, and while NFC holds the
    // shared bus every read returns ESP_ERR_NOT_FINISHED; a log line per call
    // blocks on the UART and starves the idle task (task watchdog).
    ImuSample raw;
    const esp_err_t result = ImuReadRaw(&raw);
    if (result != ESP_OK) return result;
    ImuCorrect(raw, sample);
    return ESP_OK;
}

}  // namespace hw
