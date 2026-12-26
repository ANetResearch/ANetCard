// WS2812 (GRB) LEDs through RMT: one status LED on GPIO8, a five-LED chain on
// GPIO21. Channel values are capped at kLedChannelLimit, the HiYaKa current limit.
#include "hw.h"
#include "hw_internal.h"

#include <algorithm>

#include <driver/rmt_tx.h>
#include <esp_check.h>

#include "config.h"

#ifndef YAKA_HAS_LEDS
// The development board: the lamps are on the strip below the picture.
namespace hw {
esp_err_t LedsInit() { return LedsOff(); }
esp_err_t LedStatus(uint8_t r, uint8_t g, uint8_t b) {
    const uint8_t rgb[3] = {r, g, b};
    internal::PadLamps(rgb, 0, 1);
    return ESP_OK;
}
esp_err_t LedArray(const uint8_t* rgb) {
    internal::PadLamps(rgb, 1, YAKA_LED_ARRAY_COUNT);
    return ESP_OK;
}
esp_err_t LedsOff() {
    const uint8_t off[3 * YAKA_LED_ARRAY_COUNT] = {};
    LedStatus(0, 0, 0);
    return LedArray(off);
}
}  // namespace hw
#else

namespace hw {
namespace {

constexpr char kTag[] = "leds";
constexpr uint32_t kResolutionHz = 10 * 1000 * 1000;  // 0.1 us per tick

struct Strip {
    rmt_channel_handle_t channel = nullptr;
    rmt_encoder_handle_t encoder = nullptr;
};
Strip status_strip;
Strip array_strip;

esp_err_t CreateStrip(int gpio, Strip* strip) {
    rmt_tx_channel_config_t config{};
    config.gpio_num = static_cast<gpio_num_t>(gpio);
    config.clk_src = RMT_CLK_SRC_DEFAULT;
    config.resolution_hz = kResolutionHz;
    config.mem_block_symbols = 48;
    config.trans_queue_depth = 2;
    ESP_RETURN_ON_ERROR(rmt_new_tx_channel(&config, &strip->channel), kTag, "channel");
    rmt_bytes_encoder_config_t encoder{};
    encoder.bit0 = {.duration0 = 3, .level0 = 1, .duration1 = 9, .level1 = 0};
    encoder.bit1 = {.duration0 = 9, .level0 = 1, .duration1 = 3, .level1 = 0};
    encoder.flags.msb_first = 1;
    ESP_RETURN_ON_ERROR(rmt_new_bytes_encoder(&encoder, &strip->encoder), kTag, "encoder");
    return ESP_OK;
}

esp_err_t Send(Strip& strip, const uint8_t* rgb, int count) {
    if (!strip.channel) return ESP_ERR_INVALID_STATE;
    uint8_t grb[3 * YAKA_LED_ARRAY_COUNT];
    for (int i = 0; i < count; ++i) {
        grb[3 * i + 0] = std::min(rgb[3 * i + 1], kLedChannelLimit);
        grb[3 * i + 1] = std::min(rgb[3 * i + 0], kLedChannelLimit);
        grb[3 * i + 2] = std::min(rgb[3 * i + 2], kLedChannelLimit);
    }
    // The channel is enabled only around a transmission: an enabled RMT channel
    // holds a power management lock and keeps the chip out of light sleep.
    ESP_RETURN_ON_ERROR(rmt_enable(strip.channel), kTag, "enable");
    rmt_transmit_config_t config{};
    esp_err_t result = rmt_transmit(strip.channel, strip.encoder, grb, 3 * count, &config);
    if (result == ESP_OK) result = rmt_tx_wait_all_done(strip.channel, 100);
    rmt_disable(strip.channel);
    return result;
}

}  // namespace

esp_err_t LedsInit() {
    ESP_RETURN_ON_ERROR(CreateStrip(YAKA_STATUS_RGB_GPIO, &status_strip), kTag, "status LED");
    ESP_RETURN_ON_ERROR(CreateStrip(YAKA_LED_ARRAY_GPIO, &array_strip), kTag, "LED chain");
    return LedsOff();
}

esp_err_t LedStatus(uint8_t r, uint8_t g, uint8_t b) {
    const uint8_t rgb[3] = {r, g, b};
    return Send(status_strip, rgb, 1);
}

esp_err_t LedArray(const uint8_t* rgb) { return Send(array_strip, rgb, YAKA_LED_ARRAY_COUNT); }

esp_err_t LedsOff() {
    const uint8_t off[3 * YAKA_LED_ARRAY_COUNT] = {};
    esp_err_t a = Send(status_strip, off, 1);
    esp_err_t b = Send(array_strip, off, YAKA_LED_ARRAY_COUNT);
    return a != ESP_OK ? a : b;
}

}  // namespace hw
#endif
