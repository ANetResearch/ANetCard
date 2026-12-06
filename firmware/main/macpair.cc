#include "macpair.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/inet.h>
#include <nvs.h>
#include <psa/crypto.h>

#include "anet.h"
#include "app.h"
#include "json.h"

namespace macpair {
namespace {

constexpr char kNamespace[] = "anetcard";
constexpr int64_t kConfirmWindowUs = 120LL * 1000000;   // the user confirms on the Mac
constexpr int64_t kRediscoverEveryUs = 30LL * 1000000;

std::atomic<State> state{State::kIdle};
std::atomic<bool> cancel{false};
bool quiet_start = false;
std::atomic<bool> probing{false};
char name[40] = "";
int code = 0;
char error[48] = "";
char base[48] = "";
char gateway_name[40] = "";
char gateway_id[16] = "";
char pending_id[16] = "";
bool gateway_loaded = false;
std::atomic<int64_t> unreachable_at{0};
int64_t last_rediscovery = 0;

void LoadGateway() {
    if (gateway_loaded) return;
    gateway_loaded = true;
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) != ESP_OK) return;
    size_t size = sizeof(gateway_name);
    if (nvs_get_str(h, "anet_gw", gateway_name, &size) != ESP_OK) gateway_name[0] = '\0';
    size = sizeof(gateway_id);
    if (nvs_get_str(h, "anet_gid", gateway_id, &size) != ESP_OK) gateway_id[0] = '\0';
    nvs_close(h);
}

void SaveGateway(const char* id, const char* value) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, "anet_gw", value);
    nvs_set_str(h, "anet_gid", id);
    nvs_commit(h);
    nvs_close(h);
    std::snprintf(gateway_name, sizeof(gateway_name), "%s", value);
    std::snprintf(gateway_id, sizeof(gateway_id), "%s", id);
    gateway_loaded = true;
}

void Fail(const char* why) {
    std::snprintf(error, sizeof(error), "%s", why);
    std::printf("HC macpair failed reason=%s\n", why);
    state = State::kFailed;
}

void ToHex(const uint8_t* in, size_t n, char* out) {
    static const char kHex[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) {
        out[2 * i] = kHex[in[i] >> 4];
        out[2 * i + 1] = kHex[in[i] & 15];
    }
    out[2 * n] = '\0';
}

bool FromHex(const char* hex, uint8_t* out, size_t n) {
    if (std::strlen(hex) != 2 * n) return false;
    for (size_t i = 0; i < n; ++i) {
        unsigned v = 0;
        if (std::sscanf(hex + 2 * i, "%2x", &v) != 1) return false;
        out[i] = static_cast<uint8_t>(v);
    }
    return true;
}

// SHA-256 over up to four parts.
bool Sha256(const uint8_t* const* parts, const size_t* lens, int count, uint8_t out[32]) {
    psa_hash_operation_t op = PSA_HASH_OPERATION_INIT;
    size_t n = 0;
    bool ok = psa_hash_setup(&op, PSA_ALG_SHA_256) == PSA_SUCCESS;
    for (int i = 0; ok && i < count; ++i) ok = psa_hash_update(&op, parts[i], lens[i]) == PSA_SUCCESS;
    ok = ok && psa_hash_finish(&op, out, 32, &n) == PSA_SUCCESS;
    if (!ok) psa_hash_abort(&op);
    return ok;
}

// HMAC-SHA256 (RFC 2104) for keys of up to 64 bytes.
bool Hmac(const uint8_t* key, size_t key_len, const uint8_t* msg, size_t len, uint8_t out[32]) {
    if (key_len > 64) return false;
    uint8_t pad[64];
    uint8_t inner[32];
    std::memset(pad, 0x36, sizeof(pad));
    for (size_t i = 0; i < key_len; ++i) pad[i] ^= key[i];
    const uint8_t* p1[] = {pad, msg};
    const size_t l1[] = {sizeof(pad), len};
    bool ok = Sha256(p1, l1, 2, inner);
    std::memset(pad, 0x5C, sizeof(pad));
    for (size_t i = 0; i < key_len; ++i) pad[i] ^= key[i];
    const uint8_t* p2[] = {pad, inner};
    const size_t l2[] = {sizeof(pad), sizeof(inner)};
    ok = ok && Sha256(p2, l2, 2, out);
    std::memset(pad, 0, sizeof(pad));
    std::memset(inner, 0, sizeof(inner));
    return ok;
}

// POST a JSON body; the answer (status) and up to size - 1 bytes of its body.
int Post(const char* path, const char* body, char* out, size_t size) {
    char url[96];
    std::snprintf(url, sizeof(url), "%s%s", base, path);
    esp_http_client_config_t config = {};
    config.url = url;
    config.method = HTTP_METHOD_POST;
    config.timeout_ms = 6000;
    config.buffer_size = 1024;
    config.buffer_size_tx = 512;
    config.disable_auto_redirect = true;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return -1;
    esp_http_client_set_header(client, "Content-Type", "application/json");
    int status = -1;
    const int len = static_cast<int>(std::strlen(body));
    if (esp_http_client_open(client, len) == ESP_OK && esp_http_client_write(client, body, len) == len &&
        esp_http_client_fetch_headers(client) >= 0) {
        status = esp_http_client_get_status_code(client);
        int got = 0;
        while (got < static_cast<int>(size) - 1) {
            const int n = esp_http_client_read(client, out + got, static_cast<int>(size) - 1 - got);
            if (n <= 0) break;
            got += n;
        }
        out[got] = '\0';
    }
    esp_http_client_cleanup(client);
    return status;
}

void Task(void*) {
    psa_crypto_init();
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_MONTGOMERY));
    psa_set_key_bits(&attr, 255);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_DERIVE);
    psa_set_key_algorithm(&attr, PSA_ALG_ECDH);
    psa_key_id_t key = 0;
    uint8_t card_pub[32], mac_pub[32], shared[32], secret[32], prk[32], digest[32];
    size_t n = 0;
    char* buf = static_cast<char*>(std::malloc(640));
    const int64_t started = esp_timer_get_time();
    do {
        if (!buf) { Fail("no memory"); break; }
        psa_status_t st = psa_generate_key(&attr, &key);
        if (st != PSA_SUCCESS) { Fail("x25519 unavailable"); std::printf("HC macpair psa=%d\n", static_cast<int>(st)); break; }
        if (psa_export_public_key(key, card_pub, sizeof(card_pub), &n) != PSA_SUCCESS || n != 32) { Fail("key export"); break; }

        // 1. hello
        char hex[65];
        ToHex(card_pub, 32, hex);
        char body[160];
        std::snprintf(body, sizeof(body), "{\"card\":\"%s\",\"pub\":\"%s\"}", app::DeviceId(), hex);
        int status = Post("/v1/pair/hello", body, buf, 640);
        if (status != 200 && quiet_start) {
            // The gateway this card uses is not pairing: nothing to report.
            std::printf("HC macpair probe status=%d\n", status);
            state = State::kIdle;
            break;
        }
        if (status != 200) { Fail(status == 403 ? "pairing closed on the Mac" : "no answer from the Mac"); break; }
        char session[40] = "", mac_hex[80] = "", mac_name[40] = "";
        const json::Value doc = json::Parse(buf, std::strlen(buf));
        if (!doc.Get("session").Str(session, sizeof(session)) || !doc.Get("pub").Str(mac_hex, sizeof(mac_hex)) ||
            !FromHex(mac_hex, mac_pub, 32)) {
            Fail("bad answer");
            break;
        }
        if (doc.Get("name").Str(mac_name, sizeof(mac_name))) std::snprintf(name, sizeof(name), "%s", mac_name);
        char gid[16] = "";
        if (doc.Get("id").Str(gid, sizeof(gid)) && gid[0]) std::snprintf(pending_id, sizeof(pending_id), "%s", gid);
        state = State::kLinking;

        // 2. shared secret, code, request secret
        if (psa_raw_key_agreement(PSA_ALG_ECDH, key, mac_pub, 32, shared, sizeof(shared), &n) != PSA_SUCCESS || n != 32) {
            Fail("key agreement");
            break;
        }
        static const char kSas[] = "ANET-PAIR-SAS-V1";
        const uint8_t* parts[] = {reinterpret_cast<const uint8_t*>(kSas), card_pub, mac_pub, shared};
        const size_t lens[] = {sizeof(kSas) - 1, 32, 32, 32};
        if (!Sha256(parts, lens, 4, digest)) { Fail("hash"); break; }
        const uint32_t v = (uint32_t{digest[0]} << 24) | (uint32_t{digest[1]} << 16) | (uint32_t{digest[2]} << 8) | digest[3];
        code = static_cast<int>(v % 1000000u);
        uint8_t salt[64];
        std::memcpy(salt, card_pub, 32);
        std::memcpy(salt + 32, mac_pub, 32);
        static const uint8_t kInfo[] = "ANET-CARD-SECRET-V1\x01";
        if (!Hmac(salt, sizeof(salt), shared, sizeof(shared), prk) ||
            !Hmac(prk, sizeof(prk), kInfo, sizeof(kInfo) - 1, secret)) {
            Fail("derive");
            break;
        }
        state = State::kCode;
        std::printf("HC macpair code=%06d mac=\"%s\" session=%s\n", code, name, session);

        // 3. prove the secret until the Mac confirms
        char msg[80];
        const int m = std::snprintf(msg, sizeof(msg), "ANET-PAIR-CONFIRM-V1\n%s", session);
        if (!Hmac(secret, sizeof(secret), reinterpret_cast<const uint8_t*>(msg), m, digest)) { Fail("proof"); break; }
        ToHex(digest, 32, hex);
        std::snprintf(body, sizeof(body), "{\"session\":\"%s\",\"proof\":\"%s\"}", session, hex);
        bool done = false;
        while (!cancel && esp_timer_get_time() - started < kConfirmWindowUs) {
            status = Post("/v1/pair/confirm", body, buf, 640);
            if (status == 200) { done = true; break; }
            if (status == 403) { Fail(std::strstr(buf, "rejected") ? "declined on the Mac" : "proof refused"); break; }
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
        if (state == State::kFailed) break;
        if (cancel) { Fail("cancelled"); break; }
        if (!done) { Fail("not confirmed in time"); break; }

        // 4. store
        ToHex(secret, 32, hex);
        if (anet::SetUrl(base) != ESP_OK || anet::SetKey(hex) != ESP_OK) { Fail("cannot store"); break; }
        std::memset(hex, 0, sizeof(hex));
        SaveGateway(pending_id, name);
        state = State::kDone;
        std::printf("HC macpair done url=%s mac=\"%s\" ms=%lld\n", base, name,
                    static_cast<long long>((esp_timer_get_time() - started) / 1000));
    } while (false);
    probing = false;
    if (key) psa_destroy_key(key);
    std::memset(shared, 0, sizeof(shared));
    std::memset(secret, 0, sizeof(secret));
    std::memset(prk, 0, sizeof(prk));
    std::free(buf);
    std::printf("HC macpair task stack_free=%u\n", static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    vTaskDelete(nullptr);
}

}  // namespace

bool Begin(uint32_t ip, uint16_t port, const char* id, const char* mac_name, bool quiet) {
    const State s = state;
    if (s == State::kLinking || s == State::kCode || probing) return false;
    if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) < 12 * 1024) {
        Fail("low memory");
        return false;
    }
    in_addr a{};
    a.s_addr = ip;
    std::snprintf(base, sizeof(base), "http://%s:%u", inet_ntoa(a), port);
    std::snprintf(name, sizeof(name), "%s", mac_name);
    std::snprintf(pending_id, sizeof(pending_id), "%s", id);
    code = 0;
    error[0] = '\0';
    cancel = false;
    quiet_start = quiet;
    // A probe stays invisible (kIdle) until the gateway answers the hello.
    state = quiet ? State::kIdle : State::kLinking;
    probing = quiet;
    std::printf("HC macpair begin url=%s mac=\"%s\"\n", base, name);
    if (xTaskCreate(Task, "macpair", 6144, nullptr, 4, nullptr) != pdPASS) {
        Fail("no task");
        return false;
    }
    return true;
}

void Cancel() { cancel = true; }

void Reset() {
    const State s = state;
    if (s == State::kDone || s == State::kFailed) state = State::kIdle;
}

Status Get() {
    Status s{};
    s.state = state;
    std::snprintf(s.name, sizeof(s.name), "%s", name);
    s.code = code;
    std::snprintf(s.error, sizeof(s.error), "%s", error);
    return s;
}

const char* GatewayName() {
    LoadGateway();
    return gateway_name;
}

void NoteUnreachable() { unreachable_at = esp_timer_get_time(); }

bool WantRediscovery(int64_t now) {
    const int64_t at = unreachable_at;
    if (!at || now - last_rediscovery < kRediscoverEveryUs) return false;
    LoadGateway();
    if (!gateway_id[0]) return false;
    last_rediscovery = now;
    return true;
}

void OnRediscovered(uint32_t ip, uint16_t port, const char* id) {
    LoadGateway();
    if (!gateway_id[0] || std::strcmp(id, gateway_id) != 0) return;
    in_addr a{};
    a.s_addr = ip;
    char url[48];
    std::snprintf(url, sizeof(url), "http://%s:%u", inet_ntoa(a), port);
    unreachable_at = 0;
    if (std::strcmp(url, anet::Url()) == 0) return;
    std::printf("HC macpair moved url=%s (was %s)\n", url, anet::Url());
    anet::SetUrl(url);
}

}  // namespace macpair
