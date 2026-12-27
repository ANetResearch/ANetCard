// ANet Card hardware layer: HiYaKa ESP32-C6, YaKa v4.0 (ESP32-S3) and the ESP32-S3 development board (board_*.cc).
//
// Every driver returns esp_err_t and degrades independently: a missing or
// failing module never blocks the others, so the hardware check can report it.
#pragma once

#include <cstddef>
#include <cstdint>

#include <driver/i2c_master.h>
#include <esp_err.h>

namespace hw {

// ---------------------------------------------------------------- board ----
// I2C bus, PCA9557 safe state, amplifier safe state. Call first.
esp_err_t BoardInit();
// Deep sleep (standby.h): LEDs, amplifier, codecs, motion sensor and panel
// off; the pins that would float are held at their idle level.
void PrepareDeepSleep();
// First thing after a wake from deep sleep: the held pins return to the drivers.
void ReleaseDeepSleepHolds();
i2c_master_bus_handle_t I2cBus();
// The level of the console UART's RX line: the USB serial bridge holds it high
// while it is powered. Whether it falls on battery depends on how the bridge is
// supplied; measured before it is relied on (see the power console line).
bool UartRxHigh();
// Bus lock: every driver takes it around a transaction; NFC holds it for a session.
bool I2cLock(uint32_t timeout_ms);
void I2cUnlock();
void I2cNfcSession(bool active);   // set by the NFC module while it holds the bus
bool I2cNfcActive();
bool I2cPresent(uint8_t address);
// Drivers report each transaction result: after a few timeouts in a row the
// bus is reset (nine clocks and a stop), which frees a device that holds SDA.
void I2cResult(esp_err_t result);
uint32_t I2cRecoveries();
esp_err_t I2cReadRegister(uint8_t address, uint8_t reg, uint8_t* value);

struct I2cDevice {
    const char* name;
    uint8_t address;
    bool present;
};
// Probes the five fixed devices; returns the number present.
int ProbeI2cDevices(I2cDevice out[5]);

// Motor: bounded ERM pulse (hardware limit 120 ms per pulse).
esp_err_t MotorPulse(uint32_t milliseconds);
// Direct drive for the haptic link's modulation; the caller keeps every
// on-period inside the 120 ms limit.
esp_err_t MotorDrive(bool on);

// Battery: ADC pin millivolts and derived cell voltage (divider ratio 2/3).
esp_err_t BatteryRead(int* adc_mv, int* battery_mv);
int BatteryPercentEstimate(int battery_mv);

// ---------------------------------------------------------------- input ----
enum Key : uint32_t {
    kKeyPwrA = 1u << 0,
    kKeyPwrB = 1u << 1,
    kKeyActB = 1u << 2,
    kKeyActA = 1u << 3,
    kKeyRight = 1u << 4,
    kKeyLeft = 1u << 5,
    kKeyUp = 1u << 6,
    kKeyDown = 1u << 7,
    kKeyAll = 0xffu,
};
struct KeyEvent {
    uint32_t key;       // exactly one Key bit
    bool pressed;       // false on release
    uint32_t held_ms;   // on release: how long the key was held
    bool injected;      // true for presses simulated over the serial console
};
esp_err_t InputInit();
// Waits up to timeout_ms for an event; returns false on timeout.
bool InputNextEvent(KeyEvent* event, uint32_t timeout_ms);
uint32_t InputKeysDown();
int InputDpadMillivolts();
void InputInject(uint32_t key);        // simulated press+release (serial console)
void InputSimulate(uint32_t key);      // a short press as if by hand: goes through the gestures
void InputSimulateEdge(uint32_t key, bool pressed, uint32_t held_ms);   // one edge, through the gestures
const char* KeyName(uint32_t key);
void InputFlush();
// Called from the key scan after every event (wakes the UI task).
using InputHook = void (*)();
void InputSetHook(InputHook hook);
// Key scan period: 5 ms while the screen is on, slower in standby.
esp_err_t InputSetPollPeriod(uint32_t period_us);
// Logical key layout: when set, PWR A and A, and PWR B and B, exchange roles
// (the product shell); the hardware check reads the keys as labelled.
void InputSetSwap(bool swap);
bool InputSwapped();

// The volume wheel (YaKa v4.0): notches since the last call, and whether it is pressed.
int WheelTake();
bool WheelPressed();

// -------------------------------------------------------------- display ----
constexpr int kScreenWidth = 320;
constexpr int kScreenHeight = 172;
esp_err_t DisplayInit();
// Writes a window of big-endian RGB565 pixels (w*h*2 bytes, row-major).
esp_err_t DisplayWrite(int x, int y, int w, int h, const void* pixels_be);
// Streams one window in several chunks: Begin, Stream (repeat), End. The
// expander-driven CS/DC lines change only once per window.
esp_err_t DisplayBegin(int x, int y, int w, int h);
esp_err_t DisplayStream(const void* pixels_be, size_t bytes);
esp_err_t DisplayEnd();
#if CONFIG_IDF_TARGET_ESP32C6
// Between Begin and End: a row of n pixels, each two by two (two rows of the window). Returns while it is still on its way.
esp_err_t DisplayDoubled(const uint16_t* row, int n);
#endif
// The S3 boards: the pixels are written straight into the memory they are sent from. Between Begin and End, room for kDisplayRoom bytes
// (nullptr: the panel does not answer), then as many of them as were filled.
constexpr size_t kDisplayRoom = 320 * 16 * 2;
void* DisplayRoom();
esp_err_t DisplayRoomSend(size_t bytes);
esp_err_t DisplayBacklight(bool on);
// Panel sleep: backlight off, display off, SLPIN, PARLIO transport disabled.
// Waking reverses it; the backlight stays off until the caller turns it on
// after the first frame.
esp_err_t DisplaySleep(bool sleep);

// ----------------------------------------------------------------- leds ----
esp_err_t LedsInit();
// Status RGB (single LED on GPIO8). Channels are capped for current limits.
esp_err_t LedStatus(uint8_t r, uint8_t g, uint8_t b);
// Five-LED chain on GPIO21. rgb points to 5*3 bytes in R,G,B order.
esp_err_t LedArray(const uint8_t* rgb);
esp_err_t LedsOff();
constexpr uint8_t kLedChannelLimit = 8;

// ---------------------------------------------------------------- audio ----
constexpr int kAudioSampleRate = 16000;
esp_err_t AudioInit();
bool AudioReady();
// Plays interleaved stereo frames; blocks until queued. PA is switched on
// only around playback.
esp_err_t AudioPlayTone(float frequency_hz, uint32_t duration_ms, float amplitude);
esp_err_t AudioPlayMono(const int16_t* samples, size_t count, int gain_shift);
// Records mono (left+right mix) into samples; level_cb receives per-50 ms
// peak dBFS of the left and right inputs.
using LevelCallback = void (*)(float left_dbfs, float right_dbfs, void* context);
esp_err_t AudioRecord(int16_t* samples, size_t count, LevelCallback level_cb, void* context,
                      float* left_peak_dbfs, float* right_peak_dbfs);
esp_err_t AudioChipIds(uint8_t es8311[2], uint8_t es7210[2]);
// Stops (or restarts) I2S and both codecs between uses. Running I2S DMA keeps
// the chip out of light sleep.
esp_err_t AudioPower(bool on);
// How often the I2S channels were created (they are released 10 s after power-off).
uint32_t AudioChannelOpens();
// How long the channels stay after power-off (memmode; at least a few seconds).
void AudioSetReleaseDelayMs(uint32_t ms);
// While something large runs (a cartridge) the channels stay, with the sound off too: later there may be no internal memory for them any more.
esp_err_t AudioHold(bool on);
esp_err_t AudioInput();      // power with the microphones, also while a game holds the sound
bool AudioPowered();
// Switches I2S and both codecs to another sample rate (16000 or 48000); the
// streaming functions keep their 240-frame blocks at any rate.
esp_err_t AudioSetRate(uint32_t rate);
uint32_t AudioRate();
// AudioRecordStream: -1 (default) mixes both microphones, 0 or 1 takes one.
void AudioRecordChannel(int channel);
// Streams mono (left+right mix) 16 kHz blocks of 240 samples to `block`
// until it returns false. Level of each block is in peak dBFS.
using BlockCallback = bool (*)(const int16_t* samples, size_t count, float peak_dbfs, void* context);
esp_err_t AudioRecordStream(BlockCallback block, void* context);
// Streaming playback of mono 16 kHz samples (blocks while the DMA queue is
// full); AudioPlayStop drains the queue and switches the amplifier off.
esp_err_t AudioPlayStream(const int16_t* samples, size_t count);
esp_err_t AudioPlayStop();
// Speaker volume as DAC attenuation in dB (0 = full scale); kept across power cycles of the codec.
esp_err_t AudioSetVolume(float db);
float AudioVolume();
// I2S transmit underflows since boot (the DMA ran out of samples).
uint32_t AudioUnderruns();
// Stress workload: continuous full-duplex streaming (soft melody out, both
// microphones in) on its own task. DMA underruns and overruns are counted
// from the I2S driver events.
struct AudioStressReport {
    uint32_t blocks_out;
    uint32_t blocks_in;
    uint32_t tx_underruns;
    uint32_t rx_overruns;
    uint32_t max_gap_us;     // longest interval between two block writes
    float mic_peak_dbfs;
};
esp_err_t AudioStressStart(int priority);
esp_err_t AudioStressStop(AudioStressReport* report);

// ------------------------------------------------------------------ imu ----
struct ImuSample {
    float ax, ay, az;      // g
    float gx, gy, gz;      // degrees per second
    float temperature_c;
};
// Device frame used by ImuRead: +X toward the right edge of the screen (as
// seen in landscape), +Y toward its top edge, +Z out of the screen.
// map[i] is the sensor axis feeding device axis i: +/-1, +/-2, +/-3.
struct ImuCalibration {
    int8_t map[3];
    float gyro_bias[3];   // degrees per second, sensor frame
    float accel_scale;
    bool valid;           // false until the two-step calibration has been run
};
esp_err_t ImuInit(uint8_t* who_am_i, uint8_t* revision);
// Device frame, gyro bias removed.
esp_err_t ImuRead(ImuSample* sample);
// Sensor frame, uncorrected.
esp_err_t ImuReadRaw(ImuSample* sample);
// Applies the calibration to a raw sample.
void ImuCorrect(const ImuSample& raw, ImuSample* sample);
void ImuSetCalibration(const ImuCalibration& calibration);
ImuCalibration ImuGetCalibration();
// Vibration capture: accelerometer at ~1 kHz ODR, read with a short burst.
esp_err_t ImuFastMode(bool enable);
// Standby: accelerometer only at the 21 Hz low-power rate, gyroscope off.
esp_err_t ImuLowPowerMode(bool enable);
// All sensors off (deep sleep).
esp_err_t ImuSuspend();
esp_err_t ImuReadAccel(float* ax, float* ay, float* az);

// -------------------------------------------------------------- storage ----
struct StorageReport {
    char name[8];
    uint64_t capacity_bytes;
    uint64_t free_bytes;
    uint32_t test_bytes;
    uint32_t write_kbps;
    uint32_t read_kbps;
    bool verified;
};
esp_err_t StorageCheck(StorageReport* report);
// Reference-counted mount of the card at /sdcard (FAT, SDSPI 20 MHz).
constexpr char kStorageRoot[] = "/sdcard";
esp_err_t StorageMount();
void StorageUnmount();
// Prints the card's first sector (partition types) when it will not mount.
void StorageProbe();
// Whether a usable card was in the slot at the last mount (a mount that ran
// out of memory does not count).
enum class CardState : int8_t { kUnknown = -1, kAbsent = 0, kPresent = 1 };
CardState StorageCardState();

// ------------------------------------------------------------------ net ----
struct WifiAp {
    char ssid[33];
    int8_t rssi;
    uint8_t channel;
    bool secure;
};
struct HubReport {
    int http_status;
    uint32_t elapsed_ms;
    char body[96];
};
// NVS (idempotent). NetInit calls it as well.
esp_err_t NvsInit();
esp_err_t NetInit();
esp_err_t NetScan(WifiAp* aps, int capacity, int* count);
bool NetHasCredentials();
// Up to kMaxNetworks saved networks; setting an SSID again replaces its password.
constexpr int kMaxNetworks = 4;
esp_err_t NetSetCredentials(const char* ssid, const char* password);
esp_err_t NetClearCredentials();
// Saved SSIDs (no passwords), returns the count.
int NetSavedNetworks(char ssids[][33], int capacity);
// Keeps the station connected in the background: picks the strongest saved
// network, reconnects after a loss, and enables modem power save.
esp_err_t NetAutoConnect(bool enable);
// No network is joined by itself while something needs an even beat, a game on the ESP32-C6: the key of a WPA network takes 0.3 s of the
// Wi-Fi task, which stands above the sound. A connection that is there stays; afterwards joining goes on at once.
void NetHold(bool hold);
// Current SSID and RSSI when connected.
bool NetLink(char* ssid, size_t ssid_len, int* rssi);
// Wall clock: SNTP after the first connection, kept by the RTC afterwards.
bool TimeValid();
esp_err_t NetConnect(uint32_t timeout_ms, char* ip, size_t ip_len);
bool NetConnected();
esp_err_t NetHubCheck(HubReport* report);
// The station's IPv4 address when connected.
bool NetIp(char* out, size_t len);
// Forgets one saved network.
esp_err_t NetForget(const char* ssid);
// Joins `ssid` now with `password` (auto-connect pauses meanwhile). On success
// the network is saved. *reason on failure: "wrong_password", "not_found" or
// "timeout".
esp_err_t NetJoin(const char* ssid, const char* password, uint32_t timeout_ms, const char** reason,
                  bool remember = true);
// Leaves the current network and lets auto-connect pick a saved one (after a
// test join with remember = false).
void NetReturnToSaved();
// Setup access point next to the station (AP+STA, WPA2). Its address is
// 7.7.7.7 (short to type; the network has no upstream, so nothing is shadowed).
constexpr uint8_t kApIp[4] = {7, 7, 7, 7};
constexpr char kApHost[] = "7.7.7.7";
// captive_uri: DHCP option 114 (RFC 8910) so phones open the page at once;
// nullptr for none. The AP follows the station's channel.
esp_err_t NetApStart(const char* ssid, const char* password, const char* captive_uri);
esp_err_t NetApStop();
bool NetApActive();
int NetApStations();

}  // namespace hw
