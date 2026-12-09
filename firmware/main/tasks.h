// The card's inbox: capture summaries, to-dos and reminders, and anything
// that went wrong, kept in NVS so they survive a restart.
#pragma once

#include <cstddef>
#include <cstdint>

namespace tasks {

enum class Status : uint8_t {
    kTodo,       // a to-do, optionally with a reminder time
    kWorking,    // the card is still on it (a capture being summarised)
    kAsk,        // an answer is needed
    kDone,       // finished, result available
    kError,      // failed; the detail says what to do
};

struct Task {
    char id[24];
    char title[72];
    char detail[160];
    Status status;
    bool unread;
    bool fired;        // the reminder has gone off
    uint32_t updated;  // Unix time, 0 when the clock was not set
    uint32_t due;      // reminder time (Unix), 0 for none
};

constexpr int kMaxTasks = 16;

void Load();
// Inserts or updates by id; returns the stored copy's index.
int Upsert(const Task& task);
bool Remove(const char* id);
void Clear();
int Count();
const Task& At(int index);       // newest first
int Find(const char* id);
void MarkRead(const char* id);
// Counts for the lock screen.
struct Summary {
    int working, ask, done_unread, todo;
    int fired;           // reminders that went off and are not yet read
    uint32_t next_due;   // earliest pending reminder, 0 for none
};
Summary Summarize();
// The entry the lock screen and the home tile lead with (an open question
// first, then a reminder that went off, new results, the next reminder, work
// in progress); -1 when there is none.
int Headline();
const char* StatusName(Status status);
const char* StatusLabel(Status status);   // label in the interface language
// Changes since the last call (UI redraw trigger).
bool TakeChanged();
void Print();

}  // namespace tasks
