// The strip below the picture of the development board: the keys of the card to touch with two thumbs, its six lamps, and a sign for the motor.
// The drawing is a task of its own; the key scan only reads the touch controller.
#include "config.h"
#if CONFIG_ANETCARD_BOARD_SZPI
#include "hw.h"
#include "hw_internal.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace hw::internal {
namespace {

constexpr int kW = 320, kH = YAKA_DEVPAD_LINES, kTop = kScreenHeight;
i2c_master_dev_handle_t touch = nullptr;
TaskHandle_t painter = nullptr;
std::atomic<uint32_t> shown{0};
std::atomic<bool> motor{false};
std::atomic<uint32_t> lamps[6];
uint32_t keys_before = 0;
bool skip = false;

struct Round { uint32_t key; int x, y, r; uint32_t colour; };
constexpr Round kRound[] = {{kKeyActB, 112, 44, 11, 0x8B878C}, {kKeyActA, 150, 44, 11, 0x8B878C}, {kKeyPwrB, 234, 44, 19, 0x8C2F4A}, {kKeyPwrA, 290, 25, 19, 0x8C2F4A}};
constexpr int kCrossX = 38, kCrossY = 34, kArm = 30, kHalf = 11;
constexpr uint32_t kShell = 0xD9D1C6, kGroove = 0xBDB4A8, kCross = 0x2B2A2E;

uint16_t Be(uint32_t c) {
    const uint16_t v = ((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x1F);
    return static_cast<uint16_t>(v << 8 | v >> 8);
}
uint32_t Darker(uint32_t c, int k) { return ((c >> 16 & 255) * k / 100) << 16 | ((c >> 8 & 255) * k / 100) << 8 | (c & 255) * k / 100; }

struct Canvas {
    uint16_t* p;
    void Fill(int x, int y, int w, int h, uint32_t c) {
        const uint16_t v = Be(c);
        for (int j = std::max(0, y); j < std::min(kH, y + h); ++j) for (int i = std::max(0, x); i < std::min(kW, x + w); ++i) p[j * kW + i] = v;
    }
    void Disc(int cx, int cy, int r, uint32_t c) {
        const uint16_t v = Be(c);
        for (int j = -r; j <= r; ++j) for (int i = -r; i <= r; ++i)
            if (i * i + j * j <= r * r + r / 2 && cx + i >= 0 && cx + i < kW && cy + j >= 0 && cy + j < kH) p[(cy + j) * kW + cx + i] = v;
    }
    // 3 x 5 letters, one row in three bits
    void Word(int cx, int y, const char* t, uint32_t c) {
        static constexpr struct { char k; uint8_t r[5]; } kLetters[] = {{'A', {2, 5, 7, 5, 5}}, {'B', {6, 5, 6, 5, 6}}, {'C', {3, 4, 4, 4, 3}}, {'E', {7, 4, 6, 4, 7}},
            {'L', {4, 4, 4, 4, 7}}, {'R', {6, 5, 6, 5, 5}}, {'S', {3, 4, 2, 1, 6}}, {'T', {7, 2, 2, 2, 2}}};
        int x = cx - static_cast<int>(std::strlen(t)) * 2;
        for (; *t; ++t, x += 4) for (auto& l : kLetters) if (l.k == *t) for (int j = 0; j < 5; ++j) for (int i = 0; i < 3; ++i) if (l.r[j] >> (2 - i) & 1) Fill(x + i, y + j, 1, 1, c);
    }
};

void Draw(Canvas& c, uint32_t keys, bool shakes) {
    c.Fill(0, 0, kW, kH, kShell);
    c.Fill(0, 0, kW, 1, kGroove);
    c.Disc(kCrossX, kCrossY, 33, kGroove);
    c.Disc(kCrossX, kCrossY, 32, Darker(kShell, 96));
    c.Fill(kCrossX - kHalf, kCrossY - kArm, 2 * kHalf, 2 * kArm, kCross);
    c.Fill(kCrossX - kArm, kCrossY - kHalf, 2 * kArm, 2 * kHalf, kCross);
    constexpr uint32_t lit = 0x5A575E;
    if (keys & kKeyUp) c.Fill(kCrossX - kHalf + 2, kCrossY - kArm + 2, 2 * kHalf - 4, 16, lit);
    if (keys & kKeyDown) c.Fill(kCrossX - kHalf + 2, kCrossY + kArm - 18, 2 * kHalf - 4, 16, lit);
    if (keys & kKeyLeft) c.Fill(kCrossX - kArm + 2, kCrossY - kHalf + 2, 16, 2 * kHalf - 4, lit);
    if (keys & kKeyRight) c.Fill(kCrossX + kArm - 18, kCrossY - kHalf + 2, 16, 2 * kHalf - 4, lit);
    for (const Round& k : kRound) {
        const bool down = keys & k.key;
        c.Disc(k.x, k.y, k.r + 2, kGroove);
        c.Disc(k.x, k.y, k.r, down ? Darker(k.colour, 62) : k.colour);
    }
    c.Word(112, 60, "SELECT", 0x5F5A60);
    c.Word(151, 60, "START", 0x5F5A60);
    c.Word(207, 58, "B", 0x5F5A60);
    c.Word(263, 40, "A", 0x5F5A60);
    // the lamps: 0 stands apart, 1..5 in a row; dark they look like the diffusers of the card
    for (int i = 0; i < 6; ++i) {
        const uint32_t v = lamps[i].load();
        const int top = std::max({int(v >> 16 & 255), int(v >> 8 & 255), int(v & 255)});
        uint32_t colour = 0xB8B2AA;
        if (top) {      // the chain runs at a few steps of 255 only: shown as bright as it looks
            const float k = std::min(1.0f, 0.35f + top * 0.65f / kLedChannelLimit) * 255.0f / top;
            colour = uint32_t((v >> 16 & 255) * k) << 16 | uint32_t((v >> 8 & 255) * k) << 8 | uint32_t((v & 255) * k);
        }
        c.Fill(i ? 88 + (i - 1) * 17 : 186, 10, 9, 9, colour);
    }
    if (shakes) for (int i = 0; i < 3; ++i) c.Fill(206 + i * 5, 12 - i, 2, 5 + 2 * i, 0x8C2F4A);
}

void Paint(void*) {
    auto* pixels = static_cast<uint16_t*>(heap_caps_malloc(kW * kH * 2, MALLOC_CAP_SPIRAM));
    if (!pixels) vTaskDelete(nullptr);
    Canvas c{pixels};
    for (;;) {
        Draw(c, shown.load(), motor.load());
        PanelWrite(0, kTop, kW, kH, pixels);
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        vTaskDelay(pdMS_TO_TICKS(15));      // what comes together is painted together
        ulTaskNotifyTake(pdTRUE, 0);
    }
}
void Repaint() {
    if (painter) xTaskNotifyGive(painter);
}

uint32_t At(int x, int y) {
    y -= kTop;
    if (y < -10) return 0;      // the picture
    if (x < 86) {
        const int dx = x - kCrossX, dy = y - kCrossY;
        if (dx * dx + dy * dy < 25) return 0;
        return std::abs(dx) > std::abs(dy) ? (dx > 0 ? kKeyRight : kKeyLeft) : (dy > 0 ? kKeyDown : kKeyUp);
    }
    if (x < 131) return kKeyActB;
    if (x < 185) return kKeyActA;
    return (x - 234) * (x - 234) + (y - 44) * (y - 44) < (x - 290) * (x - 290) + (y - 25) * (y - 25) ? kKeyPwrB : kKeyPwrA;
}

}  // namespace

esp_err_t PadInit(i2c_master_bus_handle_t bus) {
    i2c_device_config_t config{};
    config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    config.device_address = YAKA_FT6336_I2C_ADDRESS;
    config.scl_speed_hz = YAKA_I2C_FREQUENCY_HZ;
    const bool there = I2cPresent(YAKA_FT6336_I2C_ADDRESS);
    ESP_LOGI("devpad", "touch controller %s", there ? "found" : "missing");
    if (there) i2c_master_bus_add_device(bus, &config, &touch);
    return there ? ESP_OK : ESP_ERR_NOT_FOUND;
}

uint32_t PadKeys() {
    if (!painter && xTaskCreatePinnedToCore(Paint, "devpad", 3072, nullptr, 2, &painter, 1) != pdPASS) painter = nullptr;
    skip = !skip;      // the controller has something new every 10 ms at most
    if (!touch || skip || !I2cLock(0)) return keys_before;
    const uint8_t reg = 0x02;
    uint8_t d[11] = {};
    const esp_err_t result = i2c_master_transmit_receive(touch, &reg, 1, d, sizeof d, 5);
    I2cUnlock();
    I2cResult(result);
    if (result != ESP_OK) return keys_before;
    uint32_t keys = 0;
    const int n = std::min(d[0] & 15, 2);
    for (int i = 0; i < n; ++i) {
        const uint8_t* q = d + 1 + 6 * i;
        const int raw_x = (q[0] & 15) << 8 | q[1], raw_y = (q[2] & 15) << 8 | q[3];
        keys |= At(raw_y, 239 - raw_x);
    }
    if (keys != keys_before) {
        shown = keys_before = keys;
        Repaint();
    }
    return keys;
}
void PadLamps(const uint8_t* rgb, int first, int count) {
    bool changed = false;
    for (int i = 0; i < count; ++i) {
        const uint32_t v = rgb[3 * i] << 16 | rgb[3 * i + 1] << 8 | rgb[3 * i + 2];
        changed |= lamps[first + i].exchange(v) != v;
    }
    if (changed) Repaint();
}
void PadMotor(bool on) {
    if (motor.exchange(on) != on) Repaint();
}

}  // namespace hw::internal
#endif
