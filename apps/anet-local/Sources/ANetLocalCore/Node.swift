import Foundation

/// The user's ANet node: the standard anet daemon, with its data in
/// ~/.anet. ANet Local starts it, reads its state, declares the capabilities
/// it serves, and edits who may call them.
public final class Node {
    public struct Status {
        public var running = false
        public var aid = ""
        public var name = ""
        public var hub = ""
        public var hubState = "none"
        public var version = ""
        public var message = ""
        public func json() -> JSONObject {
            ["running": running, "aid": aid, "name": name, "hub": hub, "hubState": hubState, "version": version, "message": message]
        }
    }

    public let binary: String
    private let data = Paths.anetData
    private var cached: (Date, Status)?
    private let lock = NSLock()

    public init() {
        let bundled: String? = Bundle.main.resourceURL.map { $0.appendingPathComponent("bin/anet").path }
        // An anet the user installed comes first: the daemon and the command
        // that controls it should be the same version.
        let listed: [String?] = [
            Paths.home.appendingPathComponent(".local/bin/anet").path,
            "/opt/homebrew/bin/anet", "/usr/local/bin/anet",
            bundled,
        ]
        let candidates = listed.compactMap { $0 }
        // ANETLOCAL_ANET: another anet command (tests use one that does not exist).
        if let override = ProcessInfo.processInfo.environment["ANETLOCAL_ANET"] {
            binary = override
        } else {
            binary = candidates.first { FileManager.default.isExecutableFile(atPath: $0) } ?? "anet"
        }
    }

    /// The outcome of one anet command: exit status, the two output streams
    /// apart, whether it ran past its time limit, and why it could not start.
    public struct CommandResult {
        public var status: Int32 = -1
        public var stdout = ""
        public var stderr = ""
        public var timedOut = false
        public var launchError = ""
        /// Both streams, standard output first (for messages shown to the owner).
        public var combined: String {
            stderr.isEmpty ? stdout : (stdout.isEmpty ? stderr : stdout + "\n" + stderr)
        }
    }

    /// Runs the anet command line with a time limit that holds even when the
    /// command prints nothing. The streams are read apart, so that a warning
    /// on standard error never breaks JSON on standard output. A command that
    /// outlives its limit is asked to end (this process's own child, by its
    /// handle); its result says so.
    public func execute(_ args: [String], timeout: TimeInterval = 30) -> CommandResult {
        var result = CommandResult()
        let p = Process()
        p.executableURL = URL(fileURLWithPath: binary)
        p.arguments = args
        // The environment is passed on as it is: setting ANET_DATA_DIR here
        // would make anet treat the call as an explicit identity selection.
        p.environment = ProcessInfo.processInfo.environment
        p.standardInput = FileHandle.nullDevice
        let outPipe = Pipe(), errPipe = Pipe()
        p.standardOutput = outPipe
        p.standardError = errPipe
        let outBuffer = OutputBuffer(), errBuffer = OutputBuffer()
        outPipe.fileHandleForReading.readabilityHandler = { h in outBuffer.read(from: h) }
        errPipe.fileHandleForReading.readabilityHandler = { h in errBuffer.read(from: h) }
        let exited = DispatchSemaphore(value: 0)
        p.terminationHandler = { _ in exited.signal() }
        do { try p.run() } catch {
            outPipe.fileHandleForReading.readabilityHandler = nil
            errPipe.fileHandleForReading.readabilityHandler = nil
            result.launchError = "\(error)"
            return result
        }
        var finished = exited.wait(timeout: .now() + timeout) == .success
        if !finished {
            result.timedOut = true
            p.terminate()
            finished = exited.wait(timeout: .now() + 5) == .success
        }
        // Output written just before the exit may still be in the pipes; a
        // daemon started by the command may keep them open, so the wait is short.
        Thread.sleep(forTimeInterval: 0.05)
        outPipe.fileHandleForReading.readabilityHandler = nil
        errPipe.fileHandleForReading.readabilityHandler = nil
        result.stdout = outBuffer.text
        result.stderr = errBuffer.text
        result.status = finished ? p.terminationStatus : -1
        return result
    }

    /// Runs the anet command line; returns its exit status and its output
    /// (standard output, then standard error).
    @discardableResult
    public func run(_ args: [String], timeout: TimeInterval = 30) -> (Int32, String) {
        let r = execute(args, timeout: timeout)
        if !r.launchError.isEmpty { return (-1, r.launchError) }
        return (r.timedOut ? -1 : r.status, r.combined)
    }

    public func status(refresh: Bool = false) -> Status {
        lock.lock()
        if !refresh, let (at, s) = cached, Date().timeIntervalSince(at) < 10 {
            lock.unlock()
            return s
        }
        lock.unlock()
        var s = Status()
        let r = execute(["status", "--json"], timeout: 15)
        let out = r.stdout
        if !r.timedOut, r.status == 0, let start = out.firstIndex(of: "{"), let d = JSON.object(Data(out[start...].utf8)) {
            s.running = controlReachable()
            s.aid = d.str("aid") ?? ""
            s.name = d.str("name") ?? ""
            s.version = d.str("version") ?? ""
            let hub = d.obj("hub") ?? [:]
            s.hub = hub.str("url") ?? d.str("hub_url") ?? ""
            s.hubState = hub.str("state") ?? "none"
            s.message = hub.str("message") ?? ""
        } else {
            s.message = Node.describe(r, command: "anet status --json")
        }
        lock.lock()
        cached = (Date(), s)
        lock.unlock()
        return s
    }

    /// The node's AID as last read, without asking the node (may be empty).
    public func cachedAID() -> String {
        lock.lock(); defer { lock.unlock() }
        return cached?.1.aid ?? ""
    }

    /// Starts the daemon in the background when it is not running.
    public func ensureRunning() {
        if controlReachable() { return }
        let (code, out) = run(["up"], timeout: 60)
        Log.info("node up code=\(code) \(out.split(separator: "\n").first ?? "")")
        _ = status(refresh: true)
    }

    public func restart() {
        let (c1, _) = run(["stop"], timeout: 60)
        let (c2, out) = run(["up"], timeout: 60)
        Log.info("node restart stop=\(c1) up=\(c2) \(out.split(separator: "\n").first ?? "")")
        _ = status(refresh: true)
    }

    /// `anet version`: whether the command runs, and its first line.
    public func version() -> (ok: Bool, text: String) {
        guard binary.hasPrefix("/"), FileManager.default.isExecutableFile(atPath: binary) else { return (false, "") }
        let (code, out) = run(["version"], timeout: 15)
        return (code == 0, out.split(separator: "\n").first.map(String.init) ?? "")
    }

    /// `anet doctor --json`: what the data directory holds (identity, hub,
    /// control plane), read without the daemon.
    public func doctor() -> JSONObject? { doctorReport().json }

    /// `anet doctor --json` with the reason when it gives no report. Doctor
    /// reports failing checks inside its JSON, so the report is used whatever
    /// the exit status; only a run without a JSON object counts as no answer.
    public func doctorReport() -> (json: JSONObject?, problem: String) {
        let r = execute(["doctor", "--json"], timeout: 60)
        if !r.timedOut, let start = r.stdout.firstIndex(of: "{"),
           let d = JSON.object(Data(r.stdout[start...].utf8)), d["checks"] != nil || d["identity"] != nil {
            return (d, "")
        }
        let problem = Node.describe(r, command: "anet doctor --json")
        Log.info("node doctor: \(problem)")
        return (nil, problem)
    }

    /// One line that says why a command gave no usable answer.
    static func describe(_ r: CommandResult, command: String) -> String {
        if !r.launchError.isEmpty { return "\(command) could not be started: \(r.launchError)" }
        let firstLine: (String) -> String = { text in
            let line = text.split(whereSeparator: \.isNewline).map { $0.trimmingCharacters(in: .whitespaces) }
                .first { !$0.isEmpty } ?? ""
            return line.count > 200 ? String(line.prefix(200)) + "…" : line
        }
        let said = firstLine(r.stderr).isEmpty ? firstLine(r.stdout) : firstLine(r.stderr)
        if r.timedOut { return "\(command) did not finish within its time limit" + (said.isEmpty ? "" : ": \(said)") }
        if r.status != 0 { return "\(command) exited with status \(r.status)" + (said.isEmpty ? "" : ": \(said)") }
        return "\(command) printed no JSON report" + (said.isEmpty ? "" : ": \(said)")
    }

    /// `anet hub-register <url> --name <name> --passphrase-later`, as the
    /// installed anet's own setup guide (`anet guide setup`) describes it.
    /// The recovery passphrase is set by the user later, in a terminal.
    public func registerHub(_ url: String, name: String) -> (Int32, String) {
        let r = run(["hub-register", url, "--name", name, "--passphrase-later"], timeout: 120)
        Log.info("node hub-register code=\(r.0) \(r.1.split(separator: "\n").first ?? "")")
        _ = status(refresh: true)
        return r
    }

    /// Whether config.json declares every offer: at ANet Local's socket, or
    /// (as declare leaves it) by another backend that had the id first.
    public func declares(_ offers: [Offer]) -> Bool {
        let caps = (config().obj("modules")?.obj("service")?["capabilities"] as? [JSONObject]) ?? []
        return Set(offers.map(\.id)).isSubset(of: Set(caps.compactMap { $0.str("id") }))
    }

    // MARK: control plane (loopback, bearer token)

    private func config() -> JSONObject {
        JSON.object((try? Data(contentsOf: data.appendingPathComponent("config.json"))) ?? Data()) ?? [:]
    }

    private func controlEndpoint() -> (UInt16, String)? {
        guard let addr = config().str("control_addr"), let portText = addr.split(separator: ":").last,
              let port = UInt16(portText),
              let token = try? String(contentsOf: data.appendingPathComponent("control_token.txt"), encoding: .utf8) else { return nil }
        return (port, token.trimmingCharacters(in: .whitespacesAndNewlines))
    }

    public func controlReachable() -> Bool {
        guard let (port, token) = controlEndpoint() else { return false }
        return (try? LoopbackHTTP.fetch(port: port, method: "GET", target: "/status",
                                         headers: ["Authorization": "Bearer \(token)"], timeout: 5))?.0 == 200
    }

    public func control(_ path: String, _ body: JSONObject) throws -> JSONObject {
        guard let (port, token) = controlEndpoint() else { throw ServiceError(503, "node_not_running") }
        let (status, data) = try LoopbackHTTP.fetch(port: port, method: "POST", target: path,
                                                    headers: ["Authorization": "Bearer \(token)", "Content-Type": "application/json"],
                                                    body: JSON.data(body), timeout: 60)
        let obj = JSON.object(data) ?? [:]
        guard status == 200 else { throw ServiceError(status, "node_refused", obj.str("error") ?? "status \(status)") }
        return obj
    }

    public func allowPeer(_ aid: String) throws { _ = try control("/peers/allow", ["aid": aid]) }
    public func removePeer(_ aid: String) throws { _ = try control("/peers/remove", ["aid": aid]) }
    public func peers() -> [JSONObject] {
        ((try? control("/peers/list", [:]))?["peers"] as? [JSONObject]) ?? []
    }

    // MARK: local A2A (loopback, its own token)

    public func a2aEndpoint() -> (UInt16, String)? {
        let dir = data.appendingPathComponent("modules/a2a")
        guard let addr = try? String(contentsOf: dir.appendingPathComponent("a2a_addr.txt"), encoding: .utf8),
              let token = try? String(contentsOf: dir.appendingPathComponent("a2a_token.txt"), encoding: .utf8),
              let port = UInt16(addr.trimmingCharacters(in: .whitespacesAndNewlines).split(separator: ":").last ?? "") else { return nil }
        let host = addr.split(separator: ":").first.map(String.init) ?? ""
        guard host == "127.0.0.1" || host == "localhost" else { return nil }
        return (port, token.trimmingCharacters(in: .whitespacesAndNewlines))
    }

    // MARK: capabilities served through the node

    public struct Offer {
        public var id: String
        public var name: String
        public var description: String
        public var scope: Scope
        public var files: (count: Int, maxBytes: Int, types: [String])?
        public var tags: [String]
    }

    /// ANet Local's declarations, wherever its socket was at the time.
    private func isOurs(_ cap: JSONObject, prefix: String) -> Bool {
        let url = cap.str("url") ?? ""
        return url.hasPrefix(prefix) || url.contains("/anet-local.sock:/v1/cap/")
    }

    /// Declares every capability ANet Local can serve in the node's service
    /// module (config.json). The node reads modules at start, so a changed
    /// declaration restarts it; this happens on first launch and when an
    /// update adds a capability. Who may call each capability is decided
    /// separately (publish), without a restart. Capabilities of other
    /// backends are left as they are.
    ///
    /// `extra`: the ANet Inbox's entries (its service.d drop-ins); ANet Local
    /// writes them for it, so that this file has one writer.
    @discardableResult
    public func declare(offers: [Offer], socket: URL, tokenFile: URL, extra: [JSONObject] = []) throws -> Bool {
        let url = data.appendingPathComponent("config.json")
        let current = config()
        guard !current.isEmpty else { throw ServiceError(503, "node_not_initialised", "\(url.path) is missing") }
        var cfg = current
        let prefix = "unix://\(socket.path):"
        var modules = cfg.obj("modules") ?? [:]
        var service = modules.obj("service") ?? [:]
        var caps = (service["capabilities"] as? [JSONObject] ?? []).filter { !isOurs($0, prefix: prefix) && !MacInbox.isInbox($0) }
        let others = Set(caps.compactMap { $0.str("id") })
        for offer in offers where !others.contains(offer.id) {
            caps.append(["id": offer.id, "url": "\(prefix)/v1/cap/\(offer.id)", "name": offer.name,
                         "description": offer.description, "token_file": tokenFile.path, "tags": offer.tags,
                         "timeout_ms": 120000])
        }
        let taken = Set(caps.compactMap { $0.str("id") })
        for cap in extra where !taken.contains(cap.str("id") ?? "") {
            caps.append(cap)
        }
        service["capabilities"] = caps
        modules["service"] = service
        cfg["modules"] = modules
        guard JSON.string(current) != JSON.string(cfg) else { return false }
        try write(cfg, original: current, editable: ["modules"])
        Log.info("node: declared \(offers.count) capabilities; restarting the node")
        if controlReachable() { try restartOrRollBack() }
        return true
    }

    var configURL: URL { data.appendingPathComponent("config.json") }
    var previousURL: URL { data.appendingPathComponent("config.json.anetlocal-prev") }

    /// Writes config.json after checking that every section ANet Local does
    /// not edit comes out exactly as it went in (types included). Keeps the
    /// first original (…-backup) and the one just replaced (…-prev).
    func write(_ cfg: JSONObject, original: JSONObject, editable: Set<String>) throws {
        let out = JSON.data(cfg, pretty: true)
        guard let reparsed = JSON.object(out) else { throw ServiceError(500, "config_write_refused", "unreadable result") }
        func raw(_ v: Any?) -> String {
            guard let v else { return "absent" }
            return (try? JSONSerialization.data(withJSONObject: [v], options: [.sortedKeys, .fragmentsAllowed]))
                .map { String(decoding: $0, as: UTF8.self) } ?? "unwritable"
        }
        for key in Set(original.keys).union(reparsed.keys) where !editable.contains(key) {
            guard raw(original[key]) == raw(reparsed[key]) else {
                Log.info("node: refused to write config.json: section \(key) would change")
                throw ServiceError(500, "config_write_refused", "section \(key) would change")
            }
        }
        let backup = data.appendingPathComponent("config.json.anetlocal-backup")
        if !FileManager.default.fileExists(atPath: backup.path) {
            try? FileManager.default.copyItem(at: configURL, to: backup)
            chmod(backup.path, 0o600)
        }
        try? FileManager.default.removeItem(at: previousURL)
        try? FileManager.default.copyItem(at: configURL, to: previousURL)
        chmod(previousURL.path, 0o600)
        try out.write(to: configURL, options: .atomic)
        chmod(configURL.path, 0o600)
    }

    /// Restarts the node; if it does not come back with the new
    /// configuration, puts the previous one back and starts it again.
    func restartOrRollBack() throws {
        restart()
        for _ in 0..<20 where !controlReachable() { Thread.sleep(forTimeInterval: 0.5) }
        if controlReachable() { return }
        Log.info("node: did not start with the new configuration; restoring the previous one")
        if FileManager.default.fileExists(atPath: previousURL.path) {
            try? FileManager.default.removeItem(at: configURL)
            try? FileManager.default.copyItem(at: previousURL, to: configURL)
            chmod(configURL.path, 0o600)
        }
        let (code, out) = run(["up"], timeout: 60)
        Log.info("node: restored; up=\(code) \(out.split(separator: "\n").first ?? "")")
        _ = status(refresh: true)
        throw ServiceError(500, "node_rejected_config", String(out.prefix(300)))
    }

    /// Sets which declared capabilities are offered on the network: "people"
    /// as allow_only (only callers on the allow list), "public" to anyone;
    /// "mine" and "off" are not listed. Entries of other capabilities are kept.
    ///
    /// `extra`: the ANet Inbox's public entries; `previousExtra`: the ids it
    /// had before, removed when it no longer declares them.
    public func publish(offers: [Offer], extra: [JSONObject] = [], previousExtra: Set<String> = []) throws {
        let extraIDs = Set(extra.compactMap { $0.str("id") })
        let ours = Set(offers.map(\.id)).union(extraIDs).union(previousExtra)
        let current = (config().obj("inbound")?["public_capabilities"] as? [JSONObject]) ?? []
        var list = current.filter { !ours.contains($0.str("id") ?? "") }
        list.append(contentsOf: extra)
        for offer in offers where offer.scope == .people || offer.scope == .public {
            var pub: JSONObject = ["id": offer.id, "allow_only": offer.scope == .people, "per_caller_per_min": 30,
                                   "per_caller_inflight": 2, "max_args_bytes": 65536]
            if let f = offer.files {
                pub["files"] = ["count": f.count, "max_bytes": f.maxBytes, "types": f.types]
                pub["discard"] = true
            }
            list.append(pub)
        }
        func canonical(_ l: [JSONObject]) -> String { JSON.string(l.sorted { ($0.str("id") ?? "") < ($1.str("id") ?? "") }) }
        guard canonical(list) != canonical(current) else { return }
        if controlReachable() {
            _ = try control("/inbound/policy", ["public_capabilities": list])
        } else {
            // The node is not running: write the file; it is read at start.
            let original = config()
            var cfg = original
            var inbound = cfg.obj("inbound") ?? ["policy": "closed"]
            inbound["public_capabilities"] = list
            cfg["inbound"] = inbound
            try write(cfg, original: original, editable: ["inbound"])
        }
        Log.info("node: offered \(offers.filter { $0.scope == .people || $0.scope == .public }.map { "\($0.id)=\($0.scope.rawValue)" })")
    }

    /// The node's inbound state as the control API reports it.
    public func inbound() -> JSONObject { (try? control("/inbound/policy", [:])) ?? [:] }
}

/// Who may use a capability.
public enum Scope: String, CaseIterable {
    case off       // not served
    case mine      // only the user's own cards (through the gateway)
    case people    // also chosen ANet users (allow list)
    case `public`  // anyone on the network
}

/// Collects what a command writes to one stream; filled from the pipe's
/// reading handler on another thread.
final class OutputBuffer: @unchecked Sendable {
    private let lock = NSLock()
    private var data = Data()

    func read(from handle: FileHandle) {
        let chunk = handle.availableData
        if chunk.isEmpty {
            handle.readabilityHandler = nil
            return
        }
        lock.lock(); data.append(chunk); lock.unlock()
    }

    var text: String {
        lock.lock(); defer { lock.unlock() }
        return String(decoding: data, as: UTF8.self)
    }
}
