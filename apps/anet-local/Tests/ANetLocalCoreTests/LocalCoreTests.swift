import CoreImage
import CryptoKit
import XCTest
@testable import ANetLocalCore

/// Keeps the tests away from the user's data: a temporary data directory,
/// run directory, anet data directory and Inbox directory (no Inbox), no
/// anet command, secrets in a file.
enum TestEnv {
    static let root: URL = {
        let dir = URL(fileURLWithPath: NSTemporaryDirectory()).appendingPathComponent("alt-\(UUID().uuidString.prefix(8))")
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        setenv("ANETLOCAL_HOME", dir.appendingPathComponent("support").path, 1)
        setenv("ANETLOCAL_RUN", dir.appendingPathComponent("run").path, 1)
        setenv("ANET_DATA_DIR", dir.appendingPathComponent("anet").path, 1)
        setenv("ANET_INBOX_DIR", dir.appendingPathComponent("inbox").path, 1)
        setenv("ANETLOCAL_ANET", dir.appendingPathComponent("no-anet").path, 1)
        setenv("ANETLOCAL_SECRETS_FILE", dir.appendingPathComponent("secrets.json").path, 1)
        return dir
    }()

    static func store() throws -> Store {
        _ = root
        return try Store(path: root.appendingPathComponent("db-\(UUID().uuidString.prefix(8)).sqlite"))
    }
}

/// A clock the tests move.
final class TestClock {
    var t: Double = 1_800_000_000
    func now() -> Date { Date(timeIntervalSince1970: t) }
}

let aidA = "bafyreia" + String(repeating: "a", count: 52)
let aidB = "bafyreib" + String(repeating: "b", count: 52)
let aidC = "bafyreic" + String(repeating: "c", count: 52)

/// Services whose engines answer at once (or as the test says).
func makeServices(_ store: Store, limiter: RateLimiter = RateLimiter()) -> Services {
    let s = Services(store: store, node: Node(), limiter: limiter)
    s.runOverride = { _, _, _, _, _ in (["ok": true], 1) }
    return s
}

func call(_ s: Services, _ caller: Caller, cap: String = "text.embed/1") async -> ServiceError? {
    do {
        _ = try await s.call(cap, args: ["text": "x"], files: [], caller: caller)
        return nil
    } catch let e as ServiceError {
        return e
    } catch {
        return ServiceError(0, "unexpected", "\(error)")
    }
}

final class LimiterTests: XCTestCase {
    override class func setUp() { _ = TestEnv.root }

    func testMinuteWindows() throws {
        let clock = TestClock()
        let limiter = RateLimiter(now: clock.now)
        let limits = LimitSet(perCallerPerMinute: 2, totalPerMinute: 3)
        func take(_ caller: String) throws -> RateLimiter.Ticket {
            try limiter.acquire(service: "embed", kind: .peer, caller: caller, limits: limits) { [] }
        }
        var held: [RateLimiter.Ticket] = []
        held.append(try take("a"))
        clock.t += 10
        held.append(try take("a"))
        XCTAssertThrowsError(try take("a")) { e in
            let r = e as! RateLimiter.Refusal
            XCTAssertEqual(r.limit, "perCallerPerMinute")
            XCTAssertEqual(r.retryAfter, 50)   // the first call leaves the window 60 s after it began
        }
        held.append(try take("b"))
        XCTAssertThrowsError(try take("c")) { e in
            XCTAssertEqual((e as! RateLimiter.Refusal).limit, "totalPerMinute")
        }
        clock.t += 51
        held.append(try take("a"))   // the first call has left the window
        held.forEach { $0.done() }
        XCTAssertEqual(limiter.inProgress(service: "embed", kind: .peer), 0)
    }

    func testConcurrencyIsReleasedOnEveryExit() async throws {
        let store = try TestEnv.store()
        let s = makeServices(store)
        try s.update("embed", ["scope": "public", "limits": ["peer": ["concurrent": 1, "perCallerPerMinute": 0, "totalPerMinute": 0]]])
        let peer = Caller(id: aidA, kind: .peer)

        // An engine error.
        s.runOverride = { _, _, _, _, _ in throw ServiceError(503, "engine_unavailable") }
        let failed = await call(s, peer)
        XCTAssertEqual(failed?.code, "engine_unavailable")
        XCTAssertEqual(s.limiter.inProgress(service: "embed", kind: .peer), 0)

        // A call that is cancelled while it runs; another caller is held back meanwhile.
        let started = expectation(description: "engine started")
        s.runOverride = { _, _, _, _, _ in
            started.fulfill()
            try await Task.sleep(nanoseconds: 30_000_000_000)
            return ([:], 0)
        }
        let task = Task { await call(s, peer) }
        await fulfillment(of: [started], timeout: 5)
        XCTAssertEqual(s.limiter.inProgress(service: "embed", kind: .peer), 1)
        s.runOverride = { _, _, _, _, _ in (["ok": true], 1) }
        let busy = await call(s, Caller(id: aidB, kind: .peer))
        XCTAssertEqual(busy?.status, 429)
        XCTAssertEqual(busy?.fields["limit"] as? String, "concurrent")
        task.cancel()
        let cancelled = await task.value
        XCTAssertEqual(cancelled?.code, "cancelled")
        XCTAssertEqual(s.limiter.inProgress(service: "embed", kind: .peer), 0)

        // A ticket that is dropped without done() frees its place too.
        do {
            _ = try s.limiter.acquire(service: "embed", kind: .peer, caller: aidC, limits: LimitSet(concurrent: 1)) { [] }
        }
        XCTAssertEqual(s.limiter.inProgress(service: "embed", kind: .peer), 0)
        let after = await call(s, peer)
        XCTAssertNil(after)
    }

    func testDayQuotaSurvivesARestart() async throws {
        let store = try TestEnv.store()
        let first = makeServices(store)
        try first.update("embed", ["scope": "public", "limits": ["peer": ["perCallerPerDay": 3, "perCallerPerMinute": 2, "totalPerMinute": 0]]])
        let peer = Caller(id: aidA, kind: .peer)
        let r1 = await call(first, peer)
        let r2 = await call(first, peer)
        XCTAssertNil(r1)
        XCTAssertNil(r2)
        let r3 = await call(first, peer)
        XCTAssertEqual(r3?.fields["limit"] as? String, "perCallerPerMinute")

        // A new process: the minute window is empty, the day's calls are in the usage table.
        let second = makeServices(store)
        let r4 = await call(second, peer)
        XCTAssertNil(r4)
        let r5 = await call(second, peer)
        XCTAssertEqual(r5?.status, 429)
        XCTAssertEqual(r5?.code, "rate_limited")
        XCTAssertEqual(r5?.fields["limit"] as? String, "perCallerPerDay")
        XCTAssertGreaterThan(r5?.retryAfter ?? 0, 86000)
        XCTAssertEqual(r5?.body["retry_after"] as? Int, r5?.retryAfter)
        // Another caller has a quota of its own.
        let other = await call(second, Caller(id: aidB, kind: .peer))
        XCTAssertNil(other)

        // Limited calls are recorded and do not count as calls.
        let usage = second.usageByCaller("embed", hours: 24)
        let a = (usage["callers"] as? [JSONObject] ?? []).first { $0.str("caller") == aidA }
        XCTAssertEqual(a?.int("calls"), 3)
        XCTAssertEqual(a?.int("limited"), 2)
        XCTAssertEqual(a?.int("refused"), 0)
    }

    func testGrantOverrideAndCardExemption() async throws {
        let store = try TestEnv.store()
        let s = makeServices(store)
        try s.update("embed", ["scope": "people", "grants": [
            ["aid": aidA, "label": "Partner", "limits": ["perCallerPerMinute": 1]],
            ["aid": aidB],
        ]])
        let a1 = await call(s, Caller(id: aidA, kind: .peer))
        XCTAssertNil(a1)
        let a2 = await call(s, Caller(id: aidA, kind: .peer))
        XCTAssertEqual(a2?.fields["limit"] as? String, "perCallerPerMinute")
        let b1 = await call(s, Caller(id: aidB, kind: .peer))
        let b2 = await call(s, Caller(id: aidB, kind: .peer))
        XCTAssertNil(b1)
        XCTAssertNil(b2)   // the class allows 6 a minute

        // An override that lifts a shared limit.
        try s.update("embed", ["limits": ["peer": ["totalPerMinute": 3]]])
        let b3 = await call(s, Caller(id: aidB, kind: .peer))
        XCTAssertEqual(b3?.fields["limit"] as? String, "totalPerMinute")
        try s.putGrant("embed", ["aid": aidA, "limits": ["perCallerPerMinute": 0, "totalPerMinute": 0]])
        let a3 = await call(s, Caller(id: aidA, kind: .peer))
        XCTAssertNil(a3)

        // Own cards: no limits by default, even when the peers' are used up.
        for _ in 0..<12 {
            let c = await call(s, Caller(id: "AA74", kind: .card))
            XCTAssertNil(c)
        }
        XCTAssertEqual(s.limits("embed").card, LimitSet.cardDefault)
        try s.update("embed", ["limits": ["card": ["perCallerPerMinute": 2]]])
        _ = await call(s, Caller(id: "B008", kind: .card))
        _ = await call(s, Caller(id: "B008", kind: .card))
        let c3 = await call(s, Caller(id: "B008", kind: .card))
        XCTAssertEqual(c3?.status, 429)
        // The app's own calls are not limited.
        let local = await call(s, Caller(id: "app", kind: .local))
        XCTAssertNil(local)
        // null resets the limits to the defaults.
        try s.update("embed", ["limits": NSNull()])
        XCTAssertEqual(s.limits("embed").peer, LimitSet.peerDefault)
    }

    func testLimitValidation() throws {
        let store = try TestEnv.store()
        let s = makeServices(store)
        XCTAssertThrowsError(try s.update("embed", ["limits": ["peer": ["perCallerPerMinute": -1]]]))
        XCTAssertThrowsError(try s.update("embed", ["limits": ["peer": ["perMinute": 3]]]))
        XCTAssertThrowsError(try s.update("embed", ["limits": ["robot": ["concurrent": 3]]]))
        XCTAssertThrowsError(try s.update("embed", ["limits": ["peer": ["concurrent": 1.5]]]))
        try s.update("embed", ["limits": ["peer": ["concurrent": 4]]])
        try s.update("embed", ["limits": ["peer": ["perCallerPerDay": 10]]])
        let l = s.limits("embed").peer
        XCTAssertEqual(l, LimitSet(perCallerPerMinute: 6, perCallerPerDay: 10, totalPerMinute: 30, concurrent: 4))
    }
}

final class GrantTests: XCTestCase {
    override class func setUp() { _ = TestEnv.root }

    func testExpiredAndDisabledGrantsAreRefused() async throws {
        let store = try TestEnv.store()
        let s = makeServices(store)
        let now = Date().timeIntervalSince1970
        try s.update("embed", ["scope": "people", "grants": [
            ["aid": aidA, "expiresAt": now + 3600],
            ["aid": aidB, "expiresAt": now - 1],
            ["aid": aidC, "enabled": false],
        ]])
        let a = await call(s, Caller(id: aidA, kind: .peer))
        XCTAssertNil(a)
        let b = await call(s, Caller(id: aidB, kind: .peer))
        XCTAssertEqual(b?.status, 403)
        XCTAssertEqual(b?.code, "grant_expired")
        let c = await call(s, Caller(id: aidC, kind: .peer))
        XCTAssertEqual(c?.code, "not_allowed")
        let stranger = await call(s, Caller(id: "bafyreid" + String(repeating: "d", count: 52), kind: .peer))
        XCTAssertEqual(stranger?.code, "not_allowed")
        // In "mine" no other user may call, grant or not.
        try s.update("embed", ["scope": "mine"])
        let mine = await call(s, Caller(id: aidA, kind: .peer))
        XCTAssertEqual(mine?.code, "not_allowed")

        let usage = s.usageByCaller("embed", hours: 1)
        let rows = usage["callers"] as? [JSONObject] ?? []
        XCTAssertEqual(rows.first { $0.str("caller") == aidB }?.int("refused"), 1)
        XCTAssertEqual(rows.first { $0.str("caller") == aidB }?["grant"] as? String, "expired")
        XCTAssertEqual((usage["totals"] as? JSONObject)?.int("refused"), 4)
    }

    func testPeersStayReadableAndWritable() throws {
        let store = try TestEnv.store()
        // Settings of 0.1.0: peers only.
        store.setSetting("service.chat", ["enabled": true, "scope": "people", "engine": "minimax", "peers": [aidA]])
        let s = makeServices(store)
        XCTAssertEqual(s.grants("chat").map(\.aid), [aidA])
        XCTAssertEqual(s.grants("chat").first?.enabled, true)
        XCTAssertEqual(s.settings("chat")["peers"] as? [String], [aidA])

        try s.putGrant("chat", ["aid": aidA, "label": "王经理"])
        // The earlier interface writes the whole list of AIDs.
        try s.update("chat", ["peers": [aidA, aidB, "not-an-aid"]])
        let grants = s.grants("chat")
        XCTAssertEqual(grants.map(\.aid), [aidA, aidB])
        XCTAssertEqual(grants.first?.label, "王经理")   // kept
        XCTAssertGreaterThan(grants.last?.addedAt ?? 0, 0)
        try s.update("chat", ["peers": [aidB]])
        XCTAssertEqual(s.grants("chat").map(\.aid), [aidB])
        // A disabled grant stays in "peers" (all grants), so a write from the earlier interface keeps it.
        try s.putGrant("chat", ["aid": aidC, "enabled": false])
        XCTAssertEqual(Set(s.settings("chat")["peers"] as? [String] ?? []), [aidB, aidC])
        // What an earlier version reads after a downgrade: the active grants only.
        XCTAssertEqual((store.setting("service.chat") as? JSONObject)?["peers"] as? [String], [aidB])
    }

    func testGrantValidationAndRevoke() throws {
        let store = try TestEnv.store()
        let s = makeServices(store)
        XCTAssertThrowsError(try s.putGrant("chat", ["aid": "bafyshort"])) { XCTAssertEqual(($0 as? ServiceError)?.code, "bad_aid") }
        XCTAssertThrowsError(try s.putGrant("chat", ["aid": aidA, "label": String(repeating: "x", count: 61)]))
        XCTAssertThrowsError(try s.putGrant("chat", ["aid": aidA, "expiresAt": "tomorrow"]))
        XCTAssertThrowsError(try s.putGrant("chat", ["aid": aidA, "limits": ["concurrent": -2]]))
        XCTAssertThrowsError(try s.update("chat", ["grants": [["aid": aidA], ["aid": aidA]]])) {
            XCTAssertEqual(($0 as? ServiceError)?.code, "duplicate_grant")
        }
        let g = try s.putGrant("chat", ["aid": aidA, "label": " 合作方 ", "expiresAt": 1_900_000_000, "limits": ["perCallerPerDay": 50]])
        XCTAssertEqual(g.label, "合作方")
        let added = g.addedAt
        // A change keeps what it does not name; null clears.
        let g2 = try s.putGrant("chat", ["aid": aidA, "expiresAt": NSNull()])
        XCTAssertEqual(g2.addedAt, added)
        XCTAssertNil(g2.expiresAt)
        XCTAssertEqual(g2.limits?.int("perCallerPerDay"), 50)
        XCTAssertEqual(g2.label, "合作方")
        try s.revokeGrant("chat", aid: aidA)
        XCTAssertTrue(s.grants("chat").isEmpty)
        XCTAssertThrowsError(try s.revokeGrant("chat", aid: aidA)) { XCTAssertEqual(($0 as? ServiceError)?.code, "no_such_grant") }
    }

    /// Expired and disabled grants leave the allow list at the next sync;
    /// AIDs the user allowed by hand are never removed.
    func testAllowListFollowsActiveGrants() throws {
        let store = try TestEnv.store()
        let s = makeServices(store)
        let now = Date().timeIntervalSince1970
        try s.update("chat", ["scope": "people", "grants": [["aid": aidA], ["aid": aidB, "expiresAt": now + 60]]])
        try s.update("embed", ["scope": "people", "grants": [["aid": aidC, "enabled": false]]])
        try s.update("tts", ["scope": "mine", "grants": [["aid": aidC]]])   // "mine": not on the list
        XCTAssertEqual(s.allowedPeers(at: now), [aidA, aidB])
        let before = s.grantSignature(at: now)
        // B's grant runs out.
        XCTAssertEqual(s.allowedPeers(at: now + 120), [aidA])
        XCTAssertNotEqual(s.grantSignature(at: now + 120), before)

        let wanted = s.allowedPeers(at: now + 120)
        // A, B on the node's list, put there by ANet Local; C allowed by hand earlier.
        let plan = Engine.peerPlan(wanted: wanted, allowed: [aidA, aidB, aidC], managed: [aidA, aidB])
        XCTAssertEqual(plan.allow, [])
        XCTAssertEqual(plan.remove, [aidB])
        // B granted again: allowed again; C, never managed, is not touched.
        let again = Engine.peerPlan(wanted: [aidA, aidB], allowed: [aidA, aidC], managed: [aidA])
        XCTAssertEqual(again.allow, [aidB])
        XCTAssertEqual(again.remove, [])
        let handMade = Engine.peerPlan(wanted: [], allowed: [aidC], managed: [])
        XCTAssertEqual(handMade.remove, [])
    }
}

/// A node the setup can drive: no identity, no hub, not running at first.
final class StubNode: NodeSetupHost {
    var installed = true
    var identity = false
    var running = false
    var hubURL = ""
    var registered = false
    var admitsByAID = false
    var declared = false
    var ups = 0
    var registrations = 0
    var syncs = 0
    /// Doctor gives no report (as on a Mac where it fails); the status still answers.
    var doctorBroken = false

    func anetVersion() -> (ok: Bool, text: String, path: String) { (installed, installed ? "anet 0.3.9" : "", "/stub/anet") }
    func facts() -> NodeFacts? {
        if doctorBroken { return nil }
        var f = NodeFacts()
        f.identity = identity
        f.aid = identity ? aidA : ""
        f.hubURL = hubURL
        f.hubRegistered = registered
        if !hubURL.isEmpty && !registered { f.hubReason = "admission_pending"; f.hubDetail = "waiting for the hub's operator" }
        if identity { f.recoveryDetail = "no recovery passphrase yet"; f.recoveryHint = "anet identity protect" }
        return f
    }
    func startNode() -> (Int32, String) {
        ups += 1
        identity = true
        running = true
        return (0, "started")
    }
    func registerHub(_ url: String, name: String) -> (Int32, String) {
        registrations += 1
        hubURL = url
        if admitsByAID { return (0, "joining\nanet-hub admit \(aidA)\n") }
        registered = true
        return (0, "registered")
    }
    func factsProblem() -> String { doctorBroken ? "anet doctor --json exited with status 1: data directory busy" : "" }
    func statusFacts() -> NodeFacts? {
        guard identity else { return nil }
        var s = Node.Status()
        s.aid = aidA
        s.hub = hubURL
        s.hubState = registered ? "registered" : (hubURL.isEmpty ? "none" : "pending")
        return NodeFacts(status: s)
    }
    func nodeRunning() -> Bool { running }
    func capabilitiesDeclared() -> Bool { declared }
    func syncCapabilities() -> String? {
        syncs += 1
        declared = true
        return nil
    }
}

final class SetupTests: XCTestCase {
    func outcomes(_ r: JSONObject) -> [String: String] {
        Dictionary(uniqueKeysWithValues: (r["steps"] as? [JSONObject] ?? []).map { ($0.str("id") ?? "", $0.str("outcome") ?? "") })
    }

    func testSetupIsIdempotent() {
        let node = StubNode()
        let first = NodeSetup.run(node, hub: "https://hub.example.org", name: "Mac")
        XCTAssertEqual(outcomes(first), ["installed": "ok", "identity": "done", "hub": "done", "running": "ok", "capabilities": "done"])
        XCTAssertEqual(first["ok"] as? Bool, true)
        XCTAssertEqual((first["steps"] as? [JSONObject])?.map { $0.str("id") ?? "" }, NodeSetup.stepIDs)
        XCTAssertEqual(node.ups, 1)
        XCTAssertEqual(node.registrations, 1)
        let identity = (first["steps"] as? [JSONObject])?.first { $0.str("id") == "identity" }
        XCTAssertEqual((identity?["advice"] as? JSONObject)?.str("command"), "anet identity protect")

        // Again, with or without the hub: nothing is done twice.
        for hub in ["https://hub.example.org", nil] {
            let again = NodeSetup.run(node, hub: hub, name: nil)
            XCTAssertEqual(outcomes(again), ["installed": "ok", "identity": "ok", "hub": "ok", "running": "ok", "capabilities": "ok"])
        }
        XCTAssertEqual(node.ups, 1)
        XCTAssertEqual(node.registrations, 1)

        // A node that stopped is started again; nothing else changes.
        node.running = false
        XCTAssertEqual(outcomes(NodeSetup.run(node, hub: nil, name: nil))["running"], "done")
        XCTAssertEqual(node.registrations, 1)
    }

    func testDoctorWithoutReportFallsBackToStatus() {
        // The node runs and is registered; doctor gives no report.
        let node = StubNode()
        node.identity = true
        node.running = true
        node.hubURL = "https://hub.example.org"
        node.registered = true
        node.declared = true
        node.doctorBroken = true
        let r = NodeSetup.run(node, hub: nil, name: nil)
        XCTAssertEqual(outcomes(r), ["installed": "ok", "identity": "ok", "hub": "ok", "running": "ok", "capabilities": "ok"])
        XCTAssertEqual(r["ok"] as? Bool, true)
        let identity = (r["steps"] as? [JSONObject])?.first { $0.str("id") == "identity" }
        XCTAssertEqual(identity?.str("detail"), aidA)
        XCTAssertEqual(identity?.str("source"), "status")
        let advice = identity?["advice"] as? JSONObject
        XCTAssertTrue(advice?.str("detail")?.hasPrefix("anet doctor --json exited with status 1: data directory busy") ?? false)
        XCTAssertEqual(advice?.str("command"), "anet doctor --json")
        XCTAssertEqual(node.ups, 0)
        XCTAssertEqual(node.registrations, 0)

        // Without an identity in the status either, the step fails with doctor's reason.
        let empty = StubNode()
        empty.doctorBroken = true
        let failed = NodeSetup.run(empty, hub: nil, name: nil)
        XCTAssertEqual(outcomes(failed)["identity"], "failed")
        XCTAssertEqual(outcomes(failed)["hub"], "skipped")
        let step = (failed["steps"] as? [JSONObject])?.first { $0.str("id") == "identity" }
        XCTAssertEqual(step?.str("detail"), "anet doctor --json exited with status 1: data directory busy")
        XCTAssertEqual(step?.str("reason"), "doctor_failed")
    }

    func testStepsThatNeedTheUser() {
        let missing = StubNode()
        missing.installed = false
        let r = NodeSetup.run(missing, hub: nil, name: nil)
        XCTAssertEqual(outcomes(r), ["installed": "needs_action", "identity": "skipped", "hub": "skipped", "running": "skipped",
                                     "capabilities": "skipped"])
        XCTAssertEqual(r["ok"] as? Bool, false)
        XCTAssertEqual(missing.ups, 0)

        let node = StubNode()
        let noHub = NodeSetup.run(node, hub: nil, name: nil)
        XCTAssertEqual(outcomes(noHub)["hub"], "needs_action")
        let hubStep = (noHub["steps"] as? [JSONObject])?.first { $0.str("id") == "hub" }
        XCTAssertEqual(hubStep?.str("reason"), "hub_required")
        XCTAssertEqual(hubStep?.str("suggestedHub"), NodeSetup.defaultHub)
        // The other steps go on without a hub.
        XCTAssertEqual(outcomes(noHub)["capabilities"], "done")
        XCTAssertEqual(outcomes(NodeSetup.run(node, hub: "ftp://hub", name: "Mac"))["hub"], "needs_action")
        XCTAssertEqual(node.registrations, 0)

        // A hub that admits by AID: the line for its operator; not registered twice.
        node.admitsByAID = true
        let pending = NodeSetup.run(node, hub: "https://hub.example.org", name: "Mac")
        let step = (pending["steps"] as? [JSONObject])?.first { $0.str("id") == "hub" }
        XCTAssertEqual(step?.str("outcome"), "needs_action")
        XCTAssertEqual(step?.str("reason"), "hub_admission_pending")
        XCTAssertEqual(step?.str("command"), "anet-hub admit \(aidA)")
        let later = NodeSetup.run(node, hub: "https://hub.example.org", name: "Mac")
        XCTAssertEqual(outcomes(later)["hub"], "needs_action")
        XCTAssertEqual(node.registrations, 1)
    }

    func testDoctorFacts() {
        let doctor: JSONObject = [
            "identity": ["present": true, "aid": aidA], "hub": ["url": "https://hub.example.org", "registered": false],
            "checks": [["id": "hub", "status": "info", "reason": "no_hub_yet", "detail": "Not joined", "hint": "anet hub-register x"],
                       ["id": "identity.recovery", "status": "warn", "detail": "no passphrase", "hint": "anet identity protect"]],
        ]
        let f = NodeFacts(doctor: doctor)
        XCTAssertTrue(f.identity)
        XCTAssertEqual(f.hubURL, "https://hub.example.org")
        XCTAssertFalse(f.hubRegistered)
        XCTAssertEqual(f.hubReason, "no_hub_yet")
        XCTAssertEqual(f.recoveryHint, "anet identity protect")
        XCTAssertTrue(NodeSetup.validHub("https://hub.agentnetwork.org.cn"))
        XCTAssertTrue(NodeSetup.validHub("http://127.0.0.1:8080"))
        XCTAssertFalse(NodeSetup.validHub("http://hub.example.org"))
        XCTAssertFalse(NodeSetup.validName("a\nb"))
    }
}

final class APIShapeTests: XCTestCase {
    static var engine: Engine!
    static var api: API!

    override class func setUp() {
        _ = TestEnv.root
        engine = try! Engine()
        api = API(engine: engine)
    }

    func request(_ method: String, _ path: String, _ body: JSONObject? = nil, query: [String: String] = [:]) -> (Int, JSONObject, [String: String]) {
        let (status, value, headers) = Self.api.respond(method: method, path: path, query: query, body: body.map { JSON.data($0) } ?? Data())
        return (status, value as? JSONObject ?? [:], headers)
    }

    func testCore() {
        let (status, core, _) = request("GET", "/api/core")
        XCTAssertEqual(status, 200)
        XCTAssertEqual(core.str("api"), "1.0")
        XCTAssertEqual(core.str("platform"), "macos")
        XCTAssertEqual(core.obj("app")?.str("version"), Engine.version)
        XCTAssertEqual(Engine.version, "0.3.2")
        for f in ["services.limits", "services.grants", "services.usage", "node.setup"] {
            XCTAssertTrue((core["features"] as? [String] ?? []).contains(f), f)
        }
    }

    func testServiceShapes() {
        let (status, one, _) = request("GET", "/api/services/chat")
        XCTAssertEqual(status, 200)
        let svc = one.obj("service") ?? [:]
        XCTAssertEqual(svc.str("key"), "chat")
        XCTAssertEqual(svc.obj("limits")?.obj("peer")?.int("perCallerPerMinute"), 6)
        XCTAssertEqual(svc.obj("limits")?.obj("card")?.int("concurrent"), 0)
        XCTAssertEqual(svc.obj("limitDefaults")?.obj("peer")?.int("perCallerPerDay"), 200)
        XCTAssertNotNil(svc["grants"] as? [JSONObject])
        XCTAssertNotNil(svc["peers"] as? [String])
        XCTAssertEqual(request("GET", "/api/services/nope").0, 404)

        let (s2, added, _) = request("POST", "/api/services/chat/grants", ["aid": aidA, "label": "测试", "expiresAt": NSNull()])
        XCTAssertEqual(s2, 200)
        XCTAssertEqual(added.obj("grant")?.str("state"), "active")
        XCTAssertEqual(added.obj("grant")?.str("label"), "测试")
        XCTAssertTrue(added.obj("grant")?["expiresAt"] is NSNull)
        XCTAssertTrue(added.obj("grant")?["limits"] is NSNull)
        XCTAssertEqual((added.obj("service")?["peers"] as? [String]), [aidA])

        let (s3, patched, _) = request("POST", "/api/services/chat", ["limits": ["peer": ["perCallerPerMinute": 10]]])
        XCTAssertEqual(s3, 200)
        XCTAssertNotNil(patched["services"] as? [JSONObject])
        XCTAssertEqual(patched.obj("service")?.obj("limits")?.obj("peer")?.int("perCallerPerMinute"), 10)

        let (s4, bad, _) = request("POST", "/api/services/chat/grants", ["aid": "x"])
        XCTAssertEqual(s4, 400)
        XCTAssertEqual(bad.str("error"), "bad_aid")
        XCTAssertNotNil(bad["detail"])

        let (s5, revoked, _) = request("POST", "/api/services/chat/grants/\(aidA)/revoke")
        XCTAssertEqual(s5, 200)
        XCTAssertEqual((revoked.obj("service")?["grants"] as? [JSONObject])?.count, 0)
        XCTAssertEqual(request("POST", "/api/services/chat/grants/\(aidA)/revoke").0, 404)
        _ = request("POST", "/api/services/chat", ["limits": NSNull()])
    }

    func testUsageAndLimitErrors() async throws {
        let services = Self.engine.services
        services.runOverride = { _, _, _, _, _ in (["vectors": []], 1) }
        defer { services.runOverride = nil }
        try services.update("embed", ["scope": "public", "limits": ["peer": ["perCallerPerMinute": 1]]])
        defer { _ = try? services.update("embed", ["scope": "mine", "limits": NSNull()]) }
        let first = await call(services, Caller(id: aidB, kind: .peer))
        XCTAssertNil(first)
        let limited = await call(services, Caller(id: aidB, kind: .peer))
        XCTAssertEqual(limited?.status, 429)
        XCTAssertEqual(limited?.headers["Retry-After"], String(limited?.retryAfter ?? -1))

        let (status, usage, _) = request("GET", "/api/services/embed/usage", query: ["hours": "6"])
        XCTAssertEqual(status, 200)
        XCTAssertEqual(usage.int("hours"), 6)
        let row = (usage["callers"] as? [JSONObject] ?? []).first { $0.str("caller") == aidB } ?? [:]
        for key in ["caller", "kind", "name", "calls", "failures", "refused", "limited", "avgMs", "units", "lastCall"] {
            XCTAssertNotNil(row[key], key)
        }
        XCTAssertEqual(row.int("calls"), 1)
        XCTAssertEqual(row.int("limited"), 1)
        XCTAssertEqual(usage.obj("totals")?.int("limited"), 1)
        XCTAssertEqual(request("GET", "/api/services/nope/usage").0, 404)
    }

    /// The API socket answers a process of the same user (the peer credential check passes).
    func testAPISocketServesTheSameUser() throws {
        let server = try APISocket.start(Self.api)
        defer { server.stop() }
        var mode = stat()
        XCTAssertEqual(stat(APISocket.path.path, &mode), 0)
        XCTAssertEqual(mode.st_mode & 0o777, 0o600)
        let fd = socket(AF_UNIX, SOCK_STREAM, 0)
        defer { close(fd) }
        var addr = sockaddr_un()
        addr.sun_family = sa_family_t(AF_UNIX)
        let bytes = Array(APISocket.path.path.utf8)
        withUnsafeMutableBytes(of: &addr.sun_path) { raw in
            for (i, b) in bytes.enumerated() { raw[i] = b }
            raw[bytes.count] = 0
        }
        let ok = withUnsafePointer(to: &addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { connect(fd, $0, socklen_t(MemoryLayout<sockaddr_un>.size)) }
        }
        XCTAssertEqual(ok, 0)
        let request = Array("GET /api/core HTTP/1.1\r\nHost: local\r\nContent-Length: 0\r\n\r\n".utf8)
        XCTAssertEqual(write(fd, request, request.count), request.count)
        var answer = Data()
        var buffer = [UInt8](repeating: 0, count: 4096)
        while true {
            let n = read(fd, &buffer, buffer.count)
            if n <= 0 { break }
            answer.append(buffer, count: n)
        }
        let text = String(decoding: answer, as: UTF8.self)
        XCTAssertTrue(text.hasPrefix("HTTP/1.1 200"), text)
        XCTAssertTrue(text.contains(#""api":"1.0""#), text)
    }

    func testSettingsAndSetupShapes() {
        let (_, settings, _) = request("GET", "/api/settings")
        XCTAssertEqual(settings.bool("app.apiSocket"), true)   // on unless turned off
        // No anet command here: the setup says so and does nothing else.
        let (status, setup, _) = request("POST", "/api/node/setup", [:])
        XCTAssertEqual(status, 200)
        XCTAssertEqual(setup.bool("ok"), false)
        let steps = setup["steps"] as? [JSONObject] ?? []
        XCTAssertEqual(steps.map { $0.str("id") ?? "" }, NodeSetup.stepIDs)
        XCTAssertEqual(steps.first?.str("outcome"), "needs_action")
        XCTAssertEqual(steps.first?.str("reason"), "anet_not_installed")
        XCTAssertNotNil(setup.obj("node"))
    }
}

/// Pairing offers for phones (0.2.1): the offer, its URI and QR code, the
/// proofs (the same vectors as the client package), and the routes.
final class PhonePairingTests: XCTestCase {
    override class func setUp() { _ = TestEnv.root }

    func testProofVectors() {
        let offerSecret = Data(repeating: 0x22, count: 32)
        let devicePub = "07a37cbc142093c8b755dc1b10e86cb426374ad16aa853ed0bdfc0b2b86d1c7c"
        let computerPub = "5869aff450549732cbaaed5e5df9b30a6da31cb0e5742bad5ad4a1a768f1a67b"
        let aid = "bafyreia" + String(repeating: "a", count: 52)
        XCTAssertEqual(Pairing.offerProof(secret: offerSecret, offer: "3f9a1c2b", devicePub: devicePub, aid: aid),
                       "5f6054abf1bbf3b39c8b2720f17cfd3454a84a4b309a68de83419bf620495ede")
        XCTAssertEqual(Pairing.offerAnswerProof(secret: offerSecret, offer: "3f9a1c2b", session: "session01", macPub: computerPub,
                                                devicePub: devicePub),
                       "8a21a6bab7c4008cbea39c02cc0ff19539f9b004fb5a8ed348464c294f1bd90e")
        // The request secret and code of the handshake, for fixed keys.
        let device = try! Curve25519.KeyAgreement.PrivateKey(rawRepresentation: Data((1...32).map { UInt8($0) }))
        let computer = try! Curve25519.KeyAgreement.PrivateKey(rawRepresentation: Data((33...64).map { UInt8($0) }))
        let shared = try! computer.sharedSecretFromKeyAgreement(with: device.publicKey)
        let dk = device.publicKey.rawRepresentation, ck = computer.publicKey.rawRepresentation
        XCTAssertEqual(Pairing.secret(cardKey: dk, macKey: ck, shared: shared).hex,
                       "3546fa91eaaeaf6abe545178ef44caa3236cdf25ba6ec4fbc4db0ca7a26896c5")
        XCTAssertEqual(Pairing.code(cardKey: dk, macKey: ck, shared: shared.withUnsafeBytes { Data($0) }), "643012")
    }

    func testOfferShapeAndQRCode() throws {
        let gateway = Gateway(store: try TestEnv.store(), node: Node(), services: makeServices(try TestEnv.store()), port: 1)
        let pairing = Pairing(gateway: gateway)
        XCTAssertThrowsError(try pairing.makeOffer(kind: "card")) { XCTAssertEqual(($0 as? ServiceError)?.code, "bad_kind") }
        XCTAssertThrowsError(try pairing.makeOffer(kind: "phone", name: String(repeating: "名", count: 41)))
        let offer = try pairing.makeOffer(kind: "phone", name: "林的 iPhone", seconds: 9999)
        XCTAssertEqual(offer.expires.timeIntervalSince(offer.created), 600, accuracy: 0.01)   // at most ten minutes
        XCTAssertEqual(offer.secret.count, 32)
        let ctx = Pairing.OfferContext(service: "林的 MacBook", host: "Lins-MacBook.local", addresses: ["192.168.1.20", "10.0.0.7"],
                                       port: 47300, nodeAID: aidA)
        let view = pairing.offerView(offer, context: ctx)
        let uri = try XCTUnwrap(view.str("uri"))
        XCTAssertTrue(uri.hasPrefix("anet-local://pair?v=1&k=phone&o=\(offer.id)&s=\(Pairing.base64url(offer.secret))&g=\(pairing.gatewayID)&n=%E6%9E%97"))
        XCTAssertTrue(uri.contains("&h=Lins-MacBook.local&a=192.168.1.20,10.0.0.7&p=47300&aid=\(aidA)&e=\(Int(offer.expires.timeIntervalSince1970))"))
        XCTAssertEqual(view.obj("gateway")?.str("type"), "_anet-gw._tcp")
        XCTAssertEqual(view.obj("node")?.str("aid"), aidA)
        XCTAssertEqual(view.int("seconds"), 600)
        // The list never carries the secret.
        let listed = pairing.offerList()
        XCTAssertEqual(listed.first?.str("state"), "open")
        XCTAssertNil(listed.first?["secret"])
        XCTAssertFalse(JSON.string(pairing.state()).contains(Pairing.base64url(offer.secret)))
        // The QR code reads back as the URI.
        let svg = try XCTUnwrap(view.str("qr"))
        XCTAssertTrue(svg.hasPrefix("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 "))
        let modules = try XCTUnwrap(QRCode.modules(uri))
        XCTAssertTrue(QRCode.finder(modules, row: 0, col: 0))
        XCTAssertTrue(QRCode.finder(modules, row: 0, col: modules.count - 7))
        XCTAssertTrue(QRCode.finder(modules, row: modules.count - 7, col: 0))
        XCTAssertEqual(Self.decodeQR(modules), uri)
        try pairing.withdrawOffer(offer.id)
        XCTAssertEqual(pairing.offerList().first?.str("state"), "withdrawn")
        XCTAssertThrowsError(try pairing.withdrawOffer("nope"))
    }

    /// Draws the modules (8 px each, quiet zone 4) and reads them with Core Image's detector.
    static func decodeQR(_ modules: [[Bool]]) -> String? {
        let scale = 8, n = modules.count + 8, size = n * scale
        var pixels = [UInt8](repeating: 255, count: size * size)
        for (y, row) in modules.enumerated() {
            for (x, dark) in row.enumerated() where dark {
                for dy in 0..<scale { for dx in 0..<scale { pixels[((y + 4) * scale + dy) * size + (x + 4) * scale + dx] = 0 } }
            }
        }
        let provider = CGDataProvider(data: Data(pixels) as CFData)!
        let image = CGImage(width: size, height: size, bitsPerComponent: 8, bitsPerPixel: 8, bytesPerRow: size,
                            space: CGColorSpaceCreateDeviceGray(), bitmapInfo: CGBitmapInfo(rawValue: 0), provider: provider,
                            decode: nil, shouldInterpolate: false, intent: .defaultIntent)!
        let detector = CIDetector(ofType: CIDetectorTypeQRCode, context: nil, options: [CIDetectorAccuracy: CIDetectorAccuracyHigh])
        return (detector?.features(in: CIImage(cgImage: image)).first as? CIQRCodeFeature)?.messageString
    }

    /// The device routes of the core API: the offer, the list with kinds, withdrawal.
    func testDeviceRoutes() throws {
        let api = try APIShapeTests.api ?? API(engine: Engine())
        func request(_ method: String, _ path: String, _ body: JSONObject? = nil) -> (Int, JSONObject) {
            let (status, value, _) = api.respond(method: method, path: path, query: [:], body: body.map { JSON.data($0) } ?? Data())
            return (status, value as? JSONObject ?? [:])
        }
        let (s1, created) = request("POST", "/api/devices/pair-offer", ["kind": "phone", "name": "测试", "seconds": 120])
        XCTAssertEqual(s1, 200)
        let offer = try XCTUnwrap(created.obj("offer"))
        XCTAssertEqual(offer.str("kind"), "phone")
        XCTAssertEqual(offer.str("name"), "测试")
        XCTAssertEqual(offer.str("secret")?.count, 43)
        XCTAssertTrue(offer.str("uri")?.hasPrefix("anet-local://pair?v=1&k=phone&o=") ?? false)
        XCTAssertTrue(offer.str("qr")?.hasPrefix("<svg") ?? false)
        XCTAssertEqual(request("POST", "/api/devices/pair-offer", ["kind": "watch"]).0, 400)
        let (s2, list) = request("GET", "/api/devices")
        XCTAssertEqual(s2, 200)
        XCTAssertNotNil(list["devices"] as? [JSONObject])
        XCTAssertNotNil(list["cards"] as? [JSONObject])
        XCTAssertEqual((list["offers"] as? [JSONObject])?.first?.str("id"), offer.str("id"))
        XCTAssertEqual(request("POST", "/api/devices/pair-offer/\(offer.str("id") ?? "")/withdraw").0, 200)
        XCTAssertEqual(request("POST", "/api/devices/NOPE/rename", ["name": "x"]).0, 404)
        let (_, core) = request("GET", "/api/core")
        XCTAssertTrue((core["features"] as? [String] ?? []).contains("devices.pair-offer"))
    }
}
