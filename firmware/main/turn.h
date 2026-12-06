// voice.turn/1 over the paired gateway (docs/card-protocol.rst, LAN binding):
// the card uploads µ-law audio while it records and receives the answer as a
// stream of events and PCM audio. Recognition, routing, the answer and speech
// all run on the user's own Mac.
#pragma once

#include <cstddef>
#include <cstdint>

#include <esp_err.h>

namespace turn {

struct Events {
    void (*asr)(const char* text);
    void (*route)(const char* decision);   // conversation, todo, capture or ignore
    void (*todo)(const char* title, const char* detail, uint32_t due, const char* say);
    void (*sentence)(int index, const char* text);
    void (*audio_begin)(int index);
    bool (*audio)(const int16_t* pcm, size_t count);   // false ends the turn early
    void (*audio_end)(int index);
    void (*done)(const char* source_kind, const char* source_name, int first_ms, int total_ms);
    void (*error)(const char* code, const char* message);
};

// The gateway is configured and has not failed in the last minute.
bool Available();
void NoteFailure();

// One spoken turn. Begin opens the upload; Write sends audio as it is
// recorded; Finish ends the upload and dispatches the answer.
class Upload {
public:
    ~Upload();
    esp_err_t Begin(const char* mode, bool readout, uint32_t session);
    esp_err_t Write(const uint8_t* mulaw, size_t len);
    esp_err_t Finish(const Events& events);
    void Abort();

private:
    void* stream_ = nullptr;
};

// A typed (or console) question.
esp_err_t Text(const char* text, const char* mode, bool readout, uint32_t session, const Events& events);

}  // namespace turn
