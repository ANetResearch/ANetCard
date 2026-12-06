// Battery log for standby measurements: one sample an hour (and one a minute
// after boot), kept in NVS across resets, so a card can run unplugged for a
// week and be read afterwards over the console ("battlog").
#pragma once

namespace battlog {

void Start();
void Poll();   // one sample per hour, from the UI loop
void Print();          // HC battlog lines, oldest first
void Clear();

}  // namespace battlog
