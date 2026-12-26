#ifndef HI_YAKA_EXPANDER_LCD_IO_H_
#define HI_YAKA_EXPANDER_LCD_IO_H_

#include "hi_yaka_pca9557.h"

#include <esp_lcd_panel_io.h>

esp_err_t hi_yaka_new_expander_lcd_io(HiYaKaPca9557* expander,
                                      int clock_hz,
                                      esp_lcd_panel_io_handle_t* out_io);

// Disables or re-enables the PARLIO transport (panel asleep or awake).
esp_err_t hi_yaka_lcd_set_transport_enabled(esp_lcd_panel_io_handle_t io, bool enabled);

#ifdef HI_YAKA_LCD_STREAM_DIAGNOSTIC
// Exclusive diagnostic stream. Coordinates are inclusive controller addresses.
esp_err_t hi_yaka_lcd_begin_pixels(esp_lcd_panel_io_handle_t io,
                                  uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1);
// ANet Card: returns when the last piece is encoded, not when it has arrived; hi_yaka_lcd_end_pixels waits for that.
esp_err_t hi_yaka_lcd_write_pixels(esp_lcd_panel_io_handle_t io, const void* pixels, size_t size);
#ifdef HI_YAKA_LCD_PINGPONG
// ANet Card: a row of n pixels (RGB565, as the processor keeps them), each of them two by two: 2 n pixels in each of two rows of the window. n: 200 at most.
esp_err_t hi_yaka_lcd_write_doubled(esp_lcd_panel_io_handle_t io, const uint16_t* row, size_t n);
#endif
#ifdef HI_YAKA_LCD_DEFER_STREAM_DMA
// Queue one encoded batch. The driver owns DMA staging until the next write or stream close.
esp_err_t hi_yaka_lcd_queue_pixels(esp_lcd_panel_io_handle_t io, const void* pixels, size_t size);
#endif
esp_err_t hi_yaka_lcd_end_pixels(esp_lcd_panel_io_handle_t io);
#endif

#endif  // HI_YAKA_EXPANDER_LCD_IO_H_
