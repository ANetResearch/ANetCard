#include "turn.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <esp_timer.h>

#include "anet.h"
#include "hw.h"
#include "i18n.h"
#include "json.h"

namespace turn {
namespace {

constexpr int64_t kFailureHoldUs = 60 * 1000000LL;
constexpr int kTimeoutMs = 20000;
constexpr size_t kMaxEvent = 2048;   // a JSON event (sentences are short)
constexpr size_t kAudioChunk = 1024; // bytes handed to the sink at a time

std::atomic<int64_t> failed_at{0};

// "+08:00" from the local time zone.
void TimeZone(char* out, size_t size) {
    const time_t now = time(nullptr);
    struct tm local, utc;
    localtime_r(&now, &local);
    gmtime_r(&now, &utc);
    int minutes = (local.tm_hour - utc.tm_hour) * 60 + (local.tm_min - utc.tm_min);
    const int day = local.tm_yday - utc.tm_yday;
    if (day == 1 || day < -1) minutes += 24 * 60;
    if (day == -1 || day > 1) minutes -= 24 * 60;
    std::snprintf(out, size, "%c%02d:%02d", minutes < 0 ? '-' : '+', std::abs(minutes) / 60, std::abs(minutes) % 60);
}

// Parses the framed answer: 1-byte type, 3-byte big-endian length, payload.
// Audio payloads go to the sink in pieces; JSON events are dispatched whole.
class Reader {
public:
    Reader(anet::Stream* stream, const Events& events) : stream_(stream), events_(events) {}

    esp_err_t Run() {
        event_ = static_cast<char*>(std::malloc(kMaxEvent + 1));
        audio_ = static_cast<uint8_t*>(std::malloc(kAudioChunk + 1));
        if (!event_ || !audio_) {
            Free();
            return ESP_ERR_NO_MEM;
        }
        esp_err_t result = ESP_OK;
        while (!finished_) {
            uint8_t head[4];
            const int h = ReadExactly(head, sizeof(head));
            if (h == 0) break;   // the answer ended
            if (h < 0) {
                result = ESP_ERR_TIMEOUT;
                break;
            }
            const size_t len = (static_cast<size_t>(head[1]) << 16) | (head[2] << 8) | head[3];
            if (head[0] == 0x01) {
                result = Event(len);
            } else if (head[0] == 0x02) {
                result = Audio(len);
            } else {
                result = Skip(len);
            }
            if (result != ESP_OK) break;
        }
        Free();
        if (result == ESP_OK && !finished_) result = ESP_ERR_INVALID_RESPONSE;   // ended without done
        return failed_ ? ESP_FAIL : result;
    }

private:
    void Free() {
        std::free(event_);
        std::free(audio_);
        event_ = nullptr;
        audio_ = nullptr;
    }

    // 1 when filled, 0 at a clean end before any byte, -1 on error.
    int ReadExactly(void* out, size_t len) {
        size_t got = 0;
        auto* p = static_cast<uint8_t*>(out);
        while (got < len) {
            const int n = stream_->Read(p + got, len - got);
            if (n == 0) return got == 0 ? 0 : -1;
            if (n < 0) return -1;
            got += n;
        }
        return 1;
    }

    esp_err_t Skip(size_t len) {
        while (len) {
            const size_t n = std::min(len, kAudioChunk);
            if (ReadExactly(audio_, n) != 1) return ESP_ERR_TIMEOUT;
            len -= n;
        }
        return ESP_OK;
    }

    esp_err_t Audio(size_t len) {
        // PCM16LE; a piece always holds whole samples.
        bool keep = true;
        while (len) {
            const size_t n = std::min(len, kAudioChunk);
            if (ReadExactly(audio_ + carry_, n) != 1) return ESP_ERR_TIMEOUT;
            const size_t total = carry_ + n;
            const size_t whole = total & ~static_cast<size_t>(1);
            if (keep && whole && events_.audio) {
                keep = events_.audio(reinterpret_cast<const int16_t*>(audio_), whole / 2);
            }
            carry_ = total - whole;
            if (carry_) audio_[0] = audio_[whole];
            len -= n;
        }
        return keep ? ESP_OK : ESP_ERR_INVALID_STATE;
    }

    esp_err_t Event(size_t len) {
        if (len > kMaxEvent) return Skip(len);
        if (ReadExactly(event_, len) != 1) return ESP_ERR_TIMEOUT;
        event_[len] = '\0';
        const json::Value v = json::Parse(event_, len);
        char type[16] = "";
        v.Get("t").Str(type, sizeof(type));
        if (std::strcmp(type, "asr") == 0) {
            char text[400] = "";
            v.Get("text").Str(text, sizeof(text));
            if (events_.asr) events_.asr(text);
        } else if (std::strcmp(type, "route") == 0) {
            char decision[16] = "";
            v.Get("decision").Str(decision, sizeof(decision));
            if (events_.route) events_.route(decision);
        } else if (std::strcmp(type, "todo") == 0) {
            char title[72] = "", detail[160] = "", say[200] = "";
            v.Get("title").Str(title, sizeof(title));
            v.Get("detail").Str(detail, sizeof(detail));
            v.Get("say").Str(say, sizeof(say));
            double due = 0;
            if (!v.Get("due").Num(&due)) due = 0;
            if (events_.todo) events_.todo(title, detail, static_cast<uint32_t>(due), say);
        } else if (std::strcmp(type, "sentence") == 0) {
            double i = 0;
            v.Get("i").Num(&i);
            char text[400] = "";
            v.Get("text").Str(text, sizeof(text));
            if (events_.sentence) events_.sentence(static_cast<int>(i), text);
        } else if (std::strcmp(type, "audio") == 0) {
            double i = 0;
            v.Get("i").Num(&i);
            carry_ = 0;
            if (events_.audio_begin) events_.audio_begin(static_cast<int>(i));
        } else if (std::strcmp(type, "audio_end") == 0) {
            double i = 0;
            v.Get("i").Num(&i);
            if (events_.audio_end) events_.audio_end(static_cast<int>(i));
        } else if (std::strcmp(type, "done") == 0) {
            char kind[16] = "", name[48] = "";
            v.Path("source.kind").Str(kind, sizeof(kind));
            v.Path("source.name").Str(name, sizeof(name));
            double first = 0, total = 0;
            v.Path("ms.first").Num(&first);
            v.Path("ms.total").Num(&total);
            std::printf("HC turn done source=%s first_ms=%d total_ms=%d\n", kind, static_cast<int>(first),
                        static_cast<int>(total));
            if (events_.done) events_.done(kind, name, static_cast<int>(first), static_cast<int>(total));
            finished_ = true;
        } else if (std::strcmp(type, "error") == 0) {
            char code[32] = "", message[96] = "";
            v.Get("code").Str(code, sizeof(code));
            v.Get("message").Str(message, sizeof(message));
            std::printf("HC turn error code=%s\n", code);
            if (events_.error) events_.error(code, message);
            finished_ = true;
            failed_ = true;
        }
        return ESP_OK;
    }

    anet::Stream* stream_;
    const Events& events_;
    char* event_ = nullptr;
    uint8_t* audio_ = nullptr;
    size_t carry_ = 0;
    bool finished_ = false;
    bool failed_ = false;
};

// Reads a refusal body into a short note for the log.
void LogRefusal(anet::Stream* stream, int status) {
    char body[160];
    const int n = stream->Read(body, sizeof(body) - 1);
    body[n > 0 ? n : 0] = '\0';
    std::printf("HC turn refused status=%d body=%s\n", status, body);
}

esp_err_t Answer(anet::Stream* stream, int status, const Events& events) {
    if (status != 200) {
        if (status > 0) LogRefusal(stream, status);
        if (status < 0 || status >= 500) NoteFailure();
        if (events.error) {
            events.error(status == 403 ? "not_allowed" : "gateway",
                         status == 403 ? T("Not authorized", "本地节点未向本卡开放语音服务")
                                       : T("Node unavailable", "本地节点暂时不可用"));
        }
        return ESP_FAIL;
    }
    Reader reader(stream, events);
    const esp_err_t result = reader.Run();
    if (result == ESP_ERR_TIMEOUT || result == ESP_ERR_INVALID_RESPONSE) {
        NoteFailure();
        if (events.error) events.error("gateway", T("Reply interrupted", "本地节点的应答中断"));
    }
    return result;
}

}  // namespace

bool Available() {
    if (!anet::Configured() || !hw::NetConnected()) return false;
    const int64_t at = failed_at.load();
    return at == 0 || esp_timer_get_time() - at > kFailureHoldUs;
}

void NoteFailure() {
    failed_at = esp_timer_get_time();
    std::printf("HC turn gateway unavailable for 60 s\n");
}

Upload::~Upload() { Abort(); }

esp_err_t Upload::Begin(const char* mode, bool readout, uint32_t session) {
    Abort();
    auto* stream = new (std::nothrow) anet::Stream();
    if (!stream) return ESP_ERR_NO_MEM;
    stream_ = stream;
    char tz[16];
    TimeZone(tz, sizeof(tz));
    char target[160];
    std::snprintf(target, sizeof(target), "/v2/voice/turn?mode=%s&readout=%d&session=%lu&tz=%s%s&now=%lld", mode,
                  readout ? 1 : 0, static_cast<unsigned long>(session), tz[0] == '+' ? "%2B" : "-", tz + 1,
                  static_cast<long long>(time(nullptr)));
    const esp_err_t result = stream->Open("POST", target, "audio/basic", kTimeoutMs);
    if (result != ESP_OK) {
        std::printf("HC turn open failed: %s\n", esp_err_to_name(result));
        NoteFailure();
        Abort();
    }
    return result;
}

esp_err_t Upload::Write(const uint8_t* mulaw, size_t len) {
    auto* stream = static_cast<anet::Stream*>(stream_);
    if (!stream) return ESP_ERR_INVALID_STATE;
    if (!stream->Write(mulaw, len)) {
        NoteFailure();
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t Upload::Finish(const Events& events) {
    auto* stream = static_cast<anet::Stream*>(stream_);
    if (!stream) return ESP_ERR_INVALID_STATE;
    const esp_err_t result = Answer(stream, stream->Finish(), events);
    Abort();
    return result;
}

void Upload::Abort() {
    delete static_cast<anet::Stream*>(stream_);
    stream_ = nullptr;
}

esp_err_t Text(const char* text, const char* mode, bool readout, uint32_t session, const Events& events) {
    anet::Stream stream;
    if (stream.Open("POST", "/v2/text/turn", "application/json", kTimeoutMs) != ESP_OK) {
        NoteFailure();
        return ESP_FAIL;
    }
    char tz[16];
    TimeZone(tz, sizeof(tz));
    const size_t size = std::strlen(text) * 2 + 160;
    char* body = static_cast<char*>(std::malloc(size));
    if (!body) return ESP_ERR_NO_MEM;
    int n = std::snprintf(body, size, "{\"text\":\"");
    n += json::Escape(text, body + n, size - n);
    n += std::snprintf(body + n, size - n, "\",\"mode\":\"%s\",\"readout\":%d,\"session\":%lu,\"tz\":\"%s\",\"now\":%lld}",
                       mode, readout ? 1 : 0, static_cast<unsigned long>(session), tz,
                       static_cast<long long>(time(nullptr)));
    const bool sent = stream.Write(body, n);
    std::free(body);
    if (!sent) {
        NoteFailure();
        return ESP_FAIL;
    }
    return Answer(&stream, stream.Finish(), events);
}

}  // namespace turn
