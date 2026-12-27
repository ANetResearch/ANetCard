// Serial console commands (115200 baud, line based):
//   help                      list commands
//   wifi <ssid> <password>    store Wi-Fi credentials in NVS ("..." quotes allowed)
//   wifi-clear                erase stored credentials
//   key <name>                inject a key press: up down left right a b pwra pwrb
//   report                    print all check results
//   run <page> [action]       open a page, optionally trigger one action:
//                             diag | home | summary | about | display [colours|corners|measure|pass|fail]
//                             | buttons | vibration [pulse] | lights | speaker [play] | microphone [record]
//                             | motion | battery | storage [test] | nfc [read|write|host|guest]
//                             | haptic [send|receive|loopback] | wifi [scan|connect] | system | stress [start]
//   stats                     frame statistics and heap
//   coredump | coredump-erase show or erase the stored crash record
//   reboot                    restart the card
// Passwords are never echoed or logged.
#include "console.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <strings.h>

#include <driver/uart.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>

#include "app.h"
#include "blelink.h"
#include "card.h"
#include "ctx.h"
#include "mind.h"
#include "power.h"
#include "haptic.h"
#include "hw.h"
#include "sdkconfig.h"
#include "ui.h"

namespace console {
namespace {

constexpr uart_port_t kPort = static_cast<uart_port_t>(CONFIG_ESP_CONSOLE_UART_NUM);

// Extracts the next token; supports "quoted strings". Returns nullptr at end.
char* NextToken(char** cursor) {
    char* p = *cursor;
    while (*p == ' ') ++p;
    if (*p == '\0') return nullptr;
    char* start;
    if (*p == '"') {
        start = ++p;
        while (*p && *p != '"') ++p;
    } else {
        start = p;
        while (*p && *p != ' ') ++p;
    }
    if (*p) *p++ = '\0';
    *cursor = p;
    return start;
}

void Handle(char* line) {
    if (line[0] == '@' && line[1] == 'C') { ctx::Line(line + 2); return; }      // a frame of the context server (docs/context-server.rst): no echo
    if (line[0] == '@' && line[1] == 'W' && line[2] == ' ') { blelink::Line(line + 3); return; }      // a frame, sixty times a second: no echo
    // Product commands first (voice, power, inbox, screenshots).
    if (card::HandleConsole(line)) return;
    char* cursor = line;
    char* command = NextToken(&cursor);
    if (command == nullptr) return;
    if (strcasecmp(command, "help") == 0) {
        std::printf("commands: wifi <ssid> <password> | wifi-list | wifi-clear | key <up|down|left|right|a|b|pwra|pwrb> | "
                    "run <page> [action] | imu [samples] | hsend <text> | hrecv [seconds] | stats | report | coredump | coredump-erase | "
                    "reboot\n"
                    "product: mmkey <key> | mmvoice <id> | ask <text> | say <text> | talk [s] | listen | capture | mark | vstop | vstatus | always on|off | "
                    "sleep | wake | power | time | shot | unlock | task list|clear|notify id|status|title|detail\n");
    } else if (strcasecmp(command, "run") == 0) {
        while (*cursor == ' ') ++cursor;
        power::RequestWake(power::Reason::kConsole);
        ui::PostCommand(cursor);
        std::printf("console: run %s\n", cursor);
    } else if (strcasecmp(command, "hsend") == 0) {
        // Sends the rest of the line through the haptic link (cards in contact).
        while (*cursor == ' ') ++cursor;
        static haptic::Monitor monitor;
        const int length = std::min<int>(std::strlen(cursor), haptic::kMaxMessage);
        haptic::SendMessage(reinterpret_cast<const uint8_t*>(cursor), length, &monitor, nullptr);
    } else if (strcasecmp(command, "hrecv") == 0) {
        char* seconds = NextToken(&cursor);
        static haptic::Monitor monitor;
        uint8_t data[haptic::kMaxMessage + 1] = {};
        int length = 0;
        int errors = 0;
        const esp_err_t result = haptic::ReceiveMessage(data, &length, &errors,
                                                        seconds ? std::atoi(seconds) * 1000 : 60000, &monitor, nullptr);
        std::printf("HC haptic_msg text=\"%.*s\" errors=%d result=%s\n", length, reinterpret_cast<char*>(data), errors,
                    esp_err_to_name(result));
        char toast[48];
        std::snprintf(toast, sizeof(toast), "Haptic message: %.*s", length, reinterpret_cast<char*>(data));
        if (length > 0) ui::Toast(toast, errors > 0);
    } else if (strcasecmp(command, "stats") == 0) {
        const ui::FrameStats stats = ui::Stats();
        std::printf("HC stats frames=%" PRIu32 " flushed_kpx=%" PRIu32 " last_flush_us=%" PRIu32
                    " heap_free=%u heap_min=%u largest=%u\n",
                    stats.frames, stats.flushed_pixels / 1000, stats.last_flush_us,
                    heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                    heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    } else if (strcasecmp(command, "imu") == 0) {
        // imu [samples]: the mean of raw (sensor frame) and corrected (device
        // frame) readings, 20 ms apart, with the stored calibration; for the
        // calibration record (docs/hardware-check.rst).
        char* count = NextToken(&cursor);
        const int n = std::clamp(count ? std::atoi(count) : 50, 1, 500);
        double raw[6] = {}, cor[6] = {}, temp = 0, norm = 0;
        int ok = 0;
        for (int i = 0; i < n; ++i) {
            hw::ImuSample r{}, c{};
            if (hw::ImuReadRaw(&r) == ESP_OK) {
                hw::ImuCorrect(r, &c);
                const float rv[6] = {r.ax, r.ay, r.az, r.gx, r.gy, r.gz};
                const float cv[6] = {c.ax, c.ay, c.az, c.gx, c.gy, c.gz};
                for (int k = 0; k < 6; ++k) {
                    raw[k] += rv[k];
                    cor[k] += cv[k];
                }
                temp += r.temperature_c;
                norm += std::sqrt(c.ax * c.ax + c.ay * c.ay + c.az * c.az);
                ++ok;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        if (ok) {
            for (int k = 0; k < 6; ++k) {
                raw[k] /= ok;
                cor[k] /= ok;
            }
        }
        const hw::ImuCalibration cal = hw::ImuGetCalibration();
        std::printf("HC imu samples=%d/%d raw_a=%.3f,%.3f,%.3f raw_w=%.2f,%.2f,%.2f a=%.3f,%.3f,%.3f w=%.2f,%.2f,%.2f "
                    "norm=%.3f temp=%.1f cal_valid=%d map=%d,%d,%d bias=%.2f,%.2f,%.2f scale=%.4f\n",
                    ok, n, raw[0], raw[1], raw[2], raw[3], raw[4], raw[5], cor[0], cor[1], cor[2], cor[3], cor[4],
                    cor[5], ok ? norm / ok : 0.0, ok ? temp / ok : 0.0, cal.valid, cal.map[0], cal.map[1], cal.map[2],
                    cal.gyro_bias[0], cal.gyro_bias[1], cal.gyro_bias[2], cal.accel_scale);
    } else if (strcasecmp(command, "coredump") == 0) {
        app::PrintCrash();
    } else if (strcasecmp(command, "coredump-erase") == 0) {
        std::printf("console: coredump erase %s\n", esp_err_to_name(app::EraseCrash()));
    } else if (strcasecmp(command, "wifi") == 0) {
        char* ssid = NextToken(&cursor);
        while (*cursor == ' ') ++cursor;
        char* password = cursor;  // the rest of the line, may contain spaces
        if (*password == '"') {
            ++password;
            char* end = std::strrchr(password, '"');
            if (end) *end = '\0';
        }
        const esp_err_t result = ssid ? hw::NetSetCredentials(ssid, password) : ESP_ERR_INVALID_ARG;
        std::printf("console: wifi credentials %s (ssid=\"%s\", password %u chars)\n",
                    result == ESP_OK ? "stored" : esp_err_to_name(result), ssid ? ssid : "",
                    static_cast<unsigned>(std::strlen(password)));
        std::memset(password, 0, std::strlen(password));
    } else if (strcasecmp(command, "wifi-clear") == 0) {
        std::printf("console: wifi credentials %s\n", esp_err_to_name(hw::NetClearCredentials()));
    } else if (strcasecmp(command, "key") == 0) {
        static const struct { const char* name; uint32_t key; } kKeys[] = {
            {"up", hw::kKeyUp}, {"down", hw::kKeyDown}, {"left", hw::kKeyLeft}, {"right", hw::kKeyRight},
            {"a", hw::kKeyActA}, {"b", hw::kKeyActB}, {"pwra", hw::kKeyPwrA}, {"pwrb", hw::kKeyPwrB},
        };
        char* name = NextToken(&cursor);
        bool found = false;
        for (const auto& entry : kKeys) {
            if (name && strcasecmp(name, entry.name) == 0) {
                mind::NotByHand();
                hw::InputInject(entry.key);
                found = true;
            }
        }
        std::printf("console: key %s\n", found ? name : "unknown");
    } else if (strcasecmp(command, "tap") == 0) {
        // tap a|b: a short press of the main key as the product reads it (after the key swap).
        char* name = NextToken(&cursor);
        uint32_t key = 0;
        if (name && strcasecmp(name, "a") == 0) key = hw::kKeyActA;
        else if (name && strcasecmp(name, "b") == 0) key = hw::kKeyActB;
        mind::NotByHand();
        if (key) hw::InputSimulate(key);
        std::printf("console: tap %s\n", key ? name : "unknown");
    } else if (strcasecmp(command, "hold") == 0) {
        // hold a|b [ms]: a long press as if by hand (default 2000 ms), through the gestures.
        char* name = NextToken(&cursor);
        char* ms_text = NextToken(&cursor);
        uint32_t key = 0;
        if (name && strcasecmp(name, "a") == 0) key = hw::kKeyActA;
        else if (name && strcasecmp(name, "b") == 0) key = hw::kKeyActB;
        const uint32_t ms = ms_text ? static_cast<uint32_t>(std::atoi(ms_text)) : 2000;
        if (key) {
            mind::NotByHand();
            hw::InputSimulateEdge(key, true, 0);
            vTaskDelay(pdMS_TO_TICKS(ms));
            mind::NotByHand();
            hw::InputSimulateEdge(key, false, ms);
        }
        std::printf("console: hold %s %lu ms\n", key ? name : "unknown", static_cast<unsigned long>(ms));
    } else if (strcasecmp(command, "wifi-list") == 0) {
        char ssids[hw::kMaxNetworks][33];
        const int n = hw::NetSavedNetworks(ssids, hw::kMaxNetworks);
        char link[33] = "";
        int rssi = 0;
        const bool up = hw::NetLink(link, sizeof(link), &rssi);
        for (int i = 0; i < n; ++i) std::printf("HC wifi saved ssid=\"%s\"\n", ssids[i]);
        std::printf("HC wifi link=%d ssid=\"%s\" rssi=%d saved=%d\n", up, link, rssi, n);
    } else if (strcasecmp(command, "report") == 0) {
        app::PrintReport();
    } else if (strcasecmp(command, "reboot") == 0) {
        std::printf("console: rebooting\n");
        vTaskDelay(pdMS_TO_TICKS(100));
        esp_restart();
    } else {
        std::printf("console: unknown command \"%s\" (try help)\n", command);
    }
}

void Task(void*) {
    static char line[1100];      // a memory of a tool is the longest
    size_t length = 0;
    while (true) {
        uint8_t byte;
        if (uart_read_bytes(kPort, &byte, 1, portMAX_DELAY) != 1) continue;
        power::ConsoleActivity();
        if (byte == '\r' || byte == '\n') {
            if (length) {
                line[length] = '\0';
                Handle(line);
                std::memset(line, 0, sizeof(line));
                length = 0;
            }
        } else if (length + 1 < sizeof(line) && byte >= 0x20 && byte != 0x7F) {   // UTF-8 passes through
            line[length++] = static_cast<char>(byte);
        }
    }
}

}  // namespace

esp_err_t Start() {
    esp_err_t result = uart_driver_install(kPort, 1024, 0, 0, nullptr, 0);
    if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) return result;
    // The stack (about 4 KB used at most) lives in the LP RAM, as fx's does:
    // the main RAM is what the fetch cycle and the Wi-Fi driver run short of.
    if (xTaskCreateWithCaps(Task, "console", 5120, nullptr, 3, nullptr, MALLOC_CAP_RTCRAM | MALLOC_CAP_8BIT) == pdPASS) {
        return ESP_OK;
    }
    return xTaskCreate(Task, "console", 5120, nullptr, 3, nullptr) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

}  // namespace console
