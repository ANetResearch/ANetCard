// MiniMax client on the card: speech-to-text, chat (Anthropic-compatible
// Messages API) and streaming text-to-speech, called directly over HTTPS.
// One connection at a time; callers serialise (voice.cc runs every call on
// its worker task). The API key lives in NVS ("mm_key"), set over the serial
// console, and is never printed.
#pragma once

#include <cstddef>
#include <cstdint>

#include <esp_err.h>

namespace mm {

// The fixed room of an encrypted connection, 17.5 KB, for somebody who keeps the network away meanwhile (a game). nullptr: in use, or this board has none.
void* LendPool(size_t* size);
void ReturnPool(void* pool);
bool PoolIdle();

void Init();
bool Configured();
esp_err_t SetKey(const char* key);
esp_err_t SetVoice(const char* voice_id);
const char* Voice();
// Closes the kept connection once it has been idle for a while.
void Idle();
// How long "a while" is (memmode).
void SetIdleDropMs(uint32_t ms);

// Streaming speech-to-text: a mu-law WAV (16 kHz mono, one byte a sample)
// goes up as a chunked multipart body while it is recorded, so no utterance
// is ever held in RAM. Write() takes mu-law bytes.
class Transcriber {
public:
    ~Transcriber();
    esp_err_t Begin();
    esp_err_t Write(const void* pcm, size_t bytes);
    // Finishes the upload and waits for the transcript.
    esp_err_t End(char* text, size_t size);
    void Abort();
    bool Active() const { return client_ != nullptr; }
    size_t Sent() const { return sent_; }

private:
    void Finish();
    void* client_ = nullptr;
    char boundary_[40] = "";
    size_t sent_ = 0;
    bool failed_ = false;
};

struct Turn {
    bool user;
    const char* text;
};

// Sends the conversation and returns the text blocks of the answer.
esp_err_t Chat(const char* system, const Turn* turns, int count, int max_tokens, char* out, size_t size);

// Streams speech for `text` as 16 kHz mono PCM; `sink` returns false to stop.
using PcmSink = bool (*)(const int16_t* samples, size_t count, void* arg);
esp_err_t Speak(const char* text, PcmSink sink, void* arg);

// Escapes `text` into a JSON string body (without quotes); returns bytes
// written, or -1 when it does not fit.
int JsonEscape(const char* text, char* out, size_t size);

}  // namespace mm
