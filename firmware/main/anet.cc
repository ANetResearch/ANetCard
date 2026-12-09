#include "anet.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_pm.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs.h>
#include <psa/crypto.h>

#include "app.h"
#include "hw.h"
#include "json.h"
#include "macpair.h"

namespace anet {
namespace {

constexpr char kNamespace[] = "anetcard";
constexpr char kSignPrefix[] = "ANETCARD-HMAC-SHA256";
constexpr size_t kResponseMin = 6 * 1024;
constexpr size_t kResponseMax = 32 * 1024;
constexpr int64_t kProviderTtlUs = 10LL * 60 * 1000000;
constexpr size_t kFileChunk = 768;  // raw bytes per piece; 1024 characters of base64
constexpr int kMaxAttempts = 3;

char base_url[96] = "";
uint8_t secret[32];
bool have_secret = false;
SemaphoreHandle_t call_lock = nullptr;
esp_pm_lock_handle_t cpu_lock = nullptr;
int64_t clock_offset_s = 0;  // the bridge's clock minus ours
Stats stats{};

// Buffers for one call, on the heap while the call lock is held, so that a
// call fits on small task stacks (the console's is 6 KB).
struct Scratch {
    char url[192];
    char message[320];
    char head[256];
    char first_open[96];
    char tail[96];
    char file_tail[176];
    char path[160];
    char get[224];
    char message_id[48];
    Provider found[kMaxProviders];
    Provider single;
};
Scratch* sc = nullptr;

class Session {
public:
    explicit Session(int wait_ms) {
        if (xSemaphoreTake(call_lock, pdMS_TO_TICKS(wait_ms)) != pdTRUE) return;
        locked_ = true;
        sc = static_cast<Scratch*>(std::calloc(1, sizeof(Scratch)));
    }
    ~Session() {
        if (!locked_) return;
        std::free(sc);
        sc = nullptr;
        xSemaphoreGive(call_lock);
    }
    bool locked() const { return locked_; }
    bool ok() const { return locked_ && sc != nullptr; }

private:
    bool locked_ = false;
};

struct Cached {
    char skill[40];
    Provider providers[kMaxProviders];
    int count;
    int preferred;
    int64_t at;
};
Cached cache[4];
int cache_next = 0;

// ------------------------------------------------------------- helpers ----

void Copy(char* out, size_t size, const char* text) { std::snprintf(out, size, "%s", text ? text : ""); }

int64_t NowMs() { return esp_timer_get_time() / 1000; }

esp_err_t LoadStr(const char* name, char* out, size_t size) {
    nvs_handle_t handle;
    esp_err_t result = nvs_open(kNamespace, NVS_READONLY, &handle);
    if (result != ESP_OK) return result;
    result = nvs_get_str(handle, name, out, &size);
    nvs_close(handle);
    return result;
}

esp_err_t SaveStr(const char* name, const char* value) {
    nvs_handle_t handle;
    esp_err_t result = nvs_open(kNamespace, NVS_READWRITE, &handle);
    if (result != ESP_OK) return result;
    result = value[0] ? nvs_set_str(handle, name, value) : nvs_erase_key(handle, name);
    if (result == ESP_ERR_NVS_NOT_FOUND) result = ESP_OK;
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    return result;
}

bool ParseHex(const char* hex, uint8_t* out, size_t bytes) {
    if (std::strlen(hex) != bytes * 2) return false;
    for (size_t i = 0; i < bytes; ++i) {
        unsigned v = 0;
        if (std::sscanf(hex + 2 * i, "%2x", &v) != 1) return false;
        out[i] = static_cast<uint8_t>(v);
    }
    return true;
}

void ToHex(const uint8_t* in, size_t n, char* out) {
    static const char kHex[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) {
        out[2 * i] = kHex[in[i] >> 4];
        out[2 * i + 1] = kHex[in[i] & 15];
    }
    out[2 * n] = '\0';
}

bool Sha256Two(const uint8_t* a, size_t a_len, const uint8_t* b, size_t b_len, uint8_t out[32]) {
    psa_hash_operation_t op = PSA_HASH_OPERATION_INIT;
    size_t n = 0;
    if (psa_hash_setup(&op, PSA_ALG_SHA_256) == PSA_SUCCESS && psa_hash_update(&op, a, a_len) == PSA_SUCCESS &&
        psa_hash_update(&op, b, b_len) == PSA_SUCCESS && psa_hash_finish(&op, out, 32, &n) == PSA_SUCCESS) {
        return true;
    }
    psa_hash_abort(&op);
    return false;
}

// HMAC-SHA256 with the 32-byte card secret (RFC 2104; the key is shorter than a block).
bool Hmac(const char* msg, size_t len, uint8_t out[32]) {
    uint8_t pad[64];
    uint8_t inner[32];
    std::memset(pad, 0x36, sizeof(pad));
    for (int i = 0; i < 32; ++i) pad[i] ^= secret[i];
    if (!Sha256Two(pad, sizeof(pad), reinterpret_cast<const uint8_t*>(msg), len, inner)) return false;
    std::memset(pad, 0x5C, sizeof(pad));
    for (int i = 0; i < 32; ++i) pad[i] ^= secret[i];
    const bool ok = Sha256Two(pad, sizeof(pad), inner, sizeof(inner), out);
    std::memset(pad, 0, sizeof(pad));
    return ok;
}

size_t Base64Len(size_t n) { return (n + 2) / 3 * 4; }

size_t Base64(const uint8_t* in, size_t n, char* out) {
    static const char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    size_t i = 0;
    for (; i + 2 < n; i += 3) {
        const uint32_t v = (in[i] << 16) | (in[i + 1] << 8) | in[i + 2];
        out[o++] = kAlphabet[v >> 18];
        out[o++] = kAlphabet[(v >> 12) & 63];
        out[o++] = kAlphabet[(v >> 6) & 63];
        out[o++] = kAlphabet[v & 63];
    }
    if (i < n) {
        const uint32_t v = (in[i] << 16) | (i + 1 < n ? in[i + 1] << 8 : 0);
        out[o++] = kAlphabet[v >> 18];
        out[o++] = kAlphabet[(v >> 12) & 63];
        out[o++] = i + 1 < n ? kAlphabet[(v >> 6) & 63] : '=';
        out[o++] = '=';
    }
    return o;
}

// --------------------------------------------------------------- HTTP ----

class Request {
public:
    ~Request() { Close(); }

    // Opens a signed request; the body (content_length bytes) follows with Write.
    esp_err_t Open(const char* method, const char* path, size_t content_length, int timeout_ms) {
        std::snprintf(sc->url, sizeof(sc->url), "%s%s", base_url, path);
        esp_http_client_config_t config{};
        config.url = sc->url;
        config.method = std::strcmp(method, "GET") == 0   ? HTTP_METHOD_GET
                        : std::strcmp(method, "PUT") == 0 ? HTTP_METHOD_PUT
                                                          : HTTP_METHOD_POST;
        config.timeout_ms = timeout_ms;
        config.buffer_size = 1536;
        config.buffer_size_tx = 1024;
        config.disable_auto_redirect = true;
        if (std::strncmp(base_url, "https:", 6) == 0) config.crt_bundle_attach = esp_crt_bundle_attach;
        client_ = esp_http_client_init(&config);
        if (!client_) return ESP_ERR_NO_MEM;

        uint8_t nonce_bytes[16];
        esp_fill_random(nonce_bytes, sizeof(nonce_bytes));
        char nonce[33];
        ToHex(nonce_bytes, sizeof(nonce_bytes), nonce);
        char when[24];
        std::snprintf(when, sizeof(when), "%lld", static_cast<long long>(time(nullptr) + clock_offset_s));
        const int n = std::snprintf(sc->message, sizeof(sc->message), "%s\n%s\n%s\n%s\n%s\n%u", kSignPrefix, method,
                                    path, when, nonce, static_cast<unsigned>(content_length));
        uint8_t mac[32];
        if (n <= 0 || n >= static_cast<int>(sizeof(sc->message)) || !Hmac(sc->message, n, mac)) return ESP_FAIL;
        char sign[65];
        ToHex(mac, sizeof(mac), sign);
        esp_http_client_set_header(client_, "X-ANet-Card", app::DeviceId());
        esp_http_client_set_header(client_, "X-ANet-Time", when);
        esp_http_client_set_header(client_, "X-ANet-Nonce", nonce);
        esp_http_client_set_header(client_, "X-ANet-Sign", sign);
        esp_http_client_set_header(client_, "A2A-Version", "1.0");
        if (content_length) esp_http_client_set_header(client_, "Content-Type", "application/json");
        const esp_err_t result = esp_http_client_open(client_, static_cast<int>(content_length));
        if (result == ESP_OK) open_ = true;
        return result;
    }

    bool Write(const char* data, size_t len) {
        while (len > 0) {
            const int n = esp_http_client_write(client_, data, static_cast<int>(len));
            if (n <= 0) return false;
            data += n;
            len -= n;
        }
        return true;
    }

    // Reads the status and the body (up to size - 1 bytes, NUL-terminated).
    int Finish(char* body, size_t size, size_t* len, bool* truncated) {
        *len = 0;
        *truncated = false;
        if (esp_http_client_fetch_headers(client_) < 0) return -1;
        const int status = esp_http_client_get_status_code(client_);
        while (true) {
            char sink[256];
            const bool room = *len + 1 < size;
            const int n = room ? esp_http_client_read(client_, body + *len, static_cast<int>(size - 1 - *len))
                               : esp_http_client_read(client_, sink, sizeof(sink));
            if (n <= 0) break;
            if (room) *len += n;
            else *truncated = true;
        }
        body[*len] = '\0';
        return status;
    }

    void Close() {
        if (!client_) return;
        if (open_) esp_http_client_close(client_);
        esp_http_client_cleanup(client_);
        client_ = nullptr;
        open_ = false;
    }

private:
    esp_http_client_handle_t client_ = nullptr;
    bool open_ = false;
};

// Learns the bridge's clock from a refusal so that the next signature fits.
bool AdoptClock(const char* body, size_t len) {
    const json::Value root = json::Parse(body, len);
    if (!root.Get("reason").Equals("clock")) return false;
    double bridge = 0;
    if (!root.Get("time").Num(&bridge)) return false;
    clock_offset_s = static_cast<int64_t>(bridge) - time(nullptr);
    std::printf("HC anet clock offset_s=%lld\n", static_cast<long long>(clock_offset_s));
    return true;
}

// One signed request with a body held in memory; retries once after a clock correction.
int Exchange(const char* method, const char* path, const char* body, char* response, size_t size, size_t* len,
             int timeout_ms) {
    const size_t body_len = body ? std::strlen(body) : 0;
    for (int attempt = 0; attempt < 2; ++attempt) {
        Request request;
        if (request.Open(method, path, body_len, timeout_ms) != ESP_OK) return -1;
        if (body_len && !request.Write(body, body_len)) return -1;
        bool truncated = false;
        const int status = request.Finish(response, size, len, &truncated);
        if (status == 401 && attempt == 0 && AdoptClock(response, *len)) continue;
        if (truncated) std::printf("HC anet response truncated path=%s size=%u\n", path, static_cast<unsigned>(size));
        return status;
    }
    return -1;
}

// ------------------------------------------------------------ providers ----

Cached* CacheFor(const char* skill) {
    for (auto& c : cache) {
        if (c.count && std::strcmp(c.skill, skill) == 0 && esp_timer_get_time() - c.at < kProviderTtlUs) return &c;
    }
    return nullptr;
}

void Forget(const char* skill) {
    for (auto& c : cache) {
        if (std::strcmp(c.skill, skill) == 0) c.count = 0;
    }
}

esp_err_t FindLocked(const char* skill, Provider* out, int max, int* count) {
    *count = 0;
    char* path = sc->path;
    std::snprintf(path, sizeof(sc->path), "/a2a/v1/agents?skill=%s&limit=12", skill);
    const size_t size = 12 * 1024;
    auto* body = static_cast<char*>(std::malloc(size));
    if (!body) return ESP_ERR_NO_MEM;
    size_t len = 0;
    const int status = Exchange("GET", path, nullptr, body, size, &len, 8000);
    if (status != 200) {
        std::printf("HC anet find skill=%s status=%d\n", skill, status);
        if (status == 401) Copy(stats.last_error, sizeof(stats.last_error), "bridge refused the card");
        std::free(body);
        return status < 0 ? ESP_ERR_INVALID_RESPONSE : ESP_FAIL;
    }
    const json::Value agents = json::Parse(body, len).Get("agents");
    for (int i = 0, n = agents.Size(); i < n && *count < max; ++i) {
        const json::Value a = agents.At(i);
        // Only agents whose signed card the node verified, and only free ones
        // (the card cannot approve payments).
        if (!a.Get("verification").Equals("VERIFIED")) continue;
        const json::Value charge = a.Get("charge");
        if (charge.ok() && !charge.Equals("free")) continue;
        Provider& p = out[*count];
        if (!a.Get("aid").Str(p.aid, sizeof(p.aid))) continue;
        if (!a.Get("name").Str(p.name, sizeof(p.name))) std::snprintf(p.name, sizeof(p.name), "%.12s", p.aid);
        ++*count;
    }
    std::printf("HC anet find skill=%s providers=%d listed=%d\n", skill, *count, agents.Size());
    std::free(body);
    return *count ? ESP_OK : ESP_ERR_NOT_FOUND;
}

// ------------------------------------------------------------ messages ----

const char* ShortState(const json::Value& state) {
    static const struct {
        const char* a2a;
        const char* name;
    } kStates[] = {
        {"TASK_STATE_COMPLETED", "completed"},   {"TASK_STATE_FAILED", "failed"},
        {"TASK_STATE_REJECTED", "rejected"},     {"TASK_STATE_CANCELED", "canceled"},
        {"TASK_STATE_INPUT_REQUIRED", "input-required"}, {"TASK_STATE_AUTH_REQUIRED", "auth-required"},
        {"TASK_STATE_SUBMITTED", "submitted"},   {"TASK_STATE_WORKING", "working"},
    };
    for (const auto& s : kStates) {
        if (state.Equals(s.a2a)) return s.name;
    }
    return "unknown";
}

bool Terminal(const char* state) {
    return std::strcmp(state, "submitted") != 0 && std::strcmp(state, "working") != 0 && std::strcmp(state, "unknown") != 0;
}

void Append(Result* r, const char* text, size_t len) {
    if (!r->output || r->output_size == 0) return;
    const size_t room = r->output_size - 1 - r->output_len;
    const size_t n = std::min(room, len);
    std::memcpy(r->output + r->output_len, text, n);
    r->output_len += n;
    r->output[r->output_len] = '\0';
}

// The answer of a finished task: the service's JSON object for a capability
// call (kept by the node as the observed state of the effect), or the text
// of the reply. Returns false when the service reported a failure.
bool TakeOutput(const json::Value& task, Result* r) {
    const json::Value artifacts = task.Get("artifacts");
    bool ok = true;
    for (int i = 0, n = artifacts.Size(); i < n; ++i) {
        const json::Value parts = artifacts.At(i).Get("parts");
        for (int j = 0, m = parts.Size(); j < m; ++j) {
            const json::Value part = parts.At(j);
            const json::Value data = part.Get("data");
            if (data.ok()) {
                const json::Value status = data.Get("status");
                if (status.ok() && !status.Equals("OK")) {
                    ok = false;
                    status.Str(r->reason, sizeof(r->reason));
                }
                const json::Value observed = data.Path("evidence.observed_state");
                if (observed.IsString() && r->output) {
                    // The observed state is the service's answer, as JSON text.
                    if (!observed.Str(r->output + r->output_len, r->output_size - r->output_len)) {
                        Copy(r->reason, sizeof(r->reason), "answer larger than the buffer");
                    }
                    r->output_len = std::strlen(r->output);
                } else {
                    Append(r, data.begin(), data.Length());
                }
                continue;
            }
            const json::Value text = part.Get("text");
            if (text.IsString() && r->output) {
                if (r->output_len) Append(r, "\n", 1);
                text.Str(r->output + r->output_len, r->output_size - r->output_len);
                r->output_len = std::strlen(r->output);
            }
        }
    }
    return ok;
}

void TakeReason(const json::Value& task, Result* r) {
    if (r->reason[0]) return;
    const json::Value meta = task.Get("metadata");
    if (meta.Get("anet.reason").Str(r->reason, sizeof(r->reason))) return;
    const json::Value parts = task.Path("status.message.parts");
    for (int i = 0, n = parts.Size(); i < n; ++i) {
        if (parts.At(i).Get("text").Str(r->reason, sizeof(r->reason))) return;
    }
    Copy(r->reason, sizeof(r->reason), r->state);
}

enum class Outcome { kDone, kRetry, kStop };

// Reads a JSON-RPC answer into r. The answer holds a task or a message.
Outcome Read(const char* body, size_t len, Result* r) {
    const json::Value root = json::Parse(body, len);
    if (!root.ok()) {
        Copy(r->reason, sizeof(r->reason), "unreadable answer");
        return Outcome::kRetry;
    }
    const json::Value error = root.Get("error");
    if (error.ok()) {
        error.Get("message").Str(r->reason, sizeof(r->reason));
        double code = 0;
        error.Get("code").Num(&code);
        Copy(r->state, sizeof(r->state), "error");
        // Invalid request or parameters fail the same way everywhere.
        return code == -32600 || code == -32602 ? Outcome::kStop : Outcome::kRetry;
    }
    const json::Value result = root.Get("result");
    json::Value task = result.Get("task");
    if (!task.ok() && result.Get("status").ok()) task = result;  // GetTask answers the task itself
    if (!task.ok()) {
        const json::Value message = result.Get("message");
        if (!message.ok()) {
            Copy(r->reason, sizeof(r->reason), "answer without task or message");
            return Outcome::kRetry;
        }
        Copy(r->state, sizeof(r->state), "completed");
        const json::Value parts = message.Get("parts");
        for (int i = 0, n = parts.Size(); i < n; ++i) {
            if (parts.At(i).Get("text").IsString() && r->output) {
                parts.At(i).Get("text").Str(r->output + r->output_len, r->output_size - r->output_len);
                r->output_len = std::strlen(r->output);
            }
        }
        return Outcome::kDone;
    }
    task.Get("id").Str(r->task_id, sizeof(r->task_id));
    Copy(r->state, sizeof(r->state), ShortState(task.Path("status.state")));
    if (!Terminal(r->state)) return Outcome::kDone;  // the caller polls
    if (std::strcmp(r->state, "completed") == 0) {
        r->output_len = 0;
        if (r->output && r->output_size) r->output[0] = '\0';
        if (TakeOutput(task, r)) return Outcome::kDone;
        Copy(r->state, sizeof(r->state), "failed");
        return Outcome::kRetry;
    }
    TakeReason(task, r);
    // Another provider may take what this one failed or refused; a task that
    // waits for payment or approval does not change by asking elsewhere.
    if (std::strcmp(r->state, "failed") == 0 || std::strcmp(r->state, "rejected") == 0) return Outcome::kRetry;
    return Outcome::kStop;
}

// Sends the message to one agent, streaming any files as raw parts.
Outcome SendTo(const Call& call, const char* aid, int64_t deadline_ms, Result* r, char* response, size_t size) {
    uint8_t rnd[8];
    esp_fill_random(rnd, sizeof(rnd));
    char rnd_hex[17];
    ToHex(rnd, sizeof(rnd), rnd_hex);
    char* message_id = sc->message_id;
    std::snprintf(message_id, sizeof(sc->message_id), "card-%s-%s", app::DeviceId(), rnd_hex);

    // A text task may run for minutes: send it without waiting and read it
    // back. A capability call answers within its timeout.
    const bool wait = call.skill != nullptr;
    char* head = sc->head;
    std::snprintf(head, sizeof(sc->head),
                  "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"SendMessage\",\"params\":{\"message\":{\"role\":"
                  "\"ROLE_USER\",\"messageId\":\"%s\",\"parts\":[",
                  message_id);
    char* first_open = sc->first_open;
    const size_t first_open_size = sizeof(sc->first_open);
    const char* first_close = "\"}";
    const char* args = call.args && call.args[0] ? call.args : "{}";
    int text_len = 0;
    if (call.skill) {
        std::snprintf(first_open, first_open_size, "{\"data\":{\"skill\":\"%s\",\"args\":", call.skill);
        first_close = "}}";
    } else {
        Copy(first_open, first_open_size, "{\"text\":\"");
        text_len = json::Escape(call.text, nullptr, 0);
    }
    char* tail = sc->tail;
    std::snprintf(tail, sizeof(sc->tail), "]},\"configuration\":{\"historyLength\":0%s}}}",
                  wait ? "" : ",\"returnImmediately\":true");

    size_t length = std::strlen(head) + std::strlen(first_open) + std::strlen(first_close) + std::strlen(tail) +
                    (call.skill ? std::strlen(args) : static_cast<size_t>(text_len));
    static constexpr char kFileHead[] = ",{\"raw\":\"";
    // The JSON after a file's bytes: its name and media type.
    auto file_tail = [&](const File& f) {
        char name[64];
        if (json::Escape(f.name ? f.name : "file", name, sizeof(name)) < 0) Copy(name, sizeof(name), "file");
        std::snprintf(sc->file_tail, sizeof(sc->file_tail), "\",\"filename\":\"%s\",\"mediaType\":\"%.64s\"}", name,
                      f.mime ? f.mime : "application/octet-stream");
        return sc->file_tail;
    };
    const int files = std::min(call.file_count, 8);
    for (int i = 0; i < files; ++i) {
        length += std::strlen(kFileHead) + Base64Len(call.files[i].size) + std::strlen(file_tail(call.files[i]));
    }

    char* path = sc->path;
    std::snprintf(path, sizeof(sc->path), "/a2a/v1/agents/%s/jsonrpc", aid);
    const int timeout = static_cast<int>(std::max<int64_t>(1000, deadline_ms - NowMs()));
    for (int attempt = 0; attempt < 2; ++attempt) {
        Request request;
        if (request.Open("POST", path, length, timeout) != ESP_OK) {
            Copy(r->reason, sizeof(r->reason), "bridge unreachable");
            macpair::NoteUnreachable();   // the Mac may have a new address
            return Outcome::kStop;  // the same bridge serves every provider
        }
        bool ok = request.Write(head, std::strlen(head)) && request.Write(first_open, std::strlen(first_open));
        if (ok && call.skill) {
            ok = request.Write(args, std::strlen(args));
        } else if (ok) {
            auto* escaped = static_cast<char*>(std::malloc(text_len + 1));
            ok = escaped && json::Escape(call.text, escaped, text_len + 1) == text_len && request.Write(escaped, text_len);
            std::free(escaped);
        }
        ok = ok && request.Write(first_close, std::strlen(first_close));
        uint8_t* raw = nullptr;
        char* b64 = nullptr;
        if (ok && files) {
            raw = static_cast<uint8_t*>(std::malloc(kFileChunk));
            b64 = static_cast<char*>(std::malloc(Base64Len(kFileChunk)));
            ok = raw && b64;
        }
        for (int i = 0; ok && i < files; ++i) {
            const File& f = call.files[i];
            ok = request.Write(kFileHead, std::strlen(kFileHead));
            for (size_t offset = 0; ok && offset < f.size;) {
                const size_t want = std::min(kFileChunk, f.size - offset);
                const int got = f.read(f.arg, offset, raw, want);
                if (got != static_cast<int>(want)) {
                    Copy(r->reason, sizeof(r->reason), "file read failed");
                    ok = false;
                    break;
                }
                ok = request.Write(b64, Base64(raw, want, b64));
                offset += want;
            }
            const char* after = file_tail(f);
            ok = ok && request.Write(after, std::strlen(after));
        }
        std::free(raw);
        std::free(b64);
        ok = ok && request.Write(tail, std::strlen(tail));
        if (!ok) {
            if (!r->reason[0]) Copy(r->reason, sizeof(r->reason), "request not sent");
            return Outcome::kRetry;
        }
        size_t len = 0;
        bool truncated = false;
        const int status = request.Finish(response, size, &len, &truncated);
        if (status == 401 && attempt == 0 && AdoptClock(response, len)) continue;
        if (status != 200) {
            std::snprintf(r->reason, sizeof(r->reason), status < 0 ? "no answer from the bridge" : "bridge status %d", status);
            if (status == 401) Copy(r->reason, sizeof(r->reason), "bridge refused the card");
            return status == 401 || status == 404 || status == 413 ? Outcome::kStop : Outcome::kRetry;
        }
        if (truncated) {
            Copy(r->reason, sizeof(r->reason), "answer larger than the buffer");
            return Outcome::kStop;
        }
        Outcome outcome = Read(response, len, r);
        // Not finished yet: read the task until it ends or the time is up.
        while (outcome == Outcome::kDone && !Terminal(r->state) && r->task_id[0]) {
            if (NowMs() >= deadline_ms) {
                Copy(r->reason, sizeof(r->reason), "timeout");
                return Outcome::kStop;
            }
            vTaskDelay(pdMS_TO_TICKS(wait ? 300 : 1000));
            char* get = sc->get;
            std::snprintf(get, sizeof(sc->get),
                          "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"GetTask\",\"params\":{\"id\":\"%s\","
                          "\"historyLength\":0}}",
                          r->task_id);
            const int timeout_left = static_cast<int>(std::max<int64_t>(1000, deadline_ms - NowMs()));
            if (Exchange("POST", path, get, response, size, &len, timeout_left) != 200) continue;
            outcome = Read(response, len, r);
        }
        return outcome;
    }
    return Outcome::kRetry;
}

struct Job {
    char skill[40];
    char* args;
    int timeout_ms;
    size_t output_size;
    Done done;
    void* arg;
};

void JobTask(void* param) {
    auto* job = static_cast<Job*>(param);
    Result r{};
    auto* out = static_cast<char*>(std::malloc(job->output_size));
    r.output = out;
    r.output_size = out ? job->output_size : 0;
    Call call;
    call.skill = job->skill;
    call.args = job->args;
    call.timeout_ms = job->timeout_ms;
    const esp_err_t status = Invoke(call, &r);
    job->done(status, r, job->arg);
    std::printf("HC anet job stack_free=%u\n", static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    std::free(out);
    std::free(job->args);
    std::free(job);
    vTaskDelete(nullptr);
}

}  // namespace

void Init() {
    call_lock = xSemaphoreCreateMutex();
    esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "anet", &cpu_lock);
    psa_crypto_init();
    LoadStr("anet_url", base_url, sizeof(base_url));
    char hex[72] = "";
    have_secret = LoadStr("anet_key", hex, sizeof(hex)) == ESP_OK && ParseHex(hex, secret, sizeof(secret));
    std::memset(hex, 0, sizeof(hex));
    stats.configured = Configured();
    std::printf("HC anet init configured=%d url=%s\n", Configured(), base_url[0] ? base_url : "-");
}

bool Configured() { return base_url[0] && have_secret; }

const char* VerifyNudge(const char* card, const char* seconds, const char* nonce, const char* mac_hex) {
    if (!have_secret) return "not_paired";
    char* end = nullptr;
    const long long t = std::strtoll(seconds, &end, 10);
    if (!end || *end || t <= 0) return "format";
    // The gateway's clock, as the card last learned it.
    const long long gateway_now = static_cast<long long>(time(nullptr)) + clock_offset_s;
    if (t < gateway_now - 300 || t > gateway_now + 300) return "clock";
    char msg[160];
    const int len = std::snprintf(msg, sizeof(msg), "ANETCARD-NUDGE\n%s\n%s\n%s", card, seconds, nonce);
    if (len <= 0 || len >= static_cast<int>(sizeof(msg))) return "format";
    uint8_t mac[32];
    if (!Hmac(msg, len, mac)) return "internal";
    static const char kHex[] = "0123456789abcdef";
    uint8_t diff = 0;
    for (int i = 0; i < 32; ++i) {
        diff |= static_cast<uint8_t>(mac_hex[2 * i] ^ kHex[mac[i] >> 4]);
        diff |= static_cast<uint8_t>(mac_hex[2 * i + 1] ^ kHex[mac[i] & 15]);
    }
    return diff ? "signature" : nullptr;
}

const char* Url() { return base_url; }

esp_err_t SetUrl(const char* url) {
    if (url[0] && std::strncmp(url, "http://", 7) != 0 && std::strncmp(url, "https://", 8) != 0) return ESP_ERR_INVALID_ARG;
    char clean[sizeof(base_url)];
    if (std::strlen(url) >= sizeof(clean)) return ESP_ERR_INVALID_SIZE;
    Copy(clean, sizeof(clean), url);
    for (size_t n = std::strlen(clean); n && clean[n - 1] == '/'; --n) clean[n - 1] = '\0';
    const esp_err_t result = SaveStr("anet_url", clean);
    if (result == ESP_OK) {
        Copy(base_url, sizeof(base_url), clean);
        for (auto& c : cache) c.count = 0;
        stats.configured = Configured();
    }
    return result;
}

esp_err_t SetKey(const char* hex) {
    uint8_t key[32];
    if (hex[0] && !ParseHex(hex, key, sizeof(key))) return ESP_ERR_INVALID_ARG;
    const esp_err_t result = SaveStr("anet_key", hex);
    if (result == ESP_OK) {
        std::memcpy(secret, key, sizeof(secret));
        have_secret = hex[0] != '\0';
        stats.configured = Configured();
    }
    std::memset(key, 0, sizeof(key));
    return result;
}

esp_err_t Find(const char* skill, Provider* out, int max, int* count) {
    *count = 0;
    if (!Configured()) return ESP_ERR_INVALID_STATE;
    if (!hw::NetConnected()) return ESP_ERR_INVALID_RESPONSE;
    Session session(20000);
    if (!session.locked()) return ESP_ERR_TIMEOUT;
    if (!session.ok()) return ESP_ERR_NO_MEM;
    return FindLocked(skill, out, max, count);
}

esp_err_t WhoAmI(char* out, size_t size) {
    if (!Configured()) return ESP_ERR_INVALID_STATE;
    Session session(20000);
    if (!session.locked()) return ESP_ERR_TIMEOUT;
    if (!session.ok()) return ESP_ERR_NO_MEM;
    size_t len = 0;
    const int status = Exchange("GET", "/v1/whoami", nullptr, out, size, &len, 20000);
    return status == 200 ? ESP_OK : status == 401 ? ESP_ERR_INVALID_STATE : ESP_FAIL;
}

esp_err_t Invoke(const Call& call, Result* r) {
    char* output = r->output;
    const size_t output_size = r->output_size;
    *r = Result{};
    r->output = output;
    r->output_size = output_size;
    if (r->output && r->output_size) r->output[0] = '\0';
    Copy(r->state, sizeof(r->state), "not-sent");
    if (!call.skill && !call.text) return ESP_ERR_INVALID_ARG;
    if (!Configured()) {
        Copy(r->reason, sizeof(r->reason), "not configured");
        return ESP_ERR_INVALID_STATE;
    }
    if (!hw::NetConnected()) {
        Copy(r->reason, sizeof(r->reason), "no network");
        return ESP_ERR_INVALID_RESPONSE;
    }
    const int64_t start = NowMs();
    const int64_t deadline = start + call.timeout_ms;
    Session session(call.timeout_ms);
    if (!session.ok()) {
        Copy(r->reason, sizeof(r->reason), session.locked() ? "out of memory" : "busy");
        return session.locked() ? ESP_ERR_NO_MEM : ESP_ERR_TIMEOUT;
    }
    esp_pm_lock_acquire(cpu_lock);

    Provider& single = sc->single;
    Provider* found = sc->found;
    const Provider* providers = found;
    int count = 0;
    int preferred = 0;
    Cached* cached = nullptr;
    esp_err_t result = ESP_OK;
    if (call.aid) {
        Copy(single.aid, sizeof(single.aid), call.aid);
        std::snprintf(single.name, sizeof(single.name), "%.12s", call.aid);
        providers = &single;
        count = 1;
    } else if ((cached = CacheFor(call.skill)) != nullptr) {
        providers = cached->providers;
        count = cached->count;
        preferred = cached->preferred;
    } else {
        result = FindLocked(call.skill, found, kMaxProviders, &count);
        if (result == ESP_OK) {
            cached = &cache[cache_next];
            cache_next = (cache_next + 1) % 4;
            Copy(cached->skill, sizeof(cached->skill), call.skill);
            std::memcpy(cached->providers, found, sizeof(sc->found));
            cached->count = count;
            cached->preferred = 0;
            cached->at = esp_timer_get_time();
            providers = cached->providers;
        } else {
            Copy(r->reason, sizeof(r->reason), result == ESP_ERR_NOT_FOUND ? "no provider" : "directory unavailable");
        }
    }

    const size_t size = std::clamp(r->output_size + 4096, kResponseMin, kResponseMax);
    auto* response = count ? static_cast<char*>(std::malloc(size)) : nullptr;
    if (count && !response) {
        Copy(r->reason, sizeof(r->reason), "out of memory");
        result = ESP_ERR_NO_MEM;
    }
    Outcome outcome = Outcome::kStop;
    const int attempts = response ? std::min(count, call.retry_elsewhere ? kMaxAttempts : 1) : 0;
    for (int k = 0; k < attempts && NowMs() < deadline; ++k) {
        const int index = (preferred + k) % count;
        const Provider& p = providers[index];
        r->reason[0] = '\0';
        r->task_id[0] = '\0';
        ++r->attempts;
        Copy(r->provider, sizeof(r->provider), p.name);
        outcome = SendTo(call, p.aid, deadline, r, response, size);
        std::printf("HC anet attempt provider=\"%s\" state=%s reason=\"%s\" ms=%lld\n", p.name, r->state, r->reason,
                    static_cast<long long>(NowMs() - start));
        if (outcome == Outcome::kDone) {
            if (cached) cached->preferred = index;
            break;
        }
        if (outcome == Outcome::kStop) break;
    }
    std::free(response);
    if (outcome != Outcome::kDone && cached && std::strcmp(r->reason, "bridge unreachable") != 0) {
        Forget(call.skill);  // the directory may have changed
    }
    if (result == ESP_OK && outcome != Outcome::kDone) result = ESP_FAIL;
    if (result == ESP_OK && std::strcmp(r->state, "completed") != 0) result = ESP_FAIL;
    r->elapsed_ms = static_cast<int>(NowMs() - start);

    ++stats.calls;
    stats.last_ms = r->elapsed_ms;
    Copy(stats.last_skill, sizeof(stats.last_skill), call.skill ? call.skill : "text");
    if (result != ESP_OK) {
        ++stats.failures;
        Copy(stats.last_error, sizeof(stats.last_error), r->reason[0] ? r->reason : r->state);
    } else {
        stats.last_error[0] = '\0';
    }
    std::printf("HC anet call skill=%s state=%s provider=\"%s\" attempts=%d ms=%d out=%u reason=\"%s\" heap_free=%u\n",
                call.skill ? call.skill : "text", r->state, r->provider, r->attempts, r->elapsed_ms,
                static_cast<unsigned>(r->output_len), r->reason, heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    esp_pm_lock_release(cpu_lock);
    return result;
}

esp_err_t Submit(const char* skill, const char* args, int timeout_ms, size_t output_size, Done done, void* arg) {
    if (!Configured() || !hw::NetConnected()) return ESP_ERR_INVALID_STATE;
    // A call needs about 16 KB at its peak (task stack, buffers).
    if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) < 12 * 1024 ||
        heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 28 * 1024) {
        return ESP_ERR_NO_MEM;
    }
    auto* job = static_cast<Job*>(std::calloc(1, sizeof(Job)));
    char* args_copy = args ? strdup(args) : strdup("{}");
    if (!job || !args_copy) {
        std::free(job);
        std::free(args_copy);
        return ESP_ERR_NO_MEM;
    }
    Copy(job->skill, sizeof(job->skill), skill);
    job->args = args_copy;
    job->timeout_ms = timeout_ms;
    job->output_size = output_size;
    job->done = done;
    job->arg = arg;
    if (xTaskCreate(JobTask, "anet_call", 5120, job, 4, nullptr) != pdPASS) {
        std::free(args_copy);
        std::free(job);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

Stats GetStats() { return stats; }

// --------------------------------------------------------- /v2 stream ----

esp_err_t Stream::Open(const char* method, const char* target, const char* content_type, int timeout_ms) {
    Close();
    if (!base_url[0] || !have_secret) return ESP_ERR_INVALID_STATE;
    struct Buffers {
        char url[224];
        char message[320];
    };
    auto* b = static_cast<Buffers*>(std::malloc(sizeof(Buffers)));
    if (!b) return ESP_ERR_NO_MEM;
    std::snprintf(b->url, sizeof(b->url), "%s%s", base_url, target);
    esp_http_client_config_t config{};
    config.url = b->url;
    config.method = std::strcmp(method, "GET") == 0 ? HTTP_METHOD_GET
                    : std::strcmp(method, "PUT") == 0 ? HTTP_METHOD_PUT
                                                      : HTTP_METHOD_POST;
    config.timeout_ms = timeout_ms;
    config.buffer_size = 1536;
    config.buffer_size_tx = 1024;
    config.disable_auto_redirect = true;
    auto* client = esp_http_client_init(&config);
    if (!client) {
        std::free(b);
        return ESP_ERR_NO_MEM;
    }
    client_ = client;
    chunked_ = config.method != HTTP_METHOD_GET;
    uint8_t nonce_bytes[16];
    esp_fill_random(nonce_bytes, sizeof(nonce_bytes));
    char nonce[33];
    ToHex(nonce_bytes, sizeof(nonce_bytes), nonce);
    char when[24];
    std::snprintf(when, sizeof(when), "%lld", static_cast<long long>(time(nullptr) + clock_offset_s));
    const int n = std::snprintf(b->message, sizeof(b->message), "%s\n%s\n%s\n%s\n%s\n%s", kSignPrefix, method, target,
                                when, nonce, chunked_ ? "-1" : "0");
    uint8_t mac[32];
    const bool signed_ok = n > 0 && n < static_cast<int>(sizeof(b->message)) && Hmac(b->message, n, mac);
    std::free(b);
    if (!signed_ok) return ESP_FAIL;
    char sign[65];
    ToHex(mac, sizeof(mac), sign);
    esp_http_client_set_header(client, "X-ANet-Card", app::DeviceId());
    esp_http_client_set_header(client, "X-ANet-Time", when);
    esp_http_client_set_header(client, "X-ANet-Nonce", nonce);
    esp_http_client_set_header(client, "X-ANet-Sign", sign);
    if (content_type && chunked_) esp_http_client_set_header(client, "Content-Type", content_type);
    const esp_err_t result = esp_http_client_open(client, chunked_ ? -1 : 0);
    if (result == ESP_OK) open_ = true;
    return result;
}

bool Stream::Write(const void* data, size_t len) {
    if (!open_ || !chunked_) return false;
    if (len == 0) return true;
    auto* client = static_cast<esp_http_client_handle_t>(client_);
    char size_line[12];
    const int n = std::snprintf(size_line, sizeof(size_line), "%x\r\n", static_cast<unsigned>(len));
    if (esp_http_client_write(client, size_line, n) != n) return false;
    const char* p = static_cast<const char*>(data);
    size_t left = len;
    while (left) {
        const int w = esp_http_client_write(client, p, static_cast<int>(left));
        if (w <= 0) return false;
        p += w;
        left -= w;
    }
    return esp_http_client_write(client, "\r\n", 2) == 2;
}

int Stream::Finish() {
    if (!open_) return -1;
    auto* client = static_cast<esp_http_client_handle_t>(client_);
    if (chunked_ && esp_http_client_write(client, "0\r\n\r\n", 5) != 5) return -1;
    if (esp_http_client_fetch_headers(client) < 0) return -1;
    return esp_http_client_get_status_code(client);
}

int Stream::Read(void* out, size_t len) {
    if (!open_) return -1;
    return esp_http_client_read(static_cast<esp_http_client_handle_t>(client_), static_cast<char*>(out),
                                static_cast<int>(len));
}

void Stream::Close() {
    if (!client_) return;
    auto* client = static_cast<esp_http_client_handle_t>(client_);
    if (open_) esp_http_client_close(client);
    esp_http_client_cleanup(client);
    client_ = nullptr;
    open_ = false;
}

int Http(const char* method, const char* target, const char* body, char* out, size_t size, size_t* len,
         int timeout_ms) {
    Session session(timeout_ms);
    if (!session.ok() || !base_url[0] || !have_secret) return -1;
    return Exchange(method, target, body, out, size, len, timeout_ms);
}

}  // namespace anet
