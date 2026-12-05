# HiYaKa board support: provenance

The files in this component are imported without functional change from the
public HiYaKa repository.

| Field | Value |
|---|---|
| Repository | https://github.com/ChatChatTech/yaka |
| Branch | `mGBA` |
| Commit | `9663d234092d55312d975814e47a290092e0138b` (release `mgba-v0.2.0-preview`) |
| Source path | `firmware/board/` |
| License | MIT (see `LICENSE` in this directory) |

Imported files: `config.h`, `hi_yaka_pca9557.{h,cc}`,
`hi_yaka_expander_lcd_io.{h,cc}`, `hi_yaka_adc.{h,cc}`.

ANet Card changes:

- build glue (`CMakeLists.txt`, `Kconfig`) reproducing the compile definitions
  of the validated mGBA v0.2.0 transport;
- `hi_yaka_expander_lcd_io.cc`: optional ping-pong encode buffers
  (`HI_YAKA_LCD_PINGPONG`) so CPU encoding overlaps PARLIO DMA, with a
  completion callback releasing each buffer;
- `hi_yaka_pca9557.cc`: optional `YAKA_PCA9557_I2C_FREQUENCY_HZ` for a faster
  expander link (CS/DC/backlight).
The pin map in `config.h` reflects the first-article board as validated by the
mGBA branch; it differs from the pre-board map on the yaka `main` branch
(LCD data/clock pins, panel size, QMI8658A address and audio MCLK/DOUT).
