// ANet client: the card calls services on the ANet network through its
// owner's ANet node.
//
// The node (the standard anet daemon) serves the A2A 1.0 protocol on a
// loopback address. The ANet Card bridge (tools/anet_bridge) runs beside it,
// accepts requests from enrolled cards and forwards them unchanged. The card
// therefore speaks plain A2A: it lists the agents that offer a skill, sends
// a message (a capability call with structured arguments, or a text task),
// and reads the task. Every request is signed with the card's secret
// (HMAC-SHA256 over method, path, time, nonce and length); the secret never
// leaves the card.
//
// Capability calls may carry files (images, audio, documents) for multimodal
// services. File bytes are read in pieces while the request is written, so a
// file larger than free memory can be sent from storage.
//
// One call runs at a time; Invoke blocks the calling task.
#pragma once

#include <cstddef>
#include <cstdint>

#include <esp_err.h>

namespace anet {

constexpr int kMaxProviders = 4;

struct File {
    const char* name;  // e.g. "photo.jpg"
    const char* mime;  // e.g. "image/jpeg"
    size_t size;
    // Copies up to max bytes from offset into buf; returns the count, or a
    // negative number on error.
    int (*read)(void* arg, size_t offset, uint8_t* buf, size_t max);
    void* arg;
};

struct Call {
    const char* skill = nullptr;  // capability id, e.g. "intent.classify"; null for a text task
    const char* args = nullptr;   // the arguments as a JSON object ("{}" when null)
    const char* text = nullptr;   // a text task in natural language (when skill is null)
    const char* aid = nullptr;    // a specific agent; null: any verified free provider of the skill
    const File* files = nullptr;
    int file_count = 0;
    int timeout_ms = 15000;
    bool retry_elsewhere = true;  // try the next provider after a failure (idempotent calls only)
};

struct Result {
    char task_id[64];
    char state[24];      // completed, failed, rejected, canceled, input-required, timeout, ...
    char provider[64];   // the agent's name, or the start of its AID
    char reason[96];     // why the call did not complete
    int elapsed_ms;
    int attempts;
    // Filled with the answer: for a capability call the service's JSON
    // object, for a text task the reply text. Supplied by the caller.
    char* output;
    size_t output_size;
    size_t output_len;
};

struct Provider {
    char aid[72];
    char name[48];
};

struct Stats {
    bool configured;
    int calls;
    int failures;
    int last_ms;
    char last_skill[40];
    char last_error[64];
};

// A signed request to the paired gateway with a chunked body (Transfer-Encoding:
// chunked; the signed length is -1) and a streamed answer. Used for /v2 voice
// turns, where the card uploads while it records. Independent of Invoke: a
// stream does not wait for, or block, other calls.
class Stream {
public:
    ~Stream() { Close(); }
    // target is the path and query, signed as sent.
    esp_err_t Open(const char* method, const char* target, const char* content_type, int timeout_ms);
    bool Write(const void* data, size_t len);   // one chunk
    int Finish();                               // ends the body; the HTTP status, or -1
    int Read(void* out, size_t len);            // answer bytes; 0 at the end, < 0 on error
    void Close();

private:
    void* client_ = nullptr;
    bool open_ = false;
    bool chunked_ = false;
};

// A signed request with an in-memory JSON body (or none). Returns the HTTP
// status, or -1 when the gateway was not reached.
int Http(const char* method, const char* target, const char* body, char* out, size_t size, size_t* len,
         int timeout_ms);

void Init();
bool Configured();
const char* Url();
esp_err_t SetUrl(const char* url);  // e.g. "http://10.7.7.62:47300"; "" clears
esp_err_t SetKey(const char* hex);  // 64 hex digits; "" clears
// Checks a wake datagram's time and HMAC (wake.h); returns the reason it
// is refused, or nullptr.
const char* VerifyNudge(const char* card, const char* seconds, const char* nonce, const char* mac_hex);

esp_err_t Invoke(const Call& call, Result* result);

// Verified providers of a skill that charge nothing, from the node's directory.
esp_err_t Find(const char* skill, Provider* out, int max, int* count);

// The node behind the bridge, as the bridge reports it (JSON text).
esp_err_t WhoAmI(char* out, size_t size);

// Runs a capability call on a short-lived task and hands the result to done
// (on that task). skill and args are copied. Returns ESP_ERR_INVALID_STATE
// when not configured and ESP_ERR_NO_MEM when memory is short; done is not
// called then.
using Done = void (*)(esp_err_t status, const Result& result, void* arg);
esp_err_t Submit(const char* skill, const char* args, int timeout_ms, size_t output_size, Done done, void* arg);

Stats GetStats();

}  // namespace anet
