// The card's own storage on internal flash (/store, FAT with wear levelling):
// contacts, conversations and voice clips. Recordings still go to the TF card.
#pragma once

#include <cstddef>
#include <cstdint>

#include <esp_err.h>

namespace store {

esp_err_t Init();   // formats /store on first use; afterwards it mounts on demand
bool Ready();
bool Mounted();
// Lists the node's task-record slots (diagnostics).
void PrintRing();
// Mounts since boot and the time they took (diagnostics).
void MountStats(uint32_t* count, uint32_t* total_ms);
// Unmounts now unless a voice clip holds it (before a TLS handshake: the
// mount's buffers are about 8 KB). The next access mounts it again.
void Release();
// Keeps the volume mounted while a voice clip is written or played.
void Pin(bool hold);
void Usage(uint32_t* used_kb, uint32_t* total_kb);

// ---------------------------------------------------------------- contacts
constexpr int kMaxContacts = 32;
struct Contact {
    char aid[72];        // the other card's ANet identity
    char name[32];       // display name, UTF-8
    char card[8];        // card number, e.g. "AA74"
    uint32_t added;      // Unix seconds
    uint32_t last_at;    // time of the latest message, 0 when none
    char last[52];       // preview of the latest message
    uint16_t unread;
    uint8_t flags;       // bit 0: confirmed by both sides
    uint8_t reserved;
};

int ContactCount();
bool ContactAt(int index, Contact* out);   // most recent conversation first
int FindContact(const char* aid);          // index, or -1
esp_err_t SaveContact(const Contact& contact);   // adds or updates by aid
esp_err_t RemoveContact(const char* aid);  // also removes the conversation
int UnreadTotal();
bool TakeChanged();                         // contacts or messages changed since the last call

// ---------------------------------------------------------------- messages
enum class Dir : uint8_t { kIn, kOut };
enum class Kind : uint8_t { kText, kVoice, kQuick, kTaskRequest, kTaskAnswer, kNotice };
enum class State : uint8_t { kQueued, kSent, kDelivered, kRead, kFailed, kReceived, kOpened };

struct Message {
    char id[24];
    char ref[24];        // the request an answer closes, or the message a receipt is for
    char peer[72];       // contact aid
    uint32_t at;         // Unix seconds
    Dir dir;
    Kind kind;
    State state;
    uint8_t attempts;
    uint16_t voice_ms;   // length of the clip for kVoice
    uint16_t reserved;
    char text[192];      // text, transcript, or the request/answer
};

// Appends to the peer's conversation and updates the contact's preview and
// unread count (incoming only).
esp_err_t Append(const Message& message);
// The newest `max` messages of a conversation, oldest first; returns the count.
int Recent(const char* peer, Message* out, int max);
int MessageCount(const char* peer);
esp_err_t SetState(const char* peer, const char* id, State state);
void MarkRead(const char* peer);
// Outgoing messages still waiting to be delivered (queued or sent without receipt), oldest first.
int Pending(Message* out, int max);

// Voice clips: mu-law, 16 kHz, mono, one file per message id.
void VoicePath(const char* id, char* out, size_t size);

// Small records of the ANet node (identity, keys, peers, tasks), under
// /store/a. Task records ("al.t.*") go to a ring of kTaskSlots slots: the
// oldest is reused, since a task matters only while it is open.
constexpr int kTaskSlots = 64;
int BlobGet(const char* key, uint8_t* buf, size_t cap);   // stored length, or -1
bool BlobSet(const char* key, const uint8_t* data, size_t n);
bool BlobErase(const char* key);
void BlobWipe();   // forgets the node's identity and state

// Removes conversations older than `days` (default retention: 30 days).
void Prune(uint32_t now, int days = 30);

}  // namespace store
