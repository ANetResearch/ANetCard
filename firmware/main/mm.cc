#include "mm.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <sdkconfig.h>
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_pm.h>
#include <esp_random.h>
#include <esp_rom_sys.h>
#include <mbedtls/platform.h>
#include <esp_timer.h>
#include <nvs.h>

// mbedTLS allocations (CONFIG_MBEDTLS_CUSTOM_MEM_ALLOC). The record buffer of
// a connection (up to 16 KB, sized per record with dynamic buffers) comes from
// a fixed pool so heap fragmentation can never refuse it: any allocation of
// 3 KB or more takes the pool while it is free. Received records are buffered
// one at a time (freed before the next record), so they never wait for it.
// The send buffer (2,389 bytes with a 2 KB out content length) and everything
// else use the heap: a server's certificate record (about 3.7 KB for the hub)
// would otherwise need a contiguous block while the handshake has the heap at
// its lowest.
namespace {
#if CONFIG_SPIRAM
// The ESP32-S3 has memory outside, and a running game leaves little inside: there the outside takes what is large, and what no longer fits.
void* Take(size_t n, size_t size) {
    void* p = n * size > 512 ? nullptr : heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
void* PoolCalloc(size_t n, size_t size) { return Take(n, size); }
void PoolFree(void* ptr) { heap_caps_free(ptr); }
#else
alignas(16) uint8_t tls_pool[17 * 1024 + 512];
std::atomic<bool> tls_pool_used{false};

void* PoolCalloc(size_t n, size_t size) {
    const size_t bytes = n * size;
    if (bytes >= 3072 && bytes <= sizeof(tls_pool)) {
        bool expected = false;
        if (tls_pool_used.compare_exchange_strong(expected, true)) {
            std::memset(tls_pool, 0, bytes);
            return tls_pool;
        }
        void* p = heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        esp_rom_printf("HC tls pool busy size=%u heap=%p largest=%u\n", static_cast<unsigned>(bytes), p,
                       static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
        return p;
    }
    return heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void PoolFree(void* ptr) {
    if (ptr == tls_pool) {
        tls_pool_used.store(false);
        return;
    }
    heap_caps_free(ptr);
}
#endif
}  // namespace

namespace mm {
#if CONFIG_SPIRAM
void* LendPool(size_t*) { return nullptr; }
void ReturnPool(void*) {}
bool PoolIdle() { return false; }
#else
void* LendPool(size_t* size) {
    bool expected = false;
    if (!tls_pool_used.compare_exchange_strong(expected, true)) return nullptr;
    *size = sizeof(tls_pool);
    return tls_pool;
}
void ReturnPool(void* pool) { if (pool == tls_pool) tls_pool_used.store(false); }
bool PoolIdle() { return !tls_pool_used.load(); }
#endif
namespace {

constexpr char kBase[] = "https://api.minimax.cn";
constexpr char kNamespace[] = "anetcard";
constexpr char kChatModel[] = "MiniMax-M3.1-Flash";
constexpr char kSpeechModel[] = "speech-2.8-turbo";
constexpr char kDefaultVoice[] = "female-tianmei";

char key[192] = "";
char voice[64] = "";

using Client = esp_http_client_handle_t;

// One HTTPS connection to the API, kept open between the calls of a turn
// (speech-to-text, chat, speech) and resumed with a session ticket after the
// server drops it: each saved handshake is about a second and a burst of
// heap churn.
constexpr int64_t kReuseUs = 20LL * 1000000;
// An idle connection is closed after this (memmode; at most kReuseUs).
std::atomic<int64_t> drop_us{kReuseUs};
Client shared = nullptr;
int64_t shared_used = 0;
bool shared_open = false;
// Full CPU speed while a request runs: a handshake at the 40 MHz idle clock
// takes several times longer.
esp_pm_lock_handle_t cpu_lock = nullptr;
bool cpu_held = false;

Client Acquire(const char* path, int timeout_ms, bool fresh) {
    char url[80];
    std::snprintf(url, sizeof(url), "%s%s", kBase, path);
    if (shared && shared_open && (fresh || esp_timer_get_time() - shared_used > kReuseUs)) {
        esp_http_client_close(shared);
        shared_open = false;
    }
    if (!shared) {
        esp_http_client_config_t config{};
        config.url = url;
        config.method = HTTP_METHOD_POST;
        config.timeout_ms = timeout_ms;
        config.buffer_size = 2048;
        config.buffer_size_tx = 1024;
        config.crt_bundle_attach = esp_crt_bundle_attach;
        config.save_client_session = true;
        shared = esp_http_client_init(&config);
        if (!shared) return nullptr;
        char auth[sizeof(key) + 8];
        std::snprintf(auth, sizeof(auth), "Bearer %s", key);
        esp_http_client_set_header(shared, "Authorization", auth);
    } else {
        esp_http_client_set_url(shared, url);
        esp_http_client_set_method(shared, HTTP_METHOD_POST);
        esp_http_client_set_timeout_ms(shared, timeout_ms);
    }
    esp_http_client_delete_header(shared, "anthropic-version");
    shared_open = true;
    if (cpu_lock && !cpu_held) {
        esp_pm_lock_acquire(cpu_lock);
        cpu_held = true;
    }
    return shared;
}

// keep: the response was read to its end, so the connection can carry the
// next request.
void Release(bool keep) {
    if (!shared) return;
    if (!keep || !esp_http_client_is_complete_data_received(shared)) {
        esp_http_client_close(shared);
        shared_open = false;
    }
    shared_used = esp_timer_get_time();
    if (cpu_held) {
        esp_pm_lock_release(cpu_lock);
        cpu_held = false;
    }
}

void Drop() {
    if (!shared) return;
    esp_http_client_close(shared);
    esp_http_client_cleanup(shared);
    shared = nullptr;
    shared_open = false;
}

bool WriteAll(Client client, const void* data, size_t size) {
    const auto* p = static_cast<const char*>(data);
    while (size > 0) {
        const int n = esp_http_client_write(client, p, static_cast<int>(std::min<size_t>(size, 4096)));
        if (n <= 0) return false;
        p += n;
        size -= n;
    }
    return true;
}

bool WriteChunk(Client client, const void* data, size_t size) {
    char head[12];
    const int n = std::snprintf(head, sizeof(head), "%x\r\n", static_cast<unsigned>(size));
    return WriteAll(client, head, n) && (size == 0 || WriteAll(client, data, size)) && WriteAll(client, "\r\n", 2);
}

// Reads the whole body (up to size - 1 bytes) and terminates it.
int ReadBody(Client client, char* out, size_t size) {
    int len = 0;
    while (len < static_cast<int>(size) - 1) {
        const int n = esp_http_client_read(client, out + len, static_cast<int>(size) - 1 - len);
        if (n <= 0) break;
        len += n;
    }
    out[len] = '\0';
    return len;
}

// ------------------------------------------------------------------ JSON ----

void PutUtf8(uint32_t cp, char* out, size_t size, size_t* len) {
    char b[4];
    int n;
    if (cp < 0x80) {
        b[0] = static_cast<char>(cp);
        n = 1;
    } else if (cp < 0x800) {
        b[0] = static_cast<char>(0xC0 | (cp >> 6));
        b[1] = static_cast<char>(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        b[0] = static_cast<char>(0xE0 | (cp >> 12));
        b[1] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        b[2] = static_cast<char>(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        b[0] = static_cast<char>(0xF0 | (cp >> 18));
        b[1] = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        b[2] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        b[3] = static_cast<char>(0x80 | (cp & 0x3F));
        n = 4;
    }
    if (*len + n < size) {
        std::memcpy(out + *len, b, n);
        *len += n;
    }
}

int Hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Parses the string starting after its opening quote; returns the position
// after the closing quote. The unescaped value goes to out (truncated).
const char* ParseString(const char* p, const char* end, char* out, size_t size) {
    size_t len = 0;
    while (p < end && *p != '"') {
        if (*p == '\\' && p + 1 < end) {
            ++p;
            switch (*p) {
                case 'n': if (len + 1 < size) out[len++] = '\n'; break;
                case 't': if (len + 1 < size) out[len++] = '\t'; break;
                case 'r': break;
                case 'b': case 'f': break;
                case 'u': {
                    uint32_t cp = 0;
                    for (int i = 1; i <= 4 && p + i < end; ++i) cp = (cp << 4) | std::max(0, Hex(p[i]));
                    p += 4;
                    if (cp >= 0xD800 && cp < 0xDC00 && p + 6 < end && p[1] == '\\' && p[2] == 'u') {
                        uint32_t low = 0;
                        for (int i = 3; i <= 6; ++i) low = (low << 4) | std::max(0, Hex(p[i]));
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                        p += 6;
                    }
                    PutUtf8(cp, out, size, &len);
                    break;
                }
                default: if (len + 1 < size) out[len++] = *p; break;
            }
            ++p;
            continue;
        }
        if (len + 1 < size) out[len++] = *p;
        ++p;
    }
    if (size) out[std::min(len, size - 1)] = '\0';
    return p < end ? p + 1 : end;
}

// Calls fn(key, value) for every "key": "string" pair and for numbers
// ("key": 123 passes the digits as the value), at any depth.
template <typename Fn>
void ScanJson(const char* json, size_t length, char* scratch, size_t scratch_size, Fn fn) {
    const char* p = json;
    const char* end = json + length;
    char last_key[32] = "";
    bool after_colon = false;
    while (p < end) {
        const char c = *p;
        if (c == '"') {
            p = ParseString(p + 1, end, scratch, scratch_size);
            const char* q = p;
            while (q < end && (*q == ' ' || *q == '\n' || *q == '\r' || *q == '\t')) ++q;
            if (q < end && *q == ':' && !after_colon) {
                std::snprintf(last_key, sizeof(last_key), "%s", scratch);
                after_colon = true;
                p = q + 1;
                continue;
            }
            if (after_colon) fn(last_key, scratch);
            after_colon = false;
            continue;
        }
        if (after_colon && (c == '-' || (c >= '0' && c <= '9'))) {
            size_t n = 0;
            while (p < end && n + 1 < scratch_size && (*p == '-' || *p == '.' || (*p >= '0' && *p <= '9'))) scratch[n++] = *p++;
            scratch[n] = '\0';
            fn(last_key, scratch);
            after_colon = false;
            continue;
        }
        if (c == '{' || c == '[' || c == ',' || c == '}' || c == ']') after_colon = false;
        ++p;
    }
}

esp_err_t Load(const char* name, char* out, size_t size) {
    nvs_handle_t handle;
    esp_err_t result = nvs_open(kNamespace, NVS_READONLY, &handle);
    if (result != ESP_OK) return result;
    result = nvs_get_str(handle, name, out, &size);
    nvs_close(handle);
    return result;
}

esp_err_t Save(const char* name, const char* value) {
    nvs_handle_t handle;
    esp_err_t result = nvs_open(kNamespace, NVS_READWRITE, &handle);
    if (result != ESP_OK) return result;
    result = value[0] ? nvs_set_str(handle, name, value) : nvs_erase_key(handle, name);
    if (result == ESP_ERR_NVS_NOT_FOUND) result = ESP_OK;
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    return result;
}

void LogHeap(const char* what) {
    std::printf("HC mm %s heap_free=%u heap_largest=%u\n", what, heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

// Sends a JSON POST on the shared connection and reads the response headers;
// retries once on a fresh connection when a kept one turns out to be gone.
// Returns the HTTP status, or -1.
int PostJson(const char* path, const char* body, int len, bool anthropic) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        Client client = Acquire(path, 30000, attempt > 0);
        if (!client) return -1;
        esp_http_client_set_header(client, "Content-Type", "application/json");
        if (anthropic) esp_http_client_set_header(client, "anthropic-version", "2023-06-01");
        esp_err_t result = esp_http_client_open(client, len);
        if (result == ESP_OK && !WriteAll(client, body, len)) result = ESP_FAIL;
        if (result == ESP_OK) {
            esp_http_client_fetch_headers(client);
            const int status = esp_http_client_get_status_code(client);
            if (status > 0) return status;
        }
        std::printf("HC mm post path=%s attempt=%d result=%s\n", path, attempt, esp_err_to_name(result));
        Release(false);
    }
    LogHeap("post_failed");
    return -1;
}

}  // namespace

int JsonEscape(const char* text, char* out, size_t size) {
    size_t n = 0;
    for (const char* p = text; *p; ++p) {
        const auto c = static_cast<unsigned char>(*p);
        char esc[8];
        int len = 1;
        esc[0] = static_cast<char>(c);
        if (c == '"' || c == '\\') {
            esc[0] = '\\';
            esc[1] = static_cast<char>(c);
            len = 2;
        } else if (c == '\n') {
            std::memcpy(esc, "\\n", 2);
            len = 2;
        } else if (c < 0x20) {
            len = std::snprintf(esc, sizeof(esc), "\\u%04x", c);
        }
        if (n + len >= size) return -1;
        std::memcpy(out + n, esc, len);
        n += len;
    }
    if (n >= size) return -1;
    out[n] = '\0';
    return static_cast<int>(n);
}

void Init() {
    mbedtls_platform_set_calloc_free(PoolCalloc, PoolFree);
    esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "mm", &cpu_lock);
    Load("mm_key", key, sizeof(key));
    if (Load("mm_voice", voice, sizeof(voice)) != ESP_OK || !voice[0]) std::snprintf(voice, sizeof(voice), "%s", kDefaultVoice);
    std::printf("HC mm init configured=%d voice=%s\n", Configured(), voice);
}

bool Configured() { return key[0] != '\0'; }

esp_err_t SetKey(const char* new_key) {
    if (std::strlen(new_key) >= sizeof(key)) return ESP_ERR_INVALID_SIZE;
    const esp_err_t result = Save("mm_key", new_key);
    if (result == ESP_OK) {
        std::snprintf(key, sizeof(key), "%s", new_key);
        Drop();
    }
    return result;
}

esp_err_t SetVoice(const char* voice_id) {
    const esp_err_t result = Save("mm_voice", voice_id);
    if (result == ESP_OK) std::snprintf(voice, sizeof(voice), "%s", voice_id[0] ? voice_id : kDefaultVoice);
    return result;
}

const char* Voice() { return voice; }

void SetIdleDropMs(uint32_t ms) { drop_us = std::min<int64_t>(static_cast<int64_t>(ms) * 1000, kReuseUs); }

void Idle() {
    // An idle connection holds the TLS context (about 12 KB), and the client
    // its buffers and saved session (about 6 KB): give both back. The hub
    // cycle needs that memory (anode.cc, kMinHeap).
    if (shared && esp_timer_get_time() - shared_used > drop_us.load()) Drop();
}

// ---------------------------------------------------------- Transcriber ----

Transcriber::~Transcriber() { Abort(); }

esp_err_t Transcriber::Begin() {
    if (!Configured()) return ESP_ERR_INVALID_STATE;
    std::snprintf(boundary_, sizeof(boundary_), "anetcard%08lx%08lx", static_cast<unsigned long>(esp_random()),
                  static_cast<unsigned long>(esp_random()));
    char head[320];
    int n = std::snprintf(head, sizeof(head),
                          "--%s\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\nasr-1.0\r\n"
                          "--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"u.wav\"\r\n"
                          "Content-Type: audio/wav\r\n\r\n",
                          boundary_, boundary_);
    // G.711 mu-law, 16 kHz mono (half the bytes of PCM; the service decodes
    // it). The length is not known while recording: the RIFF and data sizes
    // say "unbounded", which the service accepts.
    const uint8_t wav[44] = {'R', 'I', 'F', 'F', 0xFF, 0xFF, 0xFF, 0xFF, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 7, 0, 1, 0,
                             0x80, 0x3E, 0, 0, 0x80, 0x3E, 0, 0, 1, 0, 8, 0, 'd', 'a', 't', 'a', 0xFF, 0xFF, 0xFF, 0xFF};
    std::memcpy(head + n, wav, sizeof(wav));
    n += sizeof(wav);
    char type[80];
    std::snprintf(type, sizeof(type), "multipart/form-data; boundary=%s", boundary_);
    const int64_t start = esp_timer_get_time();
    for (int attempt = 0; attempt < 2; ++attempt) {
        Client client = Acquire("/v1/speech_to_text", 30000, attempt > 0);
        if (!client) return ESP_ERR_NO_MEM;
        client_ = client;
        esp_http_client_set_header(client, "Content-Type", type);
        const esp_err_t result = esp_http_client_open(client, -1);
        if (result == ESP_OK && WriteChunk(client, head, n)) {
            sent_ = 0;
            failed_ = false;
            std::printf("HC mm asr open ms=%lld attempt=%d\n", static_cast<long long>((esp_timer_get_time() - start) / 1000),
                        attempt);
            return ESP_OK;
        }
        std::printf("HC mm asr open failed attempt=%d result=%s\n", attempt, esp_err_to_name(result));
        Abort();
    }
    LogHeap("asr_open_failed");
    return ESP_FAIL;
}

esp_err_t Transcriber::Write(const void* pcm, size_t bytes) {
    if (!client_ || failed_) return ESP_FAIL;
    if (!WriteChunk(static_cast<Client>(client_), pcm, bytes)) {
        failed_ = true;
        return ESP_FAIL;
    }
    sent_ += bytes;
    return ESP_OK;
}

esp_err_t Transcriber::End(char* text, size_t size) {
    text[0] = '\0';
    if (!client_ || failed_) {
        Abort();
        return ESP_FAIL;
    }
    Client client = static_cast<Client>(client_);
    char tail[64];
    const int n = std::snprintf(tail, sizeof(tail), "\r\n--%s--\r\n", boundary_);
    const int64_t start = esp_timer_get_time();
    if (!WriteChunk(client, tail, n) || !WriteChunk(client, nullptr, 0)) {
        Abort();
        return ESP_FAIL;
    }
    esp_err_t result = ESP_FAIL;
    if (esp_http_client_fetch_headers(client) >= -1) {
        const int status = esp_http_client_get_status_code(client);
        auto* body = static_cast<char*>(std::malloc(2048));
        auto* scratch = static_cast<char*>(std::malloc(1024));
        if (body && scratch) {
            const int len = ReadBody(client, body, 2048);
            long code = 0;
            ScanJson(body, len, scratch, 1024, [&](const char* k, const char* v) {
                if (std::strcmp(k, "text") == 0) std::snprintf(text, size, "%s", v);
                if (std::strcmp(k, "status_code") == 0) code = std::strtol(v, nullptr, 10);
            });
            result = status == 200 && code == 0 ? ESP_OK : ESP_FAIL;
            std::printf("HC mm asr status=%d code=%ld audio_ms=%u wait_ms=%lld chars=%u\n", status, code,
                        static_cast<unsigned>(sent_ / 16), static_cast<long long>((esp_timer_get_time() - start) / 1000),
                        static_cast<unsigned>(std::strlen(text)));
            if (result != ESP_OK) std::printf("HC mm asr error body=\"%.160s\"\n", body);
        }
        std::free(body);
        std::free(scratch);
    }
    Finish();
    return result;
}

void Transcriber::Abort() {
    if (client_) Release(false);
    client_ = nullptr;
}

void Transcriber::Finish() {
    if (client_) Release(true);
    client_ = nullptr;
}

// ------------------------------------------------------------------ Chat ----

esp_err_t Chat(const char* system, const Turn* turns, int count, int max_tokens, char* out, size_t size) {
    out[0] = '\0';
    if (!Configured()) return ESP_ERR_INVALID_STATE;
    size_t need = std::strlen(system) * 2 + 256;
    for (int i = 0; i < count; ++i) need += std::strlen(turns[i].text) * 2 + 48;
    auto* request = static_cast<char*>(std::malloc(need));
    if (!request) return ESP_ERR_NO_MEM;
    int len = std::snprintf(request, need,
                            "{\"model\":\"%s\",\"max_tokens\":%d,\"output_config\":{\"effort\":\"low\"},\"system\":\"",
                            kChatModel, max_tokens);
    int n = JsonEscape(system, request + len, need - len);
    if (n < 0) {
        std::free(request);
        return ESP_ERR_INVALID_SIZE;
    }
    len += n;
    len += std::snprintf(request + len, need - len, "\",\"messages\":[");
    for (int i = 0; i < count; ++i) {
        len += std::snprintf(request + len, need - len, "%s{\"role\":\"%s\",\"content\":\"", i ? "," : "",
                             turns[i].user ? "user" : "assistant");
        n = JsonEscape(turns[i].text, request + len, need - len);
        if (n < 0) {
            std::free(request);
            return ESP_ERR_INVALID_SIZE;
        }
        len += n;
        len += std::snprintf(request + len, need - len, "\"}");
    }
    len += std::snprintf(request + len, need - len, "]}");

    const int64_t start = esp_timer_get_time();
    const int status = PostJson("/anthropic/v1/messages", request, len, true);
    std::free(request);
    if (status < 0) return ESP_FAIL;
    Client client = shared;
    esp_err_t result = ESP_FAIL;
    {
        constexpr size_t kBody = 4096;
        auto* body = static_cast<char*>(std::malloc(kBody));
        auto* scratch = static_cast<char*>(std::malloc(1536));
        if (body && scratch) {
            const int got = ReadBody(client, body, kBody);
            size_t used = 0;
            char error[96] = "";
            int in_tokens = 0, out_tokens = 0;
            ScanJson(body, got, scratch, 1536, [&](const char* k, const char* v) {
                if (std::strcmp(k, "text") == 0) {
                    const size_t add = std::strlen(v);
                    if (used + add + 1 < size) {
                        std::memcpy(out + used, v, add);
                        used += add;
                        out[used] = '\0';
                    }
                } else if (std::strcmp(k, "message") == 0) {
                    std::snprintf(error, sizeof(error), "%s", v);
                } else if (std::strcmp(k, "input_tokens") == 0) {
                    in_tokens = std::atoi(v);
                } else if (std::strcmp(k, "output_tokens") == 0) {
                    out_tokens = std::atoi(v);
                }
            });
            result = status == 200 && used > 0 ? ESP_OK : ESP_FAIL;
            std::printf("HC mm chat status=%d ms=%lld in=%d out=%d chars=%u%s%s\n", status,
                        static_cast<long long>((esp_timer_get_time() - start) / 1000), in_tokens, out_tokens,
                        static_cast<unsigned>(used), error[0] ? " error=" : "", error);
        }
        std::free(body);
        std::free(scratch);
    }
    Release(true);
    return result;
}

// ---------------------------------------------------------------- Speech ----

namespace {

// Streams the SSE body: picks "audio" hex values apart into PCM and watches
// "status_code" without holding whole lines (an event can be 100 KB).
class SpeechParser {
public:
    SpeechParser(PcmSink sink, void* arg) : sink_(sink), arg_(arg) {}

    bool Feed(const char* data, size_t size) {
        for (size_t i = 0; i < size; ++i) {
            if (!Step(data[i])) return false;
        }
        return true;
    }

    bool Flush() {
        if (count_ && !sink_(samples_, count_, arg_)) return false;
        count_ = 0;
        return true;
    }

    long code() const { return code_; }
    size_t samples() const { return total_; }

private:
    enum class State { kOut, kString, kEscape, kAfterString, kAfterColon, kHex, kNumber };

    bool Step(char c) {
        switch (state_) {
            case State::kOut:
                if (c == '"') {
                    state_ = State::kString;
                    word_len_ = 0;
                }
                return true;
            case State::kString:
                if (c == '\\') {
                    state_ = State::kEscape;
                } else if (c == '"') {
                    word_[std::min<size_t>(word_len_, sizeof(word_) - 1)] = '\0';
                    state_ = State::kAfterString;
                } else if (word_len_ < sizeof(word_) - 1) {
                    word_[word_len_++] = c;
                } else {
                    word_len_ = sizeof(word_);   // too long to be a key we want
                }
                return true;
            case State::kEscape:
                state_ = State::kString;
                return true;
            case State::kAfterString:
                if (c == ' ' || c == '\n' || c == '\r' || c == '\t') return true;
                if (c == ':' && word_len_ < sizeof(word_)) {
                    std::memcpy(key_, word_, sizeof(key_));
                    state_ = State::kAfterColon;
                    return true;
                }
                state_ = State::kOut;
                return Step(c);
            case State::kAfterColon:
                if (c == ' ' || c == '\n' || c == '\r' || c == '\t') return true;
                if (c == '"' && std::strcmp(key_, "audio") == 0) {
                    state_ = State::kHex;
                    nibble_ = -1;
                    return true;
                }
                if ((c == '-' || (c >= '0' && c <= '9')) && std::strcmp(key_, "status_code") == 0) {
                    state_ = State::kNumber;
                    number_ = 0;
                    negative_ = c == '-';
                    if (c != '-') number_ = c - '0';
                    return true;
                }
                state_ = State::kOut;
                return Step(c);
            case State::kHex: {
                if (c == '"') {
                    state_ = State::kOut;
                    return true;
                }
                const int h = Hex(c);
                if (h < 0) return true;
                if (nibble_ < 0) {
                    nibble_ = h;
                    return true;
                }
                const uint8_t byte = static_cast<uint8_t>((nibble_ << 4) | h);
                nibble_ = -1;
                if (!low_valid_) {
                    low_ = byte;
                    low_valid_ = true;
                    return true;
                }
                low_valid_ = false;
                samples_[count_++] = static_cast<int16_t>(low_ | (byte << 8));
                ++total_;
                if (count_ == kSamples) return Flush();
                return true;
            }
            case State::kNumber:
                if (c >= '0' && c <= '9') {
                    number_ = number_ * 10 + (c - '0');
                    return true;
                }
                code_ = negative_ ? -number_ : number_;
                state_ = State::kOut;
                return Step(c);
        }
        return true;
    }

    static constexpr size_t kSamples = 480;
    PcmSink sink_;
    void* arg_;
    State state_ = State::kOut;
    char word_[16] = "";
    size_t word_len_ = 0;
    char key_[16] = "";
    int nibble_ = -1;
    uint8_t low_ = 0;
    bool low_valid_ = false;
    int16_t samples_[kSamples];
    size_t count_ = 0;
    size_t total_ = 0;
    long number_ = 0;
    bool negative_ = false;
    long code_ = 0;
};

}  // namespace

esp_err_t Speak(const char* text, PcmSink sink, void* arg) {
    if (!Configured()) return ESP_ERR_INVALID_STATE;
    const size_t need = std::strlen(text) * 2 + 512;
    auto* request = static_cast<char*>(std::malloc(need));
    if (!request) return ESP_ERR_NO_MEM;
    int len = std::snprintf(request, need, "{\"model\":\"%s\",\"text\":\"", kSpeechModel);
    const int n = JsonEscape(text, request + len, need - len);
    if (n < 0) {
        std::free(request);
        return ESP_ERR_INVALID_SIZE;
    }
    len += n;
    len += std::snprintf(request + len, need - len,
                         "\",\"stream\":true,\"stream_options\":{\"exclude_aggregated_audio\":true},"
                         "\"voice_setting\":{\"voice_id\":\"%s\",\"speed\":1.0,\"vol\":1.0,\"pitch\":0},"
                         "\"audio_setting\":{\"sample_rate\":16000,\"format\":\"pcm\",\"channel\":1},"
                         "\"language_boost\":\"auto\"}",
                         voice);
    const int64_t start = esp_timer_get_time();
    const int status = PostJson("/v1/t2a_v2", request, len, false);
    std::free(request);
    if (status < 0) return ESP_FAIL;
    Client client = shared;
    esp_err_t result = ESP_FAIL;
    bool complete = false;
    {
        auto* parser = new SpeechParser(sink, arg);
        static char buffer[1024];
        bool go_on = true;
        int64_t first = 0;
        if (status == 200) {
            int got;
            while (go_on && (got = esp_http_client_read(client, buffer, sizeof(buffer))) > 0) {
                const size_t before = parser->samples();
                go_on = parser->Feed(buffer, got);
                if (!first && parser->samples() != before) first = esp_timer_get_time();
            }
            if (go_on) go_on = parser->Flush();
            complete = go_on;
        } else {
            const int got = ReadBody(client, buffer, sizeof(buffer));
            std::printf("HC mm tts error status=%d body=\"%.160s\"\n", status, got > 0 ? buffer : "");
        }
        result = status == 200 && parser->code() == 0 && parser->samples() > 0 ? ESP_OK : ESP_FAIL;
        if (!go_on) result = ESP_ERR_INVALID_STATE;   // stopped by the sink
        std::printf("HC mm tts status=%d code=%ld first_ms=%lld total_ms=%lld audio_ms=%u stopped=%d\n", status,
                    parser->code(), first ? static_cast<long long>((first - start) / 1000) : -1LL,
                    static_cast<long long>((esp_timer_get_time() - start) / 1000),
                    static_cast<unsigned>(parser->samples() / 16), !go_on);
        delete parser;
    }
    Release(complete);
    return result;
}

}  // namespace mm
