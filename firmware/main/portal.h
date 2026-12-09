// The card's own access point and web page (docs/wifi-setup.rst).
//
// The card starts "ANET-CARD-XXXX" (WPA2, a fresh eight-digit password each
// time) next to its station. A phone joins by scanning the QR code on the
// card's screen and then uses the page at http://7.7.7.7/:
//
//   setup  Wi-Fi setup. Every name resolves to the card and the operating
//          systems' connectivity probes are redirected, so the phone opens
//          the page by itself (the "sign in to network" sheet).
//   files  Recordings and their analysis. The probes are answered as if the
//          network had internet access, so the phone stays on it and the user
//          opens the page in the browser (second QR code on the card).
//
// Served from flash: www/index.html.gz and www/qr.js.gz (tools/make_portal.py).
// While the portal runs, the hub cycle, state sync and recording analysis
// pause (memory); the station keeps or regains its connection.
#pragma once

#include <cstddef>
#include <cstdint>

#include <esp_err.h>

namespace portal {

enum class Mode : uint8_t { kSetup, kFiles };
enum class Join : uint8_t { kIdle, kConnecting, kConnected, kFailed };

struct Status {
    bool active;
    Mode mode;
    int stations;            // phones on the access point
    char ssid[20];           // ANET-CARD-XXXX
    char password[12];       // eight digits
    Join join;
    char join_ssid[33];
    char reason[20];         // wrong_password, not_found, timeout
    int64_t joined_at_us;    // when the last join succeeded
    bool done;               // the page asked to close
    uint32_t requests;       // HTTP requests served
    int64_t last_request_us;
};

// What the page shows about the card.
struct Info {
    const char* (*device_id)();       // "B008"
    const char* (*display_name)();    // "ANet Card B008"
    int (*battery_percent)();         // -1 when unknown
    bool (*network_busy)();           // a hub exchange or sync is running (it holds most of the heap)
};
void SetInfo(const Info& info);

// The setup page is about to start the access point: from now on no hub
// exchange or sync may begin, and the page waits for a running one to end
// (NetworkBusy) before it calls Start.
void SetPending(bool pending);
bool NetworkBusy();
bool Busy();   // active, or pending

esp_err_t Start(Mode mode);
void Stop();
bool Active();
Status Get();
// The payload of the QR code that joins the access point.
void WifiQr(char* out, size_t size);
constexpr char kUrl[] = "http://7.7.7.7/";

// Test client (console "portal probe <ssid> <password>"): joins another card's
// access point without saving it, plays a phone's part (captive checks, the
// page, the API, a join to a missing network), prints the results, then
// returns to the saved networks.
void Probe(const char* ssid, const char* password);
// Test switch (console "portal lan on"): also answer requests that arrive on
// the station side. Off at boot; never stored.
void SetLanAccess(bool on);

}  // namespace portal
