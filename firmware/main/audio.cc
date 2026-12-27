// Audio: full-duplex I2S0 at 16 kHz / 16-bit stereo.
//   TX -> ES8311 DAC -> NS4150B amplifier (PA_EN GPIO23, active high) -> speaker
//   RX <- ES7210 ADC (MIC1 = left slot, MIC2 = right slot, SDOUT1 on GPIO13)
// The amplifier is enabled only after the codec is running and disabled first.
#include "hw.h"
#include "hw_internal.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include <driver/gpio.h>
#include <driver/i2s_std.h>
#include <esp_check.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <esp_timer.h>

#include "config.h"
#include "esp_codec_dev_defaults.h"

// A bench image is driven by scripts, in a room with people: it hears nothing, whatever is pressed.
static esp_err_t ReadMicrophone(i2s_chan_handle_t from, void* to, size_t size, size_t* got, uint32_t wait_ms) {
    const esp_err_t r = i2s_channel_read(from, to, size, got, wait_ms);
#ifdef ANET_TEST_BUILD
    memset(to, 0, size);
#endif
    return r;
}

namespace hw {
namespace {

constexpr char kTag[] = "audio";
constexpr int kBlockFrames = 800;  // 50 ms
float dac_volume_db = -6.0f;   // set by the product (voice::SetVolume)
constexpr float kMicGainDb = 30.0f;

i2s_chan_handle_t tx = nullptr;
i2s_chan_handle_t rx = nullptr;
const audio_codec_ctrl_if_t* dac_ctrl = nullptr;
const audio_codec_ctrl_if_t* adc_ctrl = nullptr;
const audio_codec_if_t* dac = nullptr;
const audio_codec_if_t* adc = nullptr;
uint8_t es8311_id[2];
uint8_t es7210_id[2];
int16_t block[2 * kBlockFrames];
bool powered = false;
bool codecs_ready = false;
// The I2S channels hold about 7.7 KB of DMA buffers. They exist only while
// audio is in use: deleted release_us after power-off (a read or write that
// was under way has failed on the disabled channel long before), created
// again by AudioPower(true). The lock orders power changes and the release.
std::atomic<bool> held{false};
std::atomic<int64_t> release_us{10 * 1000000LL};   // memmode
SemaphoreHandle_t power_lock = nullptr;
esp_timer_handle_t release_timer = nullptr;
uint32_t channel_opens = 0;

std::atomic<uint32_t> send_overflows{0};
std::atomic<uint32_t> receive_overflows{0};

bool OnSendOverflow(i2s_chan_handle_t, i2s_event_data_t*, void*) {
    send_overflows.fetch_add(1, std::memory_order_relaxed);
    return false;
}

bool OnReceiveOverflow(i2s_chan_handle_t, i2s_event_data_t*, void*) {
    receive_overflows.fetch_add(1, std::memory_order_relaxed);
    return false;
}

using internal::Amplifier;

float PeakDbfs(int peak) {
    if (peak <= 0) return -96.0f;
    return 20.0f * std::log10(static_cast<float>(peak) / 32768.0f);
}

esp_err_t WriteBlock(const int16_t* frames, size_t count) {
    size_t written = 0;
    return i2s_channel_write(tx, frames, count * 2 * sizeof(int16_t), &written, 1000);
}

esp_err_t DrainAndMute() {
    std::memset(block, 0, sizeof(block));
    for (int i = 0; i < 3; ++i) WriteBlock(block, kBlockFrames);
    vTaskDelay(pdMS_TO_TICKS(60));
    Amplifier(false);
    return ESP_OK;
}

}  // namespace

// The rate the codecs and I2S run at: 16 kHz for speech; 48 kHz while the
// near-ultrasonic link (17.5–20.5 kHz) plays or listens.
uint32_t current_rate = kAudioSampleRate;
// AudioRecordStream: -1 mixes both microphones, 0 or 1 takes one. Mixing two
// microphones a centimetre apart cancels some near-ultrasonic frequencies.
int record_channel = -1;

void AudioRecordChannel(int channel) { record_channel = channel < 0 ? -1 : (channel > 1 ? 1 : channel); }

esp_err_t AudioChipIds(uint8_t out_es8311[2], uint8_t out_es7210[2]) {
    std::memcpy(out_es8311, es8311_id, 2);
    std::memcpy(out_es7210, es7210_id, 2);
    return ESP_OK;
}

bool AudioReady() { return codecs_ready; }

namespace {

void Lock() { xSemaphoreTakeRecursive(power_lock, portMAX_DELAY); }
void Unlock() { xSemaphoreGiveRecursive(power_lock); }

// Creates and enables both channels at the current rate; while a game holds the sound only the one to the speaker: its memory is short.
esp_err_t OpenChannels() {
    const bool input = !held.load();
    if (tx && (rx || !input)) return ESP_OK;
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel.dma_desc_num = 4;
    channel.dma_frame_num = 240;
    channel.auto_clear = true;
    if (i2s_new_channel(&channel, &tx, input ? &rx : nullptr) != ESP_OK) {
        tx = rx = nullptr;
        ESP_LOGE(kTag, "I2S channels: no memory");
        return ESP_ERR_NO_MEM;
    }
    i2s_std_config_t config{};
    config.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(current_rate);
    config.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
    config.gpio_cfg.mclk = static_cast<gpio_num_t>(YAKA_AUDIO_MCLK_GPIO);
    config.gpio_cfg.bclk = static_cast<gpio_num_t>(YAKA_AUDIO_BCLK_GPIO);
    config.gpio_cfg.ws = static_cast<gpio_num_t>(YAKA_AUDIO_WS_GPIO);
    config.gpio_cfg.dout = static_cast<gpio_num_t>(YAKA_AUDIO_DOUT_GPIO);
    config.gpio_cfg.din = static_cast<gpio_num_t>(YAKA_AUDIO_DIN_GPIO);
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(tx, &config), kTag, "I2S TX");
    if (input) ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(rx, &config), kTag, "I2S RX");
    i2s_event_callbacks_t tx_events{};
    tx_events.on_send_q_ovf = OnSendOverflow;
    i2s_channel_register_event_callback(tx, &tx_events, nullptr);
    i2s_event_callbacks_t rx_events{};
    rx_events.on_recv_q_ovf = OnReceiveOverflow;
    if (input) i2s_channel_register_event_callback(rx, &rx_events, nullptr);
    ESP_RETURN_ON_ERROR(i2s_channel_enable(tx), kTag, "TX enable");
    if (input) ESP_RETURN_ON_ERROR(i2s_channel_enable(rx), kTag, "RX enable");
    ++channel_opens;
    return ESP_OK;
}

void CloseChannels() {
    if (tx) i2s_del_channel(tx);
    if (rx) i2s_del_channel(rx);
    tx = rx = nullptr;
}

void Release(void*) {
    if (xSemaphoreTakeRecursive(power_lock, 0) != pdTRUE) {
        esp_timer_start_once(release_timer, release_us.load());
        return;
    }
    if (!powered && !held.load()) CloseChannels();
    Unlock();
}

}  // namespace

esp_err_t AudioInit() {
    if (AudioReady()) return ESP_OK;
    if (!power_lock) {
        power_lock = xSemaphoreCreateRecursiveMutex();
        esp_timer_create_args_t args{};
        args.callback = Release;
        args.name = "audio_release";
        if (!power_lock || esp_timer_create(&args, &release_timer) != ESP_OK) return ESP_ERR_NO_MEM;
    }
    Lock();
    struct Unlocker {
        ~Unlocker() { Unlock(); }
    } unlocker;
    Amplifier(false);
    I2cReadRegister(YAKA_ES8311_I2C_ADDRESS, 0xFD, &es8311_id[0]);
    I2cReadRegister(YAKA_ES8311_I2C_ADDRESS, 0xFE, &es8311_id[1]);
    I2cReadRegister(YAKA_ES7210_I2C_ADDRESS, 0x3D, &es7210_id[0]);
    I2cReadRegister(YAKA_ES7210_I2C_ADDRESS, 0x3E, &es7210_id[1]);
    ESP_RETURN_ON_ERROR(OpenChannels(), kTag, "channels");

    esp_codec_dev_sample_info_t format{};
    format.bits_per_sample = 16;
    format.channel = 2;
    format.sample_rate = current_rate;
    format.mclk_multiple = 256;

    audio_codec_i2c_cfg_t dac_i2c{};
    dac_i2c.port = YAKA_I2C_PORT;
    dac_i2c.addr = YAKA_ES8311_CODEC_ADDRESS;
    dac_i2c.bus_handle = I2cBus();
    dac_ctrl = audio_codec_new_i2c_ctrl(&dac_i2c);
    ESP_RETURN_ON_FALSE(dac_ctrl, ESP_FAIL, kTag, "ES8311 control");
    uint8_t reset = 0x1f;
    dac_ctrl->write_reg(dac_ctrl, 0, 1, &reset, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    es8311_codec_cfg_t dac_config{};
    dac_config.ctrl_if = dac_ctrl;
    dac_config.codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC;
    dac_config.pa_pin = -1;
    dac_config.use_mclk = true;
    dac_config.mclk_div = 256;
    dac = es8311_codec_new(&dac_config);
    ESP_RETURN_ON_FALSE(dac, ESP_FAIL, kTag, "ES8311");
    ESP_RETURN_ON_FALSE(dac->set_fs(dac, &format) == ESP_CODEC_DEV_OK &&
                            dac->enable(dac, true) == ESP_CODEC_DEV_OK &&
                            dac->set_vol(dac, dac_volume_db) == ESP_CODEC_DEV_OK,
                        ESP_FAIL, kTag, "ES8311 start");

    audio_codec_i2c_cfg_t adc_i2c{};
    adc_i2c.port = YAKA_I2C_PORT;
    adc_i2c.addr = YAKA_ES7210_CODEC_ADDRESS;
    adc_i2c.bus_handle = I2cBus();
    adc_ctrl = audio_codec_new_i2c_ctrl(&adc_i2c);
    ESP_RETURN_ON_FALSE(adc_ctrl, ESP_FAIL, kTag, "ES7210 control");
    es7210_codec_cfg_t adc_config{};
    adc_config.ctrl_if = adc_ctrl;
    adc_config.master_mode = false;
    adc_config.mic_selected = ES7210_SEL_MIC1 | ES7210_SEL_MIC2;
    adc_config.mclk_div = 256;
    adc = es7210_codec_new(&adc_config);
    ESP_RETURN_ON_FALSE(adc, ESP_FAIL, kTag, "ES7210");
    ESP_RETURN_ON_FALSE(adc->set_fs(adc, &format) == ESP_CODEC_DEV_OK &&
                            adc->enable(adc, true) == ESP_CODEC_DEV_OK &&
                            adc->set_mic_gain(adc, kMicGainDb) == ESP_CODEC_DEV_OK,
                        ESP_FAIL, kTag, "ES7210 start");
    ESP_LOGI(kTag, "ready rate=%d es8311=%02x%02x es7210=%02x%02x", kAudioSampleRate, es8311_id[0],
             es8311_id[1], es7210_id[0], es7210_id[1]);
    powered = true;
    codecs_ready = true;
    return ESP_OK;
}

bool AudioPowered() { return AudioReady() && powered; }

uint32_t AudioRate() { return current_rate; }

esp_err_t AudioSetRate(uint32_t rate) {
    if (!AudioReady()) ESP_RETURN_ON_ERROR(AudioInit(), kTag, "init");
    if (rate == current_rate) return ESP_OK;
    ESP_RETURN_ON_ERROR(AudioInput(), kTag, "power");
    Amplifier(false);
    i2s_channel_disable(tx);
    i2s_channel_disable(rx);
    i2s_std_clk_config_t clock = I2S_STD_CLK_DEFAULT_CONFIG(rate);
    esp_err_t result = i2s_channel_reconfig_std_clock(tx, &clock);
    if (result == ESP_OK) result = i2s_channel_reconfig_std_clock(rx, &clock);
    i2s_channel_enable(tx);
    i2s_channel_enable(rx);
    vTaskDelay(pdMS_TO_TICKS(2));
    esp_codec_dev_sample_info_t format{};
    format.bits_per_sample = 16;
    format.channel = 2;
    format.sample_rate = rate;
    format.mclk_multiple = 256;
    if (result == ESP_OK && (dac->set_fs(dac, &format) != ESP_CODEC_DEV_OK || adc->set_fs(adc, &format) != ESP_CODEC_DEV_OK)) {
        result = ESP_FAIL;
    }
    dac->enable(dac, true);
    dac->set_vol(dac, dac_volume_db);
    adc->enable(adc, true);
    adc->set_mic_gain(adc, kMicGainDb);
    if (result == ESP_OK) current_rate = rate;
    ESP_LOGI(kTag, "rate %lu: %s", static_cast<unsigned long>(rate), esp_err_to_name(result));
    return result;
}

esp_err_t AudioPower(bool on) {
    if (!AudioReady()) return on ? AudioInit() : ESP_OK;
    Lock();
    struct Unlocker {
        ~Unlocker() { Unlock(); }
    } unlocker;
    if (on == powered) return ESP_OK;
    if (on) {
        esp_timer_stop(release_timer);
        if (!tx || (!rx && !held.load())) {
            CloseChannels();
            if (const esp_err_t e = OpenChannels(); e != ESP_OK) { if (tx) i2s_channel_disable(tx); CloseChannels(); ESP_LOGE(kTag, "channels: %s", esp_err_to_name(e)); return e; }
        } else {
            esp_err_t e = i2s_channel_enable(tx);
            if (e == ESP_OK && rx && (e = i2s_channel_enable(rx)) != ESP_OK) i2s_channel_disable(tx);
            if (e != ESP_OK) { CloseChannels(); ESP_LOGE(kTag, "channels: %s", esp_err_to_name(e)); return e; }      // the next attempt begins anew
        }
        // The codecs need running clocks before they leave standby.
        vTaskDelay(pdMS_TO_TICKS(2));
        dac->enable(dac, true);
        dac->set_vol(dac, dac_volume_db);
        if (rx) { adc->enable(adc, true); adc->set_mic_gain(adc, kMicGainDb); }
    } else {
        Amplifier(false);
        dac->enable(dac, false);
        adc->enable(adc, false);
        i2s_channel_disable(tx);
        if (rx) i2s_channel_disable(rx);
        esp_timer_stop(release_timer);
        esp_timer_start_once(release_timer, release_us.load());
    }
    powered = on;
    ESP_LOGI(kTag, "power %s", on ? "on" : "off");
    return ESP_OK;
}

esp_err_t AudioHold(bool on) {
    if (!AudioReady()) ESP_RETURN_ON_ERROR(AudioInit(), kTag, "init");
    Lock();
    if (held.load() != on) {      // the channels are made anew: with the microphones, or without
        AudioPower(false);
        CloseChannels();
        held.store(on);
    }
    const esp_err_t result = on ? AudioPower(true) : ESP_OK;
    Unlock();
    return result;
}

// Someone listens while a paused game holds the sound: from here on with the microphones.
esp_err_t AudioInput() {
    if (rx) return AudioPower(true);
    held.store(false);
    Lock();
    AudioPower(false);
    CloseChannels();
    const esp_err_t result = AudioPower(true);
    Unlock();
    return result;
}

uint32_t AudioChannelOpens() { return channel_opens; }

void AudioSetReleaseDelayMs(uint32_t ms) { release_us = static_cast<int64_t>(ms) * 1000; }

esp_err_t AudioPlayStream(const int16_t* samples, size_t count) {
    ESP_RETURN_ON_ERROR(AudioPower(true), kTag, "power");
    Amplifier(true);
    int16_t stereo[2 * 240];
    for (size_t done = 0; done < count;) {
        const size_t frames = std::min<size_t>(240, count - done);
        for (size_t i = 0; i < frames; ++i) stereo[2 * i] = stereo[2 * i + 1] = samples[done + i];
        size_t written = 0;
        ESP_RETURN_ON_ERROR(i2s_channel_write(tx, stereo, frames * 2 * sizeof(int16_t), &written, 1000), kTag, "write");
        done += frames;
    }
    return ESP_OK;
}

esp_err_t AudioSetVolume(float db) {
    dac_volume_db = std::clamp(db, -60.0f, 0.0f);
    if (!AudioPowered()) return ESP_OK;
    return dac->set_vol(dac, dac_volume_db) == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
}

float AudioVolume() { return dac_volume_db; }

uint32_t AudioUnderruns() { return send_overflows.load(std::memory_order_relaxed); }

esp_err_t AudioPlayStop() {
    if (!AudioPowered()) return ESP_OK;
    return DrainAndMute();
}

esp_err_t AudioRecordStream(BlockCallback callback, void* context) {
    ESP_RETURN_ON_ERROR(AudioInput(), kTag, "power");
    constexpr size_t kFrames = 240;  // 15 ms
    int16_t stereo[2 * kFrames];
    int16_t mono[kFrames];
    size_t got = 0;
    // Discard the stale DMA contents.
    for (int i = 0; i < 4; ++i) ReadMicrophone(rx, stereo, sizeof(stereo), &got, 200);
    while (true) {
        esp_err_t result = ReadMicrophone(rx, stereo, sizeof(stereo), &got, 500);
        if (result != ESP_OK) return result;
        const size_t frames = got / (2 * sizeof(int16_t));
        int peak = 0;
        const int channel = record_channel;
        for (size_t i = 0; i < frames; ++i) {
            const int v = channel < 0 ? (stereo[2 * i] + stereo[2 * i + 1]) / 2 : stereo[2 * i + channel];
            peak = std::max(peak, std::abs(v));
            mono[i] = static_cast<int16_t>(v);
        }
        if (!callback(mono, frames, PeakDbfs(peak), context)) return ESP_OK;
    }
}

esp_err_t AudioPlayTone(float frequency_hz, uint32_t duration_ms, float amplitude) {
    if (!AudioReady() || AudioPower(true) != ESP_OK) return ESP_ERR_INVALID_STATE;
    const int rate = static_cast<int>(current_rate);
    const int total = rate * static_cast<int>(duration_ms) / 1000;
    const int fade = rate / 100;  // 10 ms ramps avoid clicks
    float phase = 0.0f;
    const float step = 2.0f * static_cast<float>(M_PI) * frequency_hz / rate;
    Amplifier(true);
    for (int done = 0; done < total;) {
        const int frames = std::min(kBlockFrames, total - done);
        for (int i = 0; i < frames; ++i) {
            const int n = done + i;
            float envelope = 1.0f;
            if (n < fade) envelope = static_cast<float>(n) / fade;
            if (total - n < fade) envelope = static_cast<float>(total - n) / fade;
            const auto value = static_cast<int16_t>(amplitude * envelope * 32767.0f * std::sin(phase));
            phase += step;
            if (phase > 2.0f * static_cast<float>(M_PI)) phase -= 2.0f * static_cast<float>(M_PI);
            block[2 * i] = block[2 * i + 1] = value;
        }
        esp_err_t result = WriteBlock(block, frames);
        if (result != ESP_OK) {
            Amplifier(false);
            return result;
        }
        done += frames;
    }
    return DrainAndMute();
}

esp_err_t AudioPlayMono(const int16_t* samples, size_t count, int gain_shift) {
    if (!AudioReady() || AudioInput() != ESP_OK) return ESP_ERR_INVALID_STATE;
    Amplifier(true);
    for (size_t done = 0; done < count;) {
        const size_t frames = std::min<size_t>(kBlockFrames, count - done);
        for (size_t i = 0; i < frames; ++i) {
            int32_t value = static_cast<int32_t>(samples[done + i]) << gain_shift;
            value = std::max<int32_t>(-32768, std::min<int32_t>(32767, value));
            block[2 * i] = block[2 * i + 1] = static_cast<int16_t>(value);
        }
        esp_err_t result = WriteBlock(block, frames);
        if (result != ESP_OK) {
            Amplifier(false);
            return result;
        }
        done += frames;
    }
    return DrainAndMute();
}

esp_err_t AudioRecord(int16_t* samples, size_t count, LevelCallback level_cb, void* context,
                      float* left_peak_dbfs, float* right_peak_dbfs) {
    if (!AudioReady() || AudioInput() != ESP_OK) return ESP_ERR_INVALID_STATE;
    size_t got = 0;
    // Discard ~100 ms of stale DMA data.
    for (int i = 0; i < 2; ++i) ReadMicrophone(rx, block, sizeof(block), &got, 200);
    int left_max = 0;
    int right_max = 0;
    for (size_t done = 0; done < count;) {
        esp_err_t result = ReadMicrophone(rx, block, sizeof(block), &got, 500);
        if (result != ESP_OK) return result;
        const size_t frames = std::min(got / (2 * sizeof(int16_t)), count - done);
        int left = 0;
        int right = 0;
        for (size_t i = 0; i < frames; ++i) {
            const int l = block[2 * i];
            const int r = block[2 * i + 1];
            left = std::max(left, std::abs(l));
            right = std::max(right, std::abs(r));
            samples[done + i] = static_cast<int16_t>((l + r) / 2);
        }
        left_max = std::max(left_max, left);
        right_max = std::max(right_max, right);
        if (level_cb) level_cb(PeakDbfs(left), PeakDbfs(right), context);
        done += frames;
    }
    if (left_peak_dbfs) *left_peak_dbfs = PeakDbfs(left_max);
    if (right_peak_dbfs) *right_peak_dbfs = PeakDbfs(right_max);
    return ESP_OK;
}

// ------------------------------------------------------------- stress ----

namespace {

constexpr int kStressFrames = 240;  // 15 ms, one DMA descriptor
TaskHandle_t stress_task = nullptr;
std::atomic<bool> stress_run{false};
SemaphoreHandle_t stress_done = nullptr;
AudioStressReport stress_report{};

int16_t sine_table[256];

void StressTask(void*) {
    static int16_t out[2 * kStressFrames];
    static int16_t in[2 * kStressFrames];
    // A soft arpeggio (A4 C#5 E5 A5), 240 ms per note, from an integer
    // wavetable: the workload models streaming PCM, not floating-point synthesis.
    if (sine_table[64] == 0) {
        for (int i = 0; i < 256; ++i) sine_table[i] = static_cast<int16_t>(std::sin(i * 2.0f * 3.14159265f / 256.0f) * 32767.0f);
    }
    static const uint32_t kSteps[4] = {
        static_cast<uint32_t>(440.0 * 4294967296.0 / kAudioSampleRate),
        static_cast<uint32_t>(554.37 * 4294967296.0 / kAudioSampleRate),
        static_cast<uint32_t>(659.25 * 4294967296.0 / kAudioSampleRate),
        static_cast<uint32_t>(880.0 * 4294967296.0 / kAudioSampleRate),
    };
    constexpr uint32_t kNoteFrames = 3840;
    uint32_t phase = 0;
    uint32_t frame_index = 0;
    int peak = 0;
    int64_t last = esp_timer_get_time();
    Amplifier(true);
    const uint32_t tx_base = send_overflows.load();
    uint32_t rx_base = 0;
    while (stress_run.load()) {
        const uint32_t step = kSteps[(frame_index / kNoteFrames) % 4];
        for (int i = 0; i < kStressFrames; ++i) {
            const uint32_t position = (frame_index + i) % kNoteFrames;
            const uint32_t edge = std::min(position, kNoteFrames - position);
            const int32_t envelope = static_cast<int32_t>(std::min<uint32_t>(edge * 8, 2400));  // 0..2400
            const auto v = static_cast<int16_t>((sine_table[phase >> 24] * envelope) >> 15);
            out[2 * i] = out[2 * i + 1] = v;
            phase += step;
        }
        frame_index += kStressFrames;
        size_t done = 0;
        if (i2s_channel_write(tx, out, sizeof(out), &done, 200) == ESP_OK) stress_report.blocks_out++;
        const int64_t now = esp_timer_get_time();
        stress_report.max_gap_us = std::max<uint32_t>(stress_report.max_gap_us, static_cast<uint32_t>(now - last));
        last = now;
        // Drain stale microphone data first, then count from a clean state.
        if (stress_report.blocks_in == 8) rx_base = receive_overflows.load();
        if (ReadMicrophone(rx, in, sizeof(in), &done, 200) == ESP_OK) {
            stress_report.blocks_in++;
            for (size_t i = 0; i < done / sizeof(int16_t); ++i) peak = std::max(peak, std::abs(static_cast<int>(in[i])));
        }
        if (stress_report.blocks_in <= 8) stress_report.max_gap_us = 0;
    }
    stress_report.tx_underruns = send_overflows.load() - tx_base;
    stress_report.rx_overruns = rx_base ? receive_overflows.load() - rx_base : 0;
    stress_report.mic_peak_dbfs = PeakDbfs(peak);
    std::memset(out, 0, sizeof(out));
    size_t done = 0;
    for (int i = 0; i < 4; ++i) i2s_channel_write(tx, out, sizeof(out), &done, 200);
    Amplifier(false);
    xSemaphoreGive(stress_done);
    vTaskDelete(nullptr);
}

}  // namespace

esp_err_t AudioStressStart(int priority) {
    if (!AudioReady() || AudioPower(true) != ESP_OK) return ESP_ERR_INVALID_STATE;
    if (stress_task) return ESP_ERR_INVALID_STATE;
    if (!stress_done) stress_done = xSemaphoreCreateBinary();
    stress_report = {};
    stress_run.store(true);
    if (xTaskCreate(StressTask, "stress_audio", 4096, nullptr, priority, &stress_task) != pdPASS) {
        stress_task = nullptr;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t AudioStressStop(AudioStressReport* report) {
    if (!stress_task) return ESP_ERR_INVALID_STATE;
    stress_run.store(false);
    xSemaphoreTake(stress_done, pdMS_TO_TICKS(1000));
    stress_task = nullptr;
    *report = stress_report;
    return ESP_OK;
}

}  // namespace hw
