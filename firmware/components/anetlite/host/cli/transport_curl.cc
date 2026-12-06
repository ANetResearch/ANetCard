#include "transport_curl.h"

#include <curl/curl.h>

#include <cstdio>
#include <cstring>

namespace anetlite_cli {

namespace {

struct Ctx {
    const anetlite::HttpRequest* req;
    anetlite::HttpResponse* resp;
    uint64_t pos = 0;
    bool status_sent = false;
    bool aborted = false;
    unsigned long long in = 0, out = 0;
};

size_t on_read(char* buf, size_t size, size_t n, void* user) {
    Ctx* c = static_cast<Ctx*>(user);
    size_t want = size * n;
    uint64_t left = c->req->content_length - c->pos;
    if (want > left) want = static_cast<size_t>(left);
    if (want == 0) return 0;
    if (!c->req->source->read(c->pos, reinterpret_cast<uint8_t*>(buf), want)) return CURL_READFUNC_ABORT;
    c->pos += want;
    c->out += want;
    return want;
}

int on_seek(void* user, curl_off_t offset, int origin) {
    Ctx* c = static_cast<Ctx*>(user);
    if (origin != SEEK_SET || offset != 0) return CURL_SEEKFUNC_CANTSEEK;
    c->pos = 0;
    return CURL_SEEKFUNC_OK;
}

size_t on_header(char* buf, size_t size, size_t n, void* user) {
    Ctx* c = static_cast<Ctx*>(user);
    size_t len = size * n;
    std::string line(buf, len);
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
    if (line.compare(0, 5, "HTTP/") == 0) {
        size_t sp = line.find(' ');
        int code = sp == std::string::npos ? 0 : atoi(line.c_str() + sp + 1);
        // Interim answers (100 Continue) are followed by the real one.
        if (code >= 200) {
            c->resp->status(code);
            c->status_sent = true;
        }
        return len;
    }
    size_t colon = line.find(':');
    if (colon != std::string::npos && c->status_sent) {
        std::string name = line.substr(0, colon);
        size_t v = colon + 1;
        while (v < line.size() && line[v] == ' ') ++v;
        c->resp->header(name.c_str(), line.c_str() + v);
    }
    return len;
}

size_t on_write(char* buf, size_t size, size_t n, void* user) {
    Ctx* c = static_cast<Ctx*>(user);
    size_t len = size * n;
    c->in += len;
    if (!c->resp->body(reinterpret_cast<const uint8_t*>(buf), len)) {
        c->aborted = true;
        return 0;
    }
    return len;
}

}  // namespace

CurlTransport::~CurlTransport() {
    if (curl_) curl_easy_cleanup(static_cast<CURL*>(curl_));
}

bool CurlTransport::exchange(const anetlite::HttpRequest& req, anetlite::HttpResponse& resp) {
    if (!curl_) curl_ = curl_easy_init();
    CURL* h = static_cast<CURL*>(curl_);
    if (!h) return false;
    curl_easy_reset(h);
    std::string url = base_ + req.path;
    curl_easy_setopt(h, CURLOPT_URL, url.c_str());
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(h, CURLOPT_TIMEOUT, 180L);
    curl_easy_setopt(h, CURLOPT_USERAGENT, "anetlite-cli/0.1");
    curl_slist* hdrs = nullptr;
    for (int i = 0; i < req.header_count; ++i) {
        std::string line = std::string(req.headers[i].name) + ": " + req.headers[i].value;
        hdrs = curl_slist_append(hdrs, line.c_str());
    }
    hdrs = curl_slist_append(hdrs, "Expect:");
    curl_easy_setopt(h, CURLOPT_HTTPHEADER, hdrs);
    Ctx c;
    c.req = &req;
    c.resp = &resp;
    if (strcmp(req.method, "POST") == 0) {
        curl_easy_setopt(h, CURLOPT_POST, 1L);
        if (req.source) {
            curl_easy_setopt(h, CURLOPT_READFUNCTION, on_read);
            curl_easy_setopt(h, CURLOPT_READDATA, &c);
            curl_easy_setopt(h, CURLOPT_SEEKFUNCTION, on_seek);
            curl_easy_setopt(h, CURLOPT_SEEKDATA, &c);
            curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(req.content_length));
        } else {
            curl_easy_setopt(h, CURLOPT_POSTFIELDS, req.body ? reinterpret_cast<const char*>(req.body) : "");
            curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(req.body_len));
            c.out = req.body_len;
        }
    } else {
        curl_easy_setopt(h, CURLOPT_HTTPGET, 1L);
    }
    curl_easy_setopt(h, CURLOPT_HEADERFUNCTION, on_header);
    curl_easy_setopt(h, CURLOPT_HEADERDATA, &c);
    curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, on_write);
    curl_easy_setopt(h, CURLOPT_WRITEDATA, &c);
    CURLcode rc = curl_easy_perform(h);
    curl_slist_free_all(hdrs);
    long code = 0;
    curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &code);
    ++requests;
    sent_bytes += c.out;
    received_bytes += c.in;
    if (verbose)
        fprintf(stderr, "http %s %s -> %ld (%s), sent %llu, received %llu\n", req.method, req.path, code,
                rc == CURLE_OK ? "ok" : curl_easy_strerror(rc), c.out, c.in);
    return rc == CURLE_OK && c.status_sent && !c.aborted;
}

}  // namespace anetlite_cli
