// ST7789 172x320 panel, landscape, driven through PARLIO with CS/DC/RST/BL on
// the PCA9557 expander. Initialization order follows HiYaKa mGBA v0.2.0:
// safe state -> transport -> reset release -> panel init -> first frame -> backlight.
#include "config.h"
#if CONFIG_ANETCARD_BOARD_C6
#include "hw.h"
#include "hw_internal.h"

#include <algorithm>
#include <cstring>

#include <esp_heap_caps.h>

#include <esp_check.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_vendor.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "config.h"
#include "hi_yaka_expander_lcd_io.h"
#include "hi_yaka_pca9557.h"

namespace hw {
namespace {

constexpr char kTag[] = "display";
constexpr int kSclkHz = 40 * 1000 * 1000;
static_assert(kScreenWidth == YAKA_LCD_VIEW_WIDTH && kScreenHeight == YAKA_LCD_VIEW_HEIGHT);

esp_lcd_panel_io_handle_t io = nullptr;
esp_lcd_panel_handle_t panel = nullptr;
SemaphoreHandle_t lock = nullptr;

void ClearToBlack() {
    constexpr int kRows = 8;
    constexpr size_t kBytes = static_cast<size_t>(kScreenWidth) * kRows * 2;
    void* black = heap_caps_calloc(1, kBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!black) return;
    const int x0 = YAKA_LCD_VIEW_GAP_X;
    const int y0 = YAKA_LCD_VIEW_GAP_Y;
    if (hi_yaka_lcd_begin_pixels(io, x0, y0, x0 + kScreenWidth - 1, y0 + kScreenHeight - 1) == ESP_OK) {
        for (int y = 0; y < kScreenHeight; y += kRows) {
            const int rows = std::min(kRows, kScreenHeight - y);
            if (hi_yaka_lcd_write_pixels(io, black, static_cast<size_t>(kScreenWidth) * rows * 2) != ESP_OK) break;
        }
        hi_yaka_lcd_end_pixels(io);
    }
    heap_caps_free(black);
}

}  // namespace

esp_err_t DisplayInit() {
    HiYaKaPca9557* expander = internal::Expander();
    ESP_RETURN_ON_FALSE(expander && expander->ready(), ESP_ERR_INVALID_STATE, kTag, "expander");
    lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(lock, ESP_ERR_NO_MEM, kTag, "mutex");
    ESP_RETURN_ON_ERROR(hi_yaka_new_expander_lcd_io(expander, kSclkHz, &io), kTag, "transport");
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_RETURN_ON_ERROR(expander->SetOutputBit(YAKA_PCA9557_LCD_RST_BIT, true), kTag, "reset release");
    vTaskDelay(pdMS_TO_TICKS(120));

    esp_lcd_panel_dev_config_t config{};
    config.reset_gpio_num = GPIO_NUM_NC;
    config.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
    config.bits_per_pixel = 16;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7789(io, &config, &panel), kTag, "ST7789");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), kTag, "panel reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), kTag, "panel init");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_swap_xy(panel, true), kTag, "landscape");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_mirror(panel, false, true), kTag, "mirror");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_set_gap(panel, YAKA_LCD_VIEW_GAP_X, YAKA_LCD_VIEW_GAP_Y), kTag, "gap");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_invert_color(panel, true), kTag, "invert");
    // After power-on the panel memory holds noise, and the first frames of a
    // boot animation only redraw what changes: clear the view to black before
    // the display is switched on, so the first thing ever shown is black.
    ClearToBlack();
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(panel, true), kTag, "display on");
    ESP_LOGI(kTag, "ST7789 ready %dx%d sclk=%d", kScreenWidth, kScreenHeight, kSclkHz);
    return ESP_OK;
}

esp_err_t DisplayWrite(int x, int y, int w, int h, const void* pixels_be) {
    if (!io || !pixels_be || w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > kScreenWidth ||
        y + h > kScreenHeight) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    const int x0 = x + YAKA_LCD_VIEW_GAP_X;
    const int y0 = y + YAKA_LCD_VIEW_GAP_Y;
    esp_err_t result = hi_yaka_lcd_begin_pixels(io, x0, y0, x0 + w - 1, y0 + h - 1);
    if (result == ESP_OK) {
        result = hi_yaka_lcd_write_pixels(io, pixels_be, static_cast<size_t>(w) * h * 2);
        const esp_err_t end = hi_yaka_lcd_end_pixels(io);
        if (result == ESP_OK) result = end;
    }
    xSemaphoreGive(lock);
    return result;
}

esp_err_t DisplayBegin(int x, int y, int w, int h) {
    if (!io || w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > kScreenWidth || y + h > kScreenHeight) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    const int x0 = x + YAKA_LCD_VIEW_GAP_X;
    const int y0 = y + YAKA_LCD_VIEW_GAP_Y;
    const esp_err_t result = hi_yaka_lcd_begin_pixels(io, x0, y0, x0 + w - 1, y0 + h - 1);
    if (result != ESP_OK) xSemaphoreGive(lock);
    return result;
}

esp_err_t DisplayStream(const void* pixels_be, size_t bytes) {
    return hi_yaka_lcd_write_pixels(io, pixels_be, bytes);
}

esp_err_t DisplayDoubled(const uint16_t* row, int n) { return hi_yaka_lcd_write_doubled(io, row, static_cast<size_t>(n)); }

esp_err_t DisplayEnd() {
    const esp_err_t result = hi_yaka_lcd_end_pixels(io);
    xSemaphoreGive(lock);
    return result;
}

esp_err_t DisplaySleep(bool sleep) {
    if (!panel || !io) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(lock, portMAX_DELAY);
    esp_err_t result = ESP_OK;
    if (sleep) {
        DisplayBacklight(false);
        esp_lcd_panel_disp_on_off(panel, false);
        result = esp_lcd_panel_disp_sleep(panel, true);
        hi_yaka_lcd_set_transport_enabled(io, false);
    } else {
        hi_yaka_lcd_set_transport_enabled(io, true);
        result = esp_lcd_panel_disp_sleep(panel, false);
        // ST7789: 5 ms after SLPOUT before the next command (120 ms before another SLPIN).
        vTaskDelay(pdMS_TO_TICKS(6));
        if (result == ESP_OK) result = esp_lcd_panel_disp_on_off(panel, true);
    }
    xSemaphoreGive(lock);
    return result;
}

esp_err_t DisplayBacklight(bool on) {
    return internal::Backlight(on);
}

}  // namespace hw
#endif
