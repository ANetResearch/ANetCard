// ESP-IDF glue for anetlite: an esp_http_client Transport, NVS Storage, the
// system clock and the hardware random number generator. Built only inside
// ESP-IDF (CONFIG_ANETLITE_IDF_GLUE).
//
//   anetlite_idf::HttpTransport tr("https://hub.agentnetwork.org.cn");
//   anetlite_idf::NvsStorage st("anetlite");
//   anetlite_idf::SystemClock clk;   // requires SNTP (or another source) set the time
//   anetlite_idf::HwRandom rnd;      // RF on, or the bootloader entropy source enabled
//   anetlite::Node node(tr, st, clk, rnd, handler, &sinks, opts);
#pragma once

#include <cstddef>
#include <cstdint>

#include "anetlite/io.h"

namespace anetlite_idf {

// HTTPS exchanges with the hub through esp_http_client. By default each
// exchange opens, uses and closes its own connection, so at most one TLS
// session exists at any time and none is held between calls. With
// `persistent`, the connection stays open between exchanges for the life of
// the transport object (when the server allows it), and a reconnect resumes
// the TLS session (CONFIG_ESP_TLS_CLIENT_SESSION_TICKETS): one full handshake
// instead of one per exchange. A kept connection the server has closed is
// replaced once, transparently, before any of the response is delivered.
//
// The request body is streamed from the request's ByteSource in 1 KiB
// writes; the response body is passed on in reads of up to 1 KiB. Server
// certificates are checked against the IDF certificate bundle
// (CONFIG_MBEDTLS_CERTIFICATE_BUNDLE).
//
// While a new connection opens (a full TLS handshake computes for several
// seconds without blocking), the calling task drops to idle priority every
// 250 ms until the idle task has run once, so that the idle task feeds the
// task watchdog and lower-priority tasks get a turn. A task already at idle
// priority is left alone.
class HttpTransport : public anetlite::Transport {
public:
    explicit HttpTransport(const char* base_url, int timeout_ms = 30000, bool persistent = false);
    ~HttpTransport() override;
    HttpTransport(const HttpTransport&) = delete;
    HttpTransport& operator=(const HttpTransport&) = delete;
    bool exchange(const anetlite::HttpRequest& req, anetlite::HttpResponse& resp) override;
    // Closes a kept connection (it is opened again by the next exchange). A
    // persistent transport keeps its TLS session: the next connection resumes
    // it, without the certificate chain and the key exchange.
    void close();
    // Forgets the client: the connection and the saved TLS session (the next
    // exchange makes a full handshake).
    void reset();
    // Trusts only the given PEM certificates (nullptr: the IDF bundle) from
    // the next connection on.
    void use_ca(const char* pem);
    // The last exchange failed because the server's certificate chain was
    // not trusted.
    bool verify_failed() const;

    // Size of the receive buffer of esp_http_client (headers must fit).
    int rx_buffer = 1536;
    int tx_buffer = 1024;
    // Trust anchors in PEM; nullptr uses the IDF certificate bundle.
    const char* ca_pem = nullptr;

private:
    bool attempt(const anetlite::HttpRequest& req, anetlite::HttpResponse& resp, bool* reused, bool* delivered);
    void drop();

    const char* base_;
    int timeout_ms_;
    bool persistent_;
    void* client_ = nullptr;    // esp_http_client_handle_t
    void* headers_ = nullptr;   // response headers collected by events
    char sent_[10][16] = {};    // request header names set on the client (the library's are at most 14 characters)
    int sent_count_ = 0;
};

// Values in one NVS namespace, as blobs. Keys are at most 15 characters
// (the library's keys are). The partition must be initialised
// (nvs_flash_init) before use.
class NvsStorage : public anetlite::Storage {
public:
    explicit NvsStorage(const char* ns = "anetlite") : ns_(ns) {}
    int get(const char* key, uint8_t* buf, size_t cap) override;
    bool set(const char* key, const uint8_t* data, size_t n) override;
    bool erase(const char* key) override;

private:
    const char* ns_;
};

// Wall-clock time in Unix milliseconds (gettimeofday).
class SystemClock : public anetlite::Clock {
public:
    uint64_t now_ms() override;
};

// esp_fill_random: true random numbers while the RF subsystem (Wi-Fi or
// Bluetooth) is enabled, or with the bootloader random source enabled.
class HwRandom : public anetlite::Random {
public:
    void fill(uint8_t* p, size_t n) override;
};

// Measures the registration proof-of-work rate on this chip (attempts per
// second) over the given number of attempts; prints nothing.
double pow_rate(uint64_t attempts);

}  // namespace anetlite_idf
