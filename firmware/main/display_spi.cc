// ST7789 on a SPI bus of its own (the ESP32-S3 boards). The callers' pixels are copied into two transfer buffers in internal RAM: one is filled
// while the other is on its way, and a caller may use its memory again as soon as the call returns.
#include "config.h"
#if !CONFIG_ANETCARD_BOARD_C6
#include "hw.h"
#include "hw_internal.h"

#include <algorithm>
#include <cstring>

#include <driver/spi_master.h>
#include <esp_check.h>
#include <esp_heap_caps.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_vendor.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "hi_yaka_pca9557.h"

namespace hw {
namespace {

constexpr char kTag[] = "display";
constexpr size_t kPart = kDisplayRoom;
#ifdef YAKA_DEVPAD_LINES
constexpr int kLines = kScreenHeight + YAKA_DEVPAD_LINES;
#else
constexpr int kLines = kScreenHeight;
#endif

esp_lcd_panel_io_handle_t io = nullptr;
esp_lcd_panel_handle_t panel = nullptr;
SemaphoreHandle_t lock = nullptr, room = nullptr;      // room: transfer buffers that are free
uint8_t* part[2];
int next = 0;
bool first = true;

bool OnSent(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*, void*) {
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(room, &woken);
    return woken == pdTRUE;
}
esp_err_t Window(int x, int y, int w, int h) {
    const int x0 = x + YAKA_LCD_VIEW_GAP_X, x1 = x0 + w - 1, y0 = y + YAKA_LCD_VIEW_GAP_Y, y1 = y0 + h - 1;
    const uint8_t columns[4] = {uint8_t(x0 >> 8), uint8_t(x0), uint8_t(x1 >> 8), uint8_t(x1)};
    const uint8_t rows[4] = {uint8_t(y0 >> 8), uint8_t(y0), uint8_t(y1 >> 8), uint8_t(y1)};
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, 0x2A, columns, 4), kTag, "columns");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, 0x2B, rows, 4), kTag, "rows");
    first = true;
    return ESP_OK;
}
uint8_t* Room() { return xSemaphoreTake(room, pdMS_TO_TICKS(200)) == pdTRUE ? part[next] : nullptr; }
esp_err_t SendRoom(size_t bytes) {
    const esp_err_t result = esp_lcd_panel_io_tx_color(io, first ? 0x2C : 0x3C, part[next], bytes);
    if (result != ESP_OK) {
        xSemaphoreGive(room);
        return result;
    }
    first = false;
    next ^= 1;
    return ESP_OK;
}
esp_err_t Pixels(const void* data, size_t bytes) {
    auto* p = static_cast<const uint8_t*>(data);
    while (bytes) {
        const size_t n = std::min(bytes, kPart);
        uint8_t* to = Room();
        if (!to) return ESP_ERR_TIMEOUT;
        std::memcpy(to, p, n);
        ESP_RETURN_ON_ERROR(SendRoom(n), kTag, "pixels");
        p += n;
        bytes -= n;
    }
    return ESP_OK;
}
void Settle() {      // everything is on the panel
    for (int i = 0; i < 2; ++i) xSemaphoreTake(room, pdMS_TO_TICKS(200));
    for (int i = 0; i < 2; ++i) xSemaphoreGive(room);
}
bool Inside(int x, int y, int w, int h, int lines) { return io && w > 0 && h > 0 && x >= 0 && y >= 0 && x + w <= kScreenWidth && y + h <= lines; }
esp_err_t Write(int x, int y, int w, int h, const void* pixels) {
    xSemaphoreTake(lock, portMAX_DELAY);
    esp_err_t result = Window(x, y, w, h);
    if (result == ESP_OK) result = Pixels(pixels, static_cast<size_t>(w) * h * 2);
    Settle();
    xSemaphoreGive(lock);
    return result;
}

}  // namespace

esp_err_t DisplayInit() {
    HiYaKaPca9557* expander = internal::Expander();
    ESP_RETURN_ON_FALSE(expander && expander->ready(), ESP_ERR_INVALID_STATE, kTag, "expander");
    lock = xSemaphoreCreateMutex();
    room = xSemaphoreCreateCounting(2, 2);
    for (auto& p : part) p = static_cast<uint8_t*>(heap_caps_malloc(kPart, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    ESP_RETURN_ON_FALSE(lock && room && part[0] && part[1], ESP_ERR_NO_MEM, kTag, "buffers");
#if CONFIG_ANETCARD_BOARD_R30
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_RETURN_ON_ERROR(expander->SetOutputBit(YAKA_U3_LCD_RESET_N, true), kTag, "reset release");
    vTaskDelay(pdMS_TO_TICKS(120));
#else
    ESP_RETURN_ON_ERROR(expander->SetOutputBit(YAKA_U3_LCD_CS_N, false), kTag, "select");
#endif
    spi_bus_config_t bus{};
    bus.mosi_io_num = YAKA_LCD_MOSI_GPIO;
    bus.miso_io_num = GPIO_NUM_NC;
    bus.sclk_io_num = YAKA_LCD_SCLK_GPIO;
    bus.quadwp_io_num = GPIO_NUM_NC;
    bus.quadhd_io_num = GPIO_NUM_NC;
    bus.max_transfer_sz = kPart;
    bus.isr_cpu_id = ESP_INTR_CPU_AFFINITY_1;      // the core of the interface, which starts every transfer
    ESP_RETURN_ON_ERROR(spi_bus_initialize(YAKA_LCD_SPI_HOST, &bus, SPI_DMA_CH_AUTO), kTag, "bus");
    esp_lcd_panel_io_spi_config_t link{};
    link.cs_gpio_num = YAKA_LCD_CS_GPIO;
    link.dc_gpio_num = YAKA_LCD_DC_GPIO;
    link.spi_mode = YAKA_LCD_SPI_MODE;
    link.pclk_hz = YAKA_LCD_SPI_HZ;
    link.trans_queue_depth = 4;
    link.lcd_cmd_bits = 8;
    link.lcd_param_bits = 8;
    link.on_color_trans_done = OnSent;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi(YAKA_LCD_SPI_HOST, &link, &io), kTag, "transport");
    esp_lcd_panel_dev_config_t config{};
    config.reset_gpio_num = GPIO_NUM_NC;
    config.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
    config.bits_per_pixel = 16;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7789(io, &config, &panel), kTag, "ST7789");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), kTag, "panel reset");
    vTaskDelay(pdMS_TO_TICKS(120));
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), kTag, "panel init");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_swap_xy(panel, true), kTag, "landscape");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_mirror(panel, YAKA_LCD_MIRROR_X, YAKA_LCD_MIRROR_Y), kTag, "mirror");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_invert_color(panel, true), kTag, "invert");
    // The first thing ever shown is black: the panel memory holds noise after power-on.
    if (void* black = heap_caps_calloc(1, kScreenWidth * 4 * 2, MALLOC_CAP_INTERNAL)) {
        for (int y = 0; y < kLines; y += 4) Write(0, y, kScreenWidth, std::min(4, kLines - y), black);
        heap_caps_free(black);
    }
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(panel, true), kTag, "display on");
    ESP_LOGI(kTag, "ST7789 ready %dx%d sclk=%d", kScreenWidth, kScreenHeight, YAKA_LCD_SPI_HZ);
    return ESP_OK;
}

esp_err_t DisplayWrite(int x, int y, int w, int h, const void* pixels_be) {
    return pixels_be && Inside(x, y, w, h, kScreenHeight) ? Write(x, y, w, h, pixels_be) : ESP_ERR_INVALID_ARG;
}
esp_err_t DisplayBegin(int x, int y, int w, int h) {
    if (!Inside(x, y, w, h, kScreenHeight)) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(lock, portMAX_DELAY);
    const esp_err_t result = Window(x, y, w, h);
    if (result != ESP_OK) xSemaphoreGive(lock);
    return result;
}
esp_err_t DisplayStream(const void* pixels_be, size_t bytes) { return Pixels(pixels_be, bytes); }
void* DisplayRoom() { return Room(); }
esp_err_t DisplayRoomSend(size_t bytes) { return SendRoom(bytes); }
esp_err_t DisplayEnd() {
    Settle();
    xSemaphoreGive(lock);
    return ESP_OK;
}
esp_err_t DisplaySleep(bool sleep) {
    if (!panel) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(lock, portMAX_DELAY);
    esp_err_t result = ESP_OK;
    if (sleep) {
        DisplayBacklight(false);
        esp_lcd_panel_disp_on_off(panel, false);
        result = esp_lcd_panel_disp_sleep(panel, true);
    } else {
        result = esp_lcd_panel_disp_sleep(panel, false);
        vTaskDelay(pdMS_TO_TICKS(6));      // ST7789: 5 ms after SLPOUT before the next command
        if (result == ESP_OK) result = esp_lcd_panel_disp_on_off(panel, true);
    }
    xSemaphoreGive(lock);
    return result;
}
esp_err_t DisplayBacklight(bool on) { return internal::Backlight(on); }

#ifdef YAKA_DEVPAD_LINES
esp_err_t internal::PanelWrite(int x, int y, int w, int h, const void* pixels) { return Inside(x, y, w, h, kLines) ? Write(x, y, w, h, pixels) : ESP_ERR_INVALID_ARG; }
#endif

}  // namespace hw
#endif
