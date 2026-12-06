// libcurl Transport for the anetlite host CLI.
#pragma once

#include <string>

#include "anetlite/io.h"

namespace anetlite_cli {

class CurlTransport : public anetlite::Transport {
public:
    explicit CurlTransport(std::string base) : base_(std::move(base)) {}
    ~CurlTransport() override;
    bool exchange(const anetlite::HttpRequest& req, anetlite::HttpResponse& resp) override;
    bool verbose = false;
    // Totals for the log.
    unsigned long long sent_bytes = 0, received_bytes = 0;
    int requests = 0;

private:
    std::string base_;
    void* curl_ = nullptr;
};

}  // namespace anetlite_cli
