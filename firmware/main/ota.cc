#include "ota.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include <esp_app_desc.h>
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_ota_ops.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <psa/crypto.h>
#include <sdkconfig.h>

#include "anet.h"
#include "anode.h"
#include "cardsync.h"
#include "hw.h"
#include "json.h"
#include "store.h"

namespace ota {
namespace {

constexpr char kWebManifest[] = CONFIG_ANETCARD_OTA_URL;
constexpr char kMacManifest[] = "/v2/firmware/ota.json";
constexpr char kMacFiles[] = "/v2/firmware/";
constexpr int kTimeoutMs = 20000;
constexpr size_t kManifestMax = 2048;
constexpr size_t kChunk = 2048;
constexpr uint32_t kTaskStack = 8 * 1024;
// Self-check of a new image: it has run this long without a reset, the data
// volume mounts, and the card is back on a saved network.
constexpr int64_t kSelfCheckAfterUs = 30 * 1000000LL;
constexpr int64_t kNetworkWaitUs = 180 * 1000000LL;

SemaphoreHandle_t lock = nullptr;
Status status{};
std::atomic<bool> active{false};
bool verified = false;

struct Release {
    Source source;
    char version[24];
    char file[96];
    char sha256[65];
    uint32_t size;
} release{};

void Set(Phase phase, const char* error = nullptr) {
    xSemaphoreTake(lock, portMAX_DELAY);
    status.phase = phase;
    if (error) std::snprintf(status.error, sizeof(status.error), "%s", error);
    xSemaphoreGive(lock);
    std::printf("HC ota phase=%d error=%s\n", static_cast<int>(phase), error ? error : "-");
}

// "1.2.3" against "1.2.10": numeric fields, missing ones count as 0.
int Compare(const char* a, const char* b) {
    for (int i = 0; i < 3; ++i) {
        const long x = std::strtol(a, const_cast<char**>(&a), 10);
        const long y = std::strtol(b, const_cast<char**>(&b), 10);
        if (x != y) return x < y ? -1 : 1;
        if (*a == '.') ++a;
        if (*b == '.') ++b;
    }
    return 0;
}

bool IsHex64(const char* s) {
    if (std::strlen(s) != 64) return false;
    for (const char* p = s; *p; ++p) {
        if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f'))) return false;
    }
    return true;
}

// A response body from either source, read in pieces.
class Reader {
public:
    virtual ~Reader() = default;
    virtual int Open(const char* path) = 0;   // HTTP status, or -1
    virtual int Read(void* out, size_t len) = 0;
};

// ANet Local: paths below /v2/firmware/, signed like every gateway request.
class MacReader : public Reader {
public:
    int Open(const char* path) override {
        if (stream_.Open("GET", path, nullptr, kTimeoutMs) != ESP_OK) return -1;
        return stream_.Finish();
    }
    int Read(void* out, size_t len) override { return stream_.Read(out, len); }

private:
    anet::Stream stream_;
};

// GitHub Pages over HTTPS (IDF certificate bundle).
class WebReader : public Reader {
public:
    ~WebReader() override {
        if (client_) {
            esp_http_client_close(client_);
            esp_http_client_cleanup(client_);
        }
    }
    int Open(const char* url) override {
        esp_http_client_config_t cfg = {};
        cfg.url = url;
        cfg.timeout_ms = kTimeoutMs;
        cfg.buffer_size = 1536;
        cfg.buffer_size_tx = 1024;
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
        cfg.max_redirection_count = 3;
        client_ = esp_http_client_init(&cfg);
        if (!client_ || esp_http_client_open(client_, 0) != ESP_OK) return -1;
        if (esp_http_client_fetch_headers(client_) < 0) return -1;
        return esp_http_client_get_status_code(client_);
    }
    int Read(void* out, size_t len) override {
        return esp_http_client_read(client_, static_cast<char*>(out), static_cast<int>(len));
    }

private:
    esp_http_client_handle_t client_ = nullptr;
};

Reader* NewReader(Source source) {
    if (source == Source::kMac) return new (std::nothrow) MacReader;
    return new (std::nothrow) WebReader;
}

// Where a file named in the manifest is fetched from.
void FileLocation(Source source, const char* file, char* out, size_t size) {
    if (source == Source::kMac) {
        std::snprintf(out, size, "%s%s", kMacFiles, file);
        return;
    }
    const char* slash = std::strrchr(kWebManifest, '/');
    const int base = slash ? static_cast<int>(slash - kWebManifest + 1) : 0;
    std::snprintf(out, size, "%.*s%s", base, kWebManifest, file);
}

// The other network users finish first: a check or an installation needs the
// heap they would hold.
void QuietNetwork() {
    for (int i = 0; i < 600 && (anode::Busy() || cardsync::Busy()); ++i) vTaskDelay(pdMS_TO_TICKS(100));
    store::Release();
}

bool ParseManifest(const char* doc, size_t len, Source source) {
    const json::Value app = json::Parse(doc, len).Get("app");
    if (!app.IsObject()) return false;
    Release r{};
    r.source = source;
    double size = 0;
    if (!app.Get("version").Str(r.version, sizeof(r.version)) || !app.Get("file").Str(r.file, sizeof(r.file)) ||
        !app.Get("sha256").Str(r.sha256, sizeof(r.sha256)) || !app.Get("size").Num(&size)) {
        return false;
    }
    // A plain relative file name: no scheme, no parent directories.
    if (!r.version[0] || !r.file[0] || std::strstr(r.file, "..") || std::strchr(r.file, ':') || r.file[0] == '/' ||
        !IsHex64(r.sha256) || size <= 0) {
        return false;
    }
    r.size = static_cast<uint32_t>(size);
    release = r;
    return true;
}

void CheckTask(void* arg) {
    const Source source = static_cast<Source>(reinterpret_cast<uintptr_t>(arg));
    QuietNetwork();
    char* doc = static_cast<char*>(heap_caps_malloc(kManifestMax, MALLOC_CAP_8BIT));
    Reader* reader = doc ? NewReader(source) : nullptr;
    const char* error = nullptr;
    if (!reader) {
        error = "内存不足";
    } else {
        const int http = reader->Open(source == Source::kMac ? kMacManifest : kWebManifest);
        size_t len = 0;
        if (http == 200) {
            for (int n; len < kManifestMax - 1 && (n = reader->Read(doc + len, kManifestMax - 1 - len)) > 0;) len += n;
        }
        if (http != 200) error = http == 404 ? "没有可用的版本" : "无法连接更新服务";
        else if (!ParseManifest(doc, len, source)) error = "更新清单无效";
        std::printf("HC ota check source=%s http=%d bytes=%u\n", source == Source::kMac ? "mac" : "web", http,
                    static_cast<unsigned>(len));
    }
    delete reader;
    heap_caps_free(doc);
    if (error) {
        Set(Phase::kFailed, error);
    } else {
        xSemaphoreTake(lock, portMAX_DELAY);
        status.source = source;
        std::snprintf(status.available, sizeof(status.available), "%s", release.version);
        status.size = release.size;
        status.done = 0;
        status.error[0] = '\0';
        xSemaphoreGive(lock);
        Set(Compare(release.version, status.current) > 0 ? Phase::kAvailable : Phase::kUpToDate);
    }
    active = false;
    vTaskDelete(nullptr);
}

void InstallTask(void*) {
    QuietNetwork();
    const Release r = release;
    const esp_partition_t* slot = esp_ota_get_next_update_partition(nullptr);
    const char* error = nullptr;
    esp_ota_handle_t handle = 0;
    bool begun = false;
    uint8_t* buf = static_cast<uint8_t*>(heap_caps_malloc(kChunk, MALLOC_CAP_8BIT));
    Reader* reader = buf ? NewReader(r.source) : nullptr;
    psa_crypto_init();   // idempotent; TLS has normally done it already
    psa_hash_operation_t sha = PSA_HASH_OPERATION_INIT;
    if (psa_hash_setup(&sha, PSA_ALG_SHA_256) != PSA_SUCCESS) error = "内存不足";
    uint32_t done = 0;
    const int64_t t0 = esp_timer_get_time();
    if (error) {
    } else if (!slot || r.size > slot->size) {
        error = "映像超出分区大小";
    } else if (!reader) {
        error = "内存不足";
    } else {
        char where[192];
        FileLocation(r.source, r.file, where, sizeof(where));
        const int http = reader->Open(where);
        if (http != 200) {
            error = "无法下载映像";
        } else if (esp_ota_begin(slot, OTA_WITH_SEQUENTIAL_WRITES, &handle) != ESP_OK) {
            error = "无法写入备用分区";
        } else {
            begun = true;
            int n = 0;
            while (done < r.size && (n = reader->Read(buf, std::min<size_t>(kChunk, r.size - done))) > 0) {
                psa_hash_update(&sha, buf, n);
                if (esp_ota_write(handle, buf, n) != ESP_OK) {
                    error = "写入失败";
                    break;
                }
                done += n;
                xSemaphoreTake(lock, portMAX_DELAY);
                status.done = done;
                xSemaphoreGive(lock);
            }
            if (!error && done != r.size) error = "下载中断";
        }
    }
    uint8_t digest[32];
    size_t digest_len = 0;
    const bool hashed = psa_hash_finish(&sha, digest, sizeof(digest), &digest_len) == PSA_SUCCESS && digest_len == 32;
    psa_hash_abort(&sha);
    if (!error && !hashed) error = "校验和不符";
    if (!error) {
        char hex[65];
        for (int i = 0; i < 32; ++i) std::snprintf(hex + i * 2, 3, "%02x", digest[i]);
        if (std::strcmp(hex, r.sha256) != 0) error = "校验和不符";
    }
    delete reader;
    heap_caps_free(buf);
    if (begun) {
        if (error) {
            esp_ota_abort(handle);
        } else {
            // Checks the image and its signature against the running image's key.
            const esp_err_t end = esp_ota_end(handle);
            if (end == ESP_ERR_OTA_VALIDATE_FAILED) error = "签名或映像校验失败";
            else if (end != ESP_OK) error = "映像校验失败";
            else if (esp_ota_set_boot_partition(slot) != ESP_OK) error = "无法切换启动分区";
        }
    }
    std::printf("HC ota install version=%s bytes=%lu ms=%lld slot=%s result=%s\n", r.version,
                static_cast<unsigned long>(done), (esp_timer_get_time() - t0) / 1000, slot ? slot->label : "-",
                error ? error : "ok");
    Set(error ? Phase::kFailed : Phase::kReady, error);
    active = false;
    vTaskDelete(nullptr);
}

// The phase is set before the task starts, so the task's own result is never overwritten.
bool Start(TaskFunction_t fn, void* arg, const char* name, Phase phase) {
    bool expected = false;
    if (!active.compare_exchange_strong(expected, true)) return false;
    Set(phase);
    if (xTaskCreate(fn, name, kTaskStack, arg, 3, nullptr) != pdPASS) {
        active = false;
        Set(Phase::kFailed, "内存不足");
        return false;
    }
    return true;
}

}  // namespace

void Init() {
    lock = xSemaphoreCreateMutex();
    std::snprintf(status.current, sizeof(status.current), "%s", esp_app_get_description()->version);
    const esp_partition_t* running = esp_ota_get_running_partition();
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    if (running && esp_ota_get_state_partition(running, &state) == ESP_OK) {
        status.pending_verify = state == ESP_OTA_IMG_PENDING_VERIFY;
    }
    std::printf("HC ota running=%s version=%s pending_verify=%d\n", running ? running->label : "-", status.current,
                status.pending_verify);
}

void Tick(int64_t now) {
    if (!status.pending_verify || verified || now < kSelfCheckAfterUs) return;
    char ssids[4][33];
    const bool needs_network = hw::NetSavedNetworks(ssids, 4) > 0;
    const bool network_ok = !needs_network || hw::NetConnected();
    if (!network_ok && now < kNetworkWaitUs) return;
    const bool store_ok = store::Ready();
    std::printf("HC ota self_check store=%d network=%d (needed=%d)\n", store_ok, network_ok, needs_network);
    if (store_ok && network_ok) {
        esp_ota_mark_app_valid_cancel_rollback();
        verified = true;
        xSemaphoreTake(lock, portMAX_DELAY);
        status.pending_verify = false;
        xSemaphoreGive(lock);
        std::printf("HC ota confirmed version=%s\n", status.current);
    } else {
        std::printf("HC ota self_check failed: returning to the previous image\n");
        esp_ota_mark_app_invalid_rollback_and_reboot();
    }
}

bool Check(bool prefer_web) {
    const Source source = !prefer_web && anet::Configured() ? Source::kMac : Source::kWeb;
    if (!hw::NetConnected()) {
        Set(Phase::kFailed, "未连接网络");
        return false;
    }
    return Start(CheckTask, reinterpret_cast<void*>(static_cast<uintptr_t>(source)), "ota_check", Phase::kChecking);
}

bool Install() {
    if (Get().phase != Phase::kAvailable) return false;
    xSemaphoreTake(lock, portMAX_DELAY);
    status.done = 0;
    xSemaphoreGive(lock);
    return Start(InstallTask, nullptr, "ota_install", Phase::kInstalling);
}

bool Active() { return active.load(); }

bool Reject() {
    if (!Get().pending_verify || verified) return false;
    std::printf("HC ota rejected: returning to the previous image\n");
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_ota_mark_app_invalid_rollback_and_reboot();
    return false;   // only reached when there is no previous image
}

Status Get() {
    xSemaphoreTake(lock, portMAX_DELAY);
    Status s = status;
    xSemaphoreGive(lock);
    return s;
}

void PrintStatus() {
    const Status s = Get();
    std::printf("HC ota phase=%d source=%s current=%s available=%s size=%lu done=%lu pending_verify=%d error=%s\n",
                static_cast<int>(s.phase), s.source == Source::kMac ? "mac" : "web", s.current,
                s.available[0] ? s.available : "-", static_cast<unsigned long>(s.size),
                static_cast<unsigned long>(s.done), s.pending_verify, s.error[0] ? s.error : "-");
}

}  // namespace ota
