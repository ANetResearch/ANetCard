// The people side of the card: messages, contacts (added by touching cards),
// requests to a friend, today's overview and the ANet network page.
#pragma once

#include <cstddef>
#include <cstdint>

#include <esp_err.h>

#include "avatar.h"
#include "store.h"
#include "ui.h"

namespace social {

// Network state shown on the ANet page and in status lines.
struct NetStatus {
    char identity[24];   // AID tail, or "" before the identity exists
    bool registered;     // accepted by the hub
    const char* path;    // "局域网直连", "ANet 中继" or "离线"
    char home[32];       // the paired Mac's name, or ""
    int calls_today;
    int calls_network;   // of which answered by network providers
};

// What the pages need from the rest of the card.
struct Env {
    uint32_t (*screen_timeout_ms)();
    void (*draw_status)(int right, int y);
    const char* (*device_id)();
    const char* (*display_name)();
    const char* (*identity)();                       // own AID, "" before it exists
    void (*net_status)(NetStatus* out);
    // Hands an outgoing message (already stored as queued) to the network.
    void (*send)(const store::Message& message);
    // A contact was added or removed: update the inbound allow list and the Mac.
    void (*contact_changed)(const store::Contact& contact, bool added);
    // Plays a voice clip file (mu-law 16 kHz); returns false when busy.
    bool (*play_clip)(const char* path);
    // Starts in-person pairing (both cards on the same network).
    void (*start_pairing)();
    // The card's own avatar as its text code ("a1-…").
    const char* (*avatar_code)();
    // A contact was just added in person: the celebration.
    void (*celebrate)(const store::Contact& contact);
};

void Init(const Env& env);

ui::Page* MessagesPage();
ui::Page* ContactsPage();
ui::Page* TodayPage();
ui::Page* NetworkPage();
ui::Page* TapToAdd();   // Friends → Add → Tap
// Adds the card of an identity line ("anet-card:1;aid=…") as a friend, with
// its direct link from the last exchange; pops the top page and celebrates.
bool AddFromLine(const char* line);
// The same for a card met in passing (passing.h), with the link agreed there; no page is popped.
bool AddPassing(const char* line, const uint8_t mac[6], const uint8_t key[32], uint8_t channel);
// What this card says of itself: the display name and avatar, and the whole identity line.
void Me(char* name, size_t size, avatar::Code* code);
void MyLine(char* out, size_t size);
bool IsSocialPage(const ui::Page* page);

// When the top page is a conversation or a contact: the peer that holding A
// records a voice message for. On a question that may be answered by voice
// (ANet Inbox feature question.voice): the agent, with the question's id in
// `reply`. Returns false on other pages.
bool VoiceTarget(const ui::Page* top, char* aid, size_t size, char* reply = nullptr, size_t reply_size = 0);
// A voice message has been recorded to `path` (store::VoicePath of `id`).
// A recorded voice message waits for its transcript (a few seconds): its
// chat shows it until VoiceRecorded. With `reply` (a question's id), the
// transcript is the answer to that question and goes as text; the clip is
// not kept.
void VoicePending(const char* aid, uint32_t ms, const char* reply = nullptr);
void VoiceRecorded(const char* aid, const char* id, uint32_t ms, const char* transcript, const char* reply = nullptr);
// Tests: answers the question on screen with `text` as if it were spoken.
bool AnswerSpoken(const char* text);

// Incoming traffic from the network layer.
// false when the store could not take the message (memory): nothing was
// written, and the caller offers it again later.
bool Received(const store::Message& message);
void Receipt(const char* peer, const char* id, store::State state);
// An Inbox's verdict on this card's answer `id` to a request: accepted, or
// refused for `reason` (contract 1.0: closed, expired, needs_hold, ...), with
// the option that settled it when known (-1 otherwise).
void Verdict(const char* peer, const char* id, bool accepted, int choice, const char* reason);
// This card's answer to the request `ask_id` could not be sent: the request
// is open again.
void AnswerFailed(const char* peer, const char* ask_id);
// Shows the request `id` of `aid` for a decision ("<id> <aid>"; UI task).
void Decide(const char* args);

// Quick phrases (synced from the Mac; four defaults).
int QuickCount();
// Whether the quick replies were set (from the Mac) rather than built in.
bool QuickCustom();
const char* QuickAt(int index);
void SetQuick(const char* const* phrases, int count);

// Queues a text message to a contact (console and tests).
bool SendText(const char* aid, const char* text);

// Opens the conversation with `aid` (from a notification).
void OpenConversation(const char* aid);

// A new message id: card id, time and a counter.
void NewId(char* out, size_t size);

}  // namespace social
