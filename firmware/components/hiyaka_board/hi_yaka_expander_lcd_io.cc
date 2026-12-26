#include "hi_yaka_expander_lcd_io.h"

#include "config.h"

#include <algorithm>
#ifdef HI_YAKA_LCD_SYNTH_CLOCK
#include <array>
#include <bit>
#include <cstring>
#include <memory>
#endif
#include <cstdlib>
#include <mutex>
#include <new>

#include <driver/parlio_tx.h>
#ifdef HI_YAKA_LCD_PINGPONG
#include <esp_attr.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#endif
#if CONFIG_HI_YAKA_LCD_GPIO_DIAGNOSTIC
#include <driver/gpio.h>
#include <esp_rom_sys.h>
#endif
#include <esp_heap_caps.h>
#ifdef HI_YAKA_LCD_STATIC_DMA_SCRATCH
#include <esp_attr.h>
#endif
#include <esp_lcd_panel_commands.h>
#include <esp_lcd_panel_io_interface.h>

namespace {

#ifdef HI_YAKA_LCD_SERIAL_CHUNK_BYTES
constexpr size_t kSerialChunkBytes = HI_YAKA_LCD_SERIAL_CHUNK_BYTES;
#else
constexpr size_t kSerialChunkBytes = YAKA_LCD_WIDTH * 20 * sizeof(uint16_t);
#endif
constexpr size_t kEncodedBytesPerSerialByte = 4;
constexpr size_t kEncodedChunkBytes =
    kSerialChunkBytes * kEncodedBytesPerSerialByte;

static_assert(kEncodedChunkBytes % sizeof(uint32_t) == 0);
#ifdef HI_YAKA_LCD_STATIC_DMA_SCRATCH
alignas(64) DMA_ATTR uint8_t diagnostic_dma_scratch[kEncodedChunkBytes];
#endif
#ifdef HI_YAKA_LCD_PINGPONG
// ANet Card: a second encode buffer so the CPU encodes chunk N+1 while the
// PARLIO DMA shifts out chunk N. Completion interrupts release buffers.
alignas(64) DMA_ATTR uint8_t pingpong_dma_scratch[kEncodedChunkBytes];
#endif

struct ExpanderLcdIo {
    esp_lcd_panel_io_t base{};
    parlio_tx_unit_handle_t tx_unit = nullptr;
    HiYaKaPca9557* expander = nullptr;
    uint8_t* encoded_buffer = nullptr;
    esp_lcd_panel_io_callbacks_t callbacks{};
    void* callback_context = nullptr;
    bool flush_pending = false;
#ifdef HI_YAKA_LCD_PINGPONG
    uint8_t* encoded_buffers[2] = {nullptr, nullptr};
    SemaphoreHandle_t free_buffers = nullptr;
    int slot = 0;      // the buffer that was handed out longest ago: the next one to become free
#endif
#ifdef HI_YAKA_LCD_STREAM_DIAGNOSTIC
    bool streaming_pixels = false;
#ifdef HI_YAKA_LCD_DEFER_STREAM_DMA
    bool stream_dma_pending = false;
#endif
#endif
    std::mutex mutex;
};

ExpanderLcdIo* ToContext(esp_lcd_panel_io_t* io) {
    return reinterpret_cast<ExpanderLcdIo*>(io);
}

#if !CONFIG_HI_YAKA_LCD_GPIO_DIAGNOSTIC
#ifdef HI_YAKA_LCD_SYNTH_CLOCK
// From HiYaKa first-article display revision b8057c2. LSB packing emits
// successive two-bit symbols, with SDA held through the SCLK low/high pair.
constexpr auto kDataAndClockWords = [] {
    std::array<uint32_t, 256> words{};
    for (unsigned value = 0; value < words.size(); ++value) {
        for (unsigned pair = 0; pair < 4; ++pair) {
            const unsigned shift = 7 - 2 * pair;
            const uint32_t packed =
                0x88U | ((value >> shift) & 1U ? 0x05U : 0U) |
                ((value >> (shift - 1)) & 1U ? 0x50U : 0U);
            words[value] |= packed << (pair * 8);
        }
    }
    return words;
}();
static_assert(std::endian::native == std::endian::little);
static_assert(kDataAndClockWords[0x80] == 0x8888888dU);
static_assert(kDataAndClockWords[0x01] == 0xd8888888U);

void EncodeSerialBytes(const uint8_t* source, size_t size, uint8_t* destination) {
    auto* output = std::assume_aligned<alignof(uint32_t)>(destination);
    for (size_t index = 0; index < size; ++index) {
        const uint32_t encoded = kDataAndClockWords[source[index]];
        std::memcpy(output + index * sizeof(encoded), &encoded, sizeof(encoded));
    }
}
#else
void EncodeSerialBytes(const uint8_t* source, size_t size, uint8_t* destination) {
    // ESP32-C6 PARLIO cannot reliably terminate sub-32-bit DMA transfers. Use
    // a four-bit parallel bus with only data line 0 connected. Each source
    // bit becomes bit 0 of one four-bit bus cycle, so one serial byte becomes
    // exactly 32 DMA bits while still producing exactly eight LCD clocks.
    for (size_t index = 0; index < size; ++index) {
        const uint8_t value = source[index];
        destination[index * 4] =
            ((value & 0x80U) != 0 ? 0x10U : 0x00U) |
            ((value & 0x40U) != 0 ? 0x01U : 0x00U);
        destination[index * 4 + 1] =
            ((value & 0x20U) != 0 ? 0x10U : 0x00U) |
            ((value & 0x10U) != 0 ? 0x01U : 0x00U);
        destination[index * 4 + 2] =
            ((value & 0x08U) != 0 ? 0x10U : 0x00U) |
            ((value & 0x04U) != 0 ? 0x01U : 0x00U);
        destination[index * 4 + 3] =
            ((value & 0x02U) != 0 ? 0x10U : 0x00U) |
            ((value & 0x01U) != 0 ? 0x01U : 0x00U);
    }
}
#endif
#endif

#ifdef HI_YAKA_LCD_DEFER_STREAM_DMA
esp_err_t DrainStreamDma(ExpanderLcdIo* context) {
    if (!context->stream_dma_pending) return ESP_OK;
    const esp_err_t result = parlio_tx_unit_wait_all_done(context->tx_unit, 250);
    if (result == ESP_OK) context->stream_dma_pending = false;
    return result;
}
#endif

#ifdef HI_YAKA_LCD_PINGPONG
// Waits for a free buffer, lets it be filled and hands it to the DMA. The transfer before may still be on its way.
template <class Fill>
esp_err_t Queue(ExpanderLcdIo* context, size_t encoded, Fill fill) {
    if (xSemaphoreTake(context->free_buffers, pdMS_TO_TICKS(250)) != pdTRUE) return ESP_ERR_TIMEOUT;
    parlio_transmit_config_t config = {};
    config.idle_value = 0;
    fill(context->encoded_buffers[context->slot]);
    const esp_err_t result = parlio_tx_unit_transmit(context->tx_unit, context->encoded_buffers[context->slot], encoded * 8, &config);
    if (result != ESP_OK) xSemaphoreGive(context->free_buffers);
    else context->slot ^= 1;
    return result;
}
esp_err_t QueueBytes(ExpanderLcdIo* context, const uint8_t* source, size_t size) {
    esp_err_t result = ESP_OK;
    while (size > 0 && result == ESP_OK) {
        const size_t chunk = std::min(size, kSerialChunkBytes);
        result = Queue(context, chunk * kEncodedBytesPerSerialByte, [&](uint8_t* to) { EncodeSerialBytes(source, chunk, to); });
        source += chunk;
        size -= chunk;
    }
    return result;
}
esp_err_t DrainQueue(ExpanderLcdIo* context) {
    const esp_err_t drained = parlio_tx_unit_wait_all_done(context->tx_unit, 250);
    // Every queued transfer has completed: both buffers are free again.
    while (uxSemaphoreGetCount(context->free_buffers) < 2) xSemaphoreGive(context->free_buffers);
    return drained;
}
#endif

esp_err_t Transmit(ExpanderLcdIo* context, const void* data, size_t size) {
    if (size == 0) {
        return ESP_OK;
    }
    if (context == nullptr || data == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }

    const auto* source = static_cast<const uint8_t*>(data);
#if CONFIG_HI_YAKA_LCD_GPIO_DIAGNOSTIC
    // Mode 0: the module latches SDA on SCL's rising edge. The 1 us holds
    // make this an independent, deliberately slow reference transport.
    for (size_t index = 0; index < size; ++index) {
        for (int bit = 7; bit >= 0; --bit) {
            gpio_set_level(YAKA_LCD_MOSI_GPIO, (source[index] >> bit) & 1U);
            esp_rom_delay_us(1);
            gpio_set_level(YAKA_LCD_SCLK_GPIO, 1);
            esp_rom_delay_us(1);
            gpio_set_level(YAKA_LCD_SCLK_GPIO, 0);
        }
    }
    gpio_set_level(YAKA_LCD_MOSI_GPIO, 0);
    return ESP_OK;
#else
    if (context->tx_unit == nullptr || context->encoded_buffer == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
#ifdef HI_YAKA_LCD_DEFER_STREAM_DMA
    const esp_err_t drain = DrainStreamDma(context);
    if (drain != ESP_OK) return drain;
#endif
#ifdef HI_YAKA_LCD_PINGPONG
    const esp_err_t queued = QueueBytes(context, source, size);
    const esp_err_t drained = DrainQueue(context);
    return queued != ESP_OK ? queued : drained;
#else
    parlio_transmit_config_t transmit_config = {};
    transmit_config.idle_value = 0;
    while (size > 0) {
        const size_t chunk_size = std::min(size, kSerialChunkBytes);
        EncodeSerialBytes(source, chunk_size, context->encoded_buffer);
        esp_err_t result = parlio_tx_unit_transmit(
            context->tx_unit, context->encoded_buffer, chunk_size * 32,
            &transmit_config);
        if (result == ESP_OK) {
            result = parlio_tx_unit_wait_all_done(context->tx_unit, 250);
        }
        if (result != ESP_OK) {
            return result;
        }
        source += chunk_size;
        size -= chunk_size;
    }
    return ESP_OK;
#endif  // HI_YAKA_LCD_PINGPONG
#endif
}

#ifdef HI_YAKA_LCD_PINGPONG
bool IRAM_ATTR OnTransferDone(parlio_tx_unit_handle_t, const parlio_tx_done_event_data_t*, void* user) {
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(user), &woken);
    return woken == pdTRUE;
}
#endif

esp_err_t FinishTransaction(ExpanderLcdIo* context, esp_err_t result) {
    const esp_err_t deselect = context->expander->SetLcdControl(false, true);
    return result == ESP_OK ? deselect : result;
}

void NotifyColorDone(ExpanderLcdIo* context) {
    if (context->callbacks.on_color_trans_done != nullptr) {
        esp_lcd_panel_io_event_data_t event = {};
        context->callbacks.on_color_trans_done(
            &context->base, &event, context->callback_context);
    }
}

esp_err_t TxParam(esp_lcd_panel_io_t* io, int lcd_cmd, const void* param,
                  size_t param_size) {
    if (io == nullptr || (param_size > 0 && param == nullptr)) {
        return ESP_ERR_INVALID_ARG;
    }
    auto* context = ToContext(io);
    esp_err_t result = ESP_OK;
    bool release_failed_flush = false;
    {
        std::lock_guard<std::mutex> lock(context->mutex);
        if (lcd_cmd == LCD_CMD_CASET) {
            // ST7789 draw_bitmap starts every LVGL flush with CASET, followed
            // by RASET and a RAMWR color transaction. Remember that sequence
            // so a failed parameter transfer can release LVGL even though the
            // driver aborts before reaching TxColor.
            context->flush_pending = true;
        }

        result = context->expander->SetLcdControl(true, false);
        if (result == ESP_OK && lcd_cmd >= 0) {
            const uint8_t command = static_cast<uint8_t>(lcd_cmd);
            result = Transmit(context, &command, sizeof(command));
        }
        if (result == ESP_OK && param_size > 0) {
            result = context->expander->SetLcdControl(true, true);
            if (result == ESP_OK) {
                result = Transmit(context, param, param_size);
            }
        }
        result = FinishTransaction(context, result);
        if (result != ESP_OK && context->flush_pending) {
            context->flush_pending = false;
            release_failed_flush = true;
        }
    }
    if (release_failed_flush) {
        NotifyColorDone(context);
    }
    return result;
}

esp_err_t TxColor(esp_lcd_panel_io_t* io, int lcd_cmd, const void* color,
                  size_t color_size) {
    if (io == nullptr || (color_size > 0 && color == nullptr)) {
        return ESP_ERR_INVALID_ARG;
    }
    auto* context = ToContext(io);
    esp_err_t result = ESP_OK;
    {
        std::lock_guard<std::mutex> lock(context->mutex);
        result = context->expander->SetLcdControl(true, false);
        if (result == ESP_OK && lcd_cmd >= 0) {
            const uint8_t command = static_cast<uint8_t>(lcd_cmd);
            result = Transmit(context, &command, sizeof(command));
        }
        if (result == ESP_OK && color_size > 0) {
            result = context->expander->SetLcdControl(true, true);
            if (result == ESP_OK) {
                result = Transmit(context, color, color_size);
            }
        }
        result = FinishTransaction(context, result);
        context->flush_pending = false;
    }

    // This implementation is deliberately synchronous because CS and DC are
    // I2C-expander outputs. PARLIO provides the serial data clock without
    // consuming ESP32-C6's only user SPI controller, leaving SPI2 for TF.
    // LVGL must receive the flush-complete callback even when the underlying
    // transfer fails. Otherwise lv_refr waits forever and taskLVGL starves the
    // idle task. The return value still preserves the transport failure.
    NotifyColorDone(context);
    return result;
}

esp_err_t RxParam(esp_lcd_panel_io_t*, int, void*, size_t) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t RegisterCallbacks(esp_lcd_panel_io_t* io,
                            const esp_lcd_panel_io_callbacks_t* callbacks,
                            void* user_context) {
    if (io == nullptr || callbacks == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    auto* context = ToContext(io);
    std::lock_guard<std::mutex> lock(context->mutex);
    context->callbacks = *callbacks;
    context->callback_context = user_context;
    return ESP_OK;
}

esp_err_t DeleteIo(esp_lcd_panel_io_t* io) {
    if (io == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    auto* context = ToContext(io);
#ifdef HI_YAKA_LCD_DEFER_STREAM_DMA
    const esp_err_t drain = DrainStreamDma(context);
    if (drain != ESP_OK) return drain;
#endif
    esp_err_t result = ESP_OK;
    if (context->tx_unit != nullptr) {
        result = parlio_tx_unit_disable(context->tx_unit);
        if (result == ESP_OK) {
            result = parlio_del_tx_unit(context->tx_unit);
        }
    }
#ifndef HI_YAKA_LCD_STATIC_DMA_SCRATCH
    free(context->encoded_buffer);
#endif
    delete context;
    return result;
}

}  // namespace

esp_err_t hi_yaka_new_expander_lcd_io(HiYaKaPca9557* expander,
                                      int clock_hz,
                                      esp_lcd_panel_io_handle_t* out_io) {
    if (expander == nullptr || !expander->ready() || clock_hz <= 0 || out_io == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }

    auto* context = new (std::nothrow) ExpanderLcdIo();
    if (context == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    context->expander = expander;
#if CONFIG_HI_YAKA_LCD_GPIO_DIAGNOSTIC
    gpio_config_t gpio_setup = {};
    gpio_setup.pin_bit_mask = (1ULL << YAKA_LCD_MOSI_GPIO) | (1ULL << YAKA_LCD_SCLK_GPIO);
    gpio_setup.mode = GPIO_MODE_OUTPUT;
    gpio_setup.pull_up_en = GPIO_PULLUP_DISABLE;
    gpio_setup.pull_down_en = GPIO_PULLDOWN_DISABLE;
    gpio_setup.intr_type = GPIO_INTR_DISABLE;
    esp_err_t result = gpio_config(&gpio_setup);
    if (result == ESP_OK) {
        result = gpio_set_level(YAKA_LCD_SCLK_GPIO, 0);
    }
    if (result == ESP_OK) {
        result = gpio_set_level(YAKA_LCD_MOSI_GPIO, 0);
    }
    if (result != ESP_OK) {
        delete context;
        return result;
    }
#else
#ifdef HI_YAKA_LCD_STATIC_DMA_SCRATCH
    context->encoded_buffer = diagnostic_dma_scratch;
#else
    context->encoded_buffer = static_cast<uint8_t*>(heap_caps_aligned_alloc(
        sizeof(uint32_t), kEncodedChunkBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
    if (context->encoded_buffer == nullptr) {
        delete context;
        return ESP_ERR_NO_MEM;
    }
#endif
#endif
    context->base.rx_param = RxParam;
    context->base.tx_param = TxParam;
    context->base.tx_color = TxColor;
    context->base.del = DeleteIo;
    context->base.register_event_callbacks = RegisterCallbacks;

#if !CONFIG_HI_YAKA_LCD_GPIO_DIAGNOSTIC
    parlio_tx_unit_config_t tx_config = {};
    tx_config.clk_src = PARLIO_CLK_SRC_DEFAULT;
    tx_config.clk_in_gpio_num = GPIO_NUM_NC;
#ifdef HI_YAKA_LCD_SYNTH_CLOCK
    tx_config.output_clk_freq_hz = clock_hz * 2;
    tx_config.data_width = 2;
#else
    tx_config.output_clk_freq_hz = clock_hz;
    tx_config.data_width = 4;
#endif
    for (auto& gpio : tx_config.data_gpio_nums) {
        gpio = GPIO_NUM_NC;
    }
    tx_config.data_gpio_nums[0] = YAKA_LCD_MOSI_GPIO;
#ifdef HI_YAKA_LCD_SYNTH_CLOCK
    tx_config.data_gpio_nums[1] = YAKA_LCD_SCLK_GPIO;
    tx_config.clk_out_gpio_num = GPIO_NUM_NC;
#else
    tx_config.clk_out_gpio_num = YAKA_LCD_SCLK_GPIO;
#endif
    tx_config.valid_gpio_num = GPIO_NUM_NC;
#ifdef HI_YAKA_LCD_PINGPONG
    tx_config.trans_queue_depth = 2;
#else
    tx_config.trans_queue_depth = 1;
#endif
    tx_config.max_transfer_size = kEncodedChunkBytes;
    tx_config.dma_burst_size = 64;
    tx_config.shift_edge = PARLIO_SHIFT_EDGE_NEG;
#ifdef HI_YAKA_LCD_SYNTH_CLOCK
    tx_config.bit_pack_order = PARLIO_BIT_PACK_ORDER_LSB;
#else
    tx_config.bit_pack_order = PARLIO_BIT_PACK_ORDER_MSB;
#endif

    esp_err_t result = parlio_new_tx_unit(&tx_config, &context->tx_unit);
#ifdef HI_YAKA_LCD_PINGPONG
    if (result == ESP_OK) {
        context->encoded_buffers[0] = context->encoded_buffer;
        context->encoded_buffers[1] = pingpong_dma_scratch;
        context->free_buffers = xSemaphoreCreateCounting(2, 2);
        if (context->free_buffers == nullptr) result = ESP_ERR_NO_MEM;
    }
    if (result == ESP_OK) {
        parlio_tx_event_callbacks_t callbacks = {};
        callbacks.on_trans_done = OnTransferDone;
        result = parlio_tx_unit_register_event_callbacks(context->tx_unit, &callbacks, context->free_buffers);
    }
#endif
    if (result == ESP_OK) {
        result = parlio_tx_unit_enable(context->tx_unit);
    }
    if (result != ESP_OK) {
        if (context->tx_unit != nullptr) {
            parlio_del_tx_unit(context->tx_unit);
        }
#ifndef HI_YAKA_LCD_STATIC_DMA_SCRATCH
        free(context->encoded_buffer);
#endif
        delete context;
        return result;
    }
#endif

    *out_io = &context->base;
    return ESP_OK;
}

#ifdef HI_YAKA_LCD_STREAM_DIAGNOSTIC
esp_err_t hi_yaka_lcd_begin_pixels(esp_lcd_panel_io_handle_t io,
                                  uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
    if (!io || x0 > x1 || y0 > y1) {
        return ESP_ERR_INVALID_ARG;
    }
    auto* context = ToContext(io);
    if (context->streaming_pixels) {
        return ESP_ERR_INVALID_STATE;
    }
    const uint8_t columns[] = {uint8_t(x0 >> 8), uint8_t(x0), uint8_t(x1 >> 8), uint8_t(x1)};
    const uint8_t rows[] = {uint8_t(y0 >> 8), uint8_t(y0), uint8_t(y1 >> 8), uint8_t(y1)};
    esp_err_t result = TxParam(io, LCD_CMD_CASET, columns, sizeof(columns));
    if (result == ESP_OK) result = TxParam(io, LCD_CMD_RASET, rows, sizeof(rows));
    if (result == ESP_OK) result = context->expander->SetLcdControl(true, false);
    if (result == ESP_OK) {
        const uint8_t ramwr = LCD_CMD_RAMWR;
        result = Transmit(context, &ramwr, sizeof(ramwr));
    }
    if (result == ESP_OK) result = context->expander->SetLcdControl(true, true);
    context->flush_pending = false;
    context->streaming_pixels = result == ESP_OK;
    return result == ESP_OK ? ESP_OK : FinishTransaction(context, result);
}

esp_err_t hi_yaka_lcd_write_pixels(esp_lcd_panel_io_handle_t io, const void* pixels, size_t size) {
    if (!io || !pixels || !size) return ESP_ERR_INVALID_ARG;
    auto* context = ToContext(io);
    if (!context->streaming_pixels) return ESP_ERR_INVALID_STATE;
#if defined(HI_YAKA_LCD_PINGPONG) && !CONFIG_HI_YAKA_LCD_GPIO_DIAGNOSTIC
    const esp_err_t result = QueueBytes(context, static_cast<const uint8_t*>(pixels), size);
    if (result != ESP_OK) DrainQueue(context);
#else
    const esp_err_t result = Transmit(context, pixels, size);
#endif
    if (result == ESP_OK) return ESP_OK;
    context->streaming_pixels = false;
    return FinishTransaction(context, result);
}

#ifdef HI_YAKA_LCD_PINGPONG
esp_err_t hi_yaka_lcd_write_doubled(esp_lcd_panel_io_handle_t io, const uint16_t* row, size_t n) {
#if CONFIG_HI_YAKA_LCD_GPIO_DIAGNOSTIC
    return ESP_ERR_NOT_SUPPORTED;
#else
    const size_t line = n * 2 * sizeof(uint16_t) * kEncodedBytesPerSerialByte;      // one row of the panel, encoded
    if (!io || !row || !n || 2 * line > kEncodedChunkBytes) return ESP_ERR_INVALID_ARG;
    auto* context = ToContext(io);
    if (!context->streaming_pixels) return ESP_ERR_INVALID_STATE;
    const esp_err_t result = Queue(context, 2 * line, [&](uint8_t* to) {
        auto* out = reinterpret_cast<uint32_t*>(to);
        for (size_t i = 0; i < n; ++i, out += 4) {
            const uint32_t c = row[i], high = kDataAndClockWords[c >> 8], low = kDataAndClockWords[c & 255];
            out[0] = high; out[1] = low; out[2] = high; out[3] = low;
        }
        std::memcpy(to + line, to, line);
    });
    if (result == ESP_OK) return ESP_OK;
    DrainQueue(context);
    context->streaming_pixels = false;
    return FinishTransaction(context, result);
#endif
}
#endif

#ifdef HI_YAKA_LCD_DEFER_STREAM_DMA
esp_err_t hi_yaka_lcd_queue_pixels(esp_lcd_panel_io_handle_t io, const void* pixels, size_t size) {
    if (!io || !pixels || !size || size > kSerialChunkBytes) return ESP_ERR_INVALID_ARG;
    auto* context = ToContext(io);
    if (!context->streaming_pixels || !context->tx_unit || !context->encoded_buffer) {
        return ESP_ERR_INVALID_STATE;
    }
    const esp_err_t drain = DrainStreamDma(context);
    if (drain != ESP_OK) return drain;
    EncodeSerialBytes(static_cast<const uint8_t*>(pixels), size, context->encoded_buffer);
    parlio_transmit_config_t config{};
    const esp_err_t result = parlio_tx_unit_transmit(
        context->tx_unit, context->encoded_buffer, size * 32, &config);
    if (result == ESP_OK) context->stream_dma_pending = true;
    return result;
}
#endif

esp_err_t hi_yaka_lcd_end_pixels(esp_lcd_panel_io_handle_t io) {
    if (!io) return ESP_ERR_INVALID_ARG;
    auto* context = ToContext(io);
    if (!context->streaming_pixels) return ESP_ERR_INVALID_STATE;
#ifdef HI_YAKA_LCD_DEFER_STREAM_DMA
    const esp_err_t drain = DrainStreamDma(context);
    if (drain != ESP_OK) return drain;
#endif
    context->streaming_pixels = false;
#if defined(HI_YAKA_LCD_PINGPONG) && !CONFIG_HI_YAKA_LCD_GPIO_DIAGNOSTIC
    return FinishTransaction(context, DrainQueue(context));      // the panel is let go when the last pixel has arrived
#else
    return FinishTransaction(context, ESP_OK);
#endif
}
#endif

// Stops the PARLIO unit while the panel sleeps: an enabled unit holds a power
// management lock and keeps the chip out of light sleep.
esp_err_t hi_yaka_lcd_set_transport_enabled(esp_lcd_panel_io_handle_t io, bool enabled) {
    if (io == nullptr) return ESP_ERR_INVALID_ARG;
    ExpanderLcdIo* context = ToContext(io);
    std::lock_guard<std::mutex> guard(context->mutex);
    if (context->tx_unit == nullptr) return ESP_ERR_INVALID_STATE;
    return enabled ? parlio_tx_unit_enable(context->tx_unit) : parlio_tx_unit_disable(context->tx_unit);
}
