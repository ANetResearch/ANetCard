// Wi-Fi, the way to the internet, and Bluetooth LE. Only counts and figures are printed.
#include "check.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <set>
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "lwip/netdb.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs.h"
#include "ping/ping_sock.h"

static const char *kHost = "agentnetwork.org.cn", *kManifest = "https://agentnetwork.org.cn/card/firmware/ota.json", *kImage = "https://agentnetwork.org.cn/card/firmware/0.6.2/anet-card-app-0.6.2.bin";      // the update place of the card
static const char *kFast = "https://mirrors.aliyun.com/ubuntu/ls-lR.gz";      // a server that is faster than the board
static EventGroupHandle_t s_ev;
static esp_netif_t *s_sta;
static bool s_online;
static int s_reason;
enum { UP = 1, DOWN = 2, AP = 4 };
static double ms(int64_t from) { return (esp_timer_get_time() - from) / 1000.0; }

static void on_event(void *, esp_event_base_t base, int32_t id, void *data) {
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) xEventGroupSetBits(s_ev, UP);
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) { s_reason = ((wifi_event_sta_disconnected_t *)data)->reason; s_online = false; xEventGroupSetBits(s_ev, DOWN); }
    if (base == WIFI_EVENT && id == WIFI_EVENT_AP_START) xEventGroupSetBits(s_ev, AP);
}

// Networks the board knows: the one given over the serial port, then those of the program that was there before (namespace "wifi", only read)
static bool network(int i, wifi_config_t &c) {
    nvs_handle_t h; char a[12] = "ssid", b[14] = "password"; if (i == 0) { if (nvs_open_from_partition("lab", "lab", NVS_READONLY, &h) != ESP_OK) return false; }
    else { if (nvs_open("wifi", NVS_READONLY, &h) != ESP_OK) return false; if (i > 1) { snprintf(a, sizeof a, "ssid%d", i - 1); snprintf(b, sizeof b, "password%d", i - 1); } }
    char s[33] = {}, p[65] = {}; size_t n = sizeof s, m = sizeof p; bool ok = nvs_get_str(h, a, s, &n) == ESP_OK && s[0]; if (ok) nvs_get_str(h, b, p, &m); nvs_close(h);
    memset(&c, 0, sizeof c); memcpy(c.sta.ssid, s, 32); memcpy(c.sta.password, p, 64); memset(p, 0, sizeof p); return ok;
}
bool have_network() { wifi_config_t c; for (int i = 0; i < 10; i++) if (network(i, c)) return true; return false; }

struct Get { int status, bytes; double took; esp_err_t err; };
static Get get(const char *url, int most) {
    Get g = {}; esp_http_client_config_t c = {}; c.url = url; c.crt_bundle_attach = esp_crt_bundle_attach; c.timeout_ms = 10000; c.buffer_size = 4096; auto h = esp_http_client_init(&c); int64_t t = esp_timer_get_time(); g.err = esp_http_client_open(h, 0);
    if (g.err == ESP_OK) { esp_http_client_fetch_headers(h); g.status = esp_http_client_get_status_code(h); auto *b = (char *)heap_caps_malloc(8192, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); int n; while (b && g.bytes < most && (n = esp_http_client_read(h, b, 8192)) > 0) g.bytes += n; free(b); }
    g.took = ms(t); esp_http_client_cleanup(h); return g;
}
static void ping_gateway() {
    esp_netif_ip_info_t ip; esp_netif_get_ip_info(s_sta, &ip); esp_ping_config_t c = ESP_PING_DEFAULT_CONFIG(); c.count = 30; c.interval_ms = 100; c.timeout_ms = 500; c.target_addr.type = IPADDR_TYPE_V4; c.target_addr.u_addr.ip4.addr = ip.gw.addr;
    esp_ping_callbacks_t cb = {}; cb.cb_args = xTaskGetCurrentTaskHandle(); cb.on_ping_end = [](esp_ping_handle_t, void *a) { xTaskNotifyGive((TaskHandle_t)a); }; esp_ping_handle_t h; if (esp_ping_new_session(&c, &cb, &h) != ESP_OK) { report("ping", kFail, "not started"); return; }
    esp_ping_start(h); ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20000)); uint32_t sent = 0, got = 0, took = 0; esp_ping_get_profile(h, ESP_PING_PROF_REQUEST, &sent, sizeof sent); esp_ping_get_profile(h, ESP_PING_PROF_REPLY, &got, sizeof got); esp_ping_get_profile(h, ESP_PING_PROF_DURATION, &took, sizeof took); esp_ping_delete_session(h);
    report("ping", got >= sent * 0.9 && sent ? kPass : got ? kFail : kSkip, "%lu of %lu answers of the router%s", (unsigned long)got, (unsigned long)sent, got ? "" : " (it may not answer at all)");
}

void wifi_checks() {
    esp_log_level_set("wifi", ESP_LOG_WARN);      // it names the network
    s_ev = xEventGroupCreate(); ESP_ERROR_CHECK(esp_netif_init()); ESP_ERROR_CHECK(esp_event_loop_create_default()); s_sta = esp_netif_create_default_wifi_sta(); esp_netif_create_default_wifi_ap();
    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT(); ic.nvs_enable = 0; esp_err_t e = esp_wifi_init(&ic); if (e != ESP_OK) { report("wifi-scan", kFail, "%s", esp_err_to_name(e)); return; }
    esp_wifi_set_storage(WIFI_STORAGE_RAM); esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr); esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr);
    esp_wifi_set_mode(WIFI_MODE_STA); ESP_ERROR_CHECK(esp_wifi_start()); wifi_country_t cn = {}; memcpy(cn.cc, "CN", 2); cn.schan = 1; cn.nchan = 13; cn.policy = WIFI_COUNTRY_POLICY_AUTO; esp_wifi_set_country(&cn);
    esp_wifi_set_ps(WIFI_PS_NONE);      // the figures are those of the radio, not of its rests
    int64_t t = esp_timer_get_time(); e = esp_wifi_scan_start(nullptr, true); double took = ms(t); uint16_t n = 0; esp_wifi_scan_get_ap_num(&n); wifi_ap_record_t r = {}; int best = -127, first = 0, channels = 0; for (int i = 0; i < n && esp_wifi_scan_get_ap_record(&r) == ESP_OK; i++) { if (!i) { best = r.rssi; first = r.primary; } channels |= 1 << r.primary; } esp_wifi_clear_ap_list();
    report("wifi-scan", e == ESP_OK && n ? kPass : kFail, "%u networks on %d channels in %.0f ms, the strongest %d dBm on channel %d", n, __builtin_popcount(channels), took, best, first);
    // the way over which somebody gives the card its network
    esp_wifi_set_mode(WIFI_MODE_APSTA); wifi_config_t ap = {}; strcpy((char *)ap.ap.ssid, "ANet-S3-Check"); ap.ap.ssid_len = 13; ap.ap.max_connection = 1; ap.ap.authmode = WIFI_AUTH_OPEN; ap.ap.channel = 1; e = esp_wifi_set_config(WIFI_IF_AP, &ap);
    report("wifi-ap", e == ESP_OK && (xEventGroupWaitBits(s_ev, AP, pdFALSE, pdTRUE, pdMS_TO_TICKS(3000)) & AP) ? kPass : kFail, "own network opened and closed"); esp_wifi_set_mode(WIFI_MODE_STA);
    if (!have_network()) { for (auto k : {"wifi-join", "dns", "clock", "https", "download", "speed"}) report(k, kSkip, "the board knows no network"); return; }
    int tried = 0, near = 0, why = 0; double joined = 0;
    for (int i = 0; i < 10 && !s_online; i++) {
        wifi_config_t c; if (!network(i, c)) continue; tried++;
        wifi_scan_config_t look = {}; look.ssid = c.sta.ssid; look.show_hidden = true; uint16_t there = 0; esp_wifi_scan_start(&look, true); esp_wifi_scan_get_ap_num(&there); esp_wifi_clear_ap_list(); if (there) near++;
        esp_wifi_set_config(WIFI_IF_STA, &c); memset(&c, 0, sizeof c);
        for (int k = 0; k < 2 && !s_online; k++) { xEventGroupClearBits(s_ev, UP | DOWN); s_reason = 0; t = esp_timer_get_time(); esp_wifi_connect(); s_online = xEventGroupWaitBits(s_ev, UP | DOWN, pdFALSE, pdFALSE, pdMS_TO_TICKS(15000)) & UP; joined = ms(t); if (!s_online) { why = s_reason; esp_wifi_disconnect(); vTaskDelay(pdMS_TO_TICKS(300)); } }
    }
    if (!s_online) { report("wifi-join", kFail, "%d known, %d of them on the air here, none joined, reason %d", tried, near, why); for (auto k : {"dns", "clock", "https", "download", "speed"}) report(k, kSkip, "no network"); return; }
    esp_wifi_sta_get_ap_info(&r); report("wifi-join", kPass, "address after %.0f ms, %d dBm, channel %d", joined, r.rssi, r.primary); ping_gateway();
    addrinfo *ai = nullptr; t = esp_timer_get_time(); int d = getaddrinfo(kHost, "443", nullptr, &ai); took = ms(t); if (ai) freeaddrinfo(ai); report("dns", d == 0 ? kPass : kFail, "%.0f ms", took);
    esp_sntp_config_t sc = ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.aliyun.com"); esp_netif_sntp_init(&sc); t = esp_timer_get_time(); e = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(15000)); time_t now = time(nullptr); tm g; gmtime_r(&now, &g); char s[32]; strftime(s, sizeof s, "%Y-%m-%d %H:%M:%S", &g); report("clock", e == ESP_OK ? kPass : kFail, "%s UTC after %.0f ms", s, ms(t));
    Get m = get(kManifest, 65536); report("https", m.err == ESP_OK && m.status == 200 && m.bytes ? kPass : kFail, "certificate checked, status %d, %d bytes in %.0f ms %s", m.status, m.bytes, m.took, m.err ? esp_err_to_name(m.err) : "");
    m = get(kImage, 1 << 20); report("download", m.status == 200 && m.bytes >= 1 << 20 ? kPass : kFail, "status %d, %d KB, %.0f KB/s", m.status, m.bytes >> 10, m.bytes / 1.024 / m.took);
    m = get(kFast, 4 << 20); report("speed", m.status == 200 && m.bytes >= 4 << 20 && m.bytes / 1.024 / m.took > 500 ? kPass : kFail, "status %d, %d KB, %.0f KB/s from a fast server, encrypted", m.status, m.bytes >> 10, m.bytes / 1.024 / m.took);
}

static SemaphoreHandle_t s_sync;
static std::set<uint64_t> *s_seen;
static volatile int s_reports, s_adv_done;
static int on_gap(ble_gap_event *e, void *) {
    if (e->type == BLE_GAP_EVENT_DISC) { uint64_t a = 0; memcpy(&a, e->disc.addr.val, 6); s_seen->insert(a); s_reports = s_reports + 1; }
    if (e->type == BLE_GAP_EVENT_ADV_COMPLETE) s_adv_done = 1;
    return 0;
}
static int listen(int time) { ble_gap_disc_params p = {}; p.passive = 1; p.itvl = 160; p.window = 80; return ble_gap_disc(BLE_OWN_ADDR_RANDOM, time, &p, on_gap, nullptr); }
void ble_checks() {
    s_seen = new std::set<uint64_t>; s_sync = xSemaphoreCreateBinary(); esp_err_t e = nimble_port_init(); if (e != ESP_OK) { report("ble", kFail, "%s", esp_err_to_name(e)); return; }
    ble_hs_cfg.sync_cb = [] { xSemaphoreGive(s_sync); }; nimble_port_freertos_init([](void *) { nimble_port_run(); nimble_port_freertos_deinit(); }); if (!xSemaphoreTake(s_sync, pdMS_TO_TICKS(5000))) { report("ble", kFail, "the controller does not answer"); return; }
    ble_addr_t a; ble_hs_id_gen_rnd(1, &a); ble_hs_id_set_rnd(a.val); int d = listen(5000); vTaskDelay(pdMS_TO_TICKS(5300)); report("ble-listen", d == 0 && !s_seen->empty() ? kPass : kFail, "%u devices, %d reports in 5 s", (unsigned)s_seen->size(), s_reports);
    ble_hs_adv_fields f = {}; f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP; f.name = (const uint8_t *)"ANet-S3-Check"; f.name_len = 13; f.name_is_complete = 1; int r = ble_gap_adv_set_fields(&f); ble_gap_adv_params p = {}; p.conn_mode = BLE_GAP_CONN_MODE_NON; p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    if (!r) r = ble_gap_adv_start(BLE_OWN_ADDR_RANDOM, nullptr, 2000, &p, on_gap, nullptr);
    vTaskDelay(pdMS_TO_TICKS(2300)); report("ble-send", r == 0 && s_adv_done ? kPass : kFail, "advertised for 2 s, code %d", r);
}

struct Load { uint32_t *p; volatile bool stop; volatile uint32_t rounds, bad; volatile int left; };
static void load(void *a) { auto *l = (Load *)a; int c = xPortGetCoreID(); const size_t w = (2 << 20) / 4; while (!l->stop) { uint32_t b = psram_pass(l->p + c * w, w, l->rounds * 7919 + c); l->bad = l->bad + b; l->rounds = l->rounds + 1; vTaskDelay(1); } l->left = l->left - 1; vTaskDelete(nullptr); }
void together_check() {
    Load l = {}; l.p = (uint32_t *)heap_caps_malloc(4 << 20, MALLOC_CAP_SPIRAM); l.left = 2; float before = chip_temperature(); int seen = s_reports; if (!l.p) { report("together", kFail, "no memory"); return; }
    listen(20000); for (int i = 0; i < 2; i++) xTaskCreatePinnedToCore(load, "load", 4096, &l, 1, nullptr, i); int64_t t = esp_timer_get_time(); int bytes = 0, errors = 0; double net = 0;
    while (ms(t) < 20000) { if (!s_online) { vTaskDelay(pdMS_TO_TICKS(500)); continue; } Get g = get(kFast, 4 << 20); if (g.status == 200) { bytes += g.bytes; net += g.took; } else { errors++; vTaskDelay(pdMS_TO_TICKS(500)); } }
    l.stop = true; while (l.left) vTaskDelay(10); free(l.p);
    report("together", l.bad || errors || s_reports == seen ? kFail : kPass, "20 s: memory %lu rounds %lu errors, BLE %d reports, %s %.0f KB/s %d errors, %.1f to %.1f C", (unsigned long)l.rounds, (unsigned long)l.bad, s_reports - seen, s_online ? "download" : "no network,", net ? bytes / 1.024 / net : 0, errors, before, chip_temperature());
}
