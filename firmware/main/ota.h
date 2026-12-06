// Firmware updates over the air.
//
// Two sources publish the same manifest (docs/ota.rst):
//   * ANet Local on the paired Mac: GET /v2/firmware/ota.json and the image
//     beside it, signed per card like every gateway request;
//   * the project's GitHub Pages site (CONFIG_ANETCARD_OTA_URL), mirrored
//     from the GitHub Release of each version.
// The image is written to the inactive app slot while it streams in, checked
// against the manifest's SHA-256 and verified by esp_ota_end against the
// ANet Card update key (Secure Boot V2 ECDSA P-256 signature block). The new
// image then boots in the "pending verify" state: unless it passes the
// self-check (Tick) within a few minutes, the bootloader returns to the
// previous one.
#pragma once

#include <cstddef>
#include <cstdint>

namespace ota {

enum class Source : uint8_t { kMac, kWeb };
enum class Phase : uint8_t { kIdle, kChecking, kUpToDate, kAvailable, kInstalling, kReady, kFailed };

struct Status {
    Phase phase;
    Source source;
    char current[24];      // the running version
    char available[24];    // the manifest's version, "" before a check
    uint32_t size;         // bytes of the available image
    uint32_t done;         // bytes written so far
    char error[48];        // why the last step failed
    bool pending_verify;   // this image has not passed its self-check yet
};

void Init();
// From the always-running tick: the self-check of a newly installed image.
void Tick(int64_t now_us);
// Starts a check on a task. Without prefer_web the paired Mac is asked when
// its gateway is reachable, otherwise the web manifest.
bool Check(bool prefer_web);
// Starts downloading and verifying the available version.
bool Install();
// A check or an installation runs: the hub cycle and the state sync wait.
bool Active();
// Rollback: while the running image is pending verification, marks it invalid
// and restarts into the previous one. False when there is nothing to reject.
bool Reject();
Status Get();
void PrintStatus();

}  // namespace ota
