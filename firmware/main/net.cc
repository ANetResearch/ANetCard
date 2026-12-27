// Wi-Fi station, scan, background connection, SNTP time, and the ANet hub
// reachability check over HTTPS. Credentials live in NVS (namespace
// "anetcard", up to kMaxNetworks); they are set over the serial console and
// never compiled into the image or written to the log.
#include "hw.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <esp_check.h>
#include <esp_crt_bundle.h>
#include <esp_event.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_netif_sntp.h>
#include <dhcpserver/dhcpserver.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/event_groups.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs.h>
#include <nvs_flash.h>

#include "sdkconfig.h"

namespace hw {
namespace {

constexpr char kTag[] = "net";
constexpr char kNamespace[] = "anetcard";
constexpr EventBits_t kConnected = BIT0;
constexpr EventBits_t kFailed = BIT1;
constexpr EventBits_t kLost = BIT2;
constexpr EventBits_t kAutoChanged = BIT3;

EventGroupHandle_t events = nullptr;
esp_netif_t* netif = nullptr;
bool started = false;
bool want_connection = false;
int retries = 0;
char ip_text[16];
char link_ssid[33];
bool auto_connect = false;
std::atomic<bool> hold_join{false};
bool sntp_started = false;
TaskHandle_t auto_task = nullptr;
SemaphoreHandle_t connect_lock = nullptr;   // NetConnect and NetJoin, one at a time
int last_reason = 0;                        // of the last station disconnect
esp_netif_t* ap_netif = nullptr;
bool ap_active = false;

void OnEvent(void*, esp_event_base_t base, int32_t id, void* data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const auto* event = static_cast<wifi_event_sta_disconnected_t*>(data);
        std::printf("HC wifi disconnect reason=%d rssi=%d\n", event->reason, event->rssi);
        last_reason = event->reason;
        const bool was_connected = xEventGroupGetBits(events) & kConnected;
        xEventGroupClearBits(events, kConnected);
        if (was_connected) xEventGroupSetBits(events, kLost);
        // A wrong password never succeeds; retrying only costs power.
        const bool hopeless = event->reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                              event->reason == WIFI_REASON_HANDSHAKE_TIMEOUT ||
                              event->reason == WIFI_REASON_AUTH_FAIL || event->reason == WIFI_REASON_MIC_FAILURE;
        if (want_connection && !hopeless && !hold_join && retries++ < 5) {
            esp_wifi_connect();
        } else {
            xEventGroupSetBits(events, kFailed);
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        std::printf("HC wifi ap station joined\n");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED) {
        std::printf("HC wifi ap station left\n");
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto* event = static_cast<ip_event_got_ip_t*>(data);
        esp_ip4addr_ntoa(&event->ip_info.ip, ip_text, sizeof(ip_text));
        retries = 0;
        xEventGroupSetBits(events, kConnected);
    }
}

// Slot 0 keeps the original key names, so credentials stored by earlier
// firmware remain valid.
void SlotKeys(int slot, char* ssid_key, char* pass_key) {
    if (slot == 0) {
        std::strcpy(ssid_key, "wifi_ssid");
        std::strcpy(pass_key, "wifi_pass");
    } else {
        std::snprintf(ssid_key, 16, "wifi_ssid%d", slot);
        std::snprintf(pass_key, 16, "wifi_pass%d", slot);
    }
}

esp_err_t LoadCredentials(int slot, char* ssid, size_t ssid_len, char* password, size_t password_len) {
    char ssid_key[16];
    char pass_key[16];
    SlotKeys(slot, ssid_key, pass_key);
    nvs_handle_t handle;
    // A fresh card has no namespace yet: not an error worth a log line.
    if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK) return ESP_ERR_NOT_FOUND;
    esp_err_t result = nvs_get_str(handle, ssid_key, ssid, &ssid_len);
    if (result == ESP_OK) result = nvs_get_str(handle, pass_key, password, &password_len);
    nvs_close(handle);
    if (result == ESP_OK && ssid[0] == '\0') result = ESP_ERR_NOT_FOUND;
    return result;
}

// The saved network with the strongest signal in a fresh scan; without a
// scan result, the first saved network.
esp_err_t ChooseNetwork(char* ssid, size_t ssid_len, char* password, size_t password_len) {
    int best_slot = -1;
    int best_rssi = -1000;
    wifi_scan_config_t scan{};
    if (esp_wifi_scan_start(&scan, true) == ESP_OK) {
        uint16_t take = 20;
        wifi_ap_record_t records[20];
        if (esp_wifi_scan_get_ap_records(&take, records) == ESP_OK) {
            for (int slot = 0; slot < kMaxNetworks; ++slot) {
                char saved[33] = {};
                char pass[65] = {};
                if (LoadCredentials(slot, saved, sizeof(saved), pass, sizeof(pass)) != ESP_OK) continue;
                std::memset(pass, 0, sizeof(pass));
                for (int i = 0; i < take; ++i) {
                    if (std::strcmp(saved, reinterpret_cast<const char*>(records[i].ssid)) == 0 && records[i].rssi > best_rssi) {
                        best_rssi = records[i].rssi;
                        best_slot = slot;
                    }
                }
            }
        }
    }
    if (best_slot < 0) {
        for (int slot = 0; slot < kMaxNetworks && best_slot < 0; ++slot) {
            if (LoadCredentials(slot, ssid, ssid_len, password, password_len) == ESP_OK) best_slot = slot;
        }
        if (best_slot < 0) return ESP_ERR_NOT_FOUND;
    }
    ESP_RETURN_ON_ERROR(LoadCredentials(best_slot, ssid, ssid_len, password, password_len), kTag, "credentials");
    std::printf("HC wifi choose ssid=\"%s\" rssi=%d\n", ssid, best_rssi > -1000 ? best_rssi : 0);
    return ESP_OK;
}

void StartSntp() {
    if (sntp_started) return;
    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(2, ESP_SNTP_SERVER_LIST("ntp.aliyun.com", "pool.ntp.org"));
    config.sync_cb = [](struct timeval*) { std::printf("HC time synced epoch=%lld\n", static_cast<long long>(time(nullptr))); };
    sntp_started = esp_netif_sntp_init(&config) == ESP_OK;
}

void AutoTask(void*) {
    uint32_t backoff_ms = 5000;
    char ip[16];
    while (true) {
        if (!auto_connect) {
            xEventGroupWaitBits(events, kAutoChanged, pdTRUE, pdFALSE, portMAX_DELAY);
            continue;
        }
        if (!NetConnected()) {
            if (hold_join) {
                xEventGroupWaitBits(events, kAutoChanged, pdTRUE, pdFALSE, pdMS_TO_TICKS(1000));
                backoff_ms = 5000;
                continue;
            }
            const esp_err_t result = NetConnect(20000, ip, sizeof(ip));
            std::printf("HC wifi auto result=%s ip=%s\n", esp_err_to_name(result), result == ESP_OK ? ip : "-");
            if (result != ESP_OK) {
                xEventGroupWaitBits(events, kAutoChanged, pdTRUE, pdFALSE, pdMS_TO_TICKS(backoff_ms));
                backoff_ms = std::min<uint32_t>(backoff_ms * 2, 300000);
                continue;
            }
            backoff_ms = 5000;
            // Modem sleep between beacons (DTIM x listen interval) lets the
            // chip enter light sleep while staying associated (not while the
            // setup access point serves a phone).
            if (!ap_active) esp_wifi_set_ps(WIFI_PS_MAX_MODEM);
            StartSntp();
        }
        xEventGroupWaitBits(events, kLost | kAutoChanged, pdTRUE, pdFALSE, portMAX_DELAY);
    }
}

}  // namespace

esp_err_t NvsInit() {
    static bool done = false;
    if (done) return ESP_OK;
    esp_err_t result = nvs_flash_init();
    if (result == ESP_ERR_NVS_NO_FREE_PAGES || result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_RETURN_ON_ERROR(nvs_flash_erase(), kTag, "nvs erase");
        result = nvs_flash_init();
    }
    ESP_RETURN_ON_ERROR(result, kTag, "nvs init");
    done = true;
    return ESP_OK;
}

esp_err_t NetInit() {
    esp_err_t result = NvsInit();
    ESP_RETURN_ON_ERROR(result, kTag, "nvs init");
    ESP_RETURN_ON_ERROR(esp_netif_init(), kTag, "netif");
    result = esp_event_loop_create_default();
    if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) return result;
    netif = esp_netif_create_default_wifi_sta();
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&config), kTag, "wifi init");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), kTag, "storage");
    events = xEventGroupCreate();
    connect_lock = xSemaphoreCreateMutex();
    // China Standard Time for the lock screen clock.
    setenv("TZ", "CST-8", 1);
    tzset();
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, OnEvent, nullptr), kTag, "evt");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, OnEvent, nullptr), kTag, "evt");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), kTag, "mode");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), kTag, "start");
    started = true;
    return ESP_OK;
}

esp_err_t NetScan(WifiAp* aps, int capacity, int* count) {
    if (!started) return ESP_ERR_INVALID_STATE;
    wifi_scan_config_t scan{};
    scan.show_hidden = false;
    // While the access point serves a phone, stay on its channel a little
    // longer between hops so the phone keeps its connection.
    if (ap_active) scan.home_chan_dwell_time = 60;
    const esp_err_t started_scan = esp_wifi_scan_start(&scan, true);
    if (started_scan != ESP_OK) return started_scan;
    uint16_t found = 0;
    esp_wifi_scan_get_ap_num(&found);
    uint16_t take = static_cast<uint16_t>(std::min<int>(found, 20));
    wifi_ap_record_t records[20];
    ESP_RETURN_ON_ERROR(esp_wifi_scan_get_ap_records(&take, records), kTag, "records");
    const int n = std::min<int>(take, capacity);
    for (int i = 0; i < n; ++i) {
        std::snprintf(aps[i].ssid, sizeof(aps[i].ssid), "%s", reinterpret_cast<const char*>(records[i].ssid));
        aps[i].rssi = records[i].rssi;
        aps[i].channel = records[i].primary;
        aps[i].secure = records[i].authmode != WIFI_AUTH_OPEN && records[i].authmode != WIFI_AUTH_OWE;
    }
    *count = found;
    return ESP_OK;
}

bool NetHasCredentials() {
    char ssids[kMaxNetworks][33];
    return NetSavedNetworks(ssids, kMaxNetworks) > 0;
}

int NetSavedNetworks(char ssids[][33], int capacity) {
    int count = 0;
    for (int slot = 0; slot < kMaxNetworks && count < capacity; ++slot) {
        char password[65] = {};
        if (LoadCredentials(slot, ssids[count], 33, password, sizeof(password)) == ESP_OK) ++count;
        std::memset(password, 0, sizeof(password));
    }
    return count;
}

void NetHold(bool hold) {
    if (hold_join.exchange(hold) != hold && !hold && started) xEventGroupSetBits(events, kAutoChanged);
}

esp_err_t NetAutoConnect(bool enable) {
    if (!started) return ESP_ERR_INVALID_STATE;
    auto_connect = enable;
    if (!connect_lock) connect_lock = xSemaphoreCreateMutex();
    if (!auto_task && xTaskCreate(AutoTask, "net_auto", 4096, nullptr, 3, &auto_task) != pdPASS) return ESP_ERR_NO_MEM;
    xEventGroupSetBits(events, kAutoChanged);
    return ESP_OK;
}

bool NetLink(char* ssid, size_t ssid_len, int* rssi) {
    if (!NetConnected()) return false;
    wifi_ap_record_t ap{};
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return false;
    std::snprintf(ssid, ssid_len, "%s", reinterpret_cast<const char*>(ap.ssid));
    if (rssi) *rssi = ap.rssi;
    return true;
}

bool TimeValid() { return time(nullptr) > 1700000000; }

esp_err_t NetSetCredentials(const char* ssid, const char* password) {
    if (!ssid || !password || std::strlen(ssid) == 0 || std::strlen(ssid) > 32 || std::strlen(password) > 64) {
        return ESP_ERR_INVALID_ARG;
    }
    // Same SSID: replace its password; otherwise the first free slot, or the last one.
    int slot = -1;
    int free_slot = -1;
    for (int i = 0; i < kMaxNetworks; ++i) {
        char saved[33] = {};
        char pass[65] = {};
        const esp_err_t found = LoadCredentials(i, saved, sizeof(saved), pass, sizeof(pass));
        std::memset(pass, 0, sizeof(pass));
        if (found == ESP_OK && std::strcmp(saved, ssid) == 0) slot = i;
        if (found != ESP_OK && free_slot < 0) free_slot = i;
    }
    if (slot < 0) slot = free_slot >= 0 ? free_slot : kMaxNetworks - 1;
    char ssid_key[16];
    char pass_key[16];
    SlotKeys(slot, ssid_key, pass_key);
    nvs_handle_t handle;
    ESP_RETURN_ON_ERROR(nvs_open(kNamespace, NVS_READWRITE, &handle), kTag, "nvs open");
    esp_err_t result = nvs_set_str(handle, ssid_key, ssid);
    if (result == ESP_OK) result = nvs_set_str(handle, pass_key, password);
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    return result;
}

esp_err_t NetClearCredentials() {
    nvs_handle_t handle;
    ESP_RETURN_ON_ERROR(nvs_open(kNamespace, NVS_READWRITE, &handle), kTag, "nvs open");
    for (int slot = 0; slot < kMaxNetworks; ++slot) {
        char ssid_key[16];
        char pass_key[16];
        SlotKeys(slot, ssid_key, pass_key);
        nvs_erase_key(handle, ssid_key);
        nvs_erase_key(handle, pass_key);
    }
    esp_err_t result = nvs_commit(handle);
    nvs_close(handle);
    want_connection = false;
    esp_wifi_disconnect();
    return result;
}

namespace {

esp_err_t ConnectWith(const char* ssid, const char* password, uint32_t timeout_ms);

}  // namespace

esp_err_t NetConnect(uint32_t timeout_ms, char* ip, size_t ip_len) {
    if (!started) return ESP_ERR_INVALID_STATE;
    if (!connect_lock) connect_lock = xSemaphoreCreateMutex();
    if (xSemaphoreTake(connect_lock, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) return ESP_ERR_TIMEOUT;
    struct Unlock {
        ~Unlock() { xSemaphoreGive(connect_lock); }
    } unlock;
    if (NetConnected()) {
        std::snprintf(ip, ip_len, "%s", ip_text);
        return ESP_OK;
    }
    char ssid[33] = {};
    char password[65] = {};
    ESP_RETURN_ON_ERROR(ChooseNetwork(ssid, sizeof(ssid), password, sizeof(password)), kTag, "no credentials");
    const esp_err_t result = ConnectWith(ssid, password, timeout_ms);
    std::memset(password, 0, sizeof(password));
    if (result == ESP_OK) std::snprintf(ip, ip_len, "%s", ip_text);
    return result;
}

namespace {

esp_err_t ConnectWith(const char* ssid, const char* password, uint32_t timeout_ms) {
    std::snprintf(link_ssid, sizeof(link_ssid), "%s", ssid);
    wifi_config_t config{};
    config.sta.listen_interval = 3;
    // A mesh or several access points share one SSID: scan every channel and
    // join the strongest, not the first one found.
    config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    std::memcpy(config.sta.ssid, ssid, std::strlen(ssid));
    std::memcpy(config.sta.password, password, std::strlen(password));
    config.sta.threshold.authmode = password[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    config.sta.pmf_cfg.capable = true;
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &config), kTag, "config");
    std::memset(&config, 0, sizeof(config));
    xEventGroupClearBits(events, kConnected | kFailed);
    retries = 0;
    last_reason = 0;
    want_connection = true;
    esp_wifi_disconnect();
    ESP_RETURN_ON_ERROR(esp_wifi_connect(), kTag, "connect");
    const EventBits_t bits =
        xEventGroupWaitBits(events, kConnected | kFailed, pdFALSE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
    if (!(bits & kConnected)) {
        // Our own disconnect reports a reason of its own; keep the one that
        // explains the failure (no such network, wrong password).
        const int reason = last_reason;
        want_connection = false;
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(50));
        if (reason) last_reason = reason;
        return (bits & kFailed) ? ESP_FAIL : ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

}  // namespace

bool NetConnected() { return events && (xEventGroupGetBits(events) & kConnected); }

bool NetIp(char* out, size_t len) {
    if (!NetConnected()) return false;
    std::snprintf(out, len, "%s", ip_text);
    return true;
}

esp_err_t NetForget(const char* ssid) {
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) return ESP_ERR_NOT_FOUND;
    esp_err_t result = ESP_ERR_NOT_FOUND;
    for (int slot = 0; slot < kMaxNetworks; ++slot) {
        char saved[33] = {};
        char pass[65] = {};
        const esp_err_t found = LoadCredentials(slot, saved, sizeof(saved), pass, sizeof(pass));
        std::memset(pass, 0, sizeof(pass));
        if (found != ESP_OK || std::strcmp(saved, ssid) != 0) continue;
        char ssid_key[16];
        char pass_key[16];
        SlotKeys(slot, ssid_key, pass_key);
        nvs_erase_key(handle, ssid_key);
        nvs_erase_key(handle, pass_key);
        result = ESP_OK;
    }
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    return result;
}

esp_err_t NetJoin(const char* ssid, const char* password, uint32_t timeout_ms, const char** reason, bool remember) {
    static const char* const kNone = "";
    *reason = kNone;
    if (!started) return ESP_ERR_INVALID_STATE;
    if (!ssid || !password || !ssid[0] || std::strlen(ssid) > 32 || std::strlen(password) > 63) return ESP_ERR_INVALID_ARG;
    if (!connect_lock) connect_lock = xSemaphoreCreateMutex();
    const bool was_auto = auto_connect;
    auto_connect = false;   // the background task must not pick another network meanwhile
    if (xSemaphoreTake(connect_lock, pdMS_TO_TICKS(30000)) != pdTRUE) {
        auto_connect = was_auto;
        *reason = "timeout";
        return ESP_ERR_TIMEOUT;
    }
    if (NetConnected()) {
        want_connection = false;
        esp_wifi_disconnect();
        xEventGroupClearBits(events, kConnected);
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    const esp_err_t result = ConnectWith(ssid, password, timeout_ms);
    xSemaphoreGive(connect_lock);
    if (result == ESP_OK && remember) {
        NetSetCredentials(ssid, password);
        if (!ap_active) esp_wifi_set_ps(WIFI_PS_MAX_MODEM);
        StartSntp();
    } else if (result != ESP_OK) {
        switch (last_reason) {
            case WIFI_REASON_AUTH_FAIL:
            case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
            case WIFI_REASON_HANDSHAKE_TIMEOUT:
            case WIFI_REASON_MIC_FAILURE:
            case WIFI_REASON_AUTH_EXPIRE:
                *reason = "wrong_password";
                break;
            case WIFI_REASON_NO_AP_FOUND:
            case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
            case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
            case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
                *reason = "not_found";
                break;
            default:
                *reason = "timeout";
                break;
        }
    }
    std::printf("HC wifi join ssid=\"%s\" result=%s reason=%s last=%d\n", ssid, esp_err_to_name(result),
                (*reason)[0] ? *reason : "-", last_reason);
    auto_connect = was_auto;
    if (was_auto) xEventGroupSetBits(events, kAutoChanged);
    return result;
}

esp_err_t NetApStart(const char* ssid, const char* password, const char* captive_uri) {
    if (!started) return ESP_ERR_INVALID_STATE;
    if (!ap_netif) {
        ap_netif = esp_netif_create_default_wifi_ap();
        ESP_RETURN_ON_FALSE(ap_netif, ESP_ERR_NO_MEM, kTag, "ap netif");
    }
    // The access point is 7.7.7.7/24. Phones read it as their DNS server too,
    // so every name resolves to the card while the setup page is open and the
    // systems' connectivity probes land on the card (the "sign in to network"
    // sheet). DHCP option 114 is not offered: phones expect an HTTPS captive
    // portal API there, and a plain page can make them skip the sheet.
    (void)captive_uri;
    esp_netif_dhcps_stop(ap_netif);
    esp_netif_ip_info_t ip_info{};
    ip_info.ip.addr = ESP_IP4TOADDR(kApIp[0], kApIp[1], kApIp[2], kApIp[3]);
    ip_info.gw.addr = ip_info.ip.addr;
    ip_info.netmask.addr = ESP_IP4TOADDR(255, 255, 255, 0);
    ESP_RETURN_ON_ERROR(esp_netif_set_ip_info(ap_netif, &ip_info), kTag, "ap ip");
    dhcps_offer_t offer = OFFER_DNS;
    esp_netif_dhcps_option(ap_netif, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offer, sizeof(offer));
    esp_netif_dns_info_t dns{};
    dns.ip.type = ESP_IPADDR_TYPE_V4;
    dns.ip.u_addr.ip4.addr = ip_info.ip.addr;
    esp_netif_set_dns_info(ap_netif, ESP_NETIF_DNS_MAIN, &dns);
    esp_netif_dhcps_start(ap_netif);
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_APSTA), kTag, "apsta");
    wifi_config_t config{};
    std::snprintf(reinterpret_cast<char*>(config.ap.ssid), sizeof(config.ap.ssid), "%s", ssid);
    config.ap.ssid_len = static_cast<uint8_t>(std::strlen(ssid));
    std::snprintf(reinterpret_cast<char*>(config.ap.password), sizeof(config.ap.password), "%s", password);
    config.ap.authmode = password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    config.ap.max_connection = 2;   // each station costs heap; one phone (and a spare) is enough
    config.ap.channel = 6;
    wifi_ap_record_t link{};
    if (NetConnected() && esp_wifi_sta_get_ap_info(&link) == ESP_OK) config.ap.channel = link.primary;
    config.ap.pmf_cfg.capable = true;
    config.ap.beacon_interval = 100;
    config.ap.dtim_period = 1;   // frames buffered for a dozing phone go out at every beacon
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &config), kTag, "ap config");
    std::memset(&config, 0, sizeof(config));
    esp_wifi_set_ps(WIFI_PS_NONE);   // an access point does not doze
    ap_active = true;
    std::printf("HC wifi ap start ssid=%s channel=%d captive=%d\n", ssid, link.primary ? link.primary : 6,
                captive_uri != nullptr);
    return ESP_OK;
}

void NetReturnToSaved() {
    want_connection = false;
    esp_wifi_disconnect();
    xEventGroupClearBits(events, kConnected);
    xEventGroupSetBits(events, kAutoChanged);
}

esp_err_t NetApStop() {
    if (!ap_active) return ESP_OK;
    ap_active = false;
    const esp_err_t result = esp_wifi_set_mode(WIFI_MODE_STA);
    if (NetConnected()) esp_wifi_set_ps(WIFI_PS_MAX_MODEM);
    std::printf("HC wifi ap stop\n");
    return result;
}

bool NetApActive() { return ap_active; }

int NetApStations() {
    if (!ap_active) return 0;
    wifi_sta_list_t list{};
    if (esp_wifi_ap_get_sta_list(&list) != ESP_OK) return 0;
    return list.num;
}

esp_err_t NetHubCheck(HubReport* report) {
    std::memset(report, 0, sizeof(*report));
    esp_http_client_config_t config{};
    config.url = CONFIG_ANETCARD_HUB_HEALTH_URL;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.timeout_ms = 10000;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    ESP_RETURN_ON_FALSE(client, ESP_ERR_NO_MEM, kTag, "client");
    const int64_t start = esp_timer_get_time();
    esp_err_t result = esp_http_client_open(client, 0);
    if (result == ESP_OK) {
        esp_http_client_fetch_headers(client);
        report->http_status = esp_http_client_get_status_code(client);
        const int got = esp_http_client_read(client, report->body, sizeof(report->body) - 1);
        report->body[got > 0 ? got : 0] = '\0';
        for (char* c = report->body; *c; ++c) {
            if (*c == '\n' || *c == '\r') *c = ' ';
        }
    }
    report->elapsed_ms = static_cast<uint32_t>((esp_timer_get_time() - start) / 1000);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    if (result != ESP_OK) return result;
    return report->http_status == 200 ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

}  // namespace hw
