# ESP32-S3 core check

A first program for the ESP32-S3R8 (16 MB flash, 8 MB octal PSRAM), the controller of the YaKa v4.0 board. It checks what every later program
rests on, and drives no pin, so it can run on a third-party development board. It is separate from `firmware/`, which is built for the ESP32-C6 board.

| Check | Subject |
|---|---|
| `chip` `flash-size` `psram-size` `temperature` | Controller, memories, internal temperature |
| `ram` `psram` | Pattern tests over all free memory, transfer rate |
| `cores` | The same work on one core and on both |
| `crypto` | SHA-256, P-256 signature and its refusal when changed |
| `flash` `settings` | 1 MB erased, written, read back; settings kept over restarts |
| `light-sleep` `deep-sleep` | Sleep and wake-up by the timer |
| `rollback` `update` | An unconfirmed program is taken back; a confirmed one stays |
| `wifi-scan` `wifi-ap` `wifi-join` `ping` `dns` `clock` `https` `download` `speed` | Wi-Fi and the way to the update server of the card |
| `ble-listen` `ble-send` | Bluetooth LE |
| `together` | 20 s of both cores, PSRAM, Bluetooth LE and download at once |

Every check prints one line, `S3 <name> PASS|FAIL|SKIP <figures>`, on UART0 (115200 baud); `S3 end` closes the report. Names of networks, addresses
and passwords are not printed.

## Use

```sh
./build.sh           # ESP-IDF 6.1 container, no signing key
./flash_remote.sh    # writes the board at another machine and records the report
```

`wifi.command`, started on the machine at the board, asks for a network (2.4 GHz), stores it on the board only and runs the check again. Without it the
board uses the network of the program that was installed before, which is read from the `nvs` partition and never changed.

Read out the flash of a board before the first use: `esptool read-flash 0 0x1000000 backup.bin`. `write-flash 0 backup.bin` restores it.

## Not covered

Display, keys, audio, NFC, motion sensor, LEDs, charging and wake-up by a pin depend on the wiring of the board and need a YaKa v4.0 board.
Images are not signed.
