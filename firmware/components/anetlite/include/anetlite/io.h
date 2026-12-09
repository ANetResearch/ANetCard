// anetlite I/O interfaces: everything the library needs from its host. The
// library opens no sockets and touches no files; the host supplies these.
#pragma once

#include <cstddef>
#include <cstdint>

namespace anetlite {

// A readable byte range, for example an audio file in flash. read() may be
// called for any offset, more than once for the same range (a large envelope
// is produced in several passes), and must return the same bytes each time.
class ByteSource {
public:
    virtual ~ByteSource() = default;
    virtual uint64_t size() const = 0;
    virtual bool read(uint64_t offset, uint8_t* buf, size_t n) = 0;
};

// A ByteSource over memory.
class MemSource : public ByteSource {
public:
    MemSource(const void* p, size_t n) : p_(static_cast<const uint8_t*>(p)), n_(n) {}
    uint64_t size() const override { return n_; }
    bool read(uint64_t offset, uint8_t* buf, size_t n) override;

private:
    const uint8_t* p_;
    size_t n_;
};

// Where a large field of an incoming message goes (an attachment, a result
// deliverable). The bytes are tentative until close(true): the envelope's
// authentication and signature are checked only after the last byte.
class ByteSink {
public:
    virtual ~ByteSink() = default;
    virtual bool write(const uint8_t* p, size_t n) = 0;
    // commit = true: the message verified; keep the data. false: discard.
    virtual void close(bool commit) = 0;
};

// Describes a large incoming field before its bytes arrive.
struct SinkInfo {
    const char* task;     // interaction id
    const char* from;     // sender AID (as claimed; verified only at close)
    const char* field;    // "attachment", "deliverable", "reply"
    const char* name;     // attachment name, or ""
    const char* mime;     // attachment media type, or ""
    uint64_t size;        // exact byte count that will be written
};

class SinkProvider {
public:
    virtual ~SinkProvider() = default;
    // Returns a sink, or null to refuse the message (it is then not acked
    // and will be offered again).
    virtual ByteSink* open(const SinkInfo& info) = 0;
};

// Small persistent records (NVS on the card, files on a host). Keys are at
// most 15 characters. Values are at most a few kilobytes.
class Storage {
public:
    virtual ~Storage() = default;
    // Returns the stored length (which may exceed cap: then nothing is
    // copied), -1 when the key is absent, or kStorageUnavailable when the
    // store cannot be read now (for example for want of memory): a message
    // being handled is then left for a later poll.
    static constexpr int kStorageUnavailable = -2;
    virtual int get(const char* key, uint8_t* buf, size_t cap) = 0;
    virtual bool set(const char* key, const uint8_t* data, size_t n) = 0;
    virtual bool erase(const char* key) = 0;
};

struct HttpHeader {
    const char* name;
    const char* value;
};

struct HttpRequest {
    const char* method;      // "GET" or "POST"
    const char* path;        // path and query, e.g. "/relay/poll"
    HttpHeader headers[10];
    int header_count = 0;
    // The body: either body/body_len, or a source of content_length bytes
    // (read sequentially from offset 0; may be read again on a retry).
    const uint8_t* body = nullptr;
    size_t body_len = 0;
    ByteSource* source = nullptr;
    uint64_t content_length = 0;
};

// Receives the response. status() first, then header() for each header the
// library asks about (Transport may pass all of them), then body() pieces.
class HttpResponse {
public:
    virtual ~HttpResponse() = default;
    virtual void status(int code) = 0;
    virtual void header(const char* name, const char* value) { (void)name; (void)value; }
    // Returning false aborts the transfer.
    virtual bool body(const uint8_t* p, size_t n) = 0;
};

class Transport {
public:
    virtual ~Transport() = default;
    // Performs one HTTPS exchange with the hub. Returns false on a transport
    // failure (no complete response): connect, TLS, timeout, reset.
    virtual bool exchange(const HttpRequest& req, HttpResponse& resp) = 0;
};

class Clock {
public:
    virtual ~Clock() = default;
    // Unix time in milliseconds (0 when unknown).
    virtual uint64_t now_ms() = 0;
};

class Random {
public:
    virtual ~Random() = default;
    // Cryptographically secure random bytes.
    virtual void fill(uint8_t* p, size_t n) = 0;
};

}  // namespace anetlite
