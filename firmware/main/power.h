// Screen and power policy for the product firmware.
//
//   on   the panel shows the UI; CPU at full speed, light sleep blocked.
//   off  panel asleep and dark, PARLIO stopped, keys scanned every 30 ms,
//        accelerometer alone at its 21 Hz low-power rate and read every
//        100 ms for a pick-up, Wi-Fi in modem sleep; the chip light-sleeps
//        between those events.
//
// The screen turns off after the top page's idle timeout. It turns on for a
// key, a pick-up (motion), a notification or a console command. While the
// card is in a pocket, repeated pick-ups that are never followed by a key
// press suspend motion wake for a few minutes.
//
// Side keys in the product UI: PWR A locks (screen off) or wakes; holding
// PWR B for 0.8 s starts or ends a silent capture without touching the screen.
#pragma once

#include <cstdint>

#include "hw.h"

namespace power {

enum class Reason { kBoot, kKey, kMotion, kNotify, kConsole, kTalk };

struct Callbacks {
    // Before the screen turns off (UI task): show the lock page.
    void (*on_sleep)();
    // After the panel is awake, before the first frame (UI task).
    void (*on_wake)(Reason reason);
    // Every key event outside the hardware check, before the pages
    // (UI task); true when consumed. screen_on is false while the panel is
    // dark; keys it does not consume wake the screen.
    bool (*on_key)(const hw::KeyEvent& event, bool screen_on);
    // Every UI loop iteration, screen on or off (UI task).
    void (*on_tick)(int64_t now);
};

void Init(const Callbacks& callbacks);
bool ScreenOn();
// Thread safe.
void RequestWake(Reason reason);
void RequestSleep();
// Prevents the idle timeout (a conversation, a capture in the foreground).
void KeepAwake(const char* owner, bool keep);
// Hardware-check pages keep their own key meaning (PWR A = OK, PWR B = Back).
void SetDiagnostics(bool active);
// Restarts the idle timeout (activity the key path does not see).
void Touch();
// The console saw input: keep the UART awake for a while (any task).
void ConsoleActivity();
// "HC power ..." summary and the power-management lock table.
void PrintStats();
int64_t OnMicros();       // total screen-on time since boot
uint32_t WakeCount();     // screen wakes since boot, all reasons
const char* ReasonName(Reason reason);

}  // namespace power
