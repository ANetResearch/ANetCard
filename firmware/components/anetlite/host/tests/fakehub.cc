#include "fakehub.h"

#include "alloc_track.h"

#include <cstdio>
#include <cstring>

#include "../../src/access.h"
#include "../../src/cbor.h"
#include "../../src/codec.h"
#include "../../src/crypto.h"
#include "../../src/hpke.h"
#include "../../src/identity.h"
#include "../../src/json.h"
#include "../../src/relay.h"

using namespace anetlite;

namespace fakehub {

static std::string str(Span s) { return std::string(reinterpret_cast<const char*>(s.p), s.n); }

static std::vector<uint8_t> unb64(Span s) {
    Buf b;
    std::vector<uint8_t> v;
    if (b64url_decode_buf(s, b)) v.assign(b.data(), b.data() + b.size());
    return v;
}

static std::string b64(const uint8_t* p, size_t n) {
    std::string s(b64url_len(n) + 1, '\0');
    b64url_encode(p, n, &s[0]);
    s.resize(b64url_len(n));
    return s;
}
static std::string b64(const std::vector<uint8_t>& v) { return b64(v.data(), v.size()); }

static bool g_lib_tracking = false;

static void reply(anetlite::HttpResponse& resp, int code, const std::string& body) {
    // The library parses the answer: its allocations count again.
    struct Resume {
        bool was = alloc_track::on;
        Resume() { alloc_track::on = g_lib_tracking; }
        ~Resume() { alloc_track::on = was; }
    } resume;
    resp.status(code);
    resp.header("X-ANet-Wire", "3");
    // In pieces, as a network would deliver them.
    size_t off = 0, step = 7;
    while (off < body.size()) {
        size_t k = std::min(step, body.size() - off);
        resp.body(reinterpret_cast<const uint8_t*>(body.data() + off), k);
        off += k;
        step = step * 3 % 1500 + 1;
    }
}

static void refuse(anetlite::HttpResponse& resp, int code, const char* reason) {
    reply(resp, code, std::string("{\"reason\":\"") + reason + "\",\"error\":\"refused\"}");
}

FakeHub::FakeHub() {
    for (int i = 0; i < 32; ++i) hub_seed_[i] = static_cast<uint8_t>(0x40 + i);
    uint8_t sk[64], pk[32], next[32], seed2[32];
    ed25519_keypair(hub_seed_, sk, pk);
    memset(seed2, 0x77, 32);
    uint8_t pk2[32];
    ed25519_public(seed2, pk2);
    sha256(pk2, 32, next);
    EventSpec e;
    memset(&e, 0, sizeof e);
    e.type = 'i';
    memcpy(e.key, pk, 32);
    memcpy(e.next, next, 32);
    e.ts = 1760000000000ull;
    e.toad = kToadHub;
    Buf ev, events, kel;
    encode_event(e, ev);
    char id[kCidTextLen + 1];
    cid_of(kCodecDagCbor, ev.data(), ev.size(), id);
    uint8_t sig[64];
    ed25519_sign(sk, ev.data(), ev.size(), sig);
    kel_append_signed(events, ev.span(), sig, id);
    kel_wrap(events.span(), 1, kel);
    hub_kel_.assign(kel.data(), kel.data() + kel.size());
    hub_aid = id;
}

std::vector<uint8_t> FakeHub::notice_for(const std::string& aid) {
    auto it = agents.find(aid);
    if (it == agents.end()) return {};
    KelInfo k;
    if (!kel_replay(Span(it->second.kel.data(), it->second.kel.size()), &k)) return {};
    Buf body;
    CborW w(body);
    w.map(6);
    w.kv_text(0, Span("anet.ksn/1"));
    w.kv_text(1, Span(aid.c_str()));
    w.kv_uint(2, static_cast<uint64_t>(k.n - 1));
    w.kv_text(3, Span(k.head));
    w.kv_uint(4, now);
    w.kv_text(5, Span(hub_aid.c_str()));
    uint8_t sk[64], pk[32], sig[64];
    ed25519_keypair(hub_seed_, sk, pk);
    ed25519_sign(sk, body.data(), body.size(), sig);
    Buf out;
    CborW o(out);
    o.map(2);
    o.kv_bytes(1, body.span());
    o.uint(2);
    o.map(4);
    o.kv_text(1, Span(hub_aid.c_str()));
    o.kv_uint(2, 0);
    o.uint(3);
    o.integer(-8);
    o.kv_bytes(4, Span(sig, 64));
    return std::vector<uint8_t>(out.data(), out.data() + out.size());
}

static const char* hdr(const HttpRequest& r, const char* name) {
    for (int i = 0; i < r.header_count; ++i)
        if (strcmp(r.headers[i].name, name) == 0) return r.headers[i].value;
    return nullptr;
}

// env_digest of a whole envelope: the outer map without key 7.
static bool env_digest_of(const std::vector<uint8_t>& env, uint8_t out[32], Span* access) {
    CborMap m;
    if (!m.parse(Span(env.data(), env.size()))) return false;
    Sha256 h;
    h.update("anet-env/v2", 11);
    h.update_byte(0);
    uint8_t hd[9];
    int n = m.count() - (m.has(7) ? 1 : 0);
    h.update(hd, cbor_head(kMajMap, static_cast<uint64_t>(n), hd));
    for (int i = 0; i < m.count(); ++i) {
        const MapEntry& e = m.at(i);
        if (e.key == 7) {
            *access = e.raw;
            continue;
        }
        h.update(hd, cbor_head(kMajUint, e.key, hd));
        h.update(e.raw.p, e.raw.n);
    }
    h.final(out);
    return true;
}

bool FakeHub::dack_of(const uint8_t handle[16], std::vector<uint8_t>* dack) const {
    alloc_track::Pause pause;
    auto it = dacks_.find(b64(handle, 16));
    if (it == dacks_.end()) return false;
    *dack = unb64(Span(it->second.c_str()));
    return true;
}

bool FakeHub::exchange(const HttpRequest& req, HttpResponse& resp) {
    g_lib_tracking = alloc_track::on;
    alloc_track::Pause pause;
    std::string path = req.path;
    std::vector<uint8_t> body;
    if (req.source) {
        body.resize(req.content_length);
        if (!req.source->read(0, body.data(), body.size())) return false;
    } else if (req.body) {
        body.assign(req.body, req.body + req.body_len);
    }
    if (body.size() > max_body) max_body = body.size();
    const char* wire = hdr(req, "X-ANet-Wire");
    if (!wire || strcmp(wire, "3") != 0) {
        refuse(resp, 400, "wire_too_old");
        return true;
    }
    log.push_back(std::string(req.method) + " " + path);
    if (path == "/hub/identity") {
        reply(resp, 200, "{\"aid\":\"" + hub_aid + "\",\"kel\":\"" + b64(hub_kel_) + "\",\"wire\":3,\"dir_max_bits\":0}");
        return true;
    }
    if (path == "/directory:bucket") {
        if (hdr(req, "X-ANet-AID")) {
            refuse(resp, 400, "identity_headers_not_allowed");
            return true;
        }
        std::string out = "{\"max_bits\":0,\"entries\":[";
        bool first = true;
        for (auto& kv : agents) {
            const Agent& a = kv.second;
            if (a.keys.empty()) continue;
            auto ntc = notice_for(a.aid);
            Buf pt;
            CborW w(pt);
            w.map(5);
            w.kv_text(1, Span(a.aid.c_str()));
            w.kv_text(2, Span(hub_aid.c_str()));
            w.kv_bytes(3, Span(a.kel.data(), a.kel.size()));
            w.kv_bytes(4, Span(a.keys.data(), a.keys.size()));
            w.kv_bytes(6, Span(ntc.data(), ntc.size()));
            uint8_t h[32], k[32], nonce[12] = {9, 9, 9};
            dir_hash(a.aid.c_str(), h);
            dir_box_key(a.aid.c_str(), k);
            std::vector<uint8_t> box(12 + pt.size() + 16);
            memcpy(box.data(), nonce, 12);
            chachapoly_seal(k, nonce, h, 32, pt.data(), pt.size(), box.data() + 12);
            out += std::string(first ? "" : ",") + "{\"h\":\"" + b64(h, 32) + "\",\"box\":\"" + b64(box) + "\"}";
            first = false;
        }
        out += "]}";
        reply(resp, 200, out);
        return true;
    }
    if (path == "/relay/send") {
        std::vector<uint8_t> acc_hdr = unb64(Span(hdr(req, "X-ANet-Access") ? hdr(req, "X-ANet-Access") : ""));
        uint8_t dg[32];
        Span access;
        if (!env_digest_of(body, dg, &access) || access.n != acc_hdr.size() ||
            memcmp(access.p, acc_hdr.data(), access.n) != 0) {
            refuse(resp, 400, "bad_envelope");
            return true;
        }
        CborMap om;
        om.parse(Span(body.data(), body.size()));
        Span to;
        om.get_text(2, &to);
        std::string to_s = str(to);
        if (!agents.count(to_s)) {
            refuse(resp, 404, "recipient_unknown");
            return true;
        }
        CborMap am;
        uint64_t kind = 9;
        am.parse(access);
        am.get_uint(1, &kind);
        if (kind == 0) {
            const char* sid = hdr(req, "X-ANet-Session");
            const char* ts = hdr(req, "X-ANet-TS");
            const char* mac = hdr(req, "X-ANet-MAC");
            if (!sid || !ts || !mac || !sessions_.count(sid)) {
                refuse(resp, 401, "session_invalid");
                return true;
            }
            auto sidb = unb64(Span(sid));
            uint8_t bd[32], want[32];
            sha256(body.data(), body.size(), bd);
            const char* home = hdr(req, "X-ANet-Home");
            session_mac(sessions_[sid].data(), sidb.data(), strtoull(ts, nullptr, 10), "POST", "/relay/send",
                        home ? home : "", bd, want);
            auto got = unb64(Span(mac));
            if (got.size() != 32 || memcmp(got.data(), want, 32) != 0) {
                refuse(resp, 401, "unauthorized");
                return true;
            }
        } else if (kind == 1) {
            // VerifyAccess: the owner's mailbox key from its stored key set.
            const Span* cap = am.get(2);
            Span proof, cb, cs;
            CapBody b;
            Agent& owner = agents[to_s];
            CborMap sm;
            Span set;
            KeySetInfo ki;
            bool ok = cap && am.get_bytes(3, &proof) && proof.n == 64 && cap_decode(*cap, &cb, &cs) &&
                      capbody_decode(cb, &b) && b.owner == to_s &&
                      sm.parse(Span(owner.keys.data(), owner.keys.size())) && sm.get_bytes(1, &set) &&
                      keyset_decode(set, &ki) && ki.mbox_epoch == b.epoch &&
                      ed25519_verify(ki.mbox_pub, cb.p, cb.n, cs.p);
            if (ok) {
                uint8_t in[15 + 16 + 32];
                memcpy(in, "anet-access/v2", 14);
                in[14] = 0;
                memcpy(in + 15, b.cap_id, 16);
                memcpy(in + 31, dg, 32);
                ok = ed25519_verify(b.holder, in, sizeof in, proof.p) && b.cap_exp >= now;
            }
            if (!ok) {
                refuse(resp, 403, "access_invalid");
                return true;
            }
        } else {
            refuse(resp, 403, "access_invalid");
            return true;
        }
        sent.push_back(body);
        uint8_t ridb[16];
        for (int i = 0; i < 16; ++i) ridb[i] = static_cast<uint8_t>(next_id * 31 + i);
        std::string rid = b64(ridb, 16);
        mailbox.push_back(Stored{next_id++, rid, to_s, body, now});
        reply(resp, 200, "{\"status\":\"queued\",\"rid\":\"" + rid + "\",\"recipient_quiet\":false}");
        return true;
    }
    if (path == "/relay/status") {
        if (hdr(req, "X-ANet-AID")) {
            refuse(resp, 400, "identity_headers_not_allowed");
            return true;
        }
        JsonTop j(4096);
        Span rid, handle;
        if (!j.parse(Span(body.data(), body.size())) || !j.get("items.0.rid", &rid) || !j.get("items.0.handle", &handle)) {
            refuse(resp, 400, "bad_status_query");
            return true;
        }
        std::string r = str(rid), h = str(handle);
        for (auto& m : mailbox)
            if (m.rid == r) {
                reply(resp, 200, "{\"items\":[{\"state\":\"queued\"}]}");
                return true;
            }
        auto it = dacks_.find(h);
        if (it != dacks_.end()) reply(resp, 200, "{\"items\":[{\"state\":\"done\",\"dack\":\"" + it->second + "\"}]}");
        else reply(resp, 200, "{\"items\":[{\"state\":\"unknown\"}]}");
        return true;
    }
    // Signed requests.
    const char* aid = hdr(req, "X-ANet-AID");
    const char* ts = hdr(req, "X-ANet-TS");
    const char* seq = hdr(req, "X-ANet-Seq");
    const char* sig = hdr(req, "X-ANet-Sig");
    if (!aid || !ts || !seq || !sig) {
        refuse(resp, 401, "unauthorized");
        return true;
    }
    std::string action;
    if (path == "/register") action = "register";
    else if (path == "/relay/poll") action = "poll";
    else if (path == "/relay/ack") action = "ack";
    else if (path == "/relay/session") action = "session";
    else if (path.compare(0, 8, "/agents/") == 0 && path.size() > 5 && path.substr(path.size() - 5) == "/keys") action = "keys";
    else {
        refuse(resp, 404, "not_found");
        return true;
    }
    JsonTop j(1 << 20);
    if (!j.parse(Span(body.data(), body.size()))) {
        refuse(resp, 400, "bad_request");
        return true;
    }
    // The key history the signature is checked under.
    std::vector<uint8_t> kel;
    if (action == "register") {
        Span k;
        j.get("kel", &k);
        kel = unb64(k);
    } else if (agents.count(aid)) {
        kel = agents[aid].kel;
    }
    KelInfo ki;
    uint64_t sq = strtoull(seq, nullptr, 10);
    if (kel.empty() || !kel_replay(Span(kel.data(), kel.size()), &ki) || ki.aid != std::string(aid) ||
        sq >= static_cast<uint64_t>(ki.n) || !ki.st[sq].active) {
        refuse(resp, 401, "unauthorized");
        return true;
    }
    uint64_t tsv = strtoull(ts, nullptr, 10);
    Agent& ag = agents[aid];
    if (ag.aid.empty()) ag.aid = aid;
    if (tsv <= ag.last_ts) {
        reply(resp, 401, "{\"reason\":\"ts_stale\",\"floor\":" + std::to_string(ag.last_ts) + "}");
        return true;
    }
    uint8_t d[32];
    relay_body_digest(req.method, req.path, Span(body.data(), body.size()), d);
    char db[48];
    b64url_encode(d, 32, db);
    std::string pre = "anet-relay/v2/" + action + "/" + aid + "/" + hub_aid + "/" + ts + "/" + db;
    auto sigb = unb64(Span(sig));
    if (sigb.size() != 64 || !ed25519_verify(ki.st[sq].key, reinterpret_cast<const uint8_t*>(pre.data()), pre.size(),
                                             sigb.data())) {
        refuse(resp, 401, "unauthorized");
        return true;
    }
    ag.last_ts = tsv;
    if (action == "register") {
        Span co;
        if (j.get("check_only", &co)) {
            reply(resp, 200, "{\"status\":\"open\"}");
            return true;
        }
        if (ki.toad != kToadAgent || hub_aid != ki.witness) {
            refuse(resp, 403, "witness_not_this_hub");
            return true;
        }
        Span ps, pn;
        bool have = j.get("pow.seed", &ps) && j.get("pow.nonce", &pn);
        uint8_t seed[32];
        for (int i = 0; i < 32; ++i) seed[i] = static_cast<uint8_t>(i * 3);
        if (!have) {
            reply(resp, 403, "{\"reason\":\"pow_required\",\"error\":\"x\",\"challenge\":{\"seed\":\"" + b64(seed, 32) +
                                 "\",\"bits\":" + std::to_string(pow_bits) + ",\"not_after\":" + std::to_string(now + 7200000) +
                                 "}}");
            return true;
        }
        auto sv = unb64(ps), nv = unb64(pn);
        if (sv.size() != 32 || memcmp(sv.data(), seed, 32) != 0 ||
            !pow_check(hub_aid.c_str(), aid, sv.data(), nv.data(), nv.size(), pow_bits)) {
            refuse(resp, 403, "pow_required");
            return true;
        }
        ag.kel = kel;
        Span ek;
        if (j.get("enc_keys", &ek)) ag.keys = unb64(ek);
        auto n = notice_for(aid);
        reply(resp, 200, "{\"aid\":\"" + std::string(aid) + "\",\"status\":\"registered\",\"keys_status\":\"ok\"," +
                             "\"card_status\":\"absent\",\"revocations\":0,\"key_state_notice\":\"" + b64(n) + "\"}");
        return true;
    }
    if (action == "keys") {
        Span ek;
        j.get("keys", &ek);
        ag.keys = unb64(ek);
        reply(resp, 200, "{\"aid\":\"" + std::string(aid) + "\",\"keys_status\":\"ok\"}");
        return true;
    }
    if (action == "session") {
        Span epk_b64;
        j.get("epk", &epk_b64);
        auto epk = unb64(epk_b64);
        uint8_t sid[16], k[32], skE[32], enc[32], ct[48];
        for (int i = 0; i < 16; ++i) sid[i] = static_cast<uint8_t>(next_id * 7 + i);
        for (int i = 0; i < 32; ++i) k[i] = static_cast<uint8_t>(next_id * 13 + i), skE[i] = static_cast<uint8_t>(i + 100);
        std::string info = std::string("anet-sess-key/v1") + '\0' + hub_aid + '\0' + std::string(reinterpret_cast<char*>(sid), 16);
        HpkeCtx c;
        hpke_setup_sender(epk.data(), skE, Span(reinterpret_cast<const uint8_t*>(info.data()), info.size()), enc, &c);
        chachapoly_seal(c.key, c.nonce, nullptr, 0, k, 32, ct);
        sessions_[b64(sid, 16)] = std::vector<uint8_t>(k, k + 32);
        reply(resp, 200, "{\"sid\":\"" + b64(sid, 16) + "\",\"exp\":" + std::to_string(now + 3600000) + ",\"enc\":\"" +
                             b64(enc, 32) + "\",\"ct\":\"" + b64(ct, 48) + "\"}");
        return true;
    }
    if (action == "poll") {
        uint64_t limit = 4, after = 0;
        j.get_u64("limit", &limit);
        j.get_u64("after_id", &after);
        std::string out = "{\"messages\":[";
        int n = 0;
        bool more = false;
        for (auto& m : mailbox) {
            if (m.to != aid || m.id <= after) continue;
            if (static_cast<uint64_t>(n) == limit) {
                more = true;
                break;
            }
            out += std::string(n ? "," : "") + "{\"id\":" + std::to_string(m.id) + ",\"envelope\":\"" + b64(m.env) +
                   "\",\"accepted_at\":" + std::to_string(m.accepted_at) + "}";
            ++n;
        }
        out += std::string("],\"more\":") + (more ? "true" : "false") + ",\"key_state_notice\":\"" + b64(notice_for(aid)) + "\"}";
        reply(resp, 200, out);
        return true;
    }
    if (action == "ack") {
        // Items: id, handle, dack. The fake reads them with a tiny parser.
        std::string s(body.begin(), body.end());
        size_t pos = 0;
        int acked = 0;
        while ((pos = s.find("\"id\":", pos)) != std::string::npos) {
            uint64_t id = strtoull(s.c_str() + pos + 5, nullptr, 10);
            size_t end = s.find('}', pos);
            std::string item = s.substr(pos, end - pos);
            size_t dk = item.find("\"dack\":\"");
            if (dk == std::string::npos) {
                acks_plain++;
            } else {
                size_t hk = item.find("\"handle\":\"");
                if (hk != std::string::npos) {
                    std::string h = item.substr(hk + 10, item.find('"', hk + 10) - hk - 10);
                    std::string d = item.substr(dk + 8, item.find('"', dk + 8) - dk - 8);
                    dacks_[h] = d;
                }
                dacks_processed++;
            }
            for (size_t i = 0; i < mailbox.size(); ++i)
                if (mailbox[i].id == id && mailbox[i].to == aid) {
                    mailbox.erase(mailbox.begin() + static_cast<long>(i));
                    ++acked;
                    break;
                }
            pos = end;
        }
        reply(resp, 200, "{\"acked\":" + std::to_string(acked) + ",\"stored\":0}");
        return true;
    }
    refuse(resp, 404, "not_found");
    return true;
}

}  // namespace fakehub
