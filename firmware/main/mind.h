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

// The lines a model is asked for when it reads a transcript, to be put behind its instructions, and the reader of its answer:
//   KEEP: kind | open or private | text | why
const char* KeepRules();
int Keep(const char* answer, const char* source);        // number of new or better memories
// One memory by the owner's own word (a voice note).
bool Note(Kind kind, const char* text, const char* why, const char* source);
// What the card knows about a question, as lines for the assistant's instructions; sealed memories never. "" when nothing fits.
void Recall(const char* question, char* out, size_t size);

// The TF card is mounted: the sealed file is copied there if it changed (ANET/MIND.BAK).
void Backup();

// A line "@M {…}" from the cable. Answers are lines "@M {…}".
void Line(const char* json);
void Console(const char* args);    // "mind", "mind list|find <text>|add <text>|forget <id>|tidy|learn on|off|code|restore <code>|page"

ui::Page* Page();
bool IsMindPage(const ui::Page* page);
void Ask();                        // UI task: shows the question of a tool to the owner

// The next key comes from the serial console. A computer can press keys there, so such a press never counts as consent.
void NotByHand();
// False for a page with memories on it: no picture of it goes over the cable (test builds excepted).
bool MayShow(const ui::Page* page);

}  // namespace mind
