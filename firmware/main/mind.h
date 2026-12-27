// The owner's memory on the card ("记忆 / Memory"): what is worth keeping from recordings, notes and talks with the assistant, sealed on the card's own
// flash (mind_core.h), used for the card's own answers, and handed to a computer or an AI tool only when the owner says so on the card.
// docs/context.rst: idea, rules, format and protocol.
#pragma once

#include <cstddef>
#include <cstdint>

#include "mind_core.h"
#include "ui.h"

namespace mind {

void Init();                       // after NVS and the store
bool Learning();                   // "keep by itself" is on
void SetLearning(bool on);
Vault::Stats GetStats();

// What a model found worth keeping in a transcript (mind_keep.h).
int Keep(const char* answer, const char* source);        // number of new or better memories
// One memory by the owner's own word (a voice note).
bool Note(Kind kind, const char* text, const char* why, const char* source);
// What the card knows about a question, as lines for the assistant's instructions; sealed memories never. "" when nothing fits.
void Recall(const char* question, char* out, size_t size);

// The TF card is mounted: the sealed file is copied there if it changed (ANET/MIND.BAK).
void Settle();                     // after new memories, in the task that brought them: work on the index of the TF card
void Yield(bool to);               // a game takes the memory of the chip: the TF card is let go and not taken again until it ends; the newest part answers
bool OnTf();                                       // the TF card is in use for the memory: the network fetch waits (anode.cc)
void Rest(bool now = false);                       // lets the TF card go when nobody asks

// For the context server (ctx.cc): the open vault for one piece of work; Return() after each Borrow() that gave one.
Vault* Borrow();
void Return();
void Changed();
void Console(const char* args);    // "mind", "mind list|find <text>|add <text>|forget <id>|tidy|learn on|off|code|restore <code>|page"

ui::Page* Page();
bool IsMindPage(const ui::Page* page);

// The next key comes from the serial console. A computer can press keys there, so such a press never counts as consent.
void NotByHand();
bool ByHand();                     // no key came from there within the last two seconds
bool TestImage();                  // a bench image, where such keys count
// False for a page with memories on it: no picture of it goes over the cable (test builds excepted).
bool MayShow(const ui::Page* page);

}  // namespace mind
