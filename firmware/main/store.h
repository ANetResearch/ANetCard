// The card's own storage on internal flash (/store, FAT with wear levelling):
// contacts, conversations and voice clips. Recordings still go to the TF card.
#pragma once

#include <cstddef>
#include <cstdint>

#include <esp_err.h>

namespace store {

esp_err_t Init();   // formats /store on first use; afterwards it mounts on demand
bool Ready();
// How long the volume stays mounted after its last use (memmode).
void SetIdleMs(uint32_t ms);
bool Mounted();
// Lists the node's task-record slots (diagnostics).
void PrintRing();
// Mounts since boot and the time they took (diagnostics).
// failed: FAT mounts that failed (memory) and whose wear-levelling layer was released.
void MountStats(uint32_t* count, uint32_t* total_ms, uint32_t* failed = nullptr);
// Unmounts now unless a voice clip holds it (before a TLS handshake: the
// mount's buffers are about 8 KB). The next access mounts it again.
struct SafeFigures { bool on, repaired; uint32_t safe, plain; int64_t safe_us; };      // blocks written with a spare copy first, and without
SafeFigures Safe();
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
    char last[44];       // preview of the latest message
    uint8_t avatar[8];   // the contact's avatar code (avatar::Code), valid with kContactAvatar
    uint16_t unread;
    uint8_t flags;       // kContact* bits
    uint8_t reserved;
};
// The record size is fixed (contacts.bin is an array): the avatar took the
// end of the preview, so records stored before 0.5 read as "no avatar".
constexpr uint8_t kContactConfirmed = 1 << 0;   // confirmed by both sides
constexpr uint8_t kContactAvatar = 1 << 1;      // avatar holds a code
constexpr uint8_t kContactAgent = 1 << 2;       // an ANet Inbox node: agents ask for approvals through it

// The store could not be mounted now (memory): not the same as "absent".
constexpr int kUnavailable = -2;

int ContactCount();
bool ContactAt(int index, Contact* out);   // most recent conversation first
int FindContact(const char* aid);          // index, -1 when absent, or kUnavailable
// 1 when aid is a contact, 0 when not, kUnavailable when the contacts were
// never read; without mounting the store once they have been read.
int KnownContact(const char* aid);
// The same for a contact marked as an agent's Inbox (kContactAgent).
int KnownAgent(const char* aid);
// Mounts the store if it can: false when it cannot (memory). Once true, the
// store stays mounted for the caller's task until Release or the idle unmount.
bool Available();
esp_err_t SaveContact(const Contact& contact);   // adds or updates by aid
esp_err_t RemoveContact(const char* aid);  // also removes the conversation
int UnreadTotal();
bool TakeChanged();                         // contacts or messages changed since the last call

// ---------------------------------------------------------------- messages
enum class Dir : uint8_t { kIn, kOut };
// Values are stored: new kinds go at the end. kAsk is a request for a
// decision from an agent (packed as in ask.h), kResult the result of a task,
// kClose the note that a request was settled elsewhere.
enum class Kind : uint8_t { kText, kVoice, kQuick, kTaskRequest, kTaskAnswer, kNotice, kAsk, kResult, kClose };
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
    uint16_t voice_ms;   // length of the clip for kVoice; for kAsk, seconds from `at` to the expiry
    uint16_t reserved;   // kAsk: packed fields (ask.h); kNotice: priority + 1; kTaskAnswer: chosen option + 1
    char text[192];      // text, transcript, or the request/answer
};

// Appends to the peer's conversation and updates the contact's preview and
// unread count (incoming only).
esp_err_t Append(const Message& message);
// The newest `max` messages of a conversation, oldest first; returns the count.
int Recent(const char* peer, Message* out, int max);
int MessageCount(const char* peer);
esp_err_t SetState(const char* peer, const char* id, State state);
// Sets the state and the reserved field of a message (an ask's outcome).
esp_err_t SetOutcome(const char* peer, const char* id, State state, uint16_t reserved);
// Reads one message of a conversation by id; false when absent.
bool Get(const char* peer, const char* id, Message* out);
void MarkRead(const char* peer);
// The oldest outgoing messages still to send (queued), across all conversations, oldest first.
int Pending(Message* out, int max);

// Voice clips: mu-law, 16 kHz, mono, one file per message id.
void VoicePath(const char* id, char* out, size_t size);

// Small records of the ANet node (identity, keys, peers, tasks), under
// /store/a. Task records ("al.t.*") go to a ring of kTaskSlots slots: the
// oldest is reused, since a task matters only while it is open.
constexpr int kTaskSlots = 64;
// Stored length, -1 when absent, or -2 when the store cannot be read now
// (mount or open failed, for example for want of memory).
int BlobGet(const char* key, uint8_t* buf, size_t cap);
bool BlobSet(const char* key, const uint8_t* data, size_t n);
bool BlobErase(const char* key);
void BlobWipe();   // forgets the node's identity and state

// Removes conversations older than `days` (default retention: 30 days).
void Prune(uint32_t now, int days = 30);

}  // namespace store
