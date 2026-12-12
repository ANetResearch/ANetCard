import CryptoKit
import Foundation
import XCTest
@testable import ANetLocalClient

/// Vectors computed independently (Python: hmac, hashlib and the
/// cryptography package's X25519 and HKDF); the gateway's tests in
/// apps/anet-local check the same values.
enum Vectors {
    static let secret = Data(repeating: 0x11, count: 32)
    static let nonce = "0123456789abcdef0123456789abcdef"
    static let devicePrivate = Data((1...32).map { UInt8($0) })
    static let computerPrivate = Data((33...64).map { UInt8($0) })
    static let devicePub = "07a37cbc142093c8b755dc1b10e86cb426374ad16aa853ed0bdfc0b2b86d1c7c"
    static let computerPub = "5869aff450549732cbaaed5e5df9b30a6da31cb0e5742bad5ad4a1a768f1a67b"
    static let derived = "3546fa91eaaeaf6abe545178ef44caa3236cdf25ba6ec4fbc4db0ca7a26896c5"
    static let code = "643012"
    static let offerSecret = Data(repeating: 0x22, count: 32)
    static let aid = "bafyreia" + String(repeating: "a", count: 52)
}

final class SigningTests: XCTestCase {
    func testRequestSignatures() {
        XCTAssertEqual(RequestSigning.signature(secret: Vectors.secret, method: "POST", target: "/v1/cap/text.embed/1", time: 1_700_000_000,
                                                nonce: Vectors.nonce, bodyLength: 17),
                       "def4e045e839adf8ffbe2fb998201ac2328f078c0a900fab1f4cf9370451b6bb")
        // A chunked body signs its length as -1; the target is signed as sent (encoded).
        XCTAssertEqual(RequestSigning.signature(secret: Vectors.secret, method: "POST",
                                                target: "/v2/voice/turn?mode=talk&readout=0&tz=%2B08%3A00", time: 1_700_000_000,
                                                nonce: Vectors.nonce, bodyLength: nil),
                       "6542b4a8d021707f0e19a831303dd7b59450a3b95a34243857743209a6a62b1e")
        XCTAssertEqual(RequestSigning.signature(secret: Vectors.secret, method: "GET", target: "/v1/whoami", time: 1_700_000_000,
                                                nonce: String(repeating: "a", count: 32), bodyLength: 0),
                       "f122e55796010bfa87895e4e7308b264476d91364d0e0d44be48de619a90b1ee")
        let headers = RequestSigning.headers(device: "PH0A1B2C", secret: Vectors.secret, method: "GET", target: "/v1/whoami",
                                             time: 1_700_000_000, nonce: String(repeating: "a", count: 32), bodyLength: 0)
        XCTAssertEqual(headers.map(\.0), ["X-ANet-Card", "X-ANet-Time", "X-ANet-Nonce", "X-ANet-Sign"])
        XCTAssertEqual(headers[3].1, "f122e55796010bfa87895e4e7308b264476d91364d0e0d44be48de619a90b1ee")
        let n = RequestSigning.nonce()
        XCTAssertEqual(n.count, 32)
        XCTAssertNotEqual(n, RequestSigning.nonce())
    }

    func testPairingDerivation() throws {
        let device = try Curve25519.KeyAgreement.PrivateKey(rawRepresentation: Vectors.devicePrivate)
        let computer = try Curve25519.KeyAgreement.PrivateKey(rawRepresentation: Vectors.computerPrivate)
        XCTAssertEqual(hex(device.publicKey.rawRepresentation), Vectors.devicePub)
        XCTAssertEqual(hex(computer.publicKey.rawRepresentation), Vectors.computerPub)
        let (secret, code) = try PairingCrypto.derive(device, computerKey: computer.publicKey.rawRepresentation)
        XCTAssertEqual(hex(secret), Vectors.derived)
        XCTAssertEqual(code, Vectors.code)
        XCTAssertEqual(PairingCrypto.confirmProof(secret: secret, session: "session01"),
                       "5b3192b19b3f30ecc59ab0cf03ea8d28588d13b7c2840609e89cd304d46d67ee")
        XCTAssertEqual(PairingCrypto.offerProof(secret: Vectors.offerSecret, offer: "3f9a1c2b", devicePub: Vectors.devicePub.uppercased(),
                                                aid: Vectors.aid),
                       "5f6054abf1bbf3b39c8b2720f17cfd3454a84a4b309a68de83419bf620495ede")
        XCTAssertEqual(PairingCrypto.offerAnswerProof(secret: Vectors.offerSecret, offer: "3f9a1c2b", session: "session01",
                                                      computerPub: Vectors.computerPub, devicePub: Vectors.devicePub),
                       "8a21a6bab7c4008cbea39c02cc0ff19539f9b004fb5a8ed348464c294f1bd90e")
        XCTAssertTrue(constantTimeEqual("abc", "abc"))
        XCTAssertFalse(constantTimeEqual("abc", "abd"))
        XCTAssertFalse(constantTimeEqual("abc", "abcd"))
    }
}

final class OfferTests: XCTestCase {
    static let uri = "anet-local://pair?v=1&k=phone&o=3f9a1c2b&s=IiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiI&g=a1b2c3d4"
        + "&n=%E6%9E%97%E7%9A%84%20MacBook&h=Lins-MacBook.local&a=192.168.1.20,10.0.0.7&p=47300&aid=\(Vectors.aid)&e=1800000300"

    func testParse() throws {
        let o = try PairingOffer(uri: Self.uri)
        XCTAssertEqual(o.version, 1)
        XCTAssertEqual(o.kind, "phone")
        XCTAssertEqual(o.id, "3f9a1c2b")
        XCTAssertEqual(o.secret, Vectors.offerSecret)
        XCTAssertEqual(o.gatewayID, "a1b2c3d4")
        XCTAssertEqual(o.serviceName, "林的 MacBook")
        XCTAssertEqual(o.host, "Lins-MacBook.local")
        XCTAssertEqual(o.addresses, ["192.168.1.20", "10.0.0.7"])
        XCTAssertEqual(o.port, 47300)
        XCTAssertEqual(o.nodeAID, Vectors.aid)
        XCTAssertEqual(o.expiresAt, Date(timeIntervalSince1970: 1_800_000_300))
        XCTAssertTrue(o.isExpired(at: Date(timeIntervalSince1970: 1_800_000_300)))
        XCTAssertFalse(o.isExpired(at: Date(timeIntervalSince1970: 1_800_000_000)))
        // The secret never appears in the description.
        XCTAssertFalse(o.description.contains("IiIi"))
        // Surrounding white space (a scanner's line end) is accepted; unknown parameters are ignored.
        XCTAssertEqual(try PairingOffer(uri: " " + Self.uri + "&x=later\n").id, "3f9a1c2b")
    }

    func testRejects() {
        func reason(_ uri: String) -> String? {
            do { _ = try PairingOffer(uri: uri); return nil } catch let ANetLocalError.invalidOffer(why) { return why } catch { return "\(error)" }
        }
        XCTAssertEqual(reason("https://example.com/pair?v=1"), "not an anet-local pairing URI")
        XCTAssertEqual(reason(Self.uri.replacingOccurrences(of: "v=1", with: "v=2")), "unsupported version 2")
        XCTAssertEqual(reason(Self.uri.replacingOccurrences(of: "k=phone", with: "k=card")), "k")
        XCTAssertEqual(reason(Self.uri.replacingOccurrences(of: "s=IiIi", with: "s=Ii")), "s")
        XCTAssertEqual(reason(Self.uri.replacingOccurrences(of: "p=47300", with: "p=70000")), "p")
        XCTAssertEqual(reason(Self.uri.replacingOccurrences(of: "192.168.1.20", with: "192.168.1.300")), "a")
        XCTAssertEqual(reason(Self.uri.replacingOccurrences(of: "aid=bafy", with: "aid=xafy")), "aid")
        XCTAssertEqual(reason(Self.uri.replacingOccurrences(of: "&e=1800000300", with: "")), "e")
        XCTAssertEqual(reason(Self.uri.replacingOccurrences(of: "o=3f9a1c2b", with: "o=")), "o")
        XCTAssertNil(reason(Self.uri.replacingOccurrences(of: "&aid=\(Vectors.aid)", with: "&aid=")))
    }
}

/// ANet Local 0.3.2: the offer may name the computer's ANet Inbox (`ia`, `in`, `ic`), and the confirmation says whether this device
/// joined its device group (`inbox.member`).
final class InboxOfferTests: XCTestCase {
    static let inboxAID = "bafyreib" + String(repeating: "b", count: 52)
    static func uri(_ extra: String) -> String { OfferTests.uri + extra }

    func testWithoutTheParametersThereIsNoInbox() throws {
        let o = try PairingOffer(uri: OfferTests.uri)
        XCTAssertNil(o.inbox)
        XCTAssertEqual(o.id, "3f9a1c2b")
    }

    func testAllThreeNameTheInbox() throws {
        let o = try PairingOffer(uri: Self.uri("&ia=\(Self.inboxAID)&in=ink-mac&ic=1.1"))
        XCTAssertEqual(o.inbox, OfferedInbox(aid: Self.inboxAID, name: "ink-mac", contract: "1.1"))
        XCTAssertEqual(o.serviceName, "林的 MacBook")           // the other parameters keep their meaning
        XCTAssertTrue(o.description.contains(Self.inboxAID) && !o.description.contains("IiIi"))
    }

    func testPercentEncodedChineseNameAndAnyOrder() throws {
        // "林的 MacBook Pro" as ANet Local encodes it; the parameters may come in any order.
        let o = try PairingOffer(uri: Self.uri("&ic=1.1&in=%E6%9E%97%E7%9A%84%20MacBook%20Pro&ia=\(Vectors.aid)"))
        XCTAssertEqual(o.inbox?.name, "林的 MacBook Pro")
        XCTAssertEqual(o.inbox?.aid, Vectors.aid)              // equal to the node AID on a computer with ANet One
    }

    func testIncompleteOrUnusableMeansNoInbox() throws {
        let aid = Self.inboxAID
        for extra in ["&ia=\(aid)", "&ia=\(aid)&in=ink-mac", "&in=ink-mac&ic=1.1",                // not all three
                      "&ia=xafyrei\(String(repeating: "c", count: 50))&in=ink-mac&ic=1.1",      // not an AID
                      "&ia=\(aid)&in=ink-mac&ic=1.0", "&ia=\(aid)&in=ink-mac&ic=2.0",            // contract without pull devices
                      "&ia=\(aid)&in=ink-mac&ic=1", "&ia=\(aid)&in=%20&ic=1.1"] {
            let o = try PairingOffer(uri: Self.uri(extra))                                   // the offer itself stays valid
            XCTAssertNil(o.inbox, extra)
        }
        XCTAssertNotNil(try PairingOffer(uri: Self.uri("&ia=\(aid)&in=ink-mac&ic=1.2")).inbox)
    }

    func testALongNameIsClippedAtACharacterBoundary() throws {
        let long = String(repeating: "林", count: 12)                                      // 36 bytes
        let enc = long.addingPercentEncoding(withAllowedCharacters: .alphanumerics)!
        XCTAssertEqual(try PairingOffer(uri: Self.uri("&ia=\(Self.inboxAID)&in=\(enc)&ic=1.1")).inbox?.name, String(repeating: "林", count: 10))
    }

    func testConfirmationAnswers() {
        let aid = Self.inboxAID
        let member: JSONValue = ["ok": true, "name": "林的 MacBook Pro", "id": "a1b2c3d4", "card": "PH3A9F1C", "kind": "phone",
                                 "inbox": ["aid": .string(aid), "name": "林的 MacBook Pro", "contract": "1.1", "member": true]]
        XCTAssertEqual(PairedInbox.confirmed(member), PairedInbox(aid: aid, name: "林的 MacBook Pro", contract: "1.1", member: true))
        let notMember: JSONValue = ["ok": true, "inbox": ["aid": .string(aid), "name": "ink-mac", "contract": "1.1", "member": false]]
        XCTAssertEqual(PairedInbox.confirmed(notMember)?.member, false)
        let missing: JSONValue = ["ok": true, "inbox": ["aid": .string(aid), "name": "ink-mac", "contract": "1.1"]]
        XCTAssertEqual(PairedInbox.confirmed(missing)?.member, false)
        // An older ANet Local, or no Inbox that takes devices: no `inbox` (or null).
        XCTAssertNil(PairedInbox.confirmed(["ok": true, "name": "ink-mac", "id": "a1b2c3d4", "card": "PH3A9F1C", "kind": "phone"]))
        XCTAssertNil(PairedInbox.confirmed(["ok": true, "inbox": nil]))
        XCTAssertNil(PairedInbox.confirmed(["ok": true, "inbox": ["aid": "not-an-aid", "member": true]]))
    }

    func testAPairingStoredBeforeTheInboxStillReads() throws {
        // Credentials kept by 0.2.1 have no `inbox` key.
        let old = #"{"deviceID":"PH3A9F1C","kind":"phone","gatewayID":"a1b2c3d4","computerName":"ink-mac","nodeAID":"","serviceName":"ink-mac","host":"","addresses":["192.168.1.20"],"port":47300,"pairedAt":0}"#
        let c = try JSONDecoder().decode(PairedComputer.self, from: Data(old.utf8))
        XCTAssertNil(c.inbox)
        XCTAssertEqual(c.computerName, "ink-mac")
    }
}

final class ErrorTests: XCTestCase {
    func map(_ status: Int, _ json: String, _ headers: [String: String] = [:]) -> ANetLocalError {
        ANetLocalError.gateway(status: status, body: Data(json.utf8), headers: headers)
    }

    func testGatewayCodes() {
        XCTAssertEqual(map(403, #"{"error":"not_allowed","detail":""}"#), .notAllowed)
        XCTAssertEqual(map(403, #"{"error":"grant_expired"}"#), .grantExpired)
        XCTAssertEqual(map(429, #"{"error":"rate_limited","detail":"embed: perCallerPerMinute","retry_after":42,"limit":"perCallerPerMinute"}"#),
                       .rateLimited(retryAfter: 42, limit: "perCallerPerMinute"))
        XCTAssertEqual(map(429, #"{"error":"too many concurrent requests","retry_after":1}"#), .rateLimited(retryAfter: 1, limit: "device_concurrent"))
        XCTAssertEqual(map(429, #"{"error":"rate_limited"}"#, ["retry-after": "7"]), .rateLimited(retryAfter: 7, limit: nil))
        XCTAssertEqual(map(401, #"{"error":"unauthorized","reason":"card not enrolled","time":1}"#), .revoked)
        XCTAssertEqual(map(401, #"{"error":"unauthorized","reason":"signature","time":1}"#), .unauthorized(reason: "signature"))
        XCTAssertEqual(map(503, #"{"error":"provider_not_configured","detail":"MiniMax"}"#),
                       .service(status: 503, code: "provider_not_configured", detail: "MiniMax"))
        XCTAssertEqual(map(500, "not json"), .service(status: 500, code: "http_500", detail: ""))
        XCTAssertEqual(map(499, #"{"error":"cancelled"}"#), .cancelled)
        XCTAssertEqual(map(429, #"{"error":"rate_limited","retry_after":42}"#).retryAfter, 42)
        XCTAssertEqual(map(403, #"{"error":"not_allowed"}"#).code, "not_allowed")
    }

    func testRemoteReasons() {
        XCTAssertEqual(ANetLocalError(remoteReason: "not_allowed"), .notAllowed)
        XCTAssertEqual(ANetLocalError(remoteReason: "grant_expired"), .grantExpired)
        XCTAssertEqual(ANetLocalError(remoteReason: "rate_limited", retryAfter: 30), .rateLimited(retryAfter: 30, limit: nil))
        XCTAssertEqual(ANetLocalError(remoteReason: "files_count"), .remote(code: "files_count", detail: ""))
    }

    func testPairingCodes() {
        func e(_ status: Int, _ code: String) -> ANetLocalError {
            ANetLocalClient.pairingError(status, Data(#"{"error":"\#(code)"}"#.utf8))
        }
        XCTAssertEqual(e(410, "offer_used"), .offerUsed)
        XCTAssertEqual(e(410, "offer_expired"), .offerExpired)
        XCTAssertEqual(e(404, "no_such_offer"), .offerNotFound)
        XCTAssertEqual(e(403, "bad_offer_proof"), .offerRejected)
        XCTAssertEqual(e(409, "card_aid_in_use"), .pairingFailed(code: "card_aid_in_use", status: 409))
    }
}

final class StreamTests: XCTestCase {
    static func event(_ json: String) -> Data { FrameDecoder.frame(type: 1, Data(json.utf8)) }

    /// A turn's frames, cut at arbitrary places, decode to the same events.
    func testFramesAcrossChunks() throws {
        var stream = Data()
        stream.append(Self.event(#"{"t":"asr","text":"明天上午十点提醒我"}"#))
        stream.append(Self.event(#"{"decision":"todo","t":"route"}"#))
        stream.append(Self.event(#"{"detail":"给王经理回电话","due":1767225600,"say":"好的，记下了。","t":"todo","title":"回电话"}"#))
        stream.append(Self.event(#"{"i":0,"t":"sentence","text":"好的，记下了。"}"#))
        stream.append(Self.event(#"{"fmt":"pcm16","i":0,"rate":16000,"t":"audio"}"#))
        stream.append(FrameDecoder.frame(type: 2, Data([1, 0, 2, 0])))
        stream.append(FrameDecoder.frame(type: 9, Data([7])))   // a later frame type is skipped
        stream.append(FrameDecoder.frame(type: 2, Data([3, 0])))
        stream.append(Self.event(#"{"i":0,"t":"audio_end"}"#))
        stream.append(Self.event(#"{"ms":{"asr":210,"first":650,"total":1400},"source":{"aid":"","kind":"local","name":"Mac"},"t":"done"}"#))
        for cut in [1, 3, 7, 64, stream.count] {
            var decoder = TurnDecoder(path: .local)
            var events: [TurnEvent] = []
            var offset = 0
            while offset < stream.count {
                let piece = stream.subdata(in: offset..<min(offset + cut, stream.count))
                offset += piece.count
                for o in try decoder.push(piece) {
                    guard case let .event(e) = o else { return XCTFail("failure") }
                    events.append(e)
                }
            }
            XCTAssertTrue(decoder.finished)
            XCTAssertEqual(events.count, 8, "cut \(cut)")
            XCTAssertEqual(events[0], .transcript("明天上午十点提醒我"))
            XCTAssertEqual(events[1], .decision(.todo))
            XCTAssertEqual(events[2], .todo(TurnTodo(title: "回电话", detail: "给王经理回电话", due: Date(timeIntervalSince1970: 1_767_225_600),
                                                      say: "好的，记下了。")))
            XCTAssertEqual(events[3], .sentence(index: 0, text: "好的，记下了。"))
            XCTAssertEqual(events[4], .audio(index: 0, pcm16: Data([1, 0, 2, 0])))
            XCTAssertEqual(events[5], .audio(index: 0, pcm16: Data([3, 0])))
            XCTAssertEqual(events[6], .audioEnd(index: 0))
            guard events.count == 8, case let .done(summary) = events[7] else { return XCTFail("done") }
            XCTAssertEqual(summary.firstMilliseconds, 650)
            XCTAssertEqual(summary.sourceKind, "local")
            XCTAssertEqual(summary.path, .local)
        }
    }

    func testErrorEventAndRemoteAudio() throws {
        var decoder = TurnDecoder(path: .local)
        let out = try decoder.push(Self.event(#"{"code":"asr_failed","message":"未能识别语音。","t":"error"}"#))
        XCTAssertEqual(out, [.failure(code: "asr_failed", message: "未能识别语音。")])
        XCTAssertTrue(decoder.finished)

        // The remote path: whole sentences of base64 µ-law, without audio_end.
        let pcm = Data([0x00, 0x10, 0x00, 0xF0, 0x34, 0x12])
        let mulaw = AudioCodec.mulaw(fromPCM16: pcm)
        var remote = TurnDecoder(path: .remote)
        let events = remote.decode(["t": "audio", "i": 2, "fmt": "mulaw", "ms": 1, "b64": .string(mulaw.base64EncodedString())])
        XCTAssertEqual(events, [.event(.audio(index: 2, pcm16: AudioCodec.pcm16(fromMulaw: mulaw))), .event(.audioEnd(index: 2))])
    }

    func testMulawRoundTripAndWAV() {
        var samples: [Int16] = []
        for v in stride(from: -32768, through: 32767, by: 97) { samples.append(Int16(v)) }
        var pcm = Data()
        for s in samples { withUnsafeBytes(of: s.littleEndian) { pcm.append(contentsOf: $0) } }
        let back = AudioCodec.pcm16(fromMulaw: AudioCodec.mulaw(fromPCM16: pcm))
        XCTAssertEqual(back.count, pcm.count)
        for i in 0..<samples.count {
            let b = Int16(bitPattern: UInt16(back[2 * i]) | UInt16(back[2 * i + 1]) << 8)
            // µ-law keeps about 13 bits: the error grows with the magnitude.
            XCTAssertLessThanOrEqual(abs(Int(b) - Int(samples[i])), max(16, abs(Int(samples[i])) / 16), "sample \(samples[i])")
        }
        let wav = AudioCodec.wav(mulaw: Data(repeating: 0xFF, count: 160))
        XCTAssertEqual(wav.count, 44 + 160)
        XCTAssertEqual(wav.prefix(4), Data("RIFF".utf8))
        XCTAssertEqual(wav[20], 7)   // format 7: µ-law
    }

    func testResponseParser() throws {
        var p = ResponseParser()
        var events = try p.feed(Data("HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Type: x\r\n\r\n4\r\nab".utf8))
        events += try p.feed(Data("cd\r\n3;ext=1\r\nefg\r\n0\r\n\r\n".utf8))
        XCTAssertEqual(events.first, .head(HTTPHead(status: 200, headers: ["transfer-encoding": "chunked", "content-type": "x"])))
        let body = events.compactMap { e -> Data? in if case let .body(d) = e { return d } else { return nil } }.reduce(Data(), +)
        XCTAssertEqual(String(decoding: body, as: UTF8.self), "abcdefg")
        XCTAssertEqual(events.last, .end)

        var q = ResponseParser()
        let fixed = try q.feed(Data("HTTP/1.1 429 Too Many Requests\r\nContent-Length: 5\r\nRetry-After: 3\r\n\r\nhello".utf8))
        XCTAssertEqual(fixed, [.head(HTTPHead(status: 429, headers: ["content-length": "5", "retry-after": "3"])), .body(Data("hello".utf8)), .end])

        var r = ResponseParser()
        _ = try r.feed(Data("HTTP/1.1 200 OK\r\n\r\npart".utf8))
        XCTAssertEqual(try r.finish(), [.end])
        var s = ResponseParser()
        _ = try s.feed(Data("HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\npart".utf8))
        XCTAssertThrowsError(try s.finish())
    }

    func testJSONValue() throws {
        let v: JSONValue = ["text": "你好", "n": 5, "x": 1.5, "ok": true, "none": nil, "list": [1, "a"]]
        let back = try JSONValue.decode(try v.encoded())
        XCTAssertEqual(back, v)
        XCTAssertEqual(back["n"]?.intValue, 5)
        XCTAssertEqual(back["x"]?.doubleValue, 1.5)
        XCTAssertEqual(back["list"]?[1]?.stringValue, "a")
        XCTAssertTrue(back["none"]?.isNull == true)
    }

    func testTurnOptions() {
        let o = TurnOptions(timeZone: TimeZone(secondsFromGMT: 8 * 3600), now: Date(timeIntervalSince1970: 0))
        XCTAssertEqual(o.tz, "+08:00")
        XCTAssertEqual(TurnOptions(timeZone: TimeZone(secondsFromGMT: -(3 * 3600 + 1800))).tz, "-03:30")
        XCTAssertEqual(ANetLocalClient.queryValue("+08:00"), "%2B08%3A00")
    }

    /// Without a pairing every call says so, and no path is reachable.
    func testNotPaired() async {
        let client = ANetLocalClient(store: MemoryCredentialStore(), configuration: .init(useBonjour: false))
        let paired = await client.isPaired()
        XCTAssertFalse(paired)
        do {
            _ = try await client.chat("x")
            XCTFail("no error")
        } catch {
            XCTAssertEqual(error as? ANetLocalError, .notPaired)
        }
        let r = await client.reachability()
        XCTAssertNil(r.path)
    }
}
