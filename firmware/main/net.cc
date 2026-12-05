// Wi-Fi station, scan, and the ANet hub reachability check over HTTPS.
// Credentials live in NVS (namespace "anetcard"); they are set over the serial
// console and never compiled into the image or written to the log.
#include "hw.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <esp_check.h>
#include <esp_crt_bundle.h>
#include <esp_event.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/event_groups.h>
#include <nvs.h>
#include <nvs_flash.h>

#include "sdkconfig.h"

namespace hw {
namespace {

constexpr char kTag[] = "net";
constexpr char kNamespace[] = "anetcard";
constexpr EventBits_t kConnected = BIT0;
constexpr EventBits_t kFailed = BIT1;

EventGroupHandle_t events = nullptr;
esp_netif_t* netif = nullptr;
bool started = false;
bool want_connection = false;
int retries = 0;
char ip_text[16];

void OnEvent(void*, esp_event_base_t base, int32_t id, void* data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(events, kConnected);
        if (want_connection && retries++ < 5) {
            esp_wifi_connect();
        } else {
            xEventGroupSetBits(events, kFailed);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto* event = static_cast<ip_event_got_ip_t*>(data);
        esp_ip4addr_ntoa(&event->ip_info.ip, ip_text, sizeof(ip_text));
        retries = 0;
        xEventGroupSetBits(events, kConnected);
    }
}

esp_err_t LoadCredentials(char* ssid, size_t ssid_len, char* password, size_t password_len) {
    nvs_handle_t handle;
    ESP_RETURN_ON_ERROR(nvs_open(kNamespace, NVS_READONLY, &handle), kTag, "nvs open");
    esp_err_t result = nvs_get_str(handle, "wifi_ssid", ssid, &ssid_len);
    if (result == ESP_OK) result = nvs_get_str(handle, "wifi_pass", password, &password_len);
    nvs_close(handle);
    return result;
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
    ESP_RETURN_ON_ERROR(esp_wifi_scan_start(&scan, true), kTag, "scan");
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
    }
    *count = found;
    return ESP_OK;
}

bool NetHasCredentials() {
    char ssid[33];
    char password[65];
    return LoadCredentials(ssid, sizeof(ssid), password, sizeof(password)) == ESP_OK && ssid[0] != '\0';
}

esp_err_t NetSetCredentials(const char* ssid, const char* password) {
    if (!ssid || !password || std::strlen(ssid) == 0 || std::strlen(ssid) > 32 || std::strlen(password) > 64) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t handle;
    ESP_RETURN_ON_ERROR(nvs_open(kNamespace, NVS_READWRITE, &handle), kTag, "nvs open");
    esp_err_t result = nvs_set_str(handle, "wifi_ssid", ssid);
    if (result == ESP_OK) result = nvs_set_str(handle, "wifi_pass", password);
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    return result;
}

esp_err_t NetClearCredentials() {
    nvs_handle_t handle;
    ESP_RETURN_ON_ERROR(nvs_open(kNamespace, NVS_READWRITE, &handle), kTag, "nvs open");
    nvs_erase_key(handle, "wifi_ssid");
    nvs_erase_key(handle, "wifi_pass");
    esp_err_t result = nvs_commit(handle);
    nvs_close(handle);
    want_connection = false;
    esp_wifi_disconnect();
    return result;
}

esp_err_t NetConnect(uint32_t timeout_ms, char* ip, size_t ip_len) {
    if (!started) return ESP_ERR_INVALID_STATE;
    if (NetConnected()) {
        std::snprintf(ip, ip_len, "%s", ip_text);
        return ESP_OK;
    }
    char ssid[33] = {};
    char password[65] = {};
    ESP_RETURN_ON_ERROR(LoadCredentials(ssid, sizeof(ssid), password, sizeof(password)), kTag, "no credentials");
    wifi_config_t config{};
    std::memcpy(config.sta.ssid, ssid, std::strlen(ssid));
    std::memcpy(config.sta.password, password, std::strlen(password));
    config.sta.threshold.authmode = password[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    config.sta.pmf_cfg.capable = true;
    std::memset(password, 0, sizeof(password));
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &config), kTag, "config");
    std::memset(&config, 0, sizeof(config));
    xEventGroupClearBits(events, kConnected | kFailed);
    retries = 0;
    want_connection = true;
    esp_wifi_disconnect();
    ESP_RETURN_ON_ERROR(esp_wifi_connect(), kTag, "connect");
    const EventBits_t bits =
        xEventGroupWaitBits(events, kConnected | kFailed, pdFALSE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
    if (!(bits & kConnected)) {
        want_connection = false;
        esp_wifi_disconnect();
        return (bits & kFailed) ? ESP_FAIL : ESP_ERR_TIMEOUT;
    }
    std::snprintf(ip, ip_len, "%s", ip_text);
    return ESP_OK;
}

bool NetConnected() { return events && (xEventGroupGetBits(events) & kConnected); }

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
