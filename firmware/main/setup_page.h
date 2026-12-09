// The card side of the access-point portal (portal.h): QR codes, the
// connection status, and the prompt shown when the saved Wi-Fi does not work.
#pragma once

#include "portal.h"
#include "ui.h"

namespace setup_page {

// Pushes the portal page; the portal starts when it opens and stops when it closes.
void Open(portal::Mode mode);
bool IsOpen();
// Modal prompt: "the saved network cannot be reached; set up with a phone?"
void OfferSetup();
bool IsSetupPage(const ui::Page* page);

}  // namespace setup_page
