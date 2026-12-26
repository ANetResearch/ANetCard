#include "anetlite_idf.h"

#include <sdkconfig.h>

#include <freertos/FreeRTOS.h>   // first: esp_freertos_hooks.h reaches portmacro.h without it
#include <esp_crt_bundle.h>
#include <esp_freertos_hooks.h>
#include <esp_http_client.h>
#include <esp_tls.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>
#include <sys/time.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>

#include "anetlite/anetlite.h"

namespace anetlite_idf {

namespace {

// Response headers arrive (as events) before the status code is available;
// they are kept here and passed on after it, as HttpResponse expects. The
// library reads only a few short ones (Retry-After, X-ANet-TS-Floor);
// headers that do not fit are dropped.
struct Headers {
    char buf[512];
    size_t used = 0;
    int tls_flags = 0;   // certificate verification flags of the last failed connection
    void add(const char* k, const char* v) {
        size_t kl = strlen(k) + 1, vl = strlen(v) + 1;
        if (used + kl + vl > sizeof buf) return;
        memcpy(buf + used, k, kl);
        memcpy(buf + used + kl, v, vl);
        used += kl + vl;
    }
    void replay(anetlite::HttpResponse& r) const {
        for (size_t o = 0; o < used;) {
            const char* k = buf + o;
            const char* v = k + strlen(k) + 1;
            r.header(k, v);
            o = static_cast<size_t>(v - buf) + strlen(v) + 1;
        }
    }
};

esp_err_t on_event(esp_http_client_event_t* evt) {
    auto* h = static_cast<Headers*>(evt->user_data);
    if (evt->event_id == HTTP_EVENT_ON_HEADER && h && evt->header_key && evt->header_value)
        h->add(evt->header_key, evt->header_value);
    if (evt->event_id == HTTP_EVENT_ERROR && h && evt->data) {
        int code = 0, flags = 0;
        esp_tls_get_and_clear_last_error(static_cast<esp_tls_error_handle_t>(evt->data), &code, &flags);
        if (flags) h->tls_flags = flags;
    }
    return ESP_OK;
}

// Turns for the idle task while a connection opens. A full TLS handshake
// checks the server's certificate chain and computes the key exchange in
// software: several seconds of computation without a blocking call. At any
// priority above idle, the idle task does not run in that time and misses
// the task watchdog (5 s), and lower-priority tasks (the UI) stall as well.
// While a connection opens, a timer lowers the opening task to idle priority
// every kIdleTurnUs; the waiting tasks run, then the idle task, whose hook
// (after the watchdog's) puts the priority back. A turn costs the handshake
// about a millisecond plus the waiting work; the watchdog is unchanged.
constexpr uint64_t kIdleTurnUs = 250000;

struct IdleTurns {
    esp_timer_handle_t timer = nullptr;
    bool ready = false;                       // timer created, hook registered
    std::atomic<TaskHandle_t> task{nullptr};  // the task opening a connection
    UBaseType_t priority = 0;                 // its priority
    std::atomic<bool> lowered{false};         // at idle priority until the idle task runs
};
IdleTurns turns;

// esp_timer task: the opening task drops to idle priority. The scheduler is
// suspended so that the idle hook and the end of the opening (the other
// writers) see the change whole.
void lower_for_idle(void*) {
    vTaskSuspendAll();
    TaskHandle_t task = turns.task.load();
    if (task && !turns.lowered.load()) {
        turns.lowered = true;
        vTaskPrioritySet(task, tskIDLE_PRIORITY);
    }
    xTaskResumeAll();
}

// Idle hook: the idle task has run; the opening task gets its priority back.
bool restore_after_idle() {
    if (!turns.lowered.load()) return true;
    vTaskSuspendAll();
    TaskHandle_t task = turns.task.load();
    if (task && turns.lowered.load()) {
        turns.lowered = false;
        vTaskPrioritySet(task, turns.priority);
    }
    xTaskResumeAll();
    return true;
}

// For the life of the object (one esp_http_client_open that opens a new
// connection), the calling task gives the idle task its turns. Nothing
// happens for a kept connection, for a task already at idle priority, while
// another task holds the turns, or if the timer or the hook cannot be set up.
class IdleTurnsWhileOpening {
public:
    explicit IdleTurnsWhileOpening(bool opening) {
        const UBaseType_t priority = uxTaskPriorityGet(nullptr);
        if (!opening || priority <= tskIDLE_PRIORITY || !setup()) return;
        vTaskSuspendAll();
        const bool free = turns.task.load() == nullptr;
        if (free) {
            turns.priority = priority;
            turns.lowered = false;
            turns.task = xTaskGetCurrentTaskHandle();
        }
        xTaskResumeAll();
        if (!free) return;
        if (esp_timer_start_periodic(turns.timer, kIdleTurnUs) != ESP_OK) {
            turns.task = nullptr;
            return;
        }
        priority_ = priority;
        held_ = true;
    }
    ~IdleTurnsWhileOpening() {
        if (!held_) return;
        // Callbacks run in the esp_timer task, above this one: none is under
        // way here, and none starts after the stop.
        esp_timer_stop(turns.timer);
        vTaskSuspendAll();
        const bool lowered = turns.lowered.load();
        turns.lowered = false;
        turns.task = nullptr;
        xTaskResumeAll();
        if (lowered) vTaskPrioritySet(nullptr, priority_);
    }
    IdleTurnsWhileOpening(const IdleTurnsWhileOpening&) = delete;
    IdleTurnsWhileOpening& operator=(const IdleTurnsWhileOpening&) = delete;

private:
    static bool setup() {
        if (turns.ready) return true;
        if (!turns.timer) {
            esp_timer_create_args_t args = {};
            args.callback = lower_for_idle;
            args.dispatch_method = ESP_TIMER_TASK;
            args.name = "idle_turn";
            if (esp_timer_create(&args, &turns.timer) != ESP_OK) {
                turns.timer = nullptr;
                return false;
            }
        }
        if (esp_register_freertos_idle_hook_for_cpu(restore_after_idle, xPortGetCoreID()) != ESP_OK) return false;
        turns.ready = true;
        return true;
    }
    UBaseType_t priority_ = 0;
    bool held_ = false;
};

}  // namespace

HttpTransport::HttpTransport(const char* base_url, int timeout_ms, bool persistent)
    : base_(base_url), timeout_ms_(timeout_ms), persistent_(persistent) {}

HttpTransport::~HttpTransport() { drop(); }

void HttpTransport::drop() {
    if (client_) {
        auto c = static_cast<esp_http_client_handle_t>(client_);
        esp_http_client_close(c);
        esp_http_client_cleanup(c);
        client_ = nullptr;
    }
    delete static_cast<Headers*>(headers_);
    headers_ = nullptr;
    sent_count_ = 0;
}

void HttpTransport::reset() { drop(); }

void HttpTransport::use_ca(const char* pem) {
    drop();   // the trust setting is part of the client's configuration
    ca_pem = pem;
}

bool HttpTransport::verify_failed() const {
    return headers_ && static_cast<const Headers*>(headers_)->tls_flags != 0;
}

void HttpTransport::close() {
    if (client_) esp_http_client_close(static_cast<esp_http_client_handle_t>(client_));
}

bool HttpTransport::exchange(const anetlite::HttpRequest& req, anetlite::HttpResponse& resp) {
    bool reused = false, delivered = false;
    bool ok = attempt(req, resp, &reused, &delivered);
    if (!ok && reused && !delivered && client_) {
        // The server closed the kept connection: once more on a new one.
        esp_http_client_close(static_cast<esp_http_client_handle_t>(client_));
        ok = attempt(req, resp, &reused, &delivered);
    }
    if (!persistent_) {
        drop();
    } else if (client_) {
        auto c = static_cast<esp_http_client_handle_t>(client_);
        if (!ok || !esp_http_client_is_persistent_connection(c)) esp_http_client_close(c);
    }
    return ok;
}

bool HttpTransport::attempt(const anetlite::HttpRequest& req, anetlite::HttpResponse& resp, bool* reused,
                            bool* delivered) {
    *reused = *delivered = false;
    size_t bl = strlen(base_), pl = strlen(req.path);
    char* url = new (std::nothrow) char[bl + pl + 1];
    if (!url) return false;
    memcpy(url, base_, bl);
    memcpy(url + bl, req.path, pl + 1);
    if (!client_) {
        Headers* hdrs = new (std::nothrow) Headers;
        if (!hdrs) {
            delete[] url;
            return false;
        }
        esp_http_client_config_t cfg = {};
        cfg.url = url;
        cfg.timeout_ms = timeout_ms_;
        cfg.buffer_size = rx_buffer;
        cfg.buffer_size_tx = tx_buffer;
        cfg.disable_auto_redirect = true;
        cfg.keep_alive_enable = false;   // TCP keep-alive probes: not needed for short-lived use
#ifdef CONFIG_ESP_TLS_CLIENT_SESSION_TICKETS
        cfg.save_client_session = persistent_;
#endif
        cfg.event_handler = on_event;
        cfg.user_data = hdrs;
        if (strncmp(base_, "https:", 6) == 0) {
            if (ca_pem) cfg.cert_pem = ca_pem;
            else cfg.crt_bundle_attach = esp_crt_bundle_attach;
        }
        esp_http_client_handle_t c = esp_http_client_init(&cfg);
        if (!c) {
            delete[] url;
            delete hdrs;
            return false;
        }
        client_ = c;
        headers_ = hdrs;
    } else if (esp_http_client_set_url(static_cast<esp_http_client_handle_t>(client_), url) != ESP_OK) {
        delete[] url;
        return false;
    }
    delete[] url;
    auto c = static_cast<esp_http_client_handle_t>(client_);
    auto* hdrs = static_cast<Headers*>(headers_);
    hdrs->used = 0;
    hdrs->tls_flags = 0;
    esp_http_client_set_method(c, strcmp(req.method, "GET") == 0 ? HTTP_METHOD_GET : HTTP_METHOD_POST);
    // Headers stay set on the client between requests: the last request's go first.
    for (int i = 0; i < sent_count_; ++i) esp_http_client_delete_header(c, sent_[i]);
    sent_count_ = 0;
    for (int i = 0; i < req.header_count; ++i) {
        esp_http_client_set_header(c, req.headers[i].name, req.headers[i].value);
        if (sent_count_ < 10) snprintf(sent_[sent_count_++], sizeof sent_[0], "%s", req.headers[i].name);
    }
    *reused = esp_http_client_get_state(c) >= HTTP_STATE_CONNECTED;
    uint64_t len = req.source ? req.content_length : req.body_len;
    bool ok = len <= 0x7fffffff;
    if (ok) {
        IdleTurnsWhileOpening turns_while_opening(!*reused);   // a new connection: the TLS handshake
        ok = esp_http_client_open(c, static_cast<int>(len)) == ESP_OK;
    }
    if (ok && len) {
        if (req.source) {
            uint8_t* buf = new (std::nothrow) uint8_t[1024];
            ok = buf != nullptr;
            for (uint64_t off = 0; ok && off < len;) {
                size_t n = len - off < 1024 ? static_cast<size_t>(len - off) : 1024;
                ok = req.source->read(off, buf, n);
                for (size_t w = 0; ok && w < n;) {
                    int k = esp_http_client_write(c, reinterpret_cast<const char*>(buf) + w, static_cast<int>(n - w));
                    if (k <= 0) ok = false;
                    else w += static_cast<size_t>(k);
                }
                off += n;
            }
            delete[] buf;
        } else {
            const char* p = reinterpret_cast<const char*>(req.body);
            for (size_t w = 0; ok && w < req.body_len;) {
                int k = esp_http_client_write(c, p + w, static_cast<int>(req.body_len - w));
                if (k <= 0) ok = false;
                else w += static_cast<size_t>(k);
            }
        }
    }
    if (ok) ok = esp_http_client_fetch_headers(c) >= 0;
    if (ok) {
        *delivered = true;
        resp.status(esp_http_client_get_status_code(c));
        hdrs->replay(resp);
        uint8_t* buf = new (std::nothrow) uint8_t[1024];
        ok = buf != nullptr;
        while (ok) {
            int n = esp_http_client_read(c, reinterpret_cast<char*>(buf), 1024);
            if (n < 0) ok = false;
            else if (n == 0) break;
            else if (!resp.body(buf, static_cast<size_t>(n))) ok = false;
        }
        delete[] buf;
        if (ok && !esp_http_client_is_complete_data_received(c)) ok = false;
    }
    return ok;
}

int NvsStorage::get(const char* key, uint8_t* buf, size_t cap) {
    nvs_handle_t h;
    if (nvs_open(ns_, NVS_READONLY, &h) != ESP_OK) return -1;
    size_t n = 0;
    int out = -1;
    if (nvs_get_blob(h, key, nullptr, &n) == ESP_OK) {
        out = static_cast<int>(n);
        if (buf && n <= cap && nvs_get_blob(h, key, buf, &n) != ESP_OK) out = -1;
    }
    nvs_close(h);
    return out;
}

bool NvsStorage::set(const char* key, const uint8_t* data, size_t n) {
    nvs_handle_t h;
    if (nvs_open(ns_, NVS_READWRITE, &h) != ESP_OK) return false;
    bool ok = nvs_set_blob(h, key, data, n) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

bool NvsStorage::erase(const char* key) {
    nvs_handle_t h;
    if (nvs_open(ns_, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t e = nvs_erase_key(h, key);
    bool ok = (e == ESP_OK || e == ESP_ERR_NVS_NOT_FOUND) && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

uint64_t SystemClock::now_ms() {
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return static_cast<uint64_t>(tv.tv_sec) * 1000u + static_cast<uint64_t>(tv.tv_usec) / 1000u;
}

void HwRandom::fill(uint8_t* p, size_t n) { esp_fill_random(p, n); }

static uint64_t us_now() { return static_cast<uint64_t>(esp_timer_get_time()); }

double pow_rate(uint64_t attempts) { return anetlite::pow_measure_rate(attempts, us_now); }

}  // namespace anetlite_idf
