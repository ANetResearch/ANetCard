#include "stress.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

#include <driver/temperature_sensor.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "gfx.h"
#include "nfc.h"

namespace stress {
namespace {

constexpr char kTag[] = "stress";
constexpr char kVideoPath[] = "/sdcard/ANETCARD/BENCH160.RGB";
constexpr size_t kFrameBytes = kVideoWidth * kVideoHeight * sizeof(uint16_t);

// ------------------------------------------------------------ temperature ----
temperature_sensor_handle_t thermometer = nullptr;

// ------------------------------------------------------------------ video ----
uint16_t* buffers[2] = {nullptr, nullptr};
int ready_index = -1;
int display_index = -1;
SemaphoreHandle_t video_lock = nullptr;
TaskHandle_t reader = nullptr;
std::atomic<bool> video_run{false};
SemaphoreHandle_t reader_done = nullptr;
VideoStats video{};
FILE* video_file = nullptr;

void RenderFrame(int frame, uint16_t* row, int y) {
    // Diagonal stripes, three bento tiles and a signal-red block sweeping across.
    const int sweep = 12 + frame * (kVideoWidth - 48) / (kVideoFrames - 1);
    for (int x = 0; x < kVideoWidth; ++x) {
        uint16_t c = ((x + y + frame * 4) & 31) < 16 ? gfx::kGray950 : gfx::kCarbon;
        const bool tile_a = x >= 6 && x < 74 && y >= 6 && y < 40;
        const bool tile_b = x >= 80 && x < 154 && y >= 6 && y < 40;
        const bool tile_c = x >= 6 && x < 154 && y >= 46 && y < 80;
        if (tile_a || tile_b || tile_c) c = gfx::kGray800;
        if (x >= sweep && x < sweep + 30 && y >= 26 && y < 60) c = gfx::kRed500;
        if (y >= 82 && y < 84 && x < (frame + 1) * kVideoWidth / kVideoFrames) c = gfx::kWhite;
        row[x] = c;
    }
}

void ReaderTask(void*) {
    while (video_run.load()) {
        int target = -1;
        // Stay at most one frame ahead: produce only when no finished frame is
        // waiting. A producer that overwrites its own pending frame never
        // blocks when frames are cheap (synthetic video) and starves the UI.
        xSemaphoreTake(video_lock, portMAX_DELAY);
        if (ready_index < 0) {
            for (int i = 0; i < 2; ++i) {
                if (i != display_index) target = i;
            }
        }
        xSemaphoreGive(video_lock);
        if (target < 0) {
            video.stalls++;
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));
            continue;
        }
        const int64_t start = esp_timer_get_time();
        size_t got = kFrameBytes;
        if (video_file) {
            got = fread(buffers[target], 1, kFrameBytes, video_file);
            if (got != kFrameBytes) {
                rewind(video_file);
                got = fread(buffers[target], 1, kFrameBytes, video_file);
            }
        } else {
            const int frame = static_cast<int>(video.frames_read % kVideoFrames);
            for (int y = 0; y < kVideoHeight; ++y) RenderFrame(frame, buffers[target] + y * kVideoWidth, y);
        }
        video.read_us += static_cast<uint64_t>(esp_timer_get_time() - start);
        if (got != kFrameBytes) {
            video.error = ESP_FAIL;
            break;
        }
        video.bytes += got;
        video.frames_read++;
        xSemaphoreTake(video_lock, portMAX_DELAY);
        ready_index = target;
        xSemaphoreGive(video_lock);
    }
    xSemaphoreGive(reader_done);
    vTaskDelete(nullptr);
}

// ------------------------------------------------------------- background ----
std::atomic<bool> background_run{false};
SemaphoreHandle_t background_done = nullptr;
int background_tasks = 0;
BackgroundStats stats{};
int64_t background_start = 0;
TaskStatus_t* cpu_before = nullptr;
UBaseType_t cpu_before_count = 0;
configRUN_TIME_COUNTER_TYPE cpu_before_total = 0;

void Finish() {
    xSemaphoreGive(background_done);
    vTaskDelete(nullptr);
}

void ImuTask(void*) {
    hw::ImuFastMode(true);
    TickType_t wake = xTaskGetTickCount();
    int64_t expected = esp_timer_get_time();
    while (background_run.load()) {
        vTaskDelayUntil(&wake, 1);
        expected += 1000;
        const int64_t now = esp_timer_get_time();
        // Re-anchor after a long stall so one hiccup is counted once.
        if (now - expected > 20000) expected = now;
        const auto late = static_cast<uint32_t>(std::max<int64_t>(0, now - expected));
        if (late > 1500) stats.imu_late++;
        stats.imu_max_late_us = std::max(stats.imu_max_late_us, late);
        hw::ImuSample sample;
        const esp_err_t result = hw::ImuRead(&sample);
        if (result == ESP_OK) stats.imu_samples++;
        else if (result == ESP_ERR_NOT_FINISHED) stats.imu_bus_busy++;
        else stats.imu_errors++;
    }
    // NFC may still hold the shared bus for a moment: the sensor must not be
    // left in its unfiltered 1 kHz mode.
    for (int attempt = 0; attempt < 50 && hw::ImuFastMode(false) != ESP_OK; ++attempt) vTaskDelay(pdMS_TO_TICKS(20));
    Finish();
}

void NfcTask(void*) {
    while (background_run.load()) {
        static const std::atomic_bool kNever{false};
        nfc::Tag target;
        const esp_err_t result = nfc::Poll(&target, 50, kNever);
        stats.nfc_polls++;
        if (result == ESP_OK) {
            stats.nfc_tags++;
        } else if (result != ESP_ERR_NOT_FOUND && result != ESP_ERR_TIMEOUT) {
            stats.nfc_errors++;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    Finish();
}

void WifiTask(void*) {
    while (background_run.load()) {
        hw::WifiAp aps[4];
        int count = 0;
        if (hw::NetScan(aps, 4, &count) == ESP_OK) stats.wifi_scans++;
        else stats.wifi_errors++;
        for (int i = 0; i < 10 && background_run.load(); ++i) vTaskDelay(pdMS_TO_TICKS(50));
    }
    Finish();
}

void LedTask(void*) {
    TickType_t wake = xTaskGetTickCount();
    uint32_t frame = 0;
    while (background_run.load()) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(33));
        uint8_t chain[15] = {};
        const int lit = static_cast<int>(frame % 10);
        const int index = lit < 5 ? lit : 9 - lit;
        chain[3 * index] = hw::kLedChannelLimit;
        chain[3 * ((index + 2) % 5) + 2] = hw::kLedChannelLimit / 2;
        if (hw::LedArray(chain) == ESP_OK) stats.led_frames++;
        if (frame % 60 == 0 && hw::MotorPulse(60) == ESP_OK) stats.motor_pulses++;
        ++frame;
    }
    hw::LedsOff();
    Finish();
}

void MonitorTask(void*) {
    while (background_run.load()) {
        int adc_mv = 0;
        int battery_mv = 0;
        if (hw::BatteryRead(&adc_mv, &battery_mv) == ESP_OK && battery_mv > 0) {
            stats.battery_min_mv = stats.battery_min_mv ? std::min(stats.battery_min_mv, battery_mv) : battery_mv;
        }
        stats.temp_max_c = std::max(stats.temp_max_c, TemperatureC());
        stats.heap_min_free = std::min<uint32_t>(stats.heap_min_free, heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        for (int i = 0; i < 10 && background_run.load(); ++i) vTaskDelay(pdMS_TO_TICKS(50));
    }
    Finish();
}

bool Spawn(TaskFunction_t fn, const char* name, uint32_t stack, int priority) {
    if (xTaskCreate(fn, name, stack, nullptr, priority, nullptr) != pdPASS) {
        ESP_LOGE(kTag, "cannot start %s", name);
        return false;
    }
    ++background_tasks;
    return true;
}

TaskStatus_t* CpuSnapshot(UBaseType_t* count, configRUN_TIME_COUNTER_TYPE* total) {
    const UBaseType_t capacity = uxTaskGetNumberOfTasks() + 6;
    auto* table = static_cast<TaskStatus_t*>(malloc(capacity * sizeof(TaskStatus_t)));
    if (!table) {
        *count = 0;
        return nullptr;
    }
    *count = uxTaskGetSystemState(table, capacity, total);
    return table;
}

void CpuReport() {
    stats.task_count = 0;
    stats.idle_permille = 0;
    if (!cpu_before) return;
    UBaseType_t count = 0;
    configRUN_TIME_COUNTER_TYPE total = 0;
    TaskStatus_t* after = CpuSnapshot(&count, &total);
    if (!after) return;
    const double span = static_cast<double>(total - cpu_before_total);
    TaskLoad loads[32];
    int n = 0;
    for (UBaseType_t i = 0; i < count && n < 32; ++i) {
        configRUN_TIME_COUNTER_TYPE before = 0;
        for (UBaseType_t j = 0; j < cpu_before_count; ++j) {
            if (cpu_before[j].xHandle == after[i].xHandle) before = cpu_before[j].ulRunTimeCounter;
        }
        const double share = span > 0 ? (after[i].ulRunTimeCounter - before) / span : 0.0;
        TaskLoad load{};
        std::snprintf(load.name, sizeof(load.name), "%s", after[i].pcTaskName);
        load.permille = static_cast<uint16_t>(std::clamp(share * 1000.0, 0.0, 1000.0));
        if (std::strncmp(load.name, "IDLE", 4) == 0) stats.idle_permille = load.permille;
        else loads[n++] = load;
    }
    std::sort(loads, loads + n, [](const TaskLoad& a, const TaskLoad& b) { return a.permille > b.permille; });
    stats.task_count = std::min(n, 6);
    std::copy(loads, loads + stats.task_count, stats.tasks);
    free(after);
    free(cpu_before);
    cpu_before = nullptr;
}

}  // namespace

float TemperatureC() {
    if (!thermometer) {
        temperature_sensor_config_t config = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
        if (temperature_sensor_install(&config, &thermometer) != ESP_OK) return 0.0f;
        temperature_sensor_enable(thermometer);
    }
    float celsius = 0.0f;
    temperature_sensor_get_celsius(thermometer, &celsius);
    return celsius;
}

// Whether VideoPrepare found a card: without one, VideoStart does not try to
// mount again (a missing card costs a 4 s timeout on the UI task).
bool card_present = false;

esp_err_t VideoPrepare(volatile int* percent) {
    esp_err_t result = hw::StorageMount();
    card_present = result == ESP_OK;
    if (result != ESP_OK) return result;
    struct stat info;
    if (stat(kVideoPath, &info) == 0 && info.st_size == static_cast<off_t>(kFrameBytes * kVideoFrames)) {
        if (percent) *percent = 100;
        hw::StorageUnmount();
        return ESP_OK;
    }
    char directory[32];
    std::snprintf(directory, sizeof(directory), "%s/ANETCARD", hw::kStorageRoot);
    mkdir(directory, 0775);
    FILE* file = fopen(kVideoPath, "wb");
    auto* frame = static_cast<uint16_t*>(malloc(kFrameBytes));
    if (!file || !frame) {
        if (file) fclose(file);
        free(frame);
        hw::StorageUnmount();
        return file ? ESP_ERR_NO_MEM : ESP_FAIL;
    }
    for (int f = 0; f < kVideoFrames && result == ESP_OK; ++f) {
        for (int y = 0; y < kVideoHeight; ++y) RenderFrame(f, frame + y * kVideoWidth, y);
        if (fwrite(frame, 1, kFrameBytes, file) != kFrameBytes) result = ESP_FAIL;
        if (percent) *percent = (f + 1) * 100 / kVideoFrames;
    }
    fclose(file);
    free(frame);
    if (result != ESP_OK) unlink(kVideoPath);
    hw::StorageUnmount();
    std::printf("HC bench video_file=%s result=%s\n", kVideoPath, esp_err_to_name(result));
    return result;
}

esp_err_t VideoStart() {
    if (reader) return ESP_ERR_INVALID_STATE;
    video_file = nullptr;
    if (card_present && hw::StorageMount() == ESP_OK) {
        video_file = fopen(kVideoPath, "rb");
        if (!video_file) hw::StorageUnmount();
    }
    if (video_file) setvbuf(video_file, nullptr, _IONBF, 0);  // read straight into the frame buffers
    for (auto& buffer : buffers) {
        buffer = static_cast<uint16_t*>(heap_caps_malloc(kFrameBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
    }
    if (!buffers[0] || !buffers[1]) {
        for (auto& buffer : buffers) {
            free(buffer);
            buffer = nullptr;
        }
        if (video_file) {
            fclose(video_file);
            video_file = nullptr;
            hw::StorageUnmount();
        }
        return ESP_ERR_NO_MEM;
    }
    if (!video_lock) video_lock = xSemaphoreCreateMutex();
    if (!reader_done) reader_done = xSemaphoreCreateBinary();
    ready_index = -1;
    display_index = -1;
    video = {};
    video.synthetic = video_file == nullptr;
    video_run.store(true);
    if (xTaskCreate(ReaderTask, "stress_video", 4096, nullptr, kPriorityVideo, &reader) != pdPASS) {
        reader = nullptr;
        VideoStop(nullptr);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

const uint16_t* VideoAcquire(bool* fresh) {
    *fresh = false;
    if (!video_lock || !buffers[0]) return nullptr;
    xSemaphoreTake(video_lock, portMAX_DELAY);
    if (ready_index >= 0) {
        display_index = ready_index;
        ready_index = -1;
        *fresh = true;
    }
    const int shown = display_index;
    xSemaphoreGive(video_lock);
    if (*fresh && reader) xTaskNotifyGive(reader);
    return shown >= 0 ? buffers[shown] : nullptr;
}

void VideoStop(VideoStats* out) {
    if (reader) {
        video_run.store(false);
        xTaskNotifyGive(reader);
        xSemaphoreTake(reader_done, pdMS_TO_TICKS(2000));
        reader = nullptr;
    }
    if (video_file) {
        fclose(video_file);
        video_file = nullptr;
        hw::StorageUnmount();
    }
    for (auto& buffer : buffers) {
        free(buffer);
        buffer = nullptr;
    }
    if (out) *out = video;
}

esp_err_t BackgroundStart(bool audio, bool nfc, bool wifi) {
    if (background_tasks) return ESP_ERR_INVALID_STATE;
    if (!background_done) background_done = xSemaphoreCreateCounting(8, 0);
    stats = {};
    stats.heap_min_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    int adc_mv = 0;
    hw::BatteryRead(&adc_mv, &stats.battery_start_mv);
    stats.battery_min_mv = stats.battery_start_mv;
    stats.temp_start_c = stats.temp_max_c = TemperatureC();
    cpu_before = CpuSnapshot(&cpu_before_count, &cpu_before_total);
    background_start = esp_timer_get_time();
    background_run.store(true);
    if (audio) stats.audio_ran = hw::AudioStressStart(kPriorityAudio) == ESP_OK;
    Spawn(ImuTask, "stress_imu", 3072, kPriorityImu);
    if (nfc) Spawn(NfcTask, "stress_nfc", 3072, kPriorityNfc);
    if (wifi) Spawn(WifiTask, "stress_wifi", 4096, kPriorityWifi);
    Spawn(LedTask, "stress_leds", 3072, kPriorityLeds);
    Spawn(MonitorTask, "stress_mon", 3072, kPriorityMonitor);
    return ESP_OK;
}

void BackgroundLive(BackgroundStats* live) {
    *live = stats;
    live->elapsed_ms = static_cast<uint32_t>((esp_timer_get_time() - background_start) / 1000);
}

void BackgroundStop(BackgroundStats* out) {
    stats.elapsed_ms = static_cast<uint32_t>((esp_timer_get_time() - background_start) / 1000);
    CpuReport();
    background_run.store(false);
    for (int i = 0; i < background_tasks; ++i) xSemaphoreTake(background_done, pdMS_TO_TICKS(4000));
    background_tasks = 0;
    if (stats.audio_ran) hw::AudioStressStop(&stats.audio);
    *out = stats;
}

}  // namespace stress
