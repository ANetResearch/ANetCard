// The page that takes the memory of another card over: its TF card is in the slot, its recovery code is entered here.
#pragma once

#include "ui.h"

namespace mind {

enum class Moved : uint8_t { kDone, kCode, kNoCard, kNoFolder, kOther, kFailed };
Moved Adopt(const char* code);            // mind.cc
bool OwnTf();                             // this card has a TF card of its own already: what is only there does not come along
ui::Page* MovePage();

}  // namespace mind
