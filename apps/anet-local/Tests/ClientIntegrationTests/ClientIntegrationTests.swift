import Foundation
import XCTest
import ANetLocalClient
@testable import ANetLocalCore

/// ANetLocalClient (apps/anet-local-client) against a gateway built from
/// ANetLocalCore in this process: a temporary store, engines that answer at
/// once, a free port on 127.0.0.1. No Bonjour, no node, nothing on the network.
final class ClientIntegrationTests: XCTestCase {
    static var store: Store!
    static var services: Services!
    static var gateway: Gateway!
    static var pairing: Pairing!
    static var port: UInt16 = 0
    static let nodeAID = "bafyreinode" + String(repeating: "n", count: 49)
    static let phoneAID = "bafyreiphone" + String(repeating: "p", count: 48)

    override class func setUp() {
        let dir = URL(fileURLWithPath: NSTemporaryDirectory()).appendingPathComponent("alci-\(UUID().uuidString.prefix(8))")
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        setenv("ANETLOCAL_HOME", dir.appendingPathComponent("support").path, 1)
        setenv("ANETLOCAL_RUN", dir.appendingPathComponent("run").path, 1)
        setenv("ANET_DATA_DIR", dir.appendingPathComponent("anet").path, 1)
        setenv("ANET_INBOX_DIR", dir.appendingPathComponent("inbox").path, 1)
        setenv("ANETLOCAL_ANET", dir.appendingPathComponent("no-anet").path, 1)
        setenv("ANETLOCAL_SECRETS_FILE", dir.appendingPathComponent("secrets.json").path, 1)
        try? Paths.prepare()
        store = try! Store(path: dir.appendingPathComponent("db.sqlite"))
        services = Services(store: store, node: Node())
        services.runOverride = { capability, _, args, _, _ in
            switch capability {
            case "text.embed/1":
                let n = (args["texts"] as? [String])?.count ?? 1
                return (["vectors": Array(repeating: [0.5, -0.5], count: n), "dimension": 2, "model": "test"], n)
            case "llm.chat/1":
                let last = ((args["messages"] as? [JSONObject])?.last?.str("content")) ?? ""
                return (["text": "答：\(last)", "model": "test", "usage": ["input_tokens": 3, "output_tokens": 2]], 5)
            default:
                return (["ok": true], 1)
            }
        }
        services.chatStreamOverride = { _, _, onText in
            for piece in ["conversation\n", "今天天气晴朗，", "气温二十度。", "明天也是晴天。"] { onText(piece) }
            return ANetLocalCore.ChatReply(text: "", inputTokens: 1, outputTokens: 1, model: "test")
        }
        (gateway, port) = startGateway()
        pairing = Pairing(gateway: gateway)
        gateway.pairing = pairing
    }

    override class func tearDown() { gateway?.stop() }

    static func startGateway() -> (Gateway, UInt16) {
        for p in UInt16(47_900)..<UInt16(47_990) {
            let g = Gateway(store: store, node: Node(), services: services, port: p, bindHost: "127.0.0.1")
            if (try? g.start()) != nil { return (g, p) }
        }
        fatalError("no free port")
    }

    static func uri(_ offer: Pairing.Offer, port: UInt16 = port, pairing: Pairing = pairing) -> String {
        Pairing.offerURI(offer, gatewayID: pairing.gatewayID,
                         context: .init(service: "Test Mac", host: "", addresses: ["127.0.0.1"], port: port, nodeAID: nodeAID))
    }

    func client(remote: (any RemoteTransport)? = nil, path: PathPreference = .automatic) -> ANetLocalClient {
        ANetLocalClient(store: MemoryCredentialStore(), remote: remote,
                        configuration: .init(path: path, useBonjour: false, probeTimeout: 2, connectTimeout: 3))
    }

    func expectError(_ expected: ANetLocalError, _ body: () async throws -> Void, file: StaticString = #filePath, line: UInt = #line) async {
        do {
            try await body()
            XCTFail("no error, expected \(expected)", file: file, line: line)
        } catch {
            XCTAssertEqual(error as? ANetLocalError, expected, file: file, line: line)
        }
    }

    /// A phone that knows nothing of the Inbox fields of the offer (this
    /// package as of ANet Local 0.2.1) reads the offer as before and pairs
    /// exactly as before; the confirmation's "inbox" is ignored. Meanwhile
    /// the core adds the phone to the Inbox (here an Inbox in memory) as a
    /// pull phone of contract 1.1.
    func testPhoneIgnoresTheInboxFields() async throws {
        let s = Self.self
        let inboxAID = "bafyreiinbox" + String(repeating: "i", count: 48)
        let offer = try s.pairing.makeOffer(kind: "phone", name: "旧版手机", seconds: 120)
        let plain = s.uri(offer)
        let uri = Pairing.offerURI(offer, gatewayID: s.pairing.gatewayID,
                                   context: .init(service: "Test Mac", host: "", addresses: ["127.0.0.1"], port: s.port,
                                                  nodeAID: s.nodeAID, inbox: .init(aid: inboxAID, name: "Test Inbox", contract: "1.1")))
        XCTAssertEqual(uri, plain + "&ia=\(inboxAID)&in=Test%20Inbox&ic=1.1")
        XCTAssertEqual(try PairingOffer(uri: uri), try PairingOffer(uri: plain))

        let lock = NSLock()
        var group: [JSONObject] = []
        let devices = InboxDevices(gateway: s.gateway)
        devices.transport = { method, target, body, _ in
            lock.lock(); defer { lock.unlock() }
            switch (method, target) {
            case ("GET", "/v1/status"):
                return ["aid": inboxAID, "name": "Test Inbox", "version": "0.2.0", "contract": "1.1", "devices": group] as JSONObject
            case ("POST", "/v1/devices"):
                group.removeAll { $0.str("aid") == body?.str("aid") }
                group.append(body ?? [:])
                return body ?? [:]
            case ("POST", "/v1/devices/remove"):
                group.removeAll { $0.str("aid") == body?.str("aid") }
                return ["ok": true] as JSONObject
            default:
                throw ServiceError(404, "not_found")
            }
        }
        s.pairing.inboxMembership = { devices.membership(of: $0) }
        defer { s.pairing.inboxMembership = nil }

        let phoneAID = "bafyreiphoneold" + String(repeating: "o", count: 45)
        let computer = try await client().pair(uri: uri, deviceName: "iPhone", deviceAID: phoneAID)
        XCTAssertEqual(computer.kind, "phone")
        XCTAssertEqual(computer.nodeAID, s.nodeAID)
        XCTAssertEqual(computer.gatewayID, s.pairing.gatewayID)
        XCTAssertEqual(s.gateway.card(forAID: phoneAID), computer.deviceID)
        let joined = lock.withLock { group.first { $0.str("aid") == phoneAID } }
        XCTAssertEqual(joined?.str("kind"), "phone")
        XCTAssertEqual(joined?.str("contract"), "1.1")
        XCTAssertTrue((joined?["features"] as? [String] ?? []).contains("pull"))
        XCTAssertEqual(joined?.str("name"), "旧版手机")

        // Revoked: it leaves the group at the next pass.
        try s.gateway.revoke(computer.deviceID)
        devices.reconcile()
        XCTAssertNil(lock.withLock { group.first { $0.str("aid") == phoneAID } })
    }

    /// Pair with an offer, call, reach a limit, be refused, be revoked.
    func testPairCallLimitRevoke() async throws {
        let s = Self.self
        let offer = try s.pairing.makeOffer(kind: "phone", name: "测试手机", seconds: 120)
        let phone = client()
        let computer = try await phone.pair(uri: s.uri(offer), deviceName: "iPhone", deviceAID: s.phoneAID)
        XCTAssertTrue(computer.deviceID.hasPrefix("PH"))
        XCTAssertEqual(computer.kind, "phone")
        XCTAssertEqual(computer.nodeAID, s.nodeAID)
        XCTAssertEqual(computer.gatewayID, s.pairing.gatewayID)
        let isPaired = await phone.isPaired()
        XCTAssertTrue(isPaired)
        // Recorded as a phone, under the offer's name, with its AID on the allow list.
        XCTAssertEqual(s.gateway.kind(of: computer.deviceID), "phone")
        XCTAssertEqual(s.gateway.card(forAID: s.phoneAID), computer.deviceID)
        XCTAssertTrue(s.gateway.cardAIDs().contains(s.phoneAID))
        let row = s.gateway.cards().first { $0.str("id") == computer.deviceID }
        XCTAssertEqual(row?.str("kind"), "phone")
        XCTAssertEqual(row?.str("name"), "测试手机")
        XCTAssertEqual(s.pairing.offer(offer.id)?.state(), "used")
        // One device per offer.
        await expectError(.offerUsed) { try await self.client().pair(uri: s.uri(offer), deviceAID: "") }

        // Typed calls; usage is recorded under the phone, in the own-devices class ("card").
        let vectors = try await phone.embed(["你好", "再见"])
        XCTAssertEqual(vectors.vectors.count, 2)
        XCTAssertEqual(vectors.dimension, 2)
        let reply = try await phone.chat("几点了")
        XCTAssertEqual(reply.text, "答：几点了")
        XCTAssertEqual(reply.inputTokens, 3)
        let generic = try await phone.call(capability: "memory.recall/1", args: ["query": "x"])
        XCTAssertEqual(generic["ok"]?.boolValue, true)
        let rows = try s.store.query("SELECT caller, caller_kind, ok FROM usage WHERE capability = 'text.embed/1'")
        XCTAssertEqual(rows.last?["caller"] as? String, computer.deviceID)
        XCTAssertEqual(rows.last?["caller_kind"] as? String, "card")

        // A text turn: the answer arrives as sentences, then done.
        var events: [TurnEvent] = []
        for try await e in phone.textTurn("今天天气怎么样", options: TurnOptions(readout: false, session: "t1")) { events.append(e) }
        let sentences = events.compactMap { e -> String? in if case let .sentence(_, text) = e { return text } else { return nil } }
        XCTAssertEqual(events.first, .decision(.conversation))
        XCTAssertEqual(sentences.joined(), "今天天气晴朗，气温二十度。明天也是晴天。")
        guard case let .done(summary)? = events.last else { return XCTFail("no done event") }
        XCTAssertEqual(summary.path, .local)

        // A service that is off is refused with its code.
        try s.services.update("summarize", ["enabled": false])
        await expectError(.notAllowed) { _ = try await phone.summarize("x") }
        try s.services.update("summarize", ["enabled": true])

        // The own-devices limit applies to the phone: one call a minute.
        try s.services.update("embed", ["limits": ["card": ["perCallerPerMinute": 1]]])
        _ = try await phone.embed(["a"])
        do {
            _ = try await phone.embed(["b"])
            XCTFail("no limit")
        } catch let ANetLocalError.rateLimited(retryAfter, limit) {
            XCTAssertGreaterThan(retryAfter, 0)
            XCTAssertLessThanOrEqual(retryAfter, 60)
            XCTAssertEqual(limit, "perCallerPerMinute")
        }
        try s.services.update("embed", ["limits": NSNull()])

        // Revoked on the computer: the phone learns it at its next call, and its AID leaves the allow list.
        try s.gateway.revoke(computer.deviceID)
        XCTAssertFalse(s.gateway.cardAIDs().contains(s.phoneAID))
        await expectError(.revoked) { _ = try await phone.embed(["a"]) }
    }

    /// Wrong secret, expiry and withdrawal of an offer.
    func testOfferRefusals() async throws {
        let s = Self.self
        let offer = try s.pairing.makeOffer(kind: "phone")
        // A wrong secret: refused, and the offer stays usable (until five wrong proofs).
        let secret = Pairing.base64url(offer.secret)
        let wrong = s.uri(offer).replacingOccurrences(of: secret, with: String(repeating: "A", count: secret.count))
        await expectError(.offerRejected) { try await self.client().pair(uri: wrong) }
        XCTAssertEqual(s.pairing.offer(offer.id)?.state(), "open")
        for _ in 0..<4 { await expectError(.offerRejected) { try await self.client().pair(uri: wrong) } }
        await expectError(.offerNotFound) { try await self.client().pair(uri: s.uri(offer)) }

        // Expired: the computer's clock decides.
        let late = try s.pairing.makeOffer(kind: "phone", seconds: 60)
        s.pairing.now = { Date().addingTimeInterval(61) }
        await expectError(.offerExpired) { try await self.client().pair(uri: s.uri(late)) }
        s.pairing.now = Date.init
        XCTAssertEqual(s.pairing.offer(late.id)?.state(at: Date().addingTimeInterval(61)), "expired")

        // Withdrawn.
        let withdrawn = try s.pairing.makeOffer(kind: "phone")
        try s.pairing.withdrawOffer(withdrawn.id)
        await expectError(.offerNotFound) { try await self.client().pair(uri: s.uri(withdrawn)) }

        // An AID that belongs to a card cannot pair as a phone.
        let cardAID = "bafyreicard" + String(repeating: "c", count: 49)
        try s.gateway.adopt("CA11", secret: String(repeating: "ab", count: 32), aid: cardAID)
        let taken = try s.pairing.makeOffer(kind: "phone")
        await expectError(.pairingFailed(code: "card_aid_in_use", status: 409)) {
            try await self.client().pair(uri: s.uri(taken), deviceAID: cardAID)
        }
        try s.gateway.revoke("CA11")
    }

    /// Unpairing on the phone revokes it on the computer.
    func testUnpair() async throws {
        let s = Self.self
        let phone = client()
        let computer = try await phone.pair(uri: s.uri(try s.pairing.makeOffer(kind: "phone")), deviceName: "Phone B")
        XCTAssertEqual(s.gateway.kind(of: computer.deviceID), "phone")
        XCTAssertEqual(s.gateway.cards().first { $0.str("id") == computer.deviceID }?.str("name"), "Phone B")
        try await phone.unpair()
        XCTAssertNil(s.gateway.kind(of: computer.deviceID))
        let paired = await phone.isPaired()
        XCTAssertFalse(paired)
        await expectError(.notPaired) { _ = try await phone.embed(["a"]) }
    }

    /// When the gateway cannot be reached the remote transport answers; a
    /// remote voice turn's events are converted like the local ones.
    func testRemoteFallback() async throws {
        let s = Self.self
        let (g2, p2) = s.startGateway()
        let pairing2 = Pairing(gateway: g2)
        g2.pairing = pairing2
        let remote = FakeRemote()
        let phone = client(remote: remote)
        _ = try await phone.pair(uri: s.uri(try pairing2.makeOffer(kind: "phone"), port: p2, pairing: pairing2), deviceAID: "")
        g2.stop()
        let reply = try await phone.chat("远程")
        XCTAssertEqual(reply.text, "remote answer")
        let calls = await remote.calls
        XCTAssertEqual(calls.first?.0, "llm.chat/1")
        XCTAssertEqual(calls.first?.1, s.nodeAID)
        let reach = await phone.reachability()
        XCTAssertEqual(reach.path, .remote)

        var events: [TurnEvent] = []
        let (audio, feed) = AsyncStream<Data>.makeStream()
        feed.yield(Data(repeating: 0, count: 3200))
        feed.finish()
        for try await e in phone.voiceTurn(audio: .pcm16(audio), options: TurnOptions(readout: true)) { events.append(e) }
        XCTAssertEqual(events.first, .transcript("远程语音"))
        XCTAssertTrue(events.contains(.audioEnd(index: 0)))
        guard case let .done(summary)? = events.last else { return XCTFail("no done") }
        XCTAssertEqual(summary.path, .remote)
        let turn = await remote.calls.last
        XCTAssertEqual(turn?.0, "voice.turn/1")
        XCTAssertEqual(turn?.3, 1600 + 44)   // 1600 samples of µ-law in a WAV file

        // Refusals from the remote path keep their codes.
        await remote.fail(with: ANetLocalError(remoteReason: "grant_expired"))
        await expectError(.grantExpired) { _ = try await phone.chat("x") }
    }
}

/// A remote transport that answers from memory.
actor FakeRemote: RemoteTransport {
    var calls: [(String, String, JSONValue, Int)] = []
    var failure: ANetLocalError?

    func fail(with e: ANetLocalError) { failure = e }

    func invoke(capability: String, on node: String, args: JSONValue, files: [ANetFile], timeout: TimeInterval) async throws -> Data {
        calls.append((capability, node, args, files.first?.data.count ?? 0))
        if let failure { throw failure }
        switch capability {
        case "voice.turn/1":
            let mulaw = Data(repeating: 0xFF, count: 160).base64EncodedString()
            return Data("""
            {"events":[{"t":"asr","text":"远程语音"},{"t":"route","decision":"conversation"},{"t":"sentence","i":0,"text":"好的。"},
            {"t":"audio","i":0,"rate":16000,"fmt":"mulaw","ms":10,"b64":"\(mulaw)"},
            {"t":"done","source":{"kind":"local","name":"Mac","aid":""},"ms":{"asr":1,"first":2,"total":3}}]}
            """.utf8)
        default:
            return Data(#"{"text":"remote answer","model":"remote"}"#.utf8)
        }
    }
}
