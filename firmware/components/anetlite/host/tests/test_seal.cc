// Sealed envelopes v2 against SEALED-2A, SEALED-2B and SEALED-2C (ANetCore
// v0.16.2): byte-exact sealing, streaming opening in uneven pieces, the
// signature preimage, the ack key and every negative case; every head of the
// outer envelope, the Wrap and the inner message written longer than needed.
#include <chrono>
#include <string>

#include "../../src/access.h"
#include "../../src/cbor.h"
#include "../../src/crypto.h"
#include "../../src/hpke.h"
#include "../../src/identity.h"
#include "../../src/cborpush.h"
#include "../../src/seal.h"
#include "alloc_track.h"
#include "cborb.h"
#include "testutil.h"

using namespace anetlite;

namespace {

std::vector<uint8_t> seed_of(const std::string& vec, const std::string& role) {
    std::string s = "anet-golden/v016/" + vec + "/" + role;
    std::vector<uint8_t> d(32);
    sha256(s.data(), s.size(), d.data());
    return d;
}

struct Keys : OpenerKeys {
    std::vector<uint8_t> sk, kid;
    std::vector<uint8_t> ix_sk, ix_kid;
    std::string ix, peer;
    bool epoch_key(const uint8_t k[16], uint8_t out[32]) override {
        if (kid.size() != 16 || memcmp(k, kid.data(), 16) != 0) return false;
        memcpy(out, sk.data(), 32);
        return true;
    }
    bool ix_key(const uint8_t k[16], uint8_t out[32], char* ixo, size_t ixc, char* p, size_t pc) override {
        if (ix_kid.size() != 16 || memcmp(k, ix_kid.data(), 16) != 0) return false;
        memcpy(out, ix_sk.data(), 32);
        snprintf(ixo, ixc, "%s", ix.c_str());
        snprintf(p, pc, "%s", peer.c_str());
        return true;
    }
};

struct Collect : OpenerClient {
    std::string type;
    std::vector<uint8_t> body;
    uint64_t want = 0;
    bool ended = false;
    bool body_begin(Span t, uint64_t len) override {
        type.assign(reinterpret_cast<const char*>(t.p), t.n);
        want = len;
        return true;
    }
    bool body_bytes(const uint8_t* p, size_t n) override {
        body.insert(body.end(), p, p + n);
        return true;
    }
    bool body_end() override {
        ended = true;
        return body.size() == want;
    }
};

struct OpenResult {
    bool opened = false;   // finish() succeeded
    bool sig_ok = false;
    bool kel_ok = true;
    std::string reason;
    bool ack = false;
    uint8_t ack_key[32];
    uint8_t pre_hash[64];
    std::vector<uint8_t> body;
    std::vector<uint8_t> grant;  // inner key 14 as received
};

OpenResult open_env(const std::vector<uint8_t>& env, const std::string& self, Keys& keys, const uint8_t* sender_pub,
                    size_t step_seed) {
    OpenResult r;
    Collect c;
    Opener o(self.c_str(), keys, c, 12 * 1024);
    size_t off = 0, k = step_seed;
    bool ok = true;
    while (ok && off < env.size()) {
        size_t take = 1 + (k * 7919) % 97;  // uneven pieces
        k++;
        if (take > env.size() - off) take = env.size() - off;
        ok = o.feed(env.data() + off, take);
        off += take;
    }
    if (ok) ok = o.finish();
    r.ack = o.layer1_open();
    if (r.ack) memcpy(r.ack_key, o.ack_key(), 32);
    if (!ok) {
        r.reason = o.reason();
        return r;
    }
    r.opened = true;
    r.body = c.body;
    Sha512 h;
    o.preimage().write(h);
    h.final(r.pre_hash);
    const InnerView& iv = o.inner();
    r.grant.assign(iv.grant.p, iv.grant.p + iv.grant.n);
    if (iv.kel.n) {
        KelInfo ki;
        r.kel_ok = kel_replay(iv.kel, &ki);
    }
    r.sig_ok = ed25519_verify_stream(sender_pub, o.preimage(), iv.sig.p);
    return r;
}

void hash512(const std::vector<uint8_t>& b, uint8_t out[64]) {
    Sha512 h;
    h.update(b.data(), b.size());
    h.final(out);
}

class SeedSigner : public PreimageSigner {
public:
    explicit SeedSigner(const uint8_t seed[32]) {
        uint8_t pk[32];
        ed25519_keypair(seed, sk_, pk);
    }
    void sign(const MsgWriter& m, uint8_t sig[64]) override { ed25519_sign_stream(sk_, m, sig); }

private:
    uint8_t sk_[64];
};

std::vector<uint8_t> drain(Pull& p) {
    std::vector<uint8_t> out;
    uint8_t buf[73];
    for (;;) {
        size_t k = p.read(buf, sizeof buf);
        if (k == 0) break;
        out.insert(out.end(), buf, buf + k);
    }
    return out;
}

}  // namespace

static void test_sealed_2a() {
    auto v = t::load_json(t::core_dir() + "/seal/testdata/vec-sealed-2a.json");
    const auto& in = (*v)["inner"];
    Keys keys;
    keys.sk = (*v)["recipient"]["sk"].bytes();
    keys.kid = (*v)["recipient"]["kid"].bytes();
    auto sender_pub = (*v)["sender"]["pub"].bytes();
    auto env = (*v)["envelope"].bytes();
    std::string self = (*v)["recipient"]["aid"].s();

    // Opening, in several piece patterns.
    uint8_t want_pre[64];
    hash512((*v)["sig_preimage"].bytes(), want_pre);
    for (size_t s = 0; s < 4; ++s) {
        OpenResult r = open_env(env, self, keys, sender_pub.data(), s);
        CHECK(r.opened);
        CHECK(r.sig_ok);
        CHECK(r.kel_ok);
        CHECK(r.body == in["body"].bytes());
        CHECK_EQ_HEX(r.ack_key, 32, (*v)["ack_key"].s());
        CHECK(memcmp(r.pre_hash, want_pre, 64) == 0);
    }
    // Negatives.
    const auto& neg = (*v)["negatives"];
    for (size_t i = 0; i < neg.size(); ++i) {
        OpenResult r = open_env(neg.at(i)["envelope"].bytes(), self, keys, sender_pub.data(), i);
        bool failed = !r.opened || !r.sig_ok;
        CHECK(failed);
        if (!r.opened && r.reason != neg.at(i)["reason"].s())
            fprintf(stderr, "SEALED-2A negative %s: reason %s, want %s\n", neg.at(i)["name"].s().c_str(), r.reason.c_str(),
                    neg.at(i)["reason"].s().c_str());
        if (!r.opened) CHECK(r.reason == neg.at(i)["reason"].s());
    }

    // Sealing reproduces the envelope byte for byte.
    InnerSpec sp;
    std::string from = in["from"].s(), to = in["to"].s(), type = in["type"].s(), ix = in["ix"].s();
    sp.from = from.c_str();
    sp.seq = in["key_state_seq"].u();
    sp.to = to.c_str();
    sp.type = type.c_str();
    sp.ix = ix.c_str();
    auto mid = in["mid"].bytes();
    memcpy(sp.mid, mid.data(), 16);
    sp.ts = in["ts"].u();
    sp.exp = in["exp"].u();
    auto kel = in["kel"].bytes();
    auto notice = in["notice"].at(0).bytes();
    auto keysb = in["keys"].bytes();
    auto grant = in["grant"].bytes();
    auto rk = in["rk"]["pub"].bytes();
    sp.kel = Span(kel.data(), kel.size());
    sp.notice = Span(notice.data(), notice.size());
    sp.keys = Span(keysb.data(), keysb.size());
    sp.grant = Span(grant.data(), grant.size());
    sp.rk = rk.data();
    auto body = in["body"].bytes();
    // The body comes from a ByteSource in two segments.
    MemSource src(body.data(), body.size());
    SegList bl;
    bl.src(&src, 0, 10);
    bl.src(&src, 10, body.size() - 10);
    uint8_t skE[32], pkE[32];
    auto ikmE = seed_of("SEALED-2A", "ikmE");
    hpke_derive_keypair(Span(ikmE.data(), 32), skE, pkE);
    auto rpub = (*v)["recipient"]["pub"].bytes();
    auto kseed = seed_of("SEALED-2A", "k1");
    SeedSigner signer(kseed.data());
    Sealer s;
    CHECK(s.init(sp, &bl, rpub.data(), nullptr, skE, skE, 0, signer));
    uint8_t d[32];
    CHECK(s.env_digest(d));
    CHECK_EQ_HEX(d, 32, (*v)["env_digest"].s());
    CHECK_EQ_HEX(s.ack_key(), 32, (*v)["ack_key"].s());
    auto sealed = drain(s.reader());
    CHECK_EQ_HEX(sealed.data(), sealed.size(), (*v)["sealed"].s());
    auto access = (*v)["access"].bytes();
    CHECK(s.set_access(Span(access.data(), access.size())));
    CHECK(s.length() == env.size());
    auto full = drain(s.reader());
    CHECK_EQ_HEX(full.data(), full.size(), (*v)["envelope"].s());
    // A second read gives the same bytes.
    s.reader().rewind();
    auto again = drain(s.reader());
    CHECK(again == full);
}

static void test_sealed_2b() {
    auto v = t::load_json(t::core_dir() + "/seal/testdata/vec-sealed-2b.json");
    Keys keys;
    keys.sk = (*v)["recipient"]["sk"].bytes();
    keys.kid = (*v)["recipient"]["kid"].bytes();
    keys.ix_sk = (*v)["recipient_ix"]["sk"].bytes();
    keys.ix_kid = (*v)["recipient_ix"]["kid"].bytes();
    keys.ix = (*v)["recipient_ix"]["ix"].s();
    keys.peer = (*v)["recipient_ix"]["peer"].s();
    auto sender_pub = (*v)["sender"]["pub"].bytes();
    std::string self = (*v)["recipient"]["aid"].s();
    uint8_t want_pre[64];
    hash512((*v)["sig_preimage"].bytes(), want_pre);
    for (size_t s = 0; s < 3; ++s) {
        OpenResult r = open_env((*v)["envelope"].bytes(), self, keys, sender_pub.data(), s);
        CHECK(r.opened);
        CHECK(r.sig_ok);
        CHECK(r.body == (*v)["inner"]["body"].bytes());
        CHECK_EQ_HEX(r.ack_key, 32, (*v)["ack_key"].s());
        CHECK(memcmp(r.pre_hash, want_pre, 64) == 0);
    }
    OpenResult r1 = open_env((*v)["single_layer"]["envelope"].bytes(), self, keys, sender_pub.data(), 9);
    CHECK(r1.opened && r1.sig_ok);
    CHECK_EQ_HEX(r1.ack_key, 32, (*v)["single_layer"]["ack_key"].s());
    const auto& neg = (*v)["negatives"];
    for (size_t i = 0; i < neg.size(); ++i) {
        OpenResult r = open_env(neg.at(i)["envelope"].bytes(), self, keys, sender_pub.data(), i);
        if (r.reason != neg.at(i)["reason"].s())
            fprintf(stderr, "SEALED-2B negative %s: reason %s, want %s\n", neg.at(i)["name"].s().c_str(), r.reason.c_str(),
                    neg.at(i)["reason"].s().c_str());
        CHECK(!r.opened && r.reason == neg.at(i)["reason"].s());
    }
}

static void test_sealed_2c() {
    auto v = t::load_json(t::core_dir() + "/seal/testdata/vec-sealed-2c.json");
    Keys keys;
    keys.sk = (*v)["recipient"]["sk"].bytes();
    keys.kid = (*v)["recipient"]["kid"].bytes();
    keys.ix_sk = (*v)["recipient_ix"]["sk"].bytes();
    keys.ix_kid = (*v)["recipient_ix"]["kid"].bytes();
    keys.ix = (*v)["recipient_ix"]["ix"].s();
    keys.peer = (*v)["recipient_ix"]["peer"].s();
    auto sender_pub = (*v)["sender"]["pub"].bytes();
    std::string self = (*v)["recipient"]["aid"].s();
    const auto& cases = (*v)["cases"];
    for (size_t i = 0; i < cases.size(); ++i) {
        const auto& c = cases.at(i);
        OpenResult r = open_env(c["envelope"].bytes(), self, keys, sender_pub.data(), i);
        std::string want = c["reason"].s(), stage = c["stage"].s();
        std::string got;
        if (!r.opened) got = r.reason;
        else if (!r.kel_ok) got = "bad-kel";
        else if (!r.sig_ok) got = "bad-sig";
        if (got != want)
            fprintf(stderr, "SEALED-2C case %s: got '%s', want '%s'\n", c["name"].s().c_str(), got.c_str(), want.c_str());
        CHECK(got == want);
        if (stage == "parse") CHECK(true);  // the ack key may exist here: the streaming parse reaches key 7 after ct
        if (stage == "open" || stage == "sig") CHECK(r.ack);
        if (c.has("sig_preimage") && r.opened) {
            uint8_t want_pre[64];
            hash512(c["sig_preimage"].bytes(), want_pre);
            CHECK(memcmp(r.pre_hash, want_pre, 64) == 0);
        }
    }
}

static void test_two_layer_roundtrip() {
    // Seal two layers with this library and open them again.
    uint8_t rsk[32], rpk[32], isk[32], ipk[32], skE[32], skE2[32], pk[32];
    uint8_t s1[32] = {1}, s2[32] = {2}, s3[32] = {3}, s4[32] = {4};
    hpke_derive_keypair(Span(s1, 32), rsk, rpk);
    hpke_derive_keypair(Span(s2, 32), isk, ipk);
    hpke_derive_keypair(Span(s3, 32), skE, pk);
    hpke_derive_keypair(Span(s4, 32), skE2, pk);
    uint8_t seed[32] = {9};
    uint8_t sk64[64], spk[32];
    ed25519_keypair(seed, sk64, spk);
    const char* from = "bafyreihjkjlaqcgiz43x6oekddpxhshgg2el6klrlfpar65jjfonxx7wa4";
    const char* to = "bafyreicykynnr3ymuas3q4zjvarapygy4rfan3zats5kp7m6ipi6bpluai";
    InnerSpec sp;
    sp.from = from;
    sp.to = to;
    sp.type = kTypeMessage;
    sp.ix = "ix_0011223344556677";
    memset(sp.mid, 7, 16);
    sp.ts = 1760000000000ull;
    sp.exp = sp.ts + 14ull * 86400000;
    std::vector<uint8_t> body(70000);
    for (size_t i = 0; i < body.size(); ++i) body[i] = static_cast<uint8_t>(i * 31 + 7);
    MemSource src(body.data(), body.size());
    SegList bl;
    bl.src(&src, 0, body.size());
    SeedSigner signer(seed);
    Sealer s;
    CHECK(s.init(sp, &bl, rpk, ipk, skE, skE2, 0, signer));
    uint8_t acc[] = {0xa1, 0x01, 0x00};
    CHECK(s.set_access(Span(acc, 3)));
    auto env = drain(s.reader());
    CHECK(env.size() == s.length());
    Keys keys;
    keys.sk.assign(rsk, rsk + 32);
    keys.kid.resize(16);
    enc_kid(rpk, keys.kid.data());
    keys.ix_sk.assign(isk, isk + 32);
    keys.ix_kid.resize(16);
    enc_kid(ipk, keys.ix_kid.data());
    keys.ix = sp.ix;
    keys.peer = from;
    OpenResult r = open_env(env, to, keys, spk, 5);
    CHECK(r.opened && r.sig_ok);
    CHECK(r.body == body);
    CHECK(memcmp(r.ack_key, s.ack_key(), 32) == 0);
    // Padme lengths of the ANetCore padme_test table.
    static const size_t pm[][2] = {{0, 0},     {1, 1},       {2, 2},       {3, 3},      {4, 4},
                                   {5, 5},     {7, 7},       {8, 8},       {9, 10},     {11, 12},
                                   {100, 104}, {1000, 1024}, {1025, 1088}, {5000, 5120}, {65536, 65536},
                                   {65537, 67584}};
    for (auto& p : pm) CHECK(padme(p[0]) == p[1]);
}

static void test_every_size_opens() {
    // One layer, every body size up to 1200 bytes, the empty body included
    // (a grant-only message has one; the push parser reports a zero-length
    // body as an item, not as a string). When the Wrap with an
    // empty pad already has a Padme length, the pad is a zero-length byte
    // string (key 21, a valid Wrap; ANetCore seals the same), which the push
    // parser reports as an item, not as a string.
    uint8_t rsk[32], rpk[32], skE[32], pk[32];
    uint8_t s1[32] = {11}, s3[32] = {13};
    hpke_derive_keypair(Span(s1, 32), rsk, rpk);
    hpke_derive_keypair(Span(s3, 32), skE, pk);
    uint8_t seed[32] = {19};
    uint8_t sk64[64], spk[32];
    ed25519_keypair(seed, sk64, spk);
    const char* from = "bafyreihjkjlaqcgiz43x6oekddpxhshgg2el6klrlfpar65jjfonxx7wa4";
    const char* to = "bafyreicykynnr3ymuas3q4zjvarapygy4rfan3zats5kp7m6ipi6bpluai";
    Keys keys;
    keys.sk.assign(rsk, rsk + 32);
    keys.kid.resize(16);
    enc_kid(rpk, keys.kid.data());
    int failed = 0, empty_pads = 0;
    std::string first_reason;
    for (size_t n = 0; n <= 1200; ++n) {
        InnerSpec sp;
        sp.from = from;
        sp.to = to;
        sp.type = kTypeMessage;
        memset(sp.mid, static_cast<int>(n & 0xff), 16);
        sp.ts = 1760000000000ull;
        sp.exp = sp.ts + 86400000;
        std::vector<uint8_t> body(n);
        for (size_t i = 0; i < n; ++i) body[i] = static_cast<uint8_t>(i * 13 + n);
        MemSource src(body.data(), body.size());
        SegList bl;
        bl.src(&src, 0, body.size());
        SeedSigner signer(seed);
        Sealer s;
        if (!s.init(sp, &bl, rpk, nullptr, skE, skE, 0, signer)) {
            ++failed;
            continue;
        }
        if (s.pad_len() == 0) ++empty_pads;
        uint8_t acc[] = {0xa1, 0x01, 0x00};
        if (!s.set_access(Span(acc, 3))) {
            ++failed;
            continue;
        }
        auto env = drain(s.reader());
        OpenResult r = open_env(env, to, keys, spk, n);
        if (!(r.opened && r.sig_ok && r.body == body)) {
            if (!failed) first_reason = "size " + std::to_string(n) + ": " + r.reason;
            ++failed;
        }
    }
    if (failed) fprintf(stderr, "  every size: %d failed, first %s\n", failed, first_reason.c_str());
    CHECK(failed == 0);
    CHECK(empty_pads > 0);  // the case is covered
}

namespace {

// An envelope opened here with the recipient's keys, so that a test can
// change its Wrap or inner message and encrypt the layers again with the same
// keys: the change is then the only difference.
struct Relayer {
    cb::Bytes env, wrap, inner;
    HpkeCtx c1, c2;
    bool two = false, ok = false;
    Relayer(const cb::Bytes& e, const char* to, const uint8_t rsk[32], const uint8_t* isk) : env(e) {
        Buf info;
        const cb::Bytes kid1 = cb::bytes_at(env, 4), enc1 = cb::bytes_at(env, 5), ct1 = cb::bytes_at(env, 6);
        if (kid1.size() != 16 || enc1.size() != 32 || ct1.size() <= 16) return;
        if (!hpke_info("anet-seal/v2", to, kid1.data(), info) || !hpke_setup_recipient(enc1.data(), rsk, info.span(), &c1)) return;
        wrap.resize(ct1.size() - 16);
        if (!chachapoly_open(c1.key, c1.nonce, nullptr, 0, ct1.data(), ct1.size(), wrap.data())) return;
        inner = cb::bytes_at(wrap, 3);
        const cb::Bytes ikid = cb::bytes_at(wrap, 1), enc2 = cb::bytes_at(wrap, 2);
        two = !ikid.empty();
        if (two) {
            if (!isk || ikid.size() != 16 || enc2.size() != 32 || inner.size() <= 16) return;
            if (!hpke_info("anet-ix/v2", to, ikid.data(), info) || !hpke_setup_recipient(enc2.data(), isk, info.span(), &c2)) return;
            const cb::Bytes ct2 = inner;
            inner.assign(ct2.size() - 16, 0);
            if (!chachapoly_open(c2.key, c2.nonce, nullptr, 0, ct2.data(), ct2.size(), inner.data())) return;
        }
        ok = !cb::heads(env).empty() && !cb::heads(wrap).empty() && !cb::heads(inner).empty();
    }
    cb::Bytes with_wrap(const cb::Bytes& w) const {
        cb::Bytes ct(w.size() + 16);
        chachapoly_seal(c1.key, c1.nonce, nullptr, 0, w.data(), w.size(), ct.data());
        return cb::with_bytes(env, 6, ct);
    }
    cb::Bytes with_inner(const cb::Bytes& in) const {
        cb::Bytes b = in;
        if (two) {
            b.resize(in.size() + 16);
            chachapoly_seal(c2.key, c2.nonce, nullptr, 0, in.data(), in.size(), b.data());
        }
        return with_wrap(cb::with_bytes(wrap, 3, b));
    }
};

std::string outcome(const OpenResult& r) { return r.opened ? "opened" : r.reason; }

}  // namespace

static void test_noncanonical_heads() {
    // Since ANetCore 6d05de6 its strict field decoders refuse a value written
    // with a longer head than needed. Each head of the outer envelope, the
    // Wrap and the inner message (one layer and two) is written in each longer
    // width, the layers are encrypted again with the same keys (so the
    // spelling is the only change), and the opener refuses the envelope with
    // the reason of its layer, as ANetCore does. The exception is ANetCore's:
    // the values under inner key 14 (the grant) and keys 64 and above are kept
    // as received (CORE-K4), so a longer head inside them opens; a grant that
    // is then no valid Grant is ignored (test_grant_v2.cc, test_node.cc).
    uint8_t rsk[32], rpk[32], isk[32], ipk[32], skE[32], skE2[32], rk[32], pk[32];
    uint8_t s1[32] = {31}, s2[32] = {32}, s3[32] = {33}, s4[32] = {34}, s5[32] = {35};
    hpke_derive_keypair(Span(s1, 32), rsk, rpk);
    hpke_derive_keypair(Span(s2, 32), isk, ipk);
    hpke_derive_keypair(Span(s3, 32), skE, pk);
    hpke_derive_keypair(Span(s4, 32), skE2, pk);
    hpke_derive_keypair(Span(s5, 32), pk, rk);
    uint8_t seed[32] = {39};
    uint8_t sk64[64], spk[32];
    ed25519_keypair(seed, sk64, spk);
    const char* from = "bafyreihjkjlaqcgiz43x6oekddpxhshgg2el6klrlfpar65jjfonxx7wa4";
    const char* to = "bafyreicykynnr3ymuas3q4zjvarapygy4rfan3zats5kp7m6ipi6bpluai";
    Keys keys;
    keys.sk.assign(rsk, rsk + 32);
    keys.kid.resize(16);
    enc_kid(rpk, keys.kid.data());
    keys.ix_sk.assign(isk, isk + 32);
    keys.ix_kid.resize(16);
    enc_kid(ipk, keys.ix_kid.data());
    keys.ix = "ix_0011223344556677";
    keys.peer = from;
    // A grant with nested maps, an array, text, unsigned values and a boolean,
    // and a body the opener does not parse.
    const cb::Bytes grant = cb::map_of({{1, cb::map_of({{1, cb::bs(cb::Bytes(100, 1))}, {2, cb::bs(cb::Bytes(64, 2))}})},
                                        {2, cb::bs(cb::Bytes(32, 3))},
                                        {3, cb::tx(cb::kHubAid)},
                                        {6, cb::Bytes{0xf5}},
                                        {7, cb::map_of(cb::peercred1())},
                                        {8, cb::arr({cb::tx(cb::kHub2Aid)})}});
    const cb::Bytes body(300, 0x5a);
    for (int layers = 1; layers <= 2; ++layers) {
        InnerSpec sp;
        sp.from = from;
        sp.to = to;
        sp.type = kTypeMessage;
        sp.ix = keys.ix.c_str();
        memset(sp.mid, 5, 16);
        sp.ts = 1760000000000ull;
        sp.exp = sp.ts + 86400000;
        sp.grant = Span(grant.data(), grant.size());
        sp.rk = rk;
        MemSource src(body.data(), body.size());
        SegList bl;
        bl.src(&src, 0, body.size());
        SeedSigner signer(seed);
        Sealer s;
        CHECK(s.init(sp, &bl, rpk, layers == 2 ? ipk : nullptr, skE, skE2, sp.exp, signer));
        uint8_t acc[] = {0xa1, 0x01, 0x00};
        CHECK(s.set_access(Span(acc, 3)));
        const Relayer rl(drain(s.reader()), to, rsk, isk);
        CHECK(rl.ok && rl.two == (layers == 2));
        // Encrypted again unchanged, the envelope opens: the harness is sound.
        OpenResult r0 = open_env(rl.with_inner(rl.inner), to, keys, spk, 3);
        CHECK(r0.opened && r0.sig_ok && r0.body == body);
        size_t g0, g1, ghl;
        CHECK(cb::map_value(rl.inner, 14, &g0, &g1, &ghl));

        struct Layer {
            const char* name;
            std::vector<cb::Bytes> envs;
            const char* want;
        };
        Layer ls[4] = {{"outer", {}, "bad-outer"}, {"wrap", {}, "bad-wrap"}, {"inner", {}, "bad-inner"}, {"grant", {}, "opened"}};
        ls[0].envs = cb::respellings(rl.env);
        for (const cb::Bytes& w : cb::respellings(rl.wrap)) ls[1].envs.push_back(rl.with_wrap(w));
        for (const cb::Bytes& in : cb::respellings(rl.inner, 0, g0)) ls[2].envs.push_back(rl.with_inner(in));
        for (const cb::Bytes& in : cb::respellings(rl.inner, g1)) ls[2].envs.push_back(rl.with_inner(in));
        // Inside the grant: any head written longer opens, except a simple
        // value in two bytes, which is not well-formed (RFC 8949 3.3).
        for (const cb::Head& h : cb::heads(rl.inner)) {
            if (h.off < g0 || h.off >= g1) continue;
            for (size_t w : {size_t(2), size_t(3), size_t(5), size_t(9)}) {
                if (w <= h.len || (h.major == kMajSimple && w != 2)) continue;
                ls[h.major == kMajSimple ? 2 : 3].envs.push_back(rl.with_inner(cb::longer(rl.inner, h, w)));
            }
        }
        for (const Layer& l : ls) {
            size_t wrong = 0;
            for (size_t i = 0; i < l.envs.size(); ++i) {
                const std::string got = outcome(open_env(l.envs[i], to, keys, spk, i));
                if (got != l.want) {
                    if (!wrong) fprintf(stderr, "  %d layer(s), %s spelling %zu: %s\n", layers, l.name, i, got.c_str());
                    ++wrong;
                }
            }
            CHECK(l.envs.size() > 8 && wrong == 0);
        }
        // Inner key 64: a longer head opens too (the key is ignored); a tag
        // does not.
        CHECK(outcome(open_env(rl.with_inner(cb::map_insert(rl.inner, 64, cb::Bytes{0x18, 0x01})), to, keys, spk, 1)) == "opened");
        CHECK(outcome(open_env(rl.with_inner(cb::map_insert(rl.inner, 64, cb::Bytes{0xc1, 0x01})), to, keys, spk, 2)) == "bad-inner");
        printf("non-shortest heads, %d layer(s): %zu outer, %zu wrap, %zu inner spellings refused; %zu in the grant opened\n",
               layers, ls[0].envs.size(), ls[1].envs.size(), ls[2].envs.size(), ls[3].envs.size());
    }
}

static void test_k4_vectors() {
    // K4-1 (host/oracle/k4): what ANetCore's Open (wp/v4-core 3deafe4) does
    // with values under inner key 14 and key 64, which it keeps as received
    // (CORE-K4). Envelopes sealed by ANetCore open, or are refused, as there,
    // with the same signature result and the same grant decoding; every value
    // of the corpus, put under key 14 and under key 64 of a valid message
    // sealed here, gives ANetCore's outcome.
    auto v = t::load_json(t::testdata_dir() + "/k4-1.json");
    const std::string to = (*v)["to"].s();
    Keys keys;
    keys.sk = (*v)["recipient_sk"].bytes();
    keys.kid = (*v)["recipient_kid"].bytes();
    const auto sender = (*v)["sender_pub"].bytes();
    const auto& envs = (*v)["envelopes"];
    size_t wrong = 0;
    for (size_t i = 0; i < envs.size(); ++i) {
        const auto& e = envs.at(i);
        const auto& want = e["anetcore"];
        OpenResult r = open_env(e["envelope"].bytes(), to, keys, sender.data(), i);
        bool same = r.opened == want["opened"].b;
        if (same && !r.opened) same = r.reason == want["reason"].s();
        if (same && r.opened) {
            same = r.sig_ok == want["sig_ok"].b;
            if (e["key"].u() == 14) {
                GrantView gv;
                const char* step = grant_check(Span(r.grant.data(), r.grant.size()), "bafyreihnnooeomsi5widaw5oc2xiisivmuipzalyxxb7mybqwu4uj7ipay",
                                               Span(""), 0, nullptr, 0, &gv);
                const bool decodes = !step || strcmp(step, "decode") != 0;
                same = same && decodes == want["grant_decodes"].b;
            }
        }
        if (!same) {
            fprintf(stderr, "  K4-1 envelope %s (key %llu): card %s\n", e["name"].s().c_str(),
                    static_cast<unsigned long long>(e["key"].u()), outcome(r).c_str());
            ++wrong;
        }
    }
    CHECK(envs.size() >= 50 && wrong == 0);

    // The corpus, under a message sealed here to the same recipient.
    uint8_t rpk[32], skE[32], pk[32], e1[32] = {41};
    x25519_public(keys.sk.data(), rpk);
    hpke_derive_keypair(Span(e1, 32), skE, pk);
    uint8_t seed[32] = {43};
    InnerSpec sp;
    sp.from = "bafyreihnnooeomsi5widaw5oc2xiisivmuipzalyxxb7mybqwu4uj7ipay";
    sp.to = to.c_str();
    sp.type = kTypeMessage;
    memset(sp.mid, 9, 16);
    sp.ts = 1767225600000ull;
    sp.exp = sp.ts + 86400000;
    const cb::Bytes body = {'k', '4'};
    MemSource src(body.data(), body.size());
    SegList bl;
    bl.src(&src, 0, body.size());
    SeedSigner signer(seed);
    Sealer s;
    CHECK(s.init(sp, &bl, rpk, nullptr, skE, skE, 0, signer));
    uint8_t acc[] = {0xa1, 0x01, 0x00};
    CHECK(s.set_access(Span(acc, 3)));
    const Relayer rl(drain(s.reader()), to.c_str(), keys.sk.data(), nullptr);
    CHECK(rl.ok);
    const auto& cases = (*v)["cases"];
    size_t opened = 0;
    wrong = 0;
    for (size_t i = 0; i < cases.size(); ++i) {
        const auto& c = cases.at(i);
        const cb::Bytes item = c["item"].bytes();
        for (uint64_t key : {uint64_t(14), uint64_t(64)}) {
            const std::string want = c[key == 14 ? "grant" : "ext"].s();
            const std::string got = outcome(open_env(rl.with_inner(cb::map_insert(rl.inner, key, item)), to, keys, sender.data(), i));
            if (got == "opened") ++opened;
            if (got != want) {
                if (wrong < 8)
                    fprintf(stderr, "  K4-1 %s %s under key %llu: card %s, ANetCore %s\n", c.has("name") ? c["name"].s().c_str() : "",
                            c["item"].s().c_str(), static_cast<unsigned long long>(key), got.c_str(), want.c_str());
                ++wrong;
            }
        }
    }
    CHECK(cases.size() == 1500 && wrong == 0);
    printf("K4-1: %zu ANetCore envelopes; %zu values under keys 14 and 64 as in ANetCore (%zu opened)\n", envs.size(),
           cases.size(), opened);
}

static void test_reader_heads() {
    // Both CBOR readers (CborR, with CborMap and skip; and CborPush, fed in
    // one piece and byte by byte) take every head at the boundaries of each
    // width and refuse each of them written longer than needed, at any depth.
    const cb::Bytes nint_vals = cb::arr({cb::head(kMajNint, 0), cb::head(kMajNint, 23), cb::head(kMajNint, 24),
                                         cb::head(kMajNint, 255), cb::head(kMajNint, 256), cb::head(kMajNint, 65535),
                                         cb::head(kMajNint, 65536), cb::head(kMajNint, 0xffffffffull),
                                         cb::head(kMajNint, 0x100000000ull)});
    const cb::Bytes item = cb::map_of(
        {{0, cb::arr({cb::u(0), cb::u(23), cb::u(24), cb::u(255), cb::u(256), cb::u(65535), cb::u(65536), cb::u(0xffffffffull),
                      cb::u(0x100000000ull), cb::u(UINT64_MAX)})},
         {1, nint_vals},
         {2, cb::bs(cb::Bytes(24, 7))},
         {3, cb::tx(std::string(256, 'a'))},
         {4, cb::bs({})},
         {5, cb::tx("")},
         {23, cb::Bytes{0xf4}},
         {24, cb::Bytes{0xf5}},
         {255, cb::Bytes{0xf6}},
         {256, cb::arr({})},
         {65535, cb::map_of({})},
         {65536, cb::arr(std::vector<cb::Bytes>(24, cb::u(1)))},
         {0x100000000ull, cb::map_of({{1, cb::arr({cb::arr({cb::u(1)})})}})}});
    auto read_r = [](const cb::Bytes& b) {
        CborR r(Span(b.data(), b.size()));
        CborMap m;
        const bool skip_ok = r.skip() && r.at_end();
        return std::make_pair(skip_ok, m.parse(Span(b.data(), b.size())));
    };
    auto read_push = [](const cb::Bytes& b, bool bytewise) {
        CborPushHandler h;
        CborPush p(h, 4096);
        bool ok = true;
        if (bytewise)
            for (size_t i = 0; ok && i < b.size(); ++i) ok = p.feed(b.data() + i, 1);
        else
            ok = p.feed(b.data(), b.size());
        return ok && p.done();
    };
    auto r0 = read_r(item);
    CHECK(r0.first && r0.second && read_push(item, false) && read_push(item, true));
    const auto spellings = cb::respellings(item);
    size_t taken = 0;
    for (const cb::Bytes& b : spellings) {
        auto r = read_r(b);
        if (r.first || r.second || read_push(b, false) || read_push(b, true)) {
            if (!taken) fprintf(stderr, "  reader took %s\n", t::hex(b.data(), b.size()).c_str());
            ++taken;
        }
    }
    CHECK(spellings.size() > 150 && taken == 0);
}

static void test_generic_work() {
    // The work of the check on values under inner key 14 and keys of 64 and
    // above is linear in their size (delta review D1 of 8d2cd70: 30 nested
    // maps of 16 keys around an array of 11,000 zeros made the earlier
    // repeated-key check read 5.5 million heads, 88 ms on the host). Each
    // key's offset is recorded once, and a map's keys are compared when it
    // completes; the same with 17 keys a map (sorted). Neither allocates.
    for (size_t per_map : {size_t(16), size_t(17)}) {
        cb::Bytes v = cb::cat(cb::head(kMajArray, 11000), cb::Bytes(11000, 0));
        for (int depth = 0; depth < 30; ++depth) {
            cb::Bytes m = cb::cat(cb::cat(cb::head(kMajMap, per_map), cb::u(0)), v);
            for (uint64_t k = 1; k < per_map; ++k) m = cb::cat(cb::cat(m, cb::u(k)), cb::u(0));
            v = m;
        }
        CHECK(v.size() == 11003 + 30 * (2 + 2 * (per_map - 1)));
        size_t steps = 0;
        alloc_track::on = true;
        const size_t before = alloc_track::total;
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = cbor_generic_ok(Span(v.data(), v.size()), 31, &steps);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const bool allocated = alloc_track::total != before;
        alloc_track::on = false;
        // One read per head (11,961 or 11,991), and the key comparisons: at
        // most 240 a map of 16 keys, and a sort of 17.
        CHECK(ok && !allocated && steps < 2 * v.size());
        // The same value as the grant and as key 64 of an envelope opens.
        uint8_t rsk[32], rpk[32], skE[32], pk[32], s1[32] = {51}, s3[32] = {53}, seed[32] = {59};
        hpke_derive_keypair(Span(s1, 32), rsk, rpk);
        hpke_derive_keypair(Span(s3, 32), skE, pk);
        uint8_t sk64[64], spk[32];
        ed25519_keypair(seed, sk64, spk);
        const char* to = "bafyreicykynnr3ymuas3q4zjvarapygy4rfan3zats5kp7m6ipi6bpluai";
        InnerSpec sp;
        sp.from = "bafyreihjkjlaqcgiz43x6oekddpxhshgg2el6klrlfpar65jjfonxx7wa4";
        sp.to = to;
        sp.type = kTypeMessage;
        memset(sp.mid, 3, 16);
        sp.ts = 1760000000000ull;
        sp.exp = sp.ts + 86400000;
        const cb::Bytes body = {1};
        MemSource src(body.data(), body.size());
        SegList bl;
        bl.src(&src, 0, body.size());
        SeedSigner signer(seed);
        Sealer s;
        uint8_t acc[] = {0xa1, 0x01, 0x00};
        CHECK(s.init(sp, &bl, rpk, nullptr, skE, skE, 0, signer) && s.set_access(Span(acc, 3)));
        const Relayer rl(drain(s.reader()), to, rsk, nullptr);
        Keys keys;
        keys.sk.assign(rsk, rsk + 32);
        keys.kid.resize(16);
        enc_kid(rpk, keys.kid.data());
        double open_ms = 0;
        for (uint64_t key : {uint64_t(14), uint64_t(64)}) {
            const cb::Bytes env = rl.with_inner(cb::map_insert(rl.inner, key, v));
            const auto o0 = std::chrono::steady_clock::now();
            CHECK(outcome(open_env(env, to, keys, spk, 7)) == "opened");
            open_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - o0).count();
        }
        printf("generic value of 30 nested maps of %zu keys (%zu bytes): %zu heads read, %.2f ms; envelopes opened in %.2f ms\n",
               per_map, v.size(), steps, ms, open_ms / 2);
    }
}

// Heap taken by cbor_generic_ok for v: the bytes held at the peak, the
// allocations made (realloc calls), and the result.
struct SpillUse {
    bool ok;
    size_t peak;
    long reallocs;
};
static SpillUse spill_use(const cb::Bytes& v) {
    alloc_track::on = true;
    alloc_track::arm(1L << 40);  // counts realloc calls, fails none
    alloc_track::reset_peak();
    const size_t base = alloc_track::current;
    const bool ok = cbor_generic_ok(Span(v.data(), v.size()), 31);
    SpillUse u{ok, alloc_track::peak - base, alloc_track::reallocs};
    alloc_track::arm(0);
    CHECK(alloc_track::current == base);  // nothing kept
    alloc_track::on = false;
    return u;
}

static void test_generic_spill() {
    // More than 256 keys open at once: the key offsets move from the stack to
    // a heap buffer that grows as keys arrive (delta review, non-blocking
    // point of 663cce8: one map of 257 keys took a buffer of the value's
    // size). 2-byte offsets, doubling from the 256 on the stack: 2 bytes a
    // key open at least, 4 at most, never more than the value's size (the
    // last step stops at the keys the rest of the value can hold).
    auto flat = [](size_t keys, uint64_t first = 0) {
        cb::Entries e;
        for (uint64_t k = 0; k < keys; ++k) e.emplace_back(first + k, cb::u(0));
        return cb::map_of(e);
    };
    for (size_t keys : {size_t(256), size_t(257), size_t(512), size_t(513), size_t(600), size_t(1024), size_t(1025)}) {
        const cb::Bytes v = flat(keys);
        const SpillUse u = spill_use(v);
        if (keys <= 256) CHECK(u.ok && u.peak == 0 && u.reallocs == 0);
        else CHECK(u.ok && u.peak >= 2 * keys && u.peak <= 4 * keys && u.peak <= v.size());
        CHECK(u.reallocs == (keys <= 256 ? 0 : keys <= 512 ? 1 : keys <= 1024 ? 2 : 3));
        if (keys == 257 || keys == 600) printf("%zu keys open (%zu bytes): %zu bytes of heap at the peak\n", keys, v.size(), u.peak);
    }
    // The case of the review: one map of 257 keys whose last value is a
    // byte string of 11,000 bytes. The buffer was sized for every key the
    // rest of the value could hold (5,760 offsets, 11,520 bytes); it now
    // takes the next step only, 512 offsets.
    {
        cb::Entries e;
        for (uint64_t k = 0; k < 256; ++k) e.emplace_back(k, cb::u(0));
        e.emplace_back(256, cb::bs(cb::Bytes(11000, 7)));
        const cb::Bytes v = cb::map_of(e);
        const SpillUse u = spill_use(v);
        printf("257 keys, the last with 11,000 bytes (%zu bytes): %zu bytes of heap at the peak\n", v.size(), u.peak);
        CHECK(u.ok && u.peak == 1024 && u.reallocs == 1);
    }
    // The largest map the 12 KiB inner limit holds (3111 keys): the buffer
    // stops at the keys the value can still hold.
    {
        cb::Entries e;
        size_t size = 3;
        for (uint64_t k = 0; size + cb::u(k).size() + 1 <= 12 * 1024; ++k) {
            e.emplace_back(k, cb::u(0));
            size += cb::u(k).size() + 1;
        }
        const cb::Bytes v = cb::map_of(e);
        const SpillUse u = spill_use(v);
        printf("%zu keys open (%zu bytes): %zu bytes of heap at the peak, %ld allocations\n", e.size(), v.size(), u.peak,
               u.reallocs);
        CHECK(u.ok && u.peak > 0 && u.peak <= v.size());
    }
    // Keys held open across nested maps: 30 maps of 20 keys, each the value
    // of the last key of the one around it (600 keys open at the innermost).
    {
        cb::Bytes v = cb::u(0);
        for (int depth = 0; depth < 30; ++depth) {
            cb::Bytes m = cb::head(kMajMap, 20);
            for (uint64_t k = 0; k < 19; ++k) m = cb::cat(cb::cat(m, cb::u(k)), cb::u(0));
            v = cb::cat(cb::cat(m, cb::u(19)), v);
        }
        const SpillUse u = spill_use(v);
        CHECK(u.ok && u.peak >= 1200 && u.peak <= 2400 && u.reallocs == 2);
    }
    // A repeated key is still found when the map's keys straddle the stack
    // and the heap, or lie wholly in the heap: an outer map of 200 keys whose
    // last value is a map of 100 keys with key 0 twice (first and last), and
    // the same inside 300 open keys.
    for (size_t outer : {size_t(200), size_t(300)}) {
        cb::Bytes inner = cb::head(kMajMap, 100);
        for (uint64_t k = 0; k < 99; ++k) inner = cb::cat(cb::cat(inner, cb::u(k)), cb::u(0));
        inner = cb::cat(cb::cat(inner, cb::u(0)), cb::u(0));
        cb::Bytes v = cb::head(kMajMap, outer);
        for (uint64_t k = 0; k + 1 < outer; ++k) v = cb::cat(cb::cat(v, cb::u(1000 + k)), cb::u(0));
        v = cb::cat(cb::cat(v, cb::u(5000)), inner);
        CHECK(!spill_use(v).ok);
    }
    // Fail-safe: whichever allocation fails (the first spill or a later
    // growth), the value is refused, the failure is counted in
    // alloc_failures (the node defers the message), and nothing is kept.
    {
        const cb::Bytes v = flat(1025);
        for (long k = 1; k <= 3; ++k) {
            const uint32_t failures = alloc_failures().load();
            alloc_track::on = true;
            const size_t base = alloc_track::current;
            alloc_track::arm(k);
            const bool ok = cbor_generic_ok(Span(v.data(), v.size()), 31);
            const bool hit = alloc_track::reallocs >= k;
            alloc_track::arm(0);
            CHECK(hit && !ok && alloc_failures().load() == failures + 1 && alloc_track::current == base);
            alloc_track::on = false;
        }
    }
}

void run_seal_tests() {
    test_sealed_2a();
    test_sealed_2b();
    test_sealed_2c();
    test_two_layer_roundtrip();
    test_every_size_opens();
    test_reader_heads();
    test_noncanonical_heads();
    test_k4_vectors();
    test_generic_work();
    test_generic_spill();
}
