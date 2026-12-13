// A minimal in-process hub for host tests: enough of hub wire 3 for two
// anetlite nodes to register, publish keys, find each other in the
// directory, open first-contact sessions, send, poll and acknowledge. It
// checks request signatures, session MACs, proofs of work and access
// credentials with the library's own primitives, so it catches internal
// inconsistencies; interoperability is the Go oracle's and the live hub's.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "anetlite/io.h"

namespace fakehub {

struct Stored {
    uint64_t id;
    std::string rid;
    std::string to;
    std::vector<uint8_t> env;
    uint64_t accepted_at;
};

struct Agent {
    std::string aid;
    std::vector<uint8_t> kel, keys;
    uint64_t last_ts = 0;
};

class FakeHub : public anetlite::Transport {
public:
    FakeHub();
    bool exchange(const anetlite::HttpRequest& req, anetlite::HttpResponse& resp) override;
    uint64_t now = 1767225600000ull;  // the hub's clock, ms
    int pow_bits = 8;
    std::string hub_aid;
    std::map<std::string, Agent> agents;
    std::vector<Stored> mailbox;
    std::vector<std::vector<uint8_t>> sent;  // every envelope accepted, in order
    std::vector<std::string> log;
    int dacks_processed = 0, dacks_refused = 0, acks_plain = 0;
    uint64_t next_id = 1;
    size_t max_body = 0;
    // The delivery token acknowledged for a message, by its handle.
    bool dack_of(const uint8_t handle[16], std::vector<uint8_t>* dack) const;

private:
    uint8_t hub_seed_[32];
    std::vector<uint8_t> hub_kel_;
    std::map<std::string, std::vector<uint8_t>> sessions_;  // sid -> k_sess
    std::map<std::string, std::string> dacks_;               // handle -> dack (base64url)
    std::vector<uint8_t> notice_for(const std::string& aid);
};

}  // namespace fakehub
