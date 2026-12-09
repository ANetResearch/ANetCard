// Standby levels (0.6; docs/standby.rst).
//
//   standard    the screen turns off, the chip light-sleeps and Wi-Fi stays in
//               modem sleep: messages arrive at once (the behaviour before).
//   long        once the screen has been off for a minute and nothing is
//               running, the chip deep-sleeps; it wakes every 30 minutes in
//               the dark, fetches messages and sleeps again.
//   ultra-long  deep sleep with no network at all until the card is woken.
//
// At every level alarms and reminders ring on time: the card wakes in the
// dark 90 s before one is due (time to start and to set the clock from the
// network), and rings at the minute. Key B wakes the card from deep sleep (it
// is the only key on a low-power pin); the card starts in about two seconds.
#pragma once

#include <cstdint>

namespace standby {

enum class Level : uint8_t { kStandard, kLong, kUltra };
enum class Boot : uint8_t { kPowerOn, kKey, kAlarm, kCheck };

// First thing in app_main: reads why the chip started and releases the pins
// held through deep sleep.
void Init();
// After NVS: the chosen level.
void Load();
Boot BootReason();
// A timed wake: no screen, lights or sounds until an alarm rings or the user
// wakes the card.
bool Dark();
Level Get();
void Set(Level level);
const char* Name(Level level);   // in the interface language
// UI loop, screen on and off.
void Tick(int64_t now_us);
// The screen turned on (power's on_wake).
void Woken();
// Hub cycles may start (not during a dark wake at the ultra-long level).
bool NetworkAllowed();
// Console: "standby", "standby now", "standby level <0|1|2>".
void PrintStatus();
void SleepNow();
// Tests: the next deep sleep at the long level checks after this many seconds.
void TestPeriod(uint32_t seconds);

}  // namespace standby
