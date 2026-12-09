// Recordings on the card: the list (newest first, with the analysis state),
// a detail page with the summary and to-dos in large type, and the way to the
// phone (the portal in files mode).
#pragma once

#include "ui.h"

namespace rec_page {

ui::Page* List();
bool IsRecPage(const ui::Page* page);

}  // namespace rec_page
