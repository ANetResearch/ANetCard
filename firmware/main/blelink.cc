#include "blelink.h"

#include <sdkconfig.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

#include <driver/uart.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <mbedtls/base64.h>

// What both ways have in common: who takes the frames, and the serial line.
namespace blelink {
namespace {

struct Frame { uint8_t n; uint8_t data[kMaxFrame]; };
constexpr int kWaiting = 6;
QueueHandle_t waiting = nullptr;
std::atomic<Sink> to{nullptr};
std::atomic<bool> open{false};
std::atomic<int64_t> serial_at{-10000000};
constexpr int64_t kSerialUs = 2500000;      // the computer on the cable is there while it speaks at least this often

void Deliver(const uint8_t* f, size_t n) {
    if (!open.load() || n == 0 || n > kMaxFrame) return;
    if (const Sink sink = to.load()) { sink(f, n); return; }
    if (!waiting) return;
    Frame q;
    q.n = static_cast<uint8_t>(n);
    std::memcpy(q.data, f, n);
    if (xQueueSend(waiting, &q, 0) != pdTRUE) {      // the oldest is worth the least
        Frame old;
        xQueueReceive(waiting, &old, 0);
        xQueueSend(waiting, &q, 0);
    }
}

bool Serial() { return open.load() && esp_timer_get_time() - serial_at.load() < kSerialUs; }

bool SerialSend(const uint8_t* f, size_t n) {
    unsigned char line[4 + (kMaxFrame + 2) / 3 * 4 + 3] = "@W ";
    size_t len = 0;
    if (n > kMaxFrame || mbedtls_base64_encode(line + 3, sizeof(line) - 5, &len, f, n) != 0) return false;
    line[3 + len] = '\n';
    uart_write_bytes(static_cast<uart_port_t>(CONFIG_ESP_CONSOLE_UART_NUM), line, len + 4);
    return true;
}

void Common(Sink sink) {
    if (!waiting) waiting = xQueueCreate(kWaiting, sizeof(Frame));
    if (waiting) xQueueReset(waiting);
    to = sink;
    serial_at = -10000000;
    open = true;
}

}  // namespace

int Take(uint8_t* frame, size_t most) {
    Frame q;
    if (!waiting || xQueueReceive(waiting, &q, 0) != pdTRUE || q.n > most) return 0;
    std::memcpy(frame, q.data, q.n);
    return q.n;
}

void Line(const char* text) {
    uint8_t f[kMaxFrame + 4];
    size_t n = 0;
    if (!open.load() || mbedtls_base64_decode(f, sizeof(f), &n, reinterpret_cast<const unsigned char*>(text), std::strlen(text)) != 0) return;
    serial_at = esp_timer_get_time();
    Deliver(f, n);
}

}  // namespace blelink

#if CONFIG_BT_ENABLED

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <host/ble_hs.h>
#include <host/util/util.h>
#include <nimble/nimble_port.h>
#include <nimble/nimble_port_freertos.h>
#include <services/gap/ble_svc_gap.h>
#include <services/gatt/ble_svc_gatt.h>

#include "app.h"

namespace blelink {
namespace {

// 9a7e0001-5c1d-4b8e-9f26-414e65744361: the service; …0002 to the card, …0003 from the card.
#define ANET_UUID(x) BLE_UUID128_INIT(0x61, 0x43, 0x74, 0x65, 0x4e, 0x41, 0x26, 0x9f, 0x8e, 0x4b, 0x1d, 0x5c, x, 0x00, 0x7e, 0x9a)
constexpr ble_uuid128_t kService = ANET_UUID(1), kIn = ANET_UUID(2), kOut = ANET_UUID(3);
constexpr size_t kNeed = 34 * 1024;      // of internal memory before the start: what remains must carry the rest of the card

std::atomic<bool> running{false}, listening{false}, synced{false};
std::atomic<uint16_t> peer{BLE_HS_CONN_HANDLE_NONE};
std::atomic<uint32_t> sent{0}, lost{0}, got{0};
uint16_t out_handle = 0;
uint8_t address_type = 0;

int Access(uint16_t, uint16_t, ble_gatt_access_ctxt* c, void*) {
    if (c->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    uint8_t frame[kMaxFrame];
    uint16_t n = 0;
    if (ble_hs_mbuf_to_flat(c->om, frame, sizeof(frame), &n) != 0) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    ++got;
    Deliver(frame, n);
    return 0;
}

ble_gatt_chr_def chars[3];
ble_gatt_svc_def services[2];

void Advertise();

int OnGap(ble_gap_event* e, void*) {
    switch (e->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (e->connect.status != 0) { Advertise(); break; }
            peer = e->connect.conn_handle;
            {
                // The shortest interval a computer grants: 7.5 to 15 ms.
                ble_gap_upd_params p{};
                p.itvl_min = 6;
                p.itvl_max = 12;
                p.supervision_timeout = 200;
                ble_gap_update_params(peer, &p);
            }
            std::printf("HC link connected\n");
            break;
        case BLE_GAP_EVENT_DISCONNECT:
            peer = BLE_HS_CONN_HANDLE_NONE;
            listening = false;
            std::printf("HC link disconnected reason=%d\n", e->disconnect.reason);
            if (running.load()) Advertise();
            break;
        case BLE_GAP_EVENT_SUBSCRIBE:
            if (e->subscribe.attr_handle == out_handle) listening = e->subscribe.cur_notify;
            break;
        case BLE_GAP_EVENT_ADV_COMPLETE:
            if (running.load()) Advertise();
            break;
        default: break;
    }
    return 0;
}

void Advertise() {
    ble_hs_adv_fields f{};
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.uuids128 = &kService;
    f.num_uuids128 = 1;
    f.uuids128_is_complete = 1;
    ble_gap_adv_set_fields(&f);
    ble_hs_adv_fields r{};
    const char* name = ble_svc_gap_device_name();
    r.name = reinterpret_cast<const uint8_t*>(name);
    r.name_len = static_cast<uint8_t>(std::strlen(name));
    r.name_is_complete = 1;
    ble_gap_adv_rsp_set_fields(&r);
    ble_gap_adv_params p{};
    p.conn_mode = BLE_GAP_CONN_MODE_UND;
    p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    const int e = ble_gap_adv_start(address_type, nullptr, BLE_HS_FOREVER, &p, OnGap, nullptr);
    if (e != 0 && e != BLE_HS_EALREADY) std::printf("HC link advertise error=%d\n", e);
}

void OnSync() {
    // An address made up for this session: the card is not recognised by it later.
    ble_addr_t a{};
    if (ble_hs_id_gen_rnd(0, &a) == 0) ble_hs_id_set_rnd(a.val);
    address_type = BLE_OWN_ADDR_RANDOM;
    synced = true;
    Advertise();
}

void Host(void*) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

}  // namespace

bool Running() { return open.load(); }
bool Connected() { return listening.load() || Serial(); }

bool Start(Sink sink) {
    if (!running.load()) Common(sink);      // the cable works even without the memory for Bluetooth
    if (running.load() || heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < kNeed) return false;
    if (nimble_port_init() != ESP_OK) return false;
    ble_hs_cfg.sync_cb = OnSync;
    chars[0] = {};
    chars[0].uuid = &kIn.u;
    chars[0].access_cb = Access;
    chars[0].flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP;
    chars[1] = {};
    chars[1].uuid = &kOut.u;
    chars[1].access_cb = Access;
    chars[1].flags = BLE_GATT_CHR_F_NOTIFY;
    chars[1].val_handle = &out_handle;
    chars[2] = {};
    services[0] = {};
    services[0].type = BLE_GATT_SVC_TYPE_PRIMARY;
    services[0].uuid = &kService.u;
    services[0].characteristics = chars;
    services[1] = {};
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_gatts_count_cfg(services);
    ble_gatts_add_svcs(services);
    char name[24];
    std::snprintf(name, sizeof(name), "ANet Card %.4s", app::DeviceId());
    ble_svc_gap_device_name_set(name);
    sent = lost = got = 0;
    running = true;
    nimble_port_freertos_init(Host);
    return true;
}

void Stop() {
    open = false;
    to = nullptr;
    if (!running.exchange(false)) return;
    if (peer.load() != BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_terminate(peer, BLE_ERR_REM_USER_CONN_TERM);
        for (int i = 0; i < 40 && peer.load() != BLE_HS_CONN_HANDLE_NONE; ++i) vTaskDelay(pdMS_TO_TICKS(10));
    } else {
        ble_gap_adv_stop();
    }
    if (nimble_port_stop() == 0) nimble_port_deinit();
    listening = synced = false;
}

bool Send(const uint8_t* frame, size_t n) {
    if (!listening.load()) return Serial() && SerialSend(frame, n);
    if (n > kMaxFrame) return false;
    os_mbuf* om = ble_hs_mbuf_from_flat(frame, static_cast<uint16_t>(n));
    const bool ok = om && ble_gatts_notify_custom(peer, out_handle, om) == 0;
    ++(ok ? sent : lost);
    return ok;
}

void Console(const char* args) {
    char word[10] = "";
    int v = 0;
    std::sscanf(args ? args : "", "%9s %d", word, &v);
    const auto heap = [] { return static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)); };
    const unsigned before = heap();
    if (!std::strcmp(word, "start")) {
        const bool ok = Start([](const uint8_t* f, size_t n) { Send(f, n); });      // the test answers with the same frame
        vTaskDelay(pdMS_TO_TICKS(400));
        std::printf("HC link start ok=%d heap_cost=%d\n", ok, static_cast<int>(before) - static_cast<int>(heap()));
    } else if (!std::strcmp(word, "stop")) {
        Stop();
        std::printf("HC link stop heap_back=%d\n", static_cast<int>(heap()) - static_cast<int>(before));
    }
    std::printf("HC link running=%d synced=%d connected=%d sent=%lu lost=%lu got=%lu heap_free=%u largest=%u\n", running.load(), synced.load(), listening.load(),
                static_cast<unsigned long>(sent.load()), static_cast<unsigned long>(lost.load()), static_cast<unsigned long>(got.load()), heap(),
                static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
}

}  // namespace blelink

#else      // the C6: no memory for Bluetooth beside Wi-Fi

namespace blelink {
bool Start(Sink sink) { Common(sink); return true; }
void Stop() { open = false; to = nullptr; }
bool Running() { return open.load(); }
bool Connected() { return Serial(); }
bool Send(const uint8_t* frame, size_t n) { return Serial() && SerialSend(frame, n); }
void Console(const char*) { std::printf("HC link cable only, open=%d connected=%d\n", open.load(), Serial()); }
}  // namespace blelink

#endif
