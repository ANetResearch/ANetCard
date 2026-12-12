import CryptoKit
import XCTest
@testable import ANetLocalCore

/// The local interface of an ANet Inbox on a Unix socket, as far as ANet
/// Local uses it (GET /v1/status, POST /v1/devices, POST /v1/devices/remove),
/// behaving as ANet Inbox 0.2.0 (contract 1.1) or 0.1.0 (contract 1.0). It
/// lives in a directory of its own under /tmp (socket paths are short) and
/// points ANET_INBOX_DIR there until it is closed.
final class FakeInbox {
    static let aid = "bafyreiinbox" + String(repeating: "i", count: 48)
    static let features10 = ["ask", "result", "status", "read", "context", "voice"]
    static let features11 = features10 + ["task", "question", "multi", "pull"]
    /// ANet Inbox 0.3.1 also knows the card features of firmware 0.6.0.
    static let features031 = features11 + ["quiet", "question.voice"]

    let dir: URL
    var socket: URL { dir.appendingPathComponent("run/inbox.sock") }
    var version: String
    var name = "Studio Mac"
    private var store: [String: JSONObject] = [:]
    private var log: [String] = []
    private var server: HTTPServer?
    private let lock = NSLock()
    private let saved: String?

    init(version: String = "0.2.0") throws {
        self.version = version
        dir = URL(fileURLWithPath: "/tmp").appendingPathComponent("aib-\(UUID().uuidString.prefix(8))")
        try FileManager.default.createDirectory(at: dir.appendingPathComponent("run"), withIntermediateDirectories: true,
                                                attributes: [.posixPermissions: 0o700])
        saved = ProcessInfo.processInfo.environment["ANET_INBOX_DIR"]
        setenv("ANET_INBOX_DIR", dir.path, 1)
    }

    func start() throws {
        let s = HTTPServer(address: .unix(path: socket.path)) { [weak self] req, w in self?.handle(req, w) }
        try s.start()
        server = s
    }

    func stop() {
        server?.stop()
        server = nil
    }

    /// Stops, gives ANET_INBOX_DIR back and removes the directory.
    func close() {
        stop()
        if let saved { setenv("ANET_INBOX_DIR", saved, 1) } else { unsetenv("ANET_INBOX_DIR") }
        try? FileManager.default.removeItem(at: dir)
    }

    var devices: [String: JSONObject] { lock.lock(); defer { lock.unlock() }; return store }
    /// "METHOD /path" of every call so far.
    var calls: [String] { lock.lock(); defer { lock.unlock() }; return log }
    var writes: [String] { calls.filter { $0.hasPrefix("POST") } }

    /// A device added by other means (the command line), or changed there.
    func put(_ device: JSONObject) {
        lock.lock(); defer { lock.unlock() }
        _ = add(device)
    }

    func set(_ aid: String, _ key: String, _ value: Any) {
        lock.lock(); defer { lock.unlock() }
        store[aid]?[key] = value
    }

    func drop(_ aid: String) {
        lock.lock(); defer { lock.unlock() }
        store[aid] = nil
    }

    /// What a device's own hello does: contract, features, name; the
    /// highest risk only lowered.
    func hello(_ aid: String, features: [String], maxRisk: Int, name: String) {
        lock.lock(); defer { lock.unlock() }
        guard var d = store[aid] else { return }
        d["contract"] = "1.1"
        d["features"] = features.filter { Self.features11.contains($0) }
        let risk = min(d.int("max_risk") ?? 0, maxRisk)
        var limits = d.obj("limits") ?? [:]
        limits["max_risk"] = risk
        d["limits"] = limits
        d["max_risk"] = risk
        d["name"] = name
        d["hello_at"] = 1_800_000_000
        store[aid] = d
    }

    static func defaults(_ kind: String) -> JSONObject {
        kind == "card"
            ? ["text": 191, "summary": 120, "options": 3, "option_bytes": 18, "detail": 0, "voice": 262144, "max_risk": 1]
            : ["text": 16000, "summary": 16000, "options": 8, "option_bytes": 64, "detail": 4096, "voice": 2097152, "max_risk": 2]
    }

    private func handle(_ req: HTTPServer.Request, _ w: ResponseWriter) {
        lock.lock(); defer { lock.unlock() }
        log.append("\(req.method) \(req.path)")
        let body = JSON.object(req.body) ?? [:]
        switch (req.method, req.path) {
        case ("GET", "/v1/status"):
            var s: JSONObject = ["aid": Self.aid, "name": name, "version": version, "config_writer": false, "node_up": true,
                                 "devices": store.values.sorted { ($0.str("aid") ?? "") < ($1.str("aid") ?? "") },
                                 "pending": NSNull(), "outbox": [String: Int]()]
            if version != "0.1.0" {
                s["contract"] = "1.1"
                s["features"] = ["ask", "result", "status", "read", "voice", "task", "question", "multi", "pull"]
            }
            w.json(200, s)
        case ("POST", "/v1/devices"):
            let (code, value) = add(body)
            w.json(code, value)
        case ("POST", "/v1/devices/remove"):
            guard let aid = body.str("aid"), store[aid] != nil else {
                w.json(422, ["error": "unknown_device", "message": "no device"])
                return
            }
            store[aid] = nil
            w.json(200, ["ok": true])
        default:
            w.json(404, ["error": "not_found", "message": req.path])
        }
    }

    /// As the Inbox's AddDevice: checks, default limits per kind, known
    /// features only, the contract version (0.2.0), an upsert.
    private func add(_ d: JSONObject) -> (Int, JSONObject) {
        guard let aid = d.str("aid"), aid.hasPrefix("b"), (40...72).contains(aid.count), aid != Self.aid else {
            return (422, ["error": "bad_device", "message": "not an AID"])
        }
        let kind = d.str("kind") ?? ""
        guard ["card", "phone", "desktop", "registrar"].contains(kind) else { return (422, ["error": "bad_device", "message": kind]) }
        let def = Self.defaults(kind)
        var limits = def
        if let l = d.obj("limits"), (l.int("text") ?? 0) > 0 {
            limits = l
            limits["text"] = min(l.int("text") ?? 0, def.int("text") ?? 0)
            limits["max_risk"] = min(l.int("max_risk") ?? 0, def.int("max_risk") ?? 0)
        }
        let known = version == "0.1.0" ? Self.features10 : version.compare("0.3.1", options: .numeric) != .orderedAscending ? Self.features031 : Self.features11
        var features: [String] = []
        for f in d["features"] as? [String] ?? [] where known.contains(f) && !features.contains(f) { features.append(f) }
        var name = (d.str("name") ?? "").trimmingCharacters(in: .whitespaces)
        if name.isEmpty { name = "\(kind) \(aid.suffix(4))" }
        var dev: JSONObject = ["aid": aid, "kind": kind, "name": name, "features": features, "limits": limits,
                               "max_risk": limits["max_risk"] ?? 0, "added": store[aid]?["added"] ?? 1_800_000_000, "via": "local",
                               "allowed_by_us": false]
        if version != "0.1.0", let c = d.str("contract"), c.hasPrefix("1.") { dev["contract"] = c }
        store[aid] = dev
        return (200, dev)
    }
}

final class InboxDevicesTests: XCTestCase {
    override class func setUp() { _ = TestEnv.root }

    let cardAID = "bafyreicard" + String(repeating: "c", count: 49)
    let card2AID = "bafyreicardtwo" + String(repeating: "d", count: 46)
    let phoneAID = "bafyreiphone" + String(repeating: "p", count: 48)
    var fake: FakeInbox?
    var lines: [String] = []

    override func tearDown() {
        fake?.close()
        fake = nil
        lines = []
    }

    func startFake(_ version: String = "0.2.0") throws -> FakeInbox {
        let f = try FakeInbox(version: version)
        try f.start()
        fake = f
        return f
    }

    func makeGateway() throws -> Gateway {
        let store = try TestEnv.store()
        return Gateway(store: store, node: Node(), services: makeServices(store), port: 1)
    }

    func makeDevices(_ gateway: Gateway) -> InboxDevices {
        let d = InboxDevices(gateway: gateway)
        d.log = { [weak self] in self?.lines.append($0) }
        return d
    }

    /// A card with an AID, a card without one, a phone.
    func pairThree(_ gw: Gateway) throws {
        try gw.adopt("AA74", secret: randomHex(32), aid: cardAID)
        try gw.adopt("B008", secret: randomHex(32))
        try gw.adopt("PH12AB34", secret: randomHex(32), aid: phoneAID, kind: "phone", name: "Work iPhone")
    }

    func agentContacts(_ gw: Gateway, _ card: String) -> [JSONObject] {
        gw.states.summary(card).contacts.filter { $0.str("aid") == FakeInbox.aid }
    }

    // MARK: pairing and revocation

    func testPairingAddsCardsAndPhones() throws {
        let inbox = try startFake()
        let gw = try makeGateway()
        try pairThree(gw)
        let devices = makeDevices(gw)
        let result = devices.reconcile()
        XCTAssertEqual(result.str("state"), "ok", "\(result)")
        XCTAssertEqual(result.obj("inbox")?.str("aid"), FakeInbox.aid)
        XCTAssertEqual(result.obj("inbox")?.str("contract"), "1.1")
        XCTAssertEqual(result.bool("enabled"), true)

        // The card: contract 1.0, the features of its firmware, the card's limits.
        let card = try XCTUnwrap(inbox.devices[cardAID])
        XCTAssertEqual(card.str("kind"), "card")
        XCTAssertEqual(card.str("contract"), "1.0")
        XCTAssertEqual(card["features"] as? [String], ["ask"])
        XCTAssertEqual(card.str("name"), "ANet Card AA74")
        XCTAssertEqual(card.int("max_risk"), 1)
        // The phone: a pull device of contract 1.1, under its name here.
        let phone = try XCTUnwrap(inbox.devices[phoneAID])
        XCTAssertEqual(phone.str("kind"), "phone")
        XCTAssertEqual(phone.str("contract"), "1.1")
        XCTAssertEqual(phone["features"] as? [String], ["ask", "result", "status", "task", "question", "multi", "pull"])
        XCTAssertEqual(phone.str("name"), "Work iPhone")
        // A card without an AID cannot join.
        XCTAssertEqual(inbox.devices.count, 2)
        let listed = result["devices"] as? [JSONObject] ?? []
        XCTAssertEqual(listed.map { $0.str("id") ?? "" }, ["AA74", "PH12AB34"])
        XCTAssertTrue(listed.allSatisfy { $0.bool("member") == true && $0.bool("managed") == true })
        XCTAssertEqual(result.obj("changes")?.int("added"), 2)

        // The card received the Inbox as a contact marked "agent"; the phone has no state document.
        let contact = try XCTUnwrap(agentContacts(gw, "AA74").first)
        XCTAssertEqual(contact.str("role"), "agent")
        XCTAssertEqual(contact.str("name"), "Studio Mac")
        XCTAssertTrue(agentContacts(gw, "B008").isEmpty)

        // A second pass changes nothing.
        let writes = inbox.writes.count
        let again = devices.reconcile()
        XCTAssertEqual(again.str("state"), "ok")
        XCTAssertEqual(inbox.writes.count, writes)
        XCTAssertEqual(again.obj("changes")?.int("added"), 0)
        XCTAssertEqual(agentContacts(gw, "AA74").count, 1)
        // A card that reports its AID later joins at the next pass.
        try gw.setAID("B008", card2AID)
        devices.reconcile()
        XCTAssertEqual(inbox.devices[card2AID]?.str("kind"), "card")
    }

    // MARK: card features

    func testCardFirmwareDeclaresItsFeatures() throws {
        let inbox = try startFake("0.3.1")
        let gw = try makeGateway()
        try gw.adopt("AA74", secret: randomHex(32), aid: cardAID)
        let devices = makeDevices(gw)
        devices.reconcile()
        // A card that declared nothing has the features of firmware 0.5.
        XCTAssertEqual(inbox.devices[cardAID]?["features"] as? [String], ["ask"])
        // Firmware 0.6.0 declares its features in its state document.
        try gw.setInboxDeclaration("AA74", ["contract": "1.0", "features": ["ask", "quiet", "question.voice", "quiet"]])
        let result = devices.reconcile()
        XCTAssertEqual(result.obj("changes")?.int("updated"), 1)
        XCTAssertEqual(inbox.devices[cardAID]?["features"] as? [String], ["ask", "quiet", "question.voice"])
        XCTAssertEqual(inbox.devices[cardAID]?.str("contract"), "1.0")
        let writes = inbox.writes.count
        devices.reconcile()
        XCTAssertEqual(inbox.writes.count, writes, "an unchanged declaration is not sent again")
        // A new pairing of the same card is added with its declaration.
        inbox.drop(cardAID)
        devices.reconcile()
        XCTAssertEqual(inbox.devices[cardAID]?["features"] as? [String], ["ask", "quiet", "question.voice"])
        // Malformed declarations are refused and change nothing.
        XCTAssertThrowsError(try gw.setInboxDeclaration("AA74", ["contract": "2.0", "features": ["ask"]]))
        XCTAssertThrowsError(try gw.setInboxDeclaration("AA74", ["contract": "1.0", "features": ["Ask!"]]))
        XCTAssertThrowsError(try gw.setInboxDeclaration("AA74", ["contract": "1.0"]))
        XCTAssertEqual(devices.pairedDevices().first?.features, ["ask", "quiet", "question.voice"])
    }

    func testOlderInboxKeepsFewerFeaturesWithoutRepeating() throws {
        let inbox = try startFake("0.3.0")
        let gw = try makeGateway()
        try gw.adopt("AA74", secret: randomHex(32), aid: cardAID)
        try gw.setInboxDeclaration("AA74", ["contract": "1.0", "features": ["ask", "quiet", "question.voice"]])
        let devices = makeDevices(gw)
        devices.reconcile()
        // ANet Inbox 0.3.0 keeps only the features it knows.
        XCTAssertEqual(inbox.devices[cardAID]?["features"] as? [String], ["ask"])
        let writes = inbox.writes.count
        devices.reconcile()
        devices.reconcile()
        XCTAssertEqual(inbox.writes.count, writes, "what an older Inbox kept of a declaration is not declared again")
        // Changed in the Inbox by other means: declared again.
        inbox.set(cardAID, "features", [String]())
        devices.reconcile()
        XCTAssertEqual(inbox.devices[cardAID]?["features"] as? [String], ["ask"])
    }

    func testRevokeRemovesOnlyOwnDevices() throws {
        let inbox = try startFake()
        let gw = try makeGateway()
        try pairThree(gw)
        // The owner added this card to the Inbox on the command line before it paired here.
        inbox.put(["aid": card2AID, "kind": "card", "name": "Kitchen card", "features": ["ask", "result"]])
        try gw.adopt("CC01", secret: randomHex(32), aid: card2AID)
        let devices = makeDevices(gw)
        var result = devices.reconcile()
        XCTAssertEqual(result.str("state"), "ok")
        let foreign = (result["devices"] as? [JSONObject] ?? []).first { $0.str("id") == "CC01" }
        XCTAssertEqual(foreign?.bool("member"), true)
        XCTAssertEqual(foreign?.bool("managed"), false)
        XCTAssertEqual(inbox.devices[card2AID]?.str("name"), "Kitchen card")
        XCTAssertEqual(inbox.devices[card2AID]?["features"] as? [String], ["ask", "result"])
        XCTAssertTrue(agentContacts(gw, "CC01").isEmpty)

        // Revoked here: ANet Local's own devices leave the group, the owner's stays.
        try gw.revoke("AA74")
        try gw.revoke("CC01")
        result = devices.reconcile()
        XCTAssertEqual(result.str("state"), "ok")
        XCTAssertNil(inbox.devices[cardAID])
        XCTAssertNotNil(inbox.devices[card2AID])
        XCTAssertEqual(result.obj("changes")?.int("removed"), 1)
        XCTAssertNil(devices.loadManaged()[cardAID])

        // A device already gone from the Inbox is simply forgotten.
        inbox.drop(phoneAID)
        try gw.revoke("PH12AB34")
        let removals = inbox.calls.filter { $0 == "POST /v1/devices/remove" }.count
        result = devices.reconcile()
        XCTAssertEqual(result.str("state"), "ok")
        XCTAssertTrue(devices.loadManaged().isEmpty)
        XCTAssertEqual(inbox.calls.filter { $0 == "POST /v1/devices/remove" }.count, removals)
    }

    func testRenameKeepsWhatThePhoneDeclared() throws {
        let inbox = try startFake()
        let gw = try makeGateway()
        try pairThree(gw)
        let devices = makeDevices(gw)
        devices.reconcile()

        // The phone declares itself with hello: fewer features, a lower risk, its own name.
        inbox.hello(phoneAID, features: ["ask", "result", "task", "pull"], maxRisk: 1, name: "Lin's iPhone")
        let writes = inbox.writes.count
        devices.reconcile()
        XCTAssertEqual(inbox.writes.count, writes, "nothing changed here, so nothing is written")
        XCTAssertEqual(inbox.devices[phoneAID]?.str("name"), "Lin's iPhone")

        // Renamed here: the new name, the phone's declaration and risk kept.
        try gw.store.query("UPDATE cards SET name = ? WHERE id = ?", ["Phone of Lin", "PH12AB34"])
        var result = devices.reconcile()
        XCTAssertEqual(result.obj("changes")?.int("updated"), 1)
        let phone = try XCTUnwrap(inbox.devices[phoneAID])
        XCTAssertEqual(phone.str("name"), "Phone of Lin")
        XCTAssertEqual(phone["features"] as? [String], ["ask", "result", "task", "pull"])
        XCTAssertEqual(phone.str("contract"), "1.1")
        XCTAssertEqual(phone.int("max_risk"), 1)

        // A card's features follow its firmware: a change made elsewhere is
        // declared again; a lowered risk stays lowered.
        inbox.set(cardAID, "features", ["ask", "status"])
        inbox.set(cardAID, "max_risk", 0)
        result = devices.reconcile()
        XCTAssertEqual(result.obj("changes")?.int("updated"), 1)
        XCTAssertEqual(inbox.devices[cardAID]?["features"] as? [String], ["ask"])
        XCTAssertEqual(inbox.devices[cardAID]?.str("contract"), "1.0")
        XCTAssertEqual(inbox.devices[cardAID]?.int("max_risk"), 0)
        try gw.store.query("UPDATE cards SET name = ? WHERE id = ?", ["Desk card", "AA74"])
        devices.reconcile()
        XCTAssertEqual(inbox.devices[cardAID]?.str("name"), "Desk card")
        XCTAssertEqual(inbox.devices[cardAID]?.int("max_risk"), 0)
        // Long names are cut to 32 bytes as the Inbox would cut them.
        try gw.store.query("UPDATE cards SET name = ? WHERE id = ?", [String(repeating: "名", count: 20), "AA74"])
        devices.reconcile()
        let name = inbox.devices[cardAID]?.str("name") ?? ""
        XCTAssertLessThanOrEqual(name.utf8.count, 32)
        XCTAssertTrue(name.hasSuffix("…"))
    }

    // MARK: start, absence, version

    /// What a start does: devices paired or revoked while the Inbox (or ANet
    /// Local) was not running are caught up in one pass; problems are
    /// logged once.
    func testStartReconcilesWhileAwayAndLogsOnce() throws {
        let gw = try makeGateway()
        try pairThree(gw)
        let inbox = try FakeInbox()   // its directory, no socket yet
        fake = inbox
        let devices = makeDevices(gw)
        let started = Date()
        for _ in 0..<3 { XCTAssertEqual(devices.reconcile().str("state"), "not_installed") }
        XCTAssertNil(devices.membership(of: phoneAID))
        XCTAssertNil(devices.offerInbox())
        XCTAssertLessThan(Date().timeIntervalSince(started), 1, "an absent Inbox costs no time")
        XCTAssertEqual(lines.filter { $0.contains("no ANet Inbox") }.count, 1, "\(lines)")

        // A socket file nobody listens on: not running.
        FileManager.default.createFile(atPath: inbox.socket.path, contents: Data())
        for _ in 0..<2 { XCTAssertEqual(devices.reconcile().str("state"), "not_running") }
        XCTAssertEqual(lines.filter { $0.contains("not running") }.count, 1, "\(lines)")
        try FileManager.default.removeItem(at: inbox.socket)

        // The Inbox comes up; a restarted ANet Local catches up at once.
        try inbox.start()
        let restarted = makeDevices(gw)
        XCTAssertEqual(restarted.reconcile().str("state"), "ok")
        XCTAssertEqual(Set(inbox.devices.keys), [cardAID, phoneAID])

        // Revoked while the Inbox was stopped: removed when it is back.
        inbox.stop()
        try gw.revoke("AA74")
        XCTAssertEqual(restarted.reconcile().str("state"), "not_installed")
        XCTAssertNotNil(inbox.devices[cardAID])
        try inbox.start()
        XCTAssertEqual(makeDevices(gw).reconcile().str("state"), "ok")
        XCTAssertNil(inbox.devices[cardAID])
        XCTAssertNotNil(inbox.devices[phoneAID])
    }

    func testInboxOfContract10IsLeftAlone() throws {
        let inbox = try startFake("0.1.0")
        let gw = try makeGateway()
        try pairThree(gw)
        let devices = makeDevices(gw)
        for _ in 0..<2 {
            let result = devices.reconcile()
            XCTAssertEqual(result.str("state"), "inbox_too_old")
            XCTAssertEqual(result.str("detail"), "0.1.0")
        }
        XCTAssertTrue(inbox.writes.isEmpty)
        XCTAssertTrue(inbox.devices.isEmpty)
        XCTAssertNil(devices.offerInbox())
        XCTAssertNil(devices.membership(of: phoneAID))
        XCTAssertEqual(lines.filter { $0.contains("predates contract 1.1") }.count, 1, "\(lines)")
        XCTAssertTrue(agentContacts(gw, "AA74").isEmpty)

        // Updated to 0.2.0: the next pass adds the devices.
        inbox.version = "0.2.0"
        XCTAssertEqual(devices.reconcile().str("state"), "ok")
        XCTAssertEqual(inbox.devices.count, 2)
        XCTAssertEqual(lines.filter { $0.contains("in step") }.count, 1)
    }

    func testSwitchOffRemovesOwnDevicesOnly() throws {
        let inbox = try startFake()
        let gw = try makeGateway()
        try pairThree(gw)
        inbox.put(["aid": card2AID, "kind": "card", "name": "Kitchen card", "features": ["ask"]])
        try gw.adopt("CC01", secret: randomHex(32), aid: card2AID)
        let devices = makeDevices(gw)
        devices.reconcile()
        XCTAssertEqual(inbox.devices.count, 3)

        gw.store.setSetting("inbox.pairedDevices", false)
        let off = devices.reconcile()
        XCTAssertEqual(off.str("state"), "off")
        XCTAssertEqual(off.bool("enabled"), false)
        XCTAssertEqual(Set(inbox.devices.keys), [card2AID])
        XCTAssertNil(devices.offerInbox())
        XCTAssertNil(devices.membership(of: phoneAID))

        gw.store.setSetting("inbox.pairedDevices", true)
        XCTAssertEqual(devices.reconcile().str("state"), "ok")
        XCTAssertEqual(inbox.devices.count, 3)
        XCTAssertEqual(agentContacts(gw, "AA74").count, 1)
    }

    func testRefusalIsReportedAndRetried() throws {
        let inbox = try startFake()
        let gw = try makeGateway()
        // An AID the Inbox refuses (too long for it).
        let long = "bafyrei" + String(repeating: "z", count: 80)
        try gw.adopt("ZZ01", secret: randomHex(32), aid: long)
        try gw.adopt("AA74", secret: randomHex(32), aid: cardAID)
        let devices = makeDevices(gw)
        let result = devices.reconcile()
        XCTAssertEqual(result.str("state"), "error")
        XCTAssertEqual(result.str("detail"), "bad_device")
        XCTAssertNotNil(inbox.devices[cardAID], "one refusal does not stop the others")
        let refused = (result["devices"] as? [JSONObject] ?? []).first { $0.str("id") == "ZZ01" }
        XCTAssertEqual(refused?.bool("member"), false)
        // Revoked: no longer tried, and nothing to remove.
        try gw.revoke("ZZ01")
        XCTAssertEqual(devices.reconcile().str("state"), "ok")
        XCTAssertNil(devices.loadManaged()[long])
    }

    // MARK: the pairing offer

    func testOfferNamesTheInboxOnlyWhenItCanTakeThePhone() throws {
        let gw = try makeGateway()
        let pairing = Pairing(gateway: gw)
        let offer = try pairing.makeOffer(kind: "phone", name: "Lin's iPhone")
        let base = Pairing.OfferContext(service: "Studio Mac", host: "Studio.local", addresses: ["192.168.1.20"], port: 47300, nodeAID: aidA)
        var with = base
        with.inbox = Pairing.OfferInbox(aid: FakeInbox.aid, name: "林的 Mac", contract: "1.1")

        // Without an Inbox: exactly as before.
        let plain = pairing.offerView(offer, context: base)
        let plainURI = try XCTUnwrap(plain.str("uri"))
        XCTAssertTrue(plainURI.hasSuffix("&aid=\(aidA)&e=\(Int(offer.expires.timeIntervalSince1970))"))
        XCTAssertFalse(plainURI.contains("&ia="))
        XCTAssertTrue(plain["inbox"] is NSNull)

        // With one: the same text, then ia, in and ic.
        let view = pairing.offerView(offer, context: with)
        let uri = try XCTUnwrap(view.str("uri"))
        XCTAssertEqual(uri, plainURI + "&ia=\(FakeInbox.aid)&in=%E6%9E%97%E7%9A%84%20Mac&ic=1.1")
        XCTAssertEqual(view.obj("inbox")?.str("aid"), FakeInbox.aid)
        XCTAssertEqual(view.obj("inbox")?.str("name"), "林的 Mac")
        XCTAssertEqual(view.obj("inbox")?.str("contract"), "1.1")
        let modules = try XCTUnwrap(QRCode.modules(uri))
        XCTAssertEqual(PhonePairingTests.decodeQR(modules), uri)
        // The fields read back as a phone reads the query.
        let items = URLComponents(string: uri)?.queryItems ?? []
        XCTAssertEqual(items.first { $0.name == "ia" }?.value, FakeInbox.aid)
        XCTAssertEqual(items.first { $0.name == "in" }?.value, "林的 Mac")
        XCTAssertEqual(items.first { $0.name == "ic" }?.value, "1.1")
        XCTAssertEqual(items.first { $0.name == "v" }?.value, "1")

        // What the core puts in: the Inbox of contract 1.1 with the switch on.
        let inbox = try startFake()
        let devices = makeDevices(gw)
        XCTAssertEqual(devices.offerInbox(), Pairing.OfferInbox(aid: FakeInbox.aid, name: "Studio Mac", contract: "1.1"))
        XCTAssertTrue(inbox.writes.isEmpty, "naming the Inbox changes nothing")
    }

    /// POST /api/devices/pair-offer through the engine's interface names the Inbox.
    func testPairOfferRouteNamesTheInbox() throws {
        _ = try startFake()
        let api = try APIShapeTests.api ?? API(engine: Engine())
        let (status, value, _) = api.respond(method: "POST", path: "/api/devices/pair-offer", query: [:],
                                             body: JSON.data(["kind": "phone", "seconds": 60]))
        XCTAssertEqual(status, 200)
        let offer = try XCTUnwrap((value as? JSONObject)?.obj("offer"))
        XCTAssertEqual(offer.obj("inbox")?.str("aid"), FakeInbox.aid)
        XCTAssertTrue(offer.str("uri")?.contains("&ia=\(FakeInbox.aid)&in=Studio%20Mac&ic=1.1") ?? false)
        let (_, view, _) = api.respond(method: "GET", path: "/api/inbox/devices", query: [:], body: Data())
        XCTAssertNotNil((view as? JSONObject)?.str("state"))
        let (_, settings, _) = api.respond(method: "GET", path: "/api/settings", query: [:], body: Data())
        XCTAssertEqual((settings as? JSONObject)?.bool("inbox.pairedDevices"), true)
        let (bad, _, _) = api.respond(method: "POST", path: "/api/settings", query: [:], body: JSON.data(["inbox.pairedDevices": "yes"]))
        XCTAssertEqual(bad, 400)
    }

    // MARK: the phone's handshake

    /// A phone pairs as ANetHi does (hello and confirm on the gateway): the
    /// answer says it is in the Inbox's group, and it is, as a pull phone of
    /// contract 1.1. Without an Inbox, or without an AID, pairing is as before.
    func testPhonePairingJoinsTheInbox() throws {
        let inbox = try startFake()
        let store = try TestEnv.store()
        var gateway: Gateway?
        var port: UInt16 = 0
        for p in UInt16(47_820)..<UInt16(47_890) {
            let g = Gateway(store: store, node: Node(), services: makeServices(store), port: p, bindHost: "127.0.0.1")
            if (try? g.start()) != nil { gateway = g; port = p; break }
        }
        let gw = try XCTUnwrap(gateway)
        defer { gw.stop() }
        let pairing = Pairing(gateway: gw)
        gw.pairing = pairing
        let devices = makeDevices(gw)
        pairing.inboxMembership = { devices.membership(of: $0) }

        func pair(aid: String) throws -> JSONObject {
            let offer = try pairing.makeOffer(kind: "phone", name: "Lin's iPhone")
            let key = Curve25519.KeyAgreement.PrivateKey()
            let pub = key.publicKey.rawRepresentation.hex
            let proof = Pairing.offerProof(secret: offer.secret, offer: offer.id, devicePub: pub, aid: aid)
            var hello: JSONObject = ["kind": "phone", "offer": offer.id, "pub": pub, "offer_proof": proof]
            if !aid.isEmpty { hello["card_aid"] = aid }
            let (s1, d1) = try LoopbackHTTP.fetch(port: port, method: "POST", target: "/v1/pair/hello",
                                                  headers: ["Content-Type": "application/json"], body: JSON.data(hello), timeout: 10)
            XCTAssertEqual(s1, 200)
            let answer = try XCTUnwrap(JSON.object(d1))
            let session = try XCTUnwrap(answer.str("session"))
            let macKey = try XCTUnwrap(answer.str("pub").flatMap { Data(hex: $0) })
            let shared = try key.sharedSecretFromKeyAgreement(with: Curve25519.KeyAgreement.PublicKey(rawRepresentation: macKey))
            let secret = Pairing.secret(cardKey: key.publicKey.rawRepresentation, macKey: macKey, shared: shared)
            let confirmProof = Data(HMAC<SHA256>.authenticationCode(for: Data("ANET-PAIR-CONFIRM-V1\n\(session)".utf8),
                                                                    using: SymmetricKey(data: secret))).hex
            let (s2, d2) = try LoopbackHTTP.fetch(port: port, method: "POST", target: "/v1/pair/confirm",
                                                  headers: ["Content-Type": "application/json"],
                                                  body: JSON.data(["session": session, "proof": confirmProof]), timeout: 10)
            XCTAssertEqual(s2, 200)
            return try XCTUnwrap(JSON.object(d2))
        }

        let done = try pair(aid: phoneAID)
        XCTAssertEqual(done.bool("ok"), true)
        XCTAssertEqual(done.str("kind"), "phone")
        let joined = try XCTUnwrap(done.obj("inbox"))
        XCTAssertEqual(joined.str("aid"), FakeInbox.aid)
        XCTAssertEqual(joined.str("name"), "Studio Mac")
        XCTAssertEqual(joined.str("contract"), "1.1")
        XCTAssertEqual(joined.bool("member"), true)
        let phone = try XCTUnwrap(inbox.devices[phoneAID])
        XCTAssertEqual(phone.str("kind"), "phone")
        XCTAssertEqual(phone.str("contract"), "1.1")
        XCTAssertTrue((phone["features"] as? [String] ?? []).contains("pull"))
        XCTAssertEqual(phone.str("name"), "Lin's iPhone")

        // A phone that gives no AID cannot join: member false, pairing done.
        let anonymous = try pair(aid: "")
        XCTAssertEqual(anonymous.bool("ok"), true)
        XCTAssertEqual(anonymous.obj("inbox")?.bool("member"), false)

        // No Inbox: the answer is the one of 0.3.1, at once.
        inbox.stop()
        let started = Date()
        let alone = try pair(aid: "bafyreiphonetwo" + String(repeating: "q", count: 45))
        XCTAssertEqual(alone.bool("ok"), true)
        XCTAssertNil(alone["inbox"])
        XCTAssertLessThan(Date().timeIntervalSince(started), 2)
    }

    // MARK: helpers

    func testContractComparisonAndClip() {
        XCTAssertTrue(InboxDevices.atLeast("1.1", "1.1"))
        XCTAssertTrue(InboxDevices.atLeast("1.2", "1.1"))
        XCTAssertTrue(InboxDevices.atLeast("2.0", "1.1"))
        XCTAssertFalse(InboxDevices.atLeast("", "1.1"))
        XCTAssertFalse(InboxDevices.atLeast("1.0", "1.1"))
        XCTAssertEqual(InboxDevices.clip("Short", 32), "Short")
        XCTAssertEqual(InboxDevices.clip(String(repeating: "a", count: 40), 32), String(repeating: "a", count: 29) + "…")
        XCTAssertLessThanOrEqual(InboxDevices.clip(String(repeating: "名", count: 20), 32).utf8.count, 32)
    }
}
