// Stress benchmark "ANETCARD-STRESS/1": a fixed, versioned workload that runs
// every module at once so firmware releases can be compared on the same card.
//
//   video    160x86 RGB565 frames streamed from the TF card (SPI2), shown at
//            2x on the display (PARLIO + I2C CS/DC) as fast as possible
//   audio    continuous full-duplex I2S: melody out, both microphones in
//   imu      accelerometer and gyroscope read at a 1 kHz deadline (I2C)
//   nfc      PN532 target polling every 100 ms (I2C)
//   wifi     back-to-back access-point scans (radio)
//   leds     LED chain animation at 30 Hz (RMT) and a motor pulse every 2 s
//   monitor  battery sag, chip temperature, heap floor, CPU share per task
//
// Task priorities are part of the workload definition; change kWorkload when
// they change so old and new results are never mixed.
#pragma once

#include <cstdint>

#include <esp_err.h>

#include "hw.h"

namespace stress {

constexpr char kWorkload[] = "ANETCARD-STRESS/1";
constexpr int kVideoWidth = 160;
constexpr int kVideoHeight = 86;
constexpr int kVideoFrames = 48;

constexpr int kPriorityAudio = 7;
constexpr int kPriorityImu = 6;
constexpr int kPriorityVideo = 5;
constexpr int kPriorityNfc = 4;
constexpr int kPriorityWifi = 3;
constexpr int kPriorityLeds = 3;
constexpr int kPriorityMonitor = 2;

// ---------------------------------------------------------------- video ----
struct VideoStats {
    bool synthetic;         // no TF card: frames generated in memory instead
    uint32_t frames_read;
    uint64_t bytes;
    uint64_t read_us;
    uint32_t stalls;        // reader waited because both buffers were busy
    esp_err_t error;
};

// Creates /sdcard/ANETCARD/BENCH160.RGB once (about 1.3 MB). percent is updated.
esp_err_t VideoPrepare(volatile int* percent);
// Streams from the TF card, or generates frames when the card or file is
// missing (reported as synthetic).
esp_err_t VideoStart();
// Latest complete frame (native RGB565, kVideoWidth x kVideoHeight), or
// nullptr before the first frame. fresh is true when the frame is new.
const uint16_t* VideoAcquire(bool* fresh);
void VideoStop(VideoStats* stats);

// ----------------------------------------------------------- background ----
struct TaskLoad {
    char name[16];
    uint16_t permille;
};

struct BackgroundStats {
    uint32_t elapsed_ms;
    bool audio_ran;
    hw::AudioStressReport audio;
    uint32_t imu_samples;
    uint32_t imu_late;          // more than 1.5 ms after its deadline
    uint32_t imu_max_late_us;
    uint32_t imu_errors;
    uint32_t imu_bus_busy;      // skipped while NFC held the shared I2C bus
    uint32_t nfc_polls;
    uint32_t nfc_errors;
    uint32_t nfc_tags;
    uint32_t wifi_scans;
    uint32_t wifi_errors;
    uint32_t led_frames;
    uint32_t motor_pulses;
    int battery_start_mv;
    int battery_min_mv;
    float temp_start_c;
    float temp_max_c;
    uint32_t heap_min_free;
    uint16_t idle_permille;
    TaskLoad tasks[6];
    int task_count;
};

esp_err_t BackgroundStart(bool audio, bool nfc, bool wifi);
// Live counters for the on-screen HUD (no CPU figures).
void BackgroundLive(BackgroundStats* live);
void BackgroundStop(BackgroundStats* stats);

float TemperatureC();

}  // namespace stress
