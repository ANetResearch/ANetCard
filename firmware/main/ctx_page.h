// Between the pages of the context server (ctx_page.cc) and the device (ctx.cc). A computer draws the same pages with its own half: tools/context/pages.
#pragma once

#include "ctx_core.h"

namespace ctx {

constexpr uint16_t kPort = 7377;

bool Here(char ssid[33]);                    // the network the card is in
bool Allowed();                              // computers may ask in it
void AllowHere(bool on);
void Settle();                               // opens or closes the server after a change of the settings
void PagesChanged();                         // any task: what the pages show has changed

}  // namespace ctx
