# anetlite

anetlite is an ANet light node for the ANet Card (ESP32-C6, ESP-IDF 6.1,
C++17). It gives the card its own ANet identity (AID), registers it with a
hub, publishes and rotates its encryption keys, looks peers up in the hub
directory, and exchanges sealed capability tasks with other ANet nodes
through the hub mailbox, as a requester and as a provider.

It follows anet 0.3.9 (ANetCore v0.16.2) and hub wire version 3, and accepts
the grants of ANet connectivity v2 (anet 0.4.0; see "Grant keys 7 and 8"
below). The wire format is specified in the "ANet 绑定" section of
`docs/card-protocol.rst`.

## Design

- **No sockets.** The library builds HTTP requests and consumes responses
  through the `Transport` interface (`include/anetlite/io.h`). It issues one
  request at a time. Storage, clock, randomness and attachment sinks are
  interfaces too.
- **Streaming.** Attachments are read from a `ByteSource` and sealed while
  they are sent. Mailbox answers are decoded, decrypted and parsed as they
  arrive. Incoming attachments and result bodies larger than
  `NodeOptions::inline_max` (1 KiB) are written to a `ByteSink`. Neither
  direction holds a whole envelope in memory.
- **Crypto.** Ed25519 and X25519 come from Monocypher 4.0.2 (vendored under
  `third_party/monocypher`). ChaCha20-Poly1305 is built incrementally on
  Monocypher's primitives. SHA-256, HMAC and HKDF run on PSA Crypto (mbedTLS)
  when `CONFIG_ANETLITE_SHA256_PSA` is set, and on a portable implementation
  otherwise. The registration proof of work always uses the portable
  compression function.

## Layout

| Path | Contents |
| --- | --- |
| `include/anetlite/anetlite.h` | Public API: `Node`, `Handler`, `Status`, call and delivery types |
| `include/anetlite/io.h` | Interfaces: `Transport`, `Storage`, `Clock`, `Random`, `ByteSource`, `SinkProvider` |
| `idf/anetlite_idf.h` | ESP-IDF glue: `HttpTransport` (esp_http_client), `NvsStorage`, `SystemClock`, `HwRandom`, `pow_rate()` |
| `src/` | Codecs (CBOR, JSON, CID), KEL v2, Seal v2, access and grants, key sets, relay authentication, delegation, node |
| `host/` | Makefile, unit tests with golden vectors, fake hub, command-line client (libcurl) |

## Use in firmware

The component is discovered in `firmware/components`. Add `anetlite` to the
`PRIV_REQUIRES` of the component that uses it.

```cpp
#include "anetlite/anetlite.h"
#include "anetlite_idf.h"

anetlite_idf::HttpTransport transport("https://hub.agentnetwork.org.cn");
anetlite_idf::NvsStorage storage("anetlite");   // after nvs_flash_init()
anetlite_idf::SystemClock clock;                // after SNTP has set the time
anetlite_idf::HwRandom random;                  // with Wi-Fi enabled
MyHandler handler;                              // implements anetlite::Handler
MySinks sinks;                                  // implements anetlite::SinkProvider

anetlite::Node node(transport, storage, clock, random, handler, &sinks, anetlite::NodeOptions{});
anetlite::Status s = node.begin();
if (s.err == anetlite::Err::NoIdentity) s = node.create_identity();
if (!node.registered()) {
    node.sync_hub();
    node.register_node(&progress);  // proof of work: run in a low-priority task
}
node.maintain_keys(false);          // daily
node.poll(&handled, &more);         // 1 s waiting for a reply, 3 s screen on, 60 s screen off
node.call(peer_aid, "voice.turn/1", args_json, files, n_files, task);
node.delivery(task, &info);         // queued, processed, or refused with a reason
```

A full TLS handshake computes for several seconds without blocking. While
`HttpTransport` opens a new connection, the calling task therefore drops to
idle priority every 250 ms until the idle task has run once (an idle hook
restores it), so that the task watchdog is fed and lower-priority tasks are
not held off. The connection, the watchdog timeout and the task's priority
outside the opening are unchanged.

Provider side: `Handler::on_call` returns `nullptr` to accept a call from an
AID on the allow list (`Node::allow`). The application then answers with
`respond_status` and `respond_result`. Calls from other AIDs are refused with
`denied` and do not reach the handler.

Kconfig (`Component config → ANet light node`):

| Option | Default | Effect |
| --- | --- | --- |
| `ANETLITE_SHA256_PSA` | y | Incremental SHA-256 through PSA Crypto |
| `ANETLITE_OPTIMIZE_SIZE` | y | Protocol code at `-Os`. `crypto.cc` and Monocypher stay at `-O2`. |
| `ANETLITE_IDF_GLUE` | y | Builds `idf/anetlite_idf.cc` |

## Resource figures

| Item | Value | Basis |
| --- | --- | --- |
| Flash, `libanetlite.a` | 110,878 bytes | IDF 6.1, esp32c6, firmware sdkconfig, `-Os`. Includes Monocypher (24,230) and the IDF glue (1,378). `-O2` throughout gives 164,898. |
| Static RAM | 4 bytes | Same build |
| Resident heap of a registered node | 8.3 KB: the `Node` object and the state `begin()` loads | Host, 64-bit, heap accounting in `host/tests/alloc_track.cc` |
| Transient heap per operation, above the resident heap | 15.8 KB worst case: a poll that streams a 256 KiB attachment to a sink. A send peaks at 13.8 KB. A message whose grant or inner key of 64 and above holds more than 256 map keys open at once adds one buffer while it is checked, 2 to 4 bytes a key open and at most the size of that value (1 KiB for 257 keys, 8 KiB for 3,141 keys in 12 KiB, the inner limit); grants written by ANet hold fewer than 30 keys. | Host, 64-bit, fake hub. TLS is excluded, and most of this memory is live while the connection is open. |
| Largest stack frames | 4.0 KB (`resolve`), 3.5 KB (`send`), 3.0 KB (`poll`) | `-fstack-usage`, RISC-V build. Recommended task stack: 12 KB or more (estimate). |
| Proof of work, 22 bits | 2.6–3.5 min expected on ESP32-C6 at 160 MHz (estimate). 0.9 s on Apple M5 Pro (measured). | About 5,800 instructions per attempt at a CPI of 1.0–1.3. Measure with `anetlite_idf::pow_rate()`. |

## Host build and tests

```sh
cd host
make test    # golden vectors of ANetCore v0.16.2 (exported from the ANetCore repository) and the two-node fake-hub test
make cli     # build/anetlite, the command-line client (libcurl)
```

The tests read the ANetCore golden vectors: KEL-2A/2B, KSN-1, RECOVERY-1,
SEALED-2A/2B/2C, SESSION-1, ACCESS-1, GRANT-1, DACK-1, ENCKEYS-2, DIR-1,
REGPOW-1 and RFC 9180 A.2.1; the connectivity v2 vectors PEERCRED-1,
PEERCRED-2, GRANT-KEY8-1 and GRANT-KEY8-2 (specification Appendix A, in
`host/tests/cborb.h`); the ANetCore goldens of the same vectors and GRANT-2
(`host/tests/testdata/anetcore-v017`, copied from ANetCore branch
`wp/v4-core` at 03f4f79 until a v0.17.0 export replaces them); and GRANTV2-1
(`host/tests/testdata/grant-v2-1.json`),
grant-only messages sealed and opened by ANetCore, which `host/oracle`
generates (`make build/anetcore/.done && cd oracle && go run . >
../tests/testdata/grant-v2-1.json`; Go, no network); and K4-1
(`host/tests/testdata/k4-1.json`), ANetCore's outcome for values under inner
key 14 and key 64, which `host/oracle/k4/gen.sh` writes (an internal test
of ANetCore's seal package, run in an export of `wp/v4-core` at 3deafe4).
The node test runs two nodes through
`host/tests/fakehub.cc`, which checks relay signatures, session MACs, proofs
of work and access credentials. The scenarios are registration, lookup, calls
in both directions, a 256 KiB attachment from source to sink, refusals,
delivery status, key republishing and the mailbox cursor. The heap accounting
uses `--wrap` and needs GNU ld; it also fails chosen allocations, to show
that a message which cannot be opened for want of memory is neither refused
nor lost.

The seal tests also seal and open one-layer envelopes of every body size from
1 to 1200 bytes, in uneven pieces. About one size in 32 gives a Wrap that
already has a Padmé length; its pad (key 21) is then an empty byte string,
which the push parser reports as an item rather than as a string. The opener
accepts it there (ANetCore seals such envelopes as well).

A handler that cannot take a call for a reason of its own (its store cannot
be read, its queue is full) returns `anetlite::kDefer` from `on_call`: the
call stays in the mailbox and is offered again at a later poll, at most 8
times in a row, after which it is refused as `busy`. The node test checks
both outcomes.

## Grant keys 7 and 8 (connectivity v2)

From firmware 0.6.2 the grant check (`grant_check`, `src/access.cc`) follows
sections 4.2.1, 4.2.2 and 7.5 of the ANet connectivity v2 specification.
A grant is kept or ignored as a wire-4 node keeps or ignores it; the values
of keys 7 and 8 are not used, since the card opens no peer connection and
sends through its home hub only. It never writes either key.

- Keys 1 to 8 only. Key 5 (retired) is checked as before.
- Key 7 is a PeerCred, decoded strictly by `peercred_decode`: a CoreDet map
  of at most 262 bytes with keys 1 to 6 only, `v` = 1, a 32-byte `id` that
  is not of small order, `exp`, and at least one of `relay` and `direct`.
  `relay` is at most 96 bytes: `https://`, a lowercase DNS host name (an
  IP literal only with `pin`, in canonical form: dotted IPv4, or bracketed
  RFC 5952 IPv6 that is not IPv4-mapped), an optional port 1-65535 without
  a leading zero, the path `/`, and nothing else (`peercred_relay_ok`).
  `direct` has 1-4 distinct entries of 6 or 18 bytes, port not 0, no
  IPv4-mapped IPv6. `pin` is 32 bytes and needs `relay`. Key 7 appears only
  in a contact capability without key 4, with `exp` at most `cap_exp` and at
  most 14 days after the message's `ts` (step `peer`).
- Key 8 is an array of 0-2 distinct AIDs, none equal to key 3. Entries
  appear only in a contact capability (step `mbox`); the empty array may
  appear in any grant.
- A grant refused by the check is ignored and the message handled, as
  before. The check allocates nothing; the PeerCred and key 8 checks run in
  a function of their own, so their stack is released before the
  capability's signature is verified.
- The values under inner key 14 (the grant) and inner keys of 64 and above
  are taken as ANetCore's `Open` takes them (CORE-K4): the opener's push
  parser keeps them byte for byte (`CborPush::raw_value`) and
  `cbor_generic_ok` accepts what ANetCore's decoder takes as a generic value:
  heads of any length and keys in any order, but no indefinite length, tag,
  two-byte simple value below 32, invalid UTF-8, nesting beyond 31 levels,
  an array, a map or an integer below -2^63 as a key, or two keys equal as decoded
  values (`bad-inner`). A value that opens but is no valid Grant (a longer
  head, keys out of order, not a map) is ignored by `grant_check` and the
  message handled. Everywhere else both readers (`CborR`, `CborPush`)
  refuse a head longer than needed, as ANetCore's strict decoders do since
  commit 6d05de6. Vectors: K4-1 (`host/oracle/k4`, ANetCore wp/v4-core
  3deafe4), 1500 values under keys 14 and 64 with ANetCore's outcome and 70
  envelopes sealed by ANetCore; the host tests also write every head of the
  outer envelope, the Wrap and the inner message (one layer and two) longer.
  The check is linear in the value's size, apart from sorting the keys of a
  map of more than 16 keys: each key's offset is recorded once as it is
  read, and a map's keys are compared when the map completes (pairwise up
  to 16, sorted above). The offsets of the keys of the maps still open take
  512 bytes of stack (256 keys); beyond that they move to a heap buffer
  that doubles as keys arrive and stops at the keys the rest of the value
  can hold, at most the value's size: 1 KiB for a map of 257 keys whose
  last value holds 11,000 bytes (it was 11.5 KB, sized for the whole rest
  of the value), 1,378 bytes for a map of 600 keys, 8 KiB in four steps
  for 3,141 keys in 12 KiB. A failed allocation, at the first step or a
  later one, defers the message like any other. On the host (`-O2`): 30 nested maps of 16 keys around 11,000
  zeros (12 KB) read 16,011 heads in 0.3 ms (the delta review measured 5.5
  million heads and 88 ms before), and one map of 3,111 keys 134,419 heads
  in 3 ms. `cbor_generic_ok` takes 1.5 KB of stack (x86-64, `-O2`).

A message of type `anet.peercred/1` (grant only, sent when a node rotates its
peer key) is handled like any other up to and including the grant, then
acknowledged as processed without a handler call; its body is not parsed.
An empty body (a zero-length byte string, which the push parser reports as
an item rather than as a string) now opens; other types with an empty body
are refused as malformed, as before.

## Memory shortage on receipt

A message that cannot be opened or handled because an allocation failed, or
because the store could not be read (`Storage::get` returned
`kStorageUnavailable`, for example when a mount failed), is not answered: it stays in the mailbox and is handled at a later poll, and the
handler's `on_deferred` reports it. The same message is deferred at most
eight times in a row; after that it is answered as before (refused, or
dropped when its first layer could not be opened). Refusals made by the
handler itself are never deferred.

The command-line client keeps its state, including private keys, in one
directory (mode 0700, files 0600):

```sh
anetlite --state DIR init | register | info | keys [--force] | resolve AID |
         allow AID | disallow AID | poll | serve [--seconds N] | delivery TASK |
         call AID CAPABILITY ARGS_JSON [--file PATH:MIME[:NAME]] [--wait S]
anetlite pow-bench [ATTEMPTS]
```

## Limitations

- Peers whose witness is a hub other than the card's own are refused
  (`key_state`).
- The card publishes no interaction keys, so peers seal one layer to it.
- Directory entries larger than 16 KB cannot be resolved.
- A call carries at most 4 attachments. A poll takes at most 4 envelopes.
- Payments, reviews and federation features beyond hub relaying are not
  implemented.
