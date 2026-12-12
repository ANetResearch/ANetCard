import Foundation

/// Keeps the device group of the ANet Inbox on this Mac in step with the
/// cards and phones paired with ANet Local, so that the agents of this
/// computer reach them (setting `inbox.pairedDevices`, on by default).
///
/// The Inbox on this Mac runs on the same anet node as ANet Local, so ANet
/// Local cannot join its group as a registrar (the Inbox refuses its own
/// node as a device) and cannot send it `inbox.pair/1` or `hello`. It uses
/// the Inbox's local interface (~/.anet-inbox/run/inbox.sock) instead:
///
/// - `GET /v1/status`: the Inbox's AID, name, version, contract and devices.
/// - `POST /v1/devices` `{aid, kind, name, contract, features, limits?}`:
///   adds a device or replaces its record. For a card this is what `hello`
///   from a registrar is elsewhere: it declares the card's contract version
///   and features.
/// - `POST /v1/devices/remove` `{aid}`: takes a device out of the group.
///
/// Cards join with contract 1.0 and the features their firmware declares in
/// its state document (firmware 0.6.0: ask, quiet, question.voice; a card
/// that declares nothing has the features of firmware 0.5, ask), and
/// receive the Inbox as a contact marked "agent" when they first join, so
/// that they show its requests. Phones join as pull devices of contract
/// 1.1; the phone's own `hello` then replaces its features, and ANet Local
/// changes no more than the phone's name afterwards. ANet Local changes and
/// removes only the devices it added itself (setting
/// `inbox.managedDevices`); a device the owner added to the Inbox by other
/// means is left as it is. An Inbox that is not installed, not running or
/// older than contract 1.1 is not changed: the problem is logged once, and
/// the next change, the next start or the Inbox coming up tries again.
/// Pairing never waits for more than one short attempt and never fails
/// because of the Inbox.
public final class InboxDevices {
    /// The contract version and features of a card that declares none
    /// (firmware 0.5: requests and their closing; results arrive as notices).
    public static let cardContract = "1.0"
    public static let cardFeatures = ["ask"]
    /// A phone (ANetHi) fetches its messages with `sync` until it declares
    /// its own features with `hello`.
    public static let phoneContract = "1.1"
    public static let phoneFeatures = ["ask", "result", "status", "task", "question", "multi", "pull"]
    /// The Inbox contract this needs (`pull`, `hello`, routing policy).
    public static let minimumContract = "1.1"
    /// Device names in the Inbox: at most 32 bytes.
    static let nameBytes = 32

    static let enabledKey = "inbox.pairedDevices"
    static let managedKey = "inbox.managedDevices"

    /// One call to the Inbox's local interface: method, target, body, timeout
    /// in seconds. Tests put a fake Inbox here.
    public typealias Transport = (_ method: String, _ target: String, _ body: JSONObject?, _ timeout: Int) throws -> Any
    public var transport: Transport = { method, target, body, timeout in
        try MacInbox.call(method, target, body, timeout: timeout)
    }

    /// The Inbox, as its status describes it.
    public struct Inbox: Equatable {
        public var aid: String
        public var name: String
        public var version: String
        public var contract: String
        public var json: JSONObject { ["aid": aid, "name": name, "version": version, "contract": contract] }
    }

    /// A paired device that has an AID.
    struct Paired {
        var id: String
        var kind: String
        var aid: String
        var name: String
        /// A card's contract and features: what its firmware declared, or
        /// those of firmware 0.5. Unused for phones (they declare their own).
        var contract: String = InboxDevices.cardContract
        var features: [String] = InboxDevices.cardFeatures
    }

    let gateway: Gateway
    var store: Store { gateway.store }
    /// Called when the result of a pass changes what the interface shows.
    public var onChange: (() -> Void)?
    /// Where problems and changes are logged; tests read it.
    var log: (String) -> Void = { Log.info($0) }

    /// Passes run one at a time on this queue.
    private let queue = DispatchQueue(label: "anetlocal.inbox-devices")
    private var pending = false
    private var lastNote = ""
    /// The last result, readable while a pass runs.
    private let lastLock = NSLock()
    private var last: JSONObject = ["state": "pending", "detail": "", "at": 0, "inbox": NSNull(), "devices": [JSONObject]()]

    public init(gateway: Gateway) {
        self.gateway = gateway
    }

    /// Whether the paired devices belong to the Inbox's device group (setting inbox.pairedDevices).
    public var enabled: Bool { store.setting(Self.enabledKey) as? Bool ?? true }

    /// The result of the last pass (GET /api/inbox/devices); never waits for a pass.
    public var view: JSONObject {
        lastLock.lock()
        let result = last
        lastLock.unlock()
        return decorate(result)
    }

    /// A pass shortly after a change; changes in quick succession share one.
    public func schedule(after delay: TimeInterval = 1.0) {
        queue.async { [self] in
            if pending { return }
            pending = true
            queue.asyncAfter(deadline: .now() + delay) { [self] in
                pending = false
                _ = pass(timeout: 5)
            }
        }
    }

    /// One pass now; returns its result. `timeout` bounds each call to the Inbox.
    @discardableResult
    public func reconcile(timeout: Int = 10) -> JSONObject {
        queue.sync { decorate(pass(timeout: timeout)) }
    }

    /// For a phone that has just paired: one pass with short time limits,
    /// then the Inbox and whether the phone is in its group. Nil when there
    /// is no Inbox the phone could join (not installed, not running, older
    /// than contract 1.1, without an identity, or the switch is off).
    public func membership(of aid: String, timeout: Int = 3) -> JSONObject? {
        let result = reconcile(timeout: timeout)
        guard let inbox = result.obj("inbox"), Self.usable(result.str("state") ?? "") else { return nil }
        let member = !aid.isEmpty && (result["devices"] as? [JSONObject] ?? []).contains {
            $0.str("aid") == aid && $0.bool("member") == true
        }
        return ["aid": inbox.str("aid") ?? "", "name": Self.shownName(inbox.str("name") ?? ""),
                "contract": inbox.str("contract") ?? "", "member": member]
    }

    /// The Inbox a pairing offer names, so that the phone can adopt it: only
    /// when the switch is on and the Inbox runs contract 1.1 or later with
    /// an identity. One status call; nothing changes.
    public func offerInbox(timeout: Int = 3) -> Pairing.OfferInbox? {
        guard enabled, let status = try? transport("GET", "/v1/status", nil, timeout) as? JSONObject else { return nil }
        let inbox = Self.inbox(status)
        guard Self.atLeast(inbox.contract, Self.minimumContract), isAID(inbox.aid) else { return nil }
        return Pairing.OfferInbox(aid: inbox.aid, name: Self.shownName(inbox.name), contract: inbox.contract)
    }

    // MARK: the pass

    /// States in which the Inbox was read and accepts devices.
    static func usable(_ state: String) -> Bool { state == "ok" || state == "error" }

    private func pass(timeout: Int) -> JSONObject {
        let now = Date().timeIntervalSince1970
        var managed = loadManaged()
        let status: JSONObject
        do {
            status = (try transport("GET", "/v1/status", nil, timeout) as? JSONObject) ?? [:]
        } catch let e as ServiceError {
            let state = e.code == "inbox_not_installed" ? "not_installed" : e.code == "inbox_not_running" ? "not_running" : "error"
            return finish(["state": state, "detail": e.code, "at": now, "inbox": NSNull(), "devices": [JSONObject]()])
        } catch {
            return finish(["state": "error", "detail": "\(error)", "at": now, "inbox": NSNull(), "devices": [JSONObject]()])
        }
        let inbox = Self.inbox(status)
        var result: JSONObject = ["state": "ok", "detail": "", "at": now, "inbox": inbox.json]
        guard Self.atLeast(inbox.contract, Self.minimumContract) else {
            // Contract 1.0 (ANet Inbox 0.1.0) has no pull devices, no hello
            // and no routing policy: its group is left as it is.
            result["state"] = "inbox_too_old"
            result["detail"] = inbox.version.isEmpty ? "contract \(inbox.contract.isEmpty ? "1.0" : inbox.contract)" : inbox.version
            result["devices"] = [JSONObject]()
            return finish(result)
        }
        guard isAID(inbox.aid) else {
            result["state"] = "no_identity"
            result["devices"] = [JSONObject]()
            return finish(result)
        }
        var present: [String: JSONObject] = [:]
        for d in status["devices"] as? [JSONObject] ?? [] {
            if let aid = d.str("aid") { present[aid] = d }
        }
        let paired = pairedDevices().filter { $0.aid != inbox.aid }
        let wanted = enabled ? Dictionary(paired.map { ($0.aid, $0) }, uniquingKeysWith: { a, _ in a }) : [:]
        var added = 0, updated = 0, removed = 0
        var problem: String?

        // Devices ANet Local added that are no longer paired (or the switch is off).
        for (aid, entry) in managed.sorted(by: { $0.key < $1.key }) where wanted[aid] == nil {
            if present[aid] != nil {
                do {
                    _ = try transport("POST", "/v1/devices/remove", ["aid": aid], timeout)
                } catch let e as ServiceError where e.code == "unknown_device" {
                } catch {
                    problem = problem ?? Self.code(error)
                    continue
                }
                present[aid] = nil
                removed += 1
                log("inbox devices: removed \(entry.str("kind") ?? "device") \(entry.str("id") ?? "") (…\(aid.suffix(8)))")
            }
            managed[aid] = nil
            saveManaged(managed)
        }

        for w in paired.sorted(by: { $0.id < $1.id }) where wanted[w.aid] != nil {
            if let record = present[w.aid] {
                // In the group: changed only when ANet Local added it.
                guard let entry = managed[w.aid] else { continue }
                guard let body = Self.update(w, record: record, entry: entry) else { continue }
                do {
                    let answer = try transport("POST", "/v1/devices", body, timeout) as? JSONObject
                    present[w.aid] = answer ?? record
                    managed[w.aid] = Self.entry(w, contact: entry.bool("contact") ?? false, kept: Self.kept(answer))
                    saveManaged(managed)
                    updated += 1
                    log("inbox devices: updated \(w.kind) \(w.id) (…\(w.aid.suffix(8)))")
                } catch {
                    problem = problem ?? Self.code(error)
                }
                continue
            }
            // Not in the group: added. Recorded first, so that a device whose
            // addition was cut short is still known as ANet Local's.
            let contact = managed[w.aid]?.bool("contact") ?? false
            managed[w.aid] = Self.entry(w, contact: contact)
            saveManaged(managed)
            do {
                let answer = try transport("POST", "/v1/devices", Self.addition(w), timeout) as? JSONObject
                present[w.aid] = answer ?? ["aid": w.aid, "kind": w.kind]
                managed[w.aid] = Self.entry(w, contact: contact, kept: Self.kept(answer))
                saveManaged(managed)
                added += 1
                log("inbox devices: added \(w.kind) \(w.id) (…\(w.aid.suffix(8)))")
            } catch {
                problem = problem ?? Self.code(error)
                continue
            }
            // A card shows the Inbox's requests only from a contact marked
            // "agent": the contact is added once, when the card first joins
            // (a contact the owner deletes later is not brought back).
            if w.kind == "card" && !contact {
                addAgentContact(w.id, inbox: inbox)
                managed[w.aid] = Self.entry(w, contact: true, kept: Self.kept(present[w.aid]))
                saveManaged(managed)
            }
        }

        result["devices"] = paired.sorted { ($0.kind, $0.id) < ($1.kind, $1.id) }.map { p -> JSONObject in
            ["id": p.id, "kind": p.kind, "aid": p.aid, "name": p.name,
             "member": present[p.aid] != nil, "managed": managed[p.aid] != nil]
        }
        result["changes"] = ["added": added, "updated": updated, "removed": removed]
        if let problem {
            result["state"] = "error"
            result["detail"] = problem
        } else if !enabled {
            result["state"] = "off"
        }
        return finish(result)
    }

    /// Records the result, logs a problem once (and its end), tells the interface.
    private func finish(_ result: JSONObject) -> JSONObject {
        let state = result.str("state") ?? ""
        let note = "\(state) \(result.str("detail") ?? "")"
        if note != lastNote {
            switch state {
            case "ok": if !lastNote.isEmpty { log("inbox devices: in step with the Inbox") }
            case "off": log("inbox devices: switched off; the paired devices are not in the Inbox's group")
            case "not_installed": log("inbox devices: no ANet Inbox on this Mac; tried again at the next change")
            case "not_running": log("inbox devices: the ANet Inbox is not running; tried again at the next change")
            case "inbox_too_old":
                log("inbox devices: the ANet Inbox (\(result.str("detail") ?? "")) predates contract \(Self.minimumContract); its group is left unchanged")
            case "no_identity": log("inbox devices: the Inbox's node has no identity yet")
            default: log("inbox devices: \(result.str("detail") ?? state); tried again at the next change")
            }
            lastNote = note
        }
        lastLock.lock()
        let changed = !NSDictionary(dictionary: last.filter { $0.key != "at" }).isEqual(to: result.filter { $0.key != "at" })
        last = result
        lastLock.unlock()
        if changed, let onChange { DispatchQueue.global(qos: .utility).async(execute: onChange) }
        return result
    }

    private func decorate(_ result: JSONObject) -> JSONObject {
        var out = result
        out["enabled"] = enabled
        return out
    }

    // MARK: records

    /// The paired devices that have an AID.
    func pairedDevices() -> [Paired] {
        let rows = (try? store.query("SELECT id, name, aid, kind, inbox FROM cards WHERE aid != ''")) ?? []
        return rows.compactMap { r in
            guard let id = r["id"] as? String, let aid = r["aid"] as? String, isAID(aid) else { return nil }
            let kind = (r["kind"] as? String) == "phone" ? "phone" : "card"
            let own = ((r["name"] as? String) ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
            let name = own.isEmpty ? (kind == "phone" ? "Phone \(id)" : "ANet Card \(id)") : own
            var p = Paired(id: id, kind: kind, aid: aid, name: Self.clip(name, Self.nameBytes))
            if kind == "card", let text = r["inbox"] as? String, !text.isEmpty, let decl = JSON.object(Data(text.utf8)),
               let contract = decl.str("contract"), let features = decl["features"] as? [String] {
                p.contract = contract
                p.features = features
            }
            return p
        }
    }

    func loadManaged() -> [String: JSONObject] {
        (store.setting(Self.managedKey) as? JSONObject ?? [:]).compactMapValues { $0 as? JSONObject }
    }

    func saveManaged(_ managed: [String: JSONObject]) {
        store.setSetting(Self.managedKey, managed)
    }

    /// What ANet Local records of a device it added: its id, kind, the name
    /// it last gave the Inbox, and whether the card received the Inbox as a
    /// contact. For a card also the features it declared to the Inbox and
    /// those the Inbox kept (an Inbox keeps only the features it knows: ANet
    /// Inbox 0.3.0 does not know quiet and question.voice), so that a card
    /// is not declared again while neither changes.
    static func entry(_ p: Paired, contact: Bool, kept: [String]? = nil) -> JSONObject {
        var e: JSONObject = ["id": p.id, "kind": p.kind, "name": p.name, "contact": contact]
        if p.kind == "card" {
            e["features"] = p.features
            if let kept { e["kept"] = kept }
        }
        return e
    }

    /// The body that adds a device.
    static func addition(_ p: Paired) -> JSONObject {
        p.kind == "phone"
            ? ["aid": p.aid, "kind": "phone", "name": p.name, "contract": phoneContract, "features": phoneFeatures]
            : ["aid": p.aid, "kind": "card", "name": p.name, "contract": p.contract, "features": p.features]
    }

    /// The body that brings a device ANet Local added up to date, or nil
    /// when nothing changed: a new kind; a new name in ANet Local (a name
    /// the device declared itself stays until the owner renames it here);
    /// for a card, the contract and features of its firmware. A phone keeps
    /// what it declared with hello. The highest risk the device may approve
    /// is kept, never raised.
    static func update(_ p: Paired, record d: JSONObject, entry: JSONObject) -> JSONObject? {
        let kindChanged = (d.str("kind") ?? "") != p.kind
        let renamed = (entry.str("name") ?? "") != p.name
        let features = (d["features"] as? [String]) ?? []
        let contract = d.str("contract") ?? ""
        var declare = false
        if p.kind == "card" {
            // Declared again when the record differs, unless it is what the
            // Inbox kept of the same declaration the last time.
            let keptBefore = Set(entry["features"] as? [String] ?? []) == Set(p.features)
                && (entry["kept"] as? [String]).map { Set($0) == Set(features) } == true
            declare = (Set(features) != Set(p.features) && !keptBefore) || (contract.isEmpty ? "1.0" : contract) != p.contract
        }
        guard kindChanged || renamed || declare else { return nil }
        var body: JSONObject = ["aid": p.aid, "kind": p.kind, "name": renamed ? p.name : (d.str("name") ?? p.name)]
        if kindChanged {
            let fresh = addition(p)
            body["contract"] = fresh["contract"]
            body["features"] = fresh["features"]
            return body
        }
        if p.kind == "card" {
            body["contract"] = p.contract
            body["features"] = p.features
        } else {
            body["features"] = features
            if !contract.isEmpty { body["contract"] = contract }
        }
        if var limits = d.obj("limits"), (limits.int("text") ?? 0) > 0 {
            let risk = min(limits.int("max_risk") ?? 0, d.int("max_risk") ?? (limits.int("max_risk") ?? 0))
            limits["max_risk"] = risk
            body["limits"] = limits
        }
        return body
    }

    /// The features of the Inbox's record of a device, as it answered a change.
    static func kept(_ record: JSONObject?) -> [String]? { record?["features"] as? [String] }

    /// The Inbox appears on a card as a contact marked "agent" (as after
    /// pairing with an Inbox elsewhere), so that the card shows its requests.
    private func addAgentContact(_ card: String, inbox: Inbox) {
        do {
            try gateway.states.addContact(card, ["aid": inbox.aid, "name": Self.shownName(inbox.name), "card": "AGENT",
                                                 "added": Int(Date().timeIntervalSince1970), "role": "agent"])
        } catch {
            log("inbox devices: the Inbox is not a contact of card \(card): \(error)")
        }
    }

    // MARK: helpers

    static func inbox(_ status: JSONObject) -> Inbox {
        Inbox(aid: status.str("aid") ?? "", name: status.str("name") ?? "", version: status.str("version") ?? "",
              contract: status.str("contract") ?? "")
    }

    /// The Inbox's name as devices show it: this Mac's name when the Inbox
    /// has none; at most 32 bytes.
    static func shownName(_ name: String) -> String {
        let n = name.trimmingCharacters(in: .whitespacesAndNewlines)
        return clip(n.isEmpty ? Pairing.displayName : n, nameBytes)
    }

    static func code(_ error: Error) -> String {
        (error as? ServiceError)?.code ?? "\(error)"
    }

    /// Whether contract version `v` ("1.1"; "" is 1.0) is at least `want`.
    static func atLeast(_ v: String, _ want: String) -> Bool {
        func parts(_ s: String) -> (Int, Int) {
            let p = (s.isEmpty ? "1.0" : s).split(separator: ".").map { Int($0) ?? 0 }
            return (p.first ?? 0, p.count > 1 ? p[1] : 0)
        }
        let (a, b) = parts(v), (c, d) = parts(want)
        return a > c || (a == c && b >= d)
    }

    /// At most `max` bytes of UTF-8, cut at a character boundary and ended
    /// with an ellipsis, as the Inbox shortens names.
    static func clip(_ s: String, _ max: Int) -> String {
        if s.utf8.count <= max { return s }
        var out = ""
        for ch in s {
            if out.utf8.count + String(ch).utf8.count + "…".utf8.count > max { break }
            out.append(ch)
        }
        while out.last == " " || out.last == "\t" || out.last == "\n" { out.removeLast() }
        return out + "…"
    }
}
