// The people side of the card: messages, contacts (added by touching cards),
// requests to a friend, today's overview and the ANet network page.
#pragma once

#include <cstddef>
#include <cstdint>

#include <esp_err.h>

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
};

void Init(const Env& env);

ui::Page* MessagesPage();
ui::Page* ContactsPage();
ui::Page* TodayPage();
ui::Page* NetworkPage();
bool IsSocialPage(const ui::Page* page);

// When the top page is a conversation or a contact: the peer that holding A
// records a voice message for. Returns false on other pages.
bool VoiceTarget(const ui::Page* top, char* aid, size_t size);
// A voice message has been recorded to `path` (store::VoicePath of `id`).
void VoiceRecorded(const char* aid, const char* id, uint32_t ms, const char* transcript);

// Incoming traffic from the network layer.
void Received(const store::Message& message);
void Receipt(const char* peer, const char* id, store::State state);

// Quick phrases (synced from the Mac; four defaults).
int QuickCount();
const char* QuickAt(int index);
void SetQuick(const char* const* phrases, int count);

// Queues a text message to a contact (console and tests).
bool SendText(const char* aid, const char* text);

// Opens the conversation with `aid` (from a notification).
void OpenConversation(const char* aid);

// A new message id: card id, time and a counter.
void NewId(char* out, size_t size);

}  // namespace social
