import Foundation

/// What the node setup reads from the node and asks it to do. The live host
/// uses the installed anet command (Node); tests use a stub.
public protocol NodeSetupHost: AnyObject {
    /// `anet version`: whether it ran, its first line, and the command's path.
    func anetVersion() -> (ok: Bool, text: String, path: String)
    /// The data directory's state (`anet doctor --json`, no daemon needed); nil if it cannot be read.
    func facts() -> NodeFacts?
    /// `anet up`: starts the node; on a data directory without a node it first creates the identity.
    func startNode() -> (Int32, String)
    /// `anet hub-register <url> --name <name> --passphrase-later`.
    func registerHub(_ url: String, name: String) -> (Int32, String)
    /// Whether the node's control plane answers.
    func nodeRunning() -> Bool
    /// Whether the node's configuration declares ANet Local's capabilities.
    func capabilitiesDeclared() -> Bool
    /// Declares the capabilities and offers them as the service settings say; the problem, if any.
    func syncCapabilities() -> String?
}

/// The facts of `anet doctor --json` that the setup decides on.
public struct NodeFacts {
    public var identity = false
    public var aid = ""
    public var hubURL = ""
    public var hubRegistered = false
    /// The doctor's "hub" check: reason, detail and the command it names.
    public var hubReason = ""
    public var hubDetail = ""
    public var hubHint = ""
    /// The doctor's "identity.recovery" check when it is not ok (the passphrase is set in a terminal).
    public var recoveryDetail = ""
    public var recoveryHint = ""

    public init() {}

    public init(doctor d: JSONObject) {
        identity = d.obj("identity")?.bool("present") ?? false
        aid = d.obj("identity")?.str("aid") ?? ""
        hubURL = d.obj("hub")?.str("url") ?? ""
        hubRegistered = d.obj("hub")?.bool("registered") ?? false
        for check in d["checks"] as? [JSONObject] ?? [] {
            let hint = check.str("hint") == "-" ? "" : (check.str("hint") ?? "")
            switch check.str("id") {
            case "hub":
                hubReason = check.str("reason") ?? ""
                hubDetail = check.str("detail") ?? ""
                hubHint = hint
            case "identity.recovery" where check.str("status") != "ok":
                recoveryDetail = check.str("detail") ?? ""
                recoveryHint = hint
            default: break
            }
        }
    }
}

/// POST /api/node/setup: the steps that make this Mac a node on ANet, in
/// order: anet installed, identity present, registered with a hub, node
/// running, capabilities declared. Each step reports one outcome:
///
/// - ok: already in place, nothing was done;
/// - done: done now;
/// - needs_action: cannot be done by ANet Local with the installed anet
///   (reason, detail, and the command or input it needs);
/// - failed: tried and failed (reason, detail);
/// - skipped: an earlier step is missing.
///
/// Running the setup again changes nothing that is in place: an identity is
/// never replaced, a hub never joined twice, the node not restarted unless
/// the capability declaration changes.
public enum NodeSetup {
    public static let stepIDs = ["installed", "identity", "hub", "running", "capabilities"]
    public static let defaultHub = "https://hub.agentnetwork.org.cn"

    /// A hub address: https, or http on the loopback address.
    public static func validHub(_ s: String) -> Bool {
        guard let u = URL(string: s), let host = u.host, !host.isEmpty, u.user == nil, u.query == nil else { return false }
        return u.scheme == "https" || (u.scheme == "http" && ["127.0.0.1", "localhost", "::1"].contains(host))
    }

    /// A node name: 1 to 64 characters, no control characters.
    public static func validName(_ s: String) -> Bool {
        !s.isEmpty && s.count <= 64 && !s.unicodeScalars.contains { CharacterSet.controlCharacters.contains($0) }
    }

    static func tail(_ text: String, _ n: Int = 600) -> String {
        let t = text.trimmingCharacters(in: .whitespacesAndNewlines)
        return t.count <= n ? t : "…" + t.suffix(n)
    }

    public static func run(_ host: NodeSetupHost, hub: String?, name: String?) -> JSONObject {
        var steps: [JSONObject] = []
        func add(_ id: String, _ outcome: String, _ detail: String = "", reason: String? = nil, command: String? = nil,
                 extra: JSONObject = [:]) {
            var s: JSONObject = extra
            s["id"] = id
            s["outcome"] = outcome
            s["detail"] = detail
            s["reason"] = reason ?? ""
            if let command { s["command"] = command }
            steps.append(s)
        }
        func skipRest(after id: String, reason: String) {
            for rest in stepIDs.drop(while: { $0 != id }).dropFirst() { add(rest, "skipped", reason: reason) }
        }
        func finish() -> JSONObject {
            let good = steps.allSatisfy { ["ok", "done"].contains($0.str("outcome") ?? "") }
            return ["ok": good, "steps": steps]
        }

        // 1. anet installed
        let version = host.anetVersion()
        guard version.ok else {
            add("installed", "needs_action", "anet was not found at \(version.path); ANet One installs it",
                reason: "anet_not_installed")
            skipRest(after: "installed", reason: "anet_not_installed")
            return finish()
        }
        add("installed", "ok", version.text, extra: ["path": version.path])

        // 2. identity present (the first `anet up` creates it)
        guard var facts = host.facts() else {
            add("identity", "failed", "anet doctor --json gave no answer", reason: "doctor_failed")
            skipRest(after: "identity", reason: "doctor_failed")
            return finish()
        }
        var advice: JSONObject = [:]
        if facts.identity {
            if !facts.recoveryHint.isEmpty { advice = ["advice": ["detail": facts.recoveryDetail, "command": facts.recoveryHint]] }
            add("identity", "ok", facts.aid, extra: advice)
        } else {
            let (code, out) = host.startNode()
            guard let after = host.facts(), after.identity else {
                add("identity", "failed", tail(out), reason: code == 0 ? "identity_missing" : "anet_up_failed")
                skipRest(after: "identity", reason: "identity_missing")
                return finish()
            }
            facts = after
            if !facts.recoveryHint.isEmpty { advice = ["advice": ["detail": facts.recoveryDetail, "command": facts.recoveryHint]] }
            add("identity", "done", facts.aid, extra: advice)
        }

        // 3. registered with a hub
        let wantedHub = (hub ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        let wantedName = (name ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        let joinCommand = "anet hub-register <hub> --name <name> --passphrase-later"
        if facts.hubRegistered {
            add("hub", "ok", facts.hubURL, extra: ["hub": facts.hubURL])
        } else if !facts.hubURL.isEmpty {
            // Joined but not admitted yet (or held back): the node finishes on its own; not registered twice.
            add("hub", "needs_action", facts.hubDetail.isEmpty ? "waiting for the hub at \(facts.hubURL)" : facts.hubDetail,
                reason: facts.hubReason.isEmpty ? "hub_pending" : facts.hubReason,
                command: facts.hubHint.isEmpty ? nil : facts.hubHint, extra: ["hub": facts.hubURL])
        } else if wantedHub.isEmpty || wantedName.isEmpty {
            add("hub", "needs_action", "give the hub's address and a name for this node (hub, name)",
                reason: wantedHub.isEmpty ? "hub_required" : "name_required", command: joinCommand,
                extra: ["suggestedHub": defaultHub])
        } else if !validHub(wantedHub) {
            add("hub", "needs_action", "the hub address must be an https URL", reason: "bad_hub")
        } else if !validName(wantedName) {
            add("hub", "needs_action", "the name has 1 to 64 characters", reason: "bad_name")
        } else {
            // anet's setup guide starts the node before it joins a hub.
            if !host.nodeRunning() { _ = host.startNode() }
            let (code, out) = host.registerHub(wantedHub, name: wantedName)
            let after = host.facts() ?? facts
            let admit = out.split(separator: "\n").map { $0.trimmingCharacters(in: .whitespaces) }
                .first { $0.hasPrefix("anet-hub admit ") }
            if after.hubRegistered {
                add("hub", "done", after.hubURL, extra: ["hub": after.hubURL])
            } else if let admit {
                add("hub", "needs_action", "the hub admits by AID: send this line to its operator; joining then finishes on its own",
                    reason: "hub_admission_pending", command: admit, extra: ["hub": wantedHub])
            } else {
                add("hub", "failed", tail(out), reason: code == 0 ? (after.hubReason.isEmpty ? "not_registered" : after.hubReason)
                                                           : "hub_register_failed", extra: ["hub": wantedHub])
            }
        }

        // 4. running
        var running = host.nodeRunning()
        if running {
            add("running", "ok")
        } else {
            let (_, out) = host.startNode()
            running = host.nodeRunning()
            if running { add("running", "done") } else { add("running", "failed", tail(out), reason: "node_not_running") }
        }

        // 5. capabilities declared (and offered as the service settings say)
        if !running {
            add("capabilities", "skipped", reason: "node_not_running")
        } else {
            let before = host.capabilitiesDeclared()
            if let problem = host.syncCapabilities() {
                add("capabilities", "failed", tail(problem), reason: "sync_failed")
            } else if host.capabilitiesDeclared() {
                add("capabilities", before ? "ok" : "done")
            } else {
                add("capabilities", "failed", "the node's configuration does not list the capabilities", reason: "not_declared")
            }
        }
        return finish()
    }
}

/// The setup against the installed anet and this engine.
final class LiveNodeSetupHost: NodeSetupHost {
    let engine: Engine
    init(engine: Engine) { self.engine = engine }

    func anetVersion() -> (ok: Bool, text: String, path: String) {
        let v = engine.node.version()
        return (v.ok, v.text, engine.node.binary)
    }

    func facts() -> NodeFacts? { engine.node.doctor().map(NodeFacts.init(doctor:)) }

    func startNode() -> (Int32, String) {
        let r = engine.node.run(["up"], timeout: 60)
        Log.info("node setup: up code=\(r.0) \(r.1.split(separator: "\n").first ?? "")")
        for _ in 0..<20 where !engine.node.controlReachable() { Thread.sleep(forTimeInterval: 0.5) }
        _ = engine.node.status(refresh: true)
        return r
    }

    func registerHub(_ url: String, name: String) -> (Int32, String) { engine.node.registerHub(url, name: name) }

    func nodeRunning() -> Bool { engine.node.controlReachable() }

    func capabilitiesDeclared() -> Bool { engine.node.declares(engine.services.offers()) }

    func syncCapabilities() -> String? { engine.sync() }
}
