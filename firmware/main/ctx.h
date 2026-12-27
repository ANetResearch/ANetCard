// The context server on the card: its pages ("Computers and tools", the question to the owner), the cable, the network. What is said and allowed: ctx_core.h.
#pragma once

#include "ctx_core.h"
#include "ui.h"

namespace ctx {

void Start();                                // after NVS, the network and mind::Init
void Line(const char* text);                 // what follows "@C" on the cable
void Ask();                                  // UI task: shows the question that waits
void Console(const char* args);              // "ctx": state, times and memory; in a bench image also "ctx lan on|off", "ctx direct on|off", "ctx code"
bool OnNet();                                // computers may ask in the network the card is in now
ui::Page* Page();
bool IsPage(const ui::Page* page);
bool Secret();                               // a page with a code, a token or a memory is somewhere on the stack: no picture of it over the cable

}  // namespace ctx
