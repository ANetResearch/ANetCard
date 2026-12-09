// Alarms.
//
// Two kinds ring the same page:
//   alarm clocks  set on the card (home, ALARM): a time, the days it repeats
//                 on (none: once), on or off; kept in NVS (alarm/clocks).
//   voice alarms  inbox entries whose id starts with 'A' ("明天七点叫我"),
//                 and reminders (inbox entries with a due time).
// The ringing page shows the time; vibration in triplets, a chime from the
// speaker and the light bar, until the user stops it, snoozes it (five
// minutes) or two minutes pass. Standby (standby.h) wakes the card for the
// next one: NextDue().
#pragma once

#include <cstdint>

#include "tasks.h"
#include "ui.h"

namespace alarms {

bool IsAlarm(const tasks::Task& task);
// UI task: shows the ringing page.
void Ring(const tasks::Task& task);
bool Ringing();
bool IsAlarmPage(const ui::Page* page);

// Alarm clocks.
struct Clock {
    uint8_t hour;
    uint8_t minute;
    uint8_t days;   // bit 0 Monday ... bit 6 Sunday; 0: once
    bool on;
};
constexpr int kMaxClocks = 8;
void Load();
int ClockCount();
Clock ClockAt(int index);
// UI loop (screen on and off): rings an alarm clock that falls due.
void Tick();
// The next alarm clock, snooze, voice alarm or reminder after now (Unix
// seconds), 0 for none; one already due counts as now.
uint32_t NextDue(uint32_t now);
// The next alarm clock as "07:00" ("" for none).
void NextClockText(char* out, size_t size);
// Home: the alarm clocks.
ui::Page* ListPage();
// Console: "alarm list", "alarm add 07:30 [days]", "alarm del <i>".
void Console(const char* args);

}  // namespace alarms
