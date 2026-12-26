// Core check for ESP32-S3R8 boards: chip, memories, both cores, crypto, flash, settings, update with rollback, sleep, Wi-Fi and Bluetooth LE.
// It drives no pin, so it can run on a board whose wiring is not known.
#include "check.h"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include "driver/temperature_sensor.h"
#include "esp_attr.h"
#include "esp_chip_info.h"
#include "esp_cpu.h"
#include "esp_flash.h"
#include "esp_image_format.h"
#include "esp_private/esp_clk.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_psram.h"
#include "esp_random.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "psa/crypto.h"

static int s_pass, s_fail, s_skip;
RTC_DATA_ATTR static uint32_t s_rtc_mark;
static nvs_handle_t s_lab;

void report(const char *name, Result r, const char *fmt, ...) {
    char t[200]; va_list a; va_start(a, fmt); vsnprintf(t, sizeof t, fmt, a); va_end(a);
    (r == kPass ? s_pass : r == kFail ? s_fail : s_skip)++;
    printf("S3 %s %s %s\n", name, r == kPass ? "PASS" : r == kFail ? "FAIL" : "SKIP", t);
}
static double ms(int64_t from) { return (esp_timer_get_time() - from) / 1000.0; }
static int32_t lab_get(const char *k) { int32_t v = 0; nvs_get_i32(s_lab, k, &v); return v; }
static void lab_set(const char *k, int32_t v) { ESP_ERROR_CHECK(nvs_set_i32(s_lab, k, v)); ESP_ERROR_CHECK(nvs_commit(s_lab)); }

static temperature_sensor_handle_t s_temp;
float chip_temperature() { float c = -99; if (s_temp) temperature_sensor_get_celsius(s_temp, &c); return c; }

uint32_t psram_pass(uint32_t *p, size_t words, uint32_t seed) {
    uint32_t bad = 0;
    for (size_t i = 0; i < words; i++) p[i] = (uint32_t)(i * 2654435761u) ^ seed;
    for (size_t i = 0; i < words; i++) if (p[i] != ((uint32_t)(i * 2654435761u) ^ seed)) bad++;
    return bad;
}

static void chip() {
    esp_chip_info_t c; esp_chip_info(&c); uint32_t size = 0, id = 0; esp_flash_get_size(nullptr, &size); esp_flash_read_id(nullptr, &id);
    report("chip", c.model == CHIP_ESP32S3 && c.cores == 2 ? kPass : kFail, "ESP32-S3 rev %d.%d, %d cores, reset reason %d", c.revision / 100, c.revision % 100, c.cores, (int)esp_reset_reason());
    report("flash-size", size == 16u << 20 ? kPass : kFail, "%lu MB, id %06lx", (unsigned long)(size >> 20), (unsigned long)id);
    report("psram-size", esp_psram_get_size() == 8u << 20 ? kPass : kFail, "%u MB", (unsigned)(esp_psram_get_size() >> 20));
    temperature_sensor_config_t t = TEMPERATURE_SENSOR_CONFIG_DEFAULT(10, 80);
    if (temperature_sensor_install(&t, &s_temp) == ESP_OK) temperature_sensor_enable(s_temp);
    float v = chip_temperature(); report("temperature", v > 5 && v < 80 ? kPass : kFail, "%.1f C", v);
}

static void memory() {
    size_t n = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) & ~3u;
    auto *r = (uint32_t *)heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); uint32_t bad = r ? psram_pass(r, n / 4, 0) + psram_pass(r, n / 4, ~0u) : 1; free(r);
    report("ram", bad ? kFail : kPass, "%u KB in one piece, %lu errors", (unsigned)(n >> 10), (unsigned long)bad);
    n = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) & ~3u; auto *p = (uint32_t *)heap_caps_malloc(n, MALLOC_CAP_SPIRAM); bad = p ? 0 : 1; int64_t t = esp_timer_get_time();
    for (uint32_t s : {0u, ~0u, 0x55555555u, 0xAAAAAAAAu}) if (p) bad += psram_pass(p, n / 4, s ^ esp_random());
    double took = ms(t), rd = 0, wr = 0;
    if (p) {       // larger than the cache, so the memory itself is measured
        t = esp_timer_get_time(); memset(p, 0x5a, n); wr = n / 1048.576 / ms(t); volatile uint32_t sum = 0; uint32_t s = 0; t = esp_timer_get_time(); for (size_t i = 0; i < n / 4; i += 4) s += p[i] + p[i + 1] + p[i + 2] + p[i + 3]; sum = s; (void)sum; rd = n / 1048.576 / ms(t);
    }
    free(p); report("psram", bad ? kFail : kPass, "%u KB, 4 patterns, %lu errors, %.0f ms, read %.0f MB/s, write %.0f MB/s", (unsigned)(n >> 10), (unsigned long)bad, took, rd, wr);
}

struct Work { SemaphoreHandle_t go, done; uint32_t out; int core; };
static uint32_t __attribute__((noinline)) grind() { uint32_t x = 1; float f = 1; for (int i = 0; i < 6000000; i++) { x = x * 1664525u + 1013904223u; f = f * 0.999f + (x & 7); } return x ^ (uint32_t)f; }
static void worker(void *a) { auto *w = (Work *)a; xSemaphoreTake(w->go, portMAX_DELAY); w->core = xPortGetCoreID(); w->out = grind(); xSemaphoreGive(w->done); vTaskDelete(nullptr); }
static void cores() {
    int64_t t = esp_timer_get_time(); uint32_t want = grind(); double one = ms(t); Work w[2] = {};
    for (int i = 0; i < 2; i++) { w[i].go = xSemaphoreCreateBinary(); w[i].done = xSemaphoreCreateBinary(); xTaskCreatePinnedToCore(worker, "w", 4096, &w[i], 5, nullptr, i); }
    // the core on which this runs comes last: its worker takes it over at once
    t = esp_timer_get_time(); xSemaphoreGive(w[!xPortGetCoreID()].go); xSemaphoreGive(w[xPortGetCoreID()].go);
    for (auto &i : w) { xSemaphoreTake(i.done, portMAX_DELAY); vSemaphoreDelete(i.done); vSemaphoreDelete(i.go); } double two = ms(t);
    bool ok = w[0].out == want && w[1].out == want && w[0].core == 0 && w[1].core == 1 && two < one * 1.2;
    report("cores", ok ? kPass : kFail, "one core %.0f ms, the same on both at once %.0f ms, %lu MHz", one, two, (unsigned long)(esp_clk_cpu_freq() / 1000000));
}

static void crypto() {
    psa_crypto_init(); static const uint8_t want[4] = {0xba, 0x78, 0x16, 0xbf}; uint8_t h[32], sig[64]; size_t n = 0; psa_hash_compute(PSA_ALG_SHA_256, (const uint8_t *)"abc", 3, h, sizeof h, &n);
    const size_t big = 256 << 10; auto *b = (uint8_t *)heap_caps_calloc(1, big, MALLOC_CAP_SPIRAM); bool ok = n == 32 && !memcmp(h, want, 4) && b; int64_t t = esp_timer_get_time(); if (b) psa_hash_compute(PSA_ALG_SHA_256, b, big, h, sizeof h, &n); double rate = big / 1048.576 / ms(t); free(b);
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT; psa_set_key_type(&a, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1)); psa_set_key_bits(&a, 256); psa_set_key_algorithm(&a, PSA_ALG_ECDSA(PSA_ALG_SHA_256)); psa_set_key_usage_flags(&a, PSA_KEY_USAGE_SIGN_HASH | PSA_KEY_USAGE_VERIFY_HASH);
    psa_key_id_t k = 0; ok = ok && psa_generate_key(&a, &k) == PSA_SUCCESS; t = esp_timer_get_time(); ok = ok && psa_sign_hash(k, PSA_ALG_ECDSA(PSA_ALG_SHA_256), h, 32, sig, sizeof sig, &n) == PSA_SUCCESS; double sign = ms(t);
    t = esp_timer_get_time(); ok = ok && psa_verify_hash(k, PSA_ALG_ECDSA(PSA_ALG_SHA_256), h, 32, sig, n) == PSA_SUCCESS; double verify = ms(t); sig[5] ^= 1; ok = ok && psa_verify_hash(k, PSA_ALG_ECDSA(PSA_ALG_SHA_256), h, 32, sig, n) != PSA_SUCCESS; psa_destroy_key(k);
    report("crypto", ok ? kPass : kFail, "SHA-256 %.1f MB/s, P-256 sign %.0f ms, verify %.0f ms, a changed signature is refused", rate, sign, verify);
}

static void flash() {
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "store"); const size_t all = 1 << 20, step = 64 << 10;
    auto *b = (uint32_t *)heap_caps_malloc(step, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); if (!p || !b) { report("flash", kFail, "no room"); free(b); return; }
    uint32_t seed = esp_random(), bad = 0; int64_t t = esp_timer_get_time(); bool ok = esp_partition_erase_range(p, 0, all) == ESP_OK; double er = ms(t), wr = 0, rd = 0;
    for (size_t o = 0; ok && o < all; o += step) { for (size_t i = 0; i < step / 4; i++) b[i] = (o + i) * 2654435761u ^ seed; t = esp_timer_get_time(); ok = esp_partition_write(p, o, b, step) == ESP_OK; wr += ms(t); }
    for (size_t o = 0; ok && o < all; o += step) { t = esp_timer_get_time(); ok = esp_partition_read(p, o, b, step) == ESP_OK; rd += ms(t); for (size_t i = 0; i < step / 4; i++) if (b[i] != (uint32_t)((o + i) * 2654435761u ^ seed)) bad++; }
    free(b); report("flash", ok && !bad ? kPass : kFail, "1 MB: erase %.0f ms, write %.0f KB/s, read %.1f MB/s, %lu errors", er, 1024e3 / wr, 1000 / rd, (unsigned long)bad);
}

static void light_sleep() {
    fflush(stdout); vTaskDelay(pdMS_TO_TICKS(50)); esp_sleep_enable_timer_wakeup(500000); int64_t t = esp_timer_get_time(); esp_err_t e = esp_light_sleep_start(); double d = ms(t); esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER); vTaskDelay(pdMS_TO_TICKS(50));
    report("light-sleep", e == ESP_OK && d > 480 && d < 560 ? kPass : kFail, "asked 500 ms, slept %.1f ms", d);
}

// The running program is copied into the second place and started there: once without a confirmation, then the loader has to come back; once with it.
static void copy_and_start() {
    const esp_partition_t *from = esp_ota_get_running_partition(), *to = esp_ota_get_next_update_partition(nullptr); esp_ota_handle_t h; const size_t step = 16 << 10; auto *b = (uint8_t *)heap_caps_malloc(step, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    esp_partition_pos_t pos = {from->address, from->size}; esp_image_metadata_t m; bool ok = b && esp_image_get_metadata(&pos, &m) == ESP_OK && esp_ota_begin(to, m.image_len, &h) == ESP_OK; int64_t t = esp_timer_get_time();
    for (size_t o = 0; ok && o < m.image_len; o += step) { size_t n = std::min<size_t>(step, m.image_len - o); ok = esp_partition_read(from, o, b, n) == ESP_OK && esp_ota_write(h, b, n) == ESP_OK; }
    ok = ok && esp_ota_end(h) == ESP_OK && esp_ota_set_boot_partition(to) == ESP_OK; free(b);
    if (!ok) { report("update", kFail, "the second place cannot be written"); lab_set("phase", 9); return; }
    printf("S3 note: %lu KB copied in %.0f ms, starting the second place\n", (unsigned long)(m.image_len >> 10), ms(t)); fflush(stdout); vTaskDelay(pdMS_TO_TICKS(100)); esp_restart();
}

extern "C" void app_main() {
    // the settings of the program that was there before are only read, and never erased
    bool old = nvs_flash_init() == ESP_OK; esp_err_t e = nvs_flash_init_partition("lab"); if (e != ESP_OK) { nvs_flash_erase_partition("lab"); e = nvs_flash_init_partition("lab"); }
    ESP_ERROR_CHECK(e); ESP_ERROR_CHECK(nvs_open_from_partition("lab", "lab", NVS_READWRITE, &s_lab));
    int32_t phase = lab_get("phase"); s_pass = lab_get("pass"); s_fail = lab_get("fail"); s_skip = lab_get("skip"); auto keep = [] { lab_set("pass", s_pass); lab_set("fail", s_fail); lab_set("skip", s_skip); };
    const bool second = esp_ota_get_running_partition()->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1; esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED; esp_ota_get_state_partition(esp_ota_get_running_partition(), &st);
    if (phase == 9) { phase = 0; if (esp_reset_reason() == ESP_RST_SW) phase = 9; }      // a key or the power starts it again
    const esp_reset_reason_t why = esp_reset_reason();
    if (phase != 9 && (why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT || why == ESP_RST_BROWNOUT)) { report("stable", kFail, "restarted in step %ld, reason %d", (long)phase, (int)why); phase = 9; lab_set("phase", 9); }
    if (phase == 0) {
        s_pass = s_fail = s_skip = 0; printf("\nS3 begin core check 0.1.0, IDF %s, old settings %s\n", esp_get_idf_version(), old ? "readable" : "none");
        chip(); memory(); cores(); crypto(); flash(); light_sleep(); wifi_checks(); ble_checks(); together_check(); lab_set("phase", 1); keep(); copy_and_start(); phase = 9;
    }
    if (phase == 1 && second) { printf("S3 note: second place runs, not confirmed, restart\n"); lab_set("phase", 2); fflush(stdout); vTaskDelay(pdMS_TO_TICKS(100)); esp_restart(); }
    if (phase == 2) { report("rollback", second ? kFail : kPass, "a program that is not confirmed is taken back by the loader"); lab_set("phase", 3); keep(); copy_and_start(); phase = 9; }
    if (phase == 3) {
        bool ok = second && st == ESP_OTA_IMG_PENDING_VERIFY && esp_ota_mark_app_valid_cancel_rollback() == ESP_OK; report("update", ok ? kPass : kFail, "the second place runs and is confirmed");
        const esp_partition_t *first = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr); ESP_ERROR_CHECK(esp_ota_set_boot_partition(first)); lab_set("phase", 4); keep();
        s_rtc_mark = 0x53334f4b; printf("S3 note: deep sleep for 5 s\n"); fflush(stdout); vTaskDelay(pdMS_TO_TICKS(100)); esp_sleep_enable_timer_wakeup(5000000); esp_deep_sleep_start();
    }
    if (phase == 4) {
        esp_ota_mark_app_valid_cancel_rollback(); bool ok = esp_reset_reason() == ESP_RST_DEEPSLEEP && s_rtc_mark == 0x53334f4b && (esp_sleep_get_wakeup_causes() & (1u << ESP_SLEEP_WAKEUP_TIMER));
        report("deep-sleep", ok ? kPass : kFail, "woken by the timer, the memory of the RTC is kept"); report("settings", lab_get("phase") == 4 ? kPass : kFail, "kept over 4 restarts"); keep(); lab_set("phase", 9);
    }
    printf("S3 end %d passed, %d failed, %d skipped\n", s_pass, s_fail, s_skip);
    // "wifi <name>|<password>" gives the board a network (kept in its own place), "run" starts again
    char line[120]; size_t n = 0;
    for (;;) {
        int c = getchar(); if (c == EOF) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
        if (c != '\n' && c != '\r') { if (n < sizeof line - 1) line[n++] = c; continue; } line[n] = 0; n = 0;
        if (!strncmp(line, "wifi ", 5)) { char *bar = strchr(line + 5, '|'); if (bar) { *bar = 0; nvs_set_str(s_lab, "ssid", line + 5); nvs_set_str(s_lab, "password", bar + 1); nvs_commit(s_lab); printf("S3 note: network kept\n"); } }
        else if (!strcmp(line, "run")) { lab_set("phase", 0); fflush(stdout); esp_restart(); }
        memset(line, 0, sizeof line);
    }
}
