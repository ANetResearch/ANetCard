import CryptoKit
import Foundation

/// The terminal gateway: ANet Cards on the local network reach the user's
/// node through it. Requests are signed with the card's secret
/// (HMAC-SHA256 over method, path, time, nonce and length); the secret never
/// travels. Capabilities this Mac serves are answered here, as A2A tasks of
/// a local agent listed first; everything else passes through unchanged to
/// the node's local A2A interface.
public final class Gateway {
    static let signPrefix = "ANETCARD-HMAC-SHA256"
    static let clockWindow: TimeInterval = 300

    let store: Store
    let node: Node
    let services: Services
    let port: UInt16
    private var server: HTTPServer?
    private var nonces: [String: Date] = [:]
    private var active: [String: Int] = [:]
    private var tasks: [String: JSONObject] = [:]   // recent local tasks, for GetTask
    private var taskOrder: [String] = []
    private let lock = NSLock()
    public var pairing: Pairing?
    /// The card state documents (GET/PUT /v2/card/state).
    public let states: CardStates
    /// Copies of the cards' messages (POST /v2/archive).
    public let archive: Archive
    /// Firmware images for the cards (GET /v2/firmware/…).
    public let firmware = FirmwareStore()
    /// Cards were paired, revoked, or reported a new AID (the node's allow list follows).
    public var onCardsChanged: (() -> Void)?

    static let v2Paths: Set<String> = ["/v2/voice/turn", "/v2/text/turn", "/v2/card/state", "/v2/archive", "/v2/device/forget"]
    /// Routes that only cards use (their state document, message copies and firmware).
    static let cardOnlyPaths: Set<String> = ["/v2/card/state", "/v2/archive"]

    /// The kinds of paired device: ANet Cards, and the owner's phones
    /// (paired with a pairing offer). Both are the owner's own devices:
    /// their calls are in the "card" limit class.
    public static let deviceKinds = ["card", "phone"]

    /// The address the gateway listens on: every interface, or loopback in tests.
    let bindHost: String

    /// The gateway's standard port.
    public static let standardPort: UInt16 = 47300
    /// The port this process uses: ANETLOCAL_GATEWAY_PORT, else 47300.
    public static var configuredPort: UInt16 {
        UInt16(ProcessInfo.processInfo.environment["ANETLOCAL_GATEWAY_PORT"] ?? "") ?? standardPort
    }

    public init(store: Store, node: Node, services: Services,
                port: UInt16 = Gateway.configuredPort,
                bindHost: String = "0.0.0.0") {
        self.store = store
        self.node = node
        self.services = services
        self.port = port
        self.bindHost = bindHost
        states = CardStates(store: store)
        archive = Archive(store: store, services: services, states: states)
    }

    public func start() throws {
        let s = HTTPServer(address: .tcp(host: bindHost, port: port), acceptsChunked: true) { [weak self] req, w in self?.handle(req, w) }
        try s.start()
        server = s
    }

    /// Closes the listening socket: the port is free when this returns.
    public func stop() {
        server?.stop()
        server = nil
    }

    // MARK: cards

    public func cards() -> [JSONObject] {
        let now = Date().timeIntervalSince1970
        let since = now - 86400
        let counts = Dictionary(uniqueKeysWithValues: ((try? store.query(
            "SELECT caller, COUNT(*) AS n FROM usage WHERE caller_kind = 'card' AND at >= ? GROUP BY caller", [since])) ?? [])
            .compactMap { r -> (String, Int)? in
                guard let c = r["caller"] as? String else { return nil }
                return (c, r["n"] as? Int ?? 0)
            })
        return ((try? store.query("SELECT id, name, enrolled, last_seen, last_ip, aid, kind FROM cards ORDER BY kind, id")) ?? []).map { r in
            let id = r["id"] as? String ?? ""
            let seen = r["last_seen"] as? Double ?? 0
            let st = states.summary(id)
            return ["id": id, "kind": r["kind"] as? String ?? "card", "name": r["name"] ?? "", "enrolled": r["enrolled"] ?? 0, "lastSeen": seen,
                    "online": now - seen < 180, "address": r["last_ip"] ?? "", "calls24h": counts[id] ?? 0,
                    "hasSecret": Secrets.has("card.\(id)"), "aid": r["aid"] ?? "", "displayName": st.name,
                    "stateRev": st.rev, "contacts": st.contacts.count, "pending": st.pending]
        }
    }

    /// The paired card with this ANet AID (a call through the hub from the user's own card).
    public func card(forAID aid: String) -> String? {
        guard !aid.isEmpty else { return nil }
        return (try? store.query("SELECT id FROM cards WHERE aid = ?", [aid]))?.first?["id"] as? String
    }

    /// The kind of a paired device ("card" or "phone"); nil when not paired.
    public func kind(of id: String) -> String? {
        (try? store.query("SELECT kind FROM cards WHERE id = ?", [id.uppercased()]))?.first?["kind"] as? String
    }

    /// The AIDs of all paired devices (cards and phones), for the node's allow list.
    public func cardAIDs() -> Set<String> {
        Set(((try? store.query("SELECT aid FROM cards WHERE aid != ''")) ?? []).compactMap { $0["aid"] as? String })
    }

    /// Records the card's own AID (from pairing, or later from the card).
    public func setAID(_ card: String, _ aid: String) throws {
        guard isAID(aid) else { throw ServiceError(400, "bad_card_aid") }
        let id = card.uppercased()
        let old = (try store.query("SELECT aid FROM cards WHERE id = ?", [id])).first?["aid"] as? String
        guard old != aid else { return }
        if let other = self.card(forAID: aid), other != id { throw ServiceError(409, "card_aid_in_use", other) }
        try store.query("UPDATE cards SET aid = ? WHERE id = ?", [aid, id])
        Log.info("card \(id) aid …\(aid.suffix(8))")
        onCardsChanged?()
    }

    /// Records what a card's firmware declares to the ANet Inbox (the
    /// `inbox` object of its state document, firmware 0.6.0 and later):
    /// contract 1.x and up to 16 feature names. The device group of this
    /// Mac's Inbox follows it (InboxDevices).
    public func setInboxDeclaration(_ card: String, _ inbox: JSONObject) throws {
        guard let contract = inbox.str("contract"), contract.range(of: "^1\\.[0-9]{1,3}$", options: .regularExpression) != nil,
              let raw = inbox["features"] as? [String], raw.count <= 16,
              raw.allSatisfy({ $0.range(of: "^[a-z][a-z0-9.]{0,31}$", options: .regularExpression) != nil })
        else { throw ServiceError(400, "bad_inbox") }
        var features: [String] = []
        for f in raw where !features.contains(f) { features.append(f) }
        let id = card.uppercased()
        let value = JSON.string(["contract": contract, "features": features])
        let old = (try store.query("SELECT inbox FROM cards WHERE id = ?", [id])).first?["inbox"] as? String
        guard old != value else { return }
        try store.query("UPDATE cards SET inbox = ? WHERE id = ?", [value, id])
        Log.info("card \(id) declares contract \(contract) features \(features.joined(separator: ","))")
        onCardsChanged?()
    }

    /// Adds a card with a new secret; returns the secret (hex) once.
    public func enroll(_ id: String, name: String = "") throws -> String {
        let card = id.uppercased()
        guard card.range(of: "^[A-Z0-9_-]{1,32}$", options: .regularExpression) != nil else { throw ServiceError(400, "bad_card_id") }
        let secret = randomHex(32)
        guard Secrets.set("card.\(card)", secret) else { throw ServiceError(500, "keychain_failed") }
        try store.query("INSERT INTO cards(id, name, enrolled) VALUES(?,?,?) ON CONFLICT(id) DO UPDATE SET enrolled = excluded.enrolled",
                        [card, name, Date().timeIntervalSince1970])
        Log.info("card enrolled \(card)")
        return secret
    }

    /// Stores a paired device's request secret (hex). A card paired again
    /// keeps its name; a phone paired again takes the kind and, when one is
    /// given, the new name.
    public func adopt(_ id: String, secret: String, aid: String = "", kind: String = "card", name: String = "") throws {
        let card = id.uppercased()
        guard Data(hex: secret)?.count == 32 else { throw ServiceError(400, "bad_secret") }
        guard Self.deviceKinds.contains(kind) else { throw ServiceError(400, "bad_kind") }
        guard Secrets.set("card.\(card)", secret) else { throw ServiceError(500, "keychain_failed") }
        try store.query("INSERT INTO cards(id, name, enrolled, kind) VALUES(?,?,?,?) ON CONFLICT(id) DO UPDATE SET kind = excluded.kind",
                        [card, name, Date().timeIntervalSince1970, kind])
        if !name.isEmpty { try store.query("UPDATE cards SET name = ? WHERE id = ?", [name, card]) }
        if !aid.isEmpty { try setAID(card, aid) }
    }

    public func revoke(_ id: String) throws {
        let card = id.uppercased()
        let hadAID = !(((try? store.query("SELECT aid FROM cards WHERE id = ?", [card]))?.first?["aid"] as? String) ?? "").isEmpty
        Secrets.set("card.\(card)", nil)
        try store.query("DELETE FROM cards WHERE id = ?", [card])
        states.delete(card)
        Log.info("card revoked \(id)")
        if hadAID { onCardsChanged?() }
    }

    /// Imports what the earlier Python bridge kept, once: the enrolled cards
    /// and the MiniMax key (~/.config/anetcard/minimax.key, mode 600).
    public func importLegacy() {
        guard store.setting("legacy.imported") == nil else { return }
        defer { store.setSetting("legacy.imported", true) }
        let mmFile = Paths.legacyBridge.deletingLastPathComponent().appendingPathComponent("minimax.key")
        if !Secrets.has("provider.minimax.key"),
           let key = try? String(contentsOf: mmFile, encoding: .utf8).trimmingCharacters(in: .whitespacesAndNewlines),
           !key.isEmpty, key.count < 512 {
            if Secrets.set("provider.minimax.key", key) { Log.info("imported the MiniMax key from the earlier bridge") }
        }
        guard let cfg = JSON.object((try? Data(contentsOf: Paths.legacyBridge)) ?? Data()),
              let cards = cfg.obj("cards") else { return }
        for (id, entry) in cards {
            if let key = (entry as? JSONObject)?.str("key") { try? adopt(id, secret: key) }
        }
        Log.info("imported \(cards.count) card(s) from the earlier bridge")
    }

    // MARK: requests

    private func handle(_ req: HTTPServer.Request, _ w: ResponseWriter) {
        let started = Date()
        if req.path == "/healthz" {
            // "id" lets a device tell this gateway from another one at the same address.
            w.json(200, ["ok": true, "service": "anet-local-gateway", "id": pairing?.gatewayID ?? ""])
            return
        }
        // Only the /v2 interface takes chunked bodies (streamed audio).
        if req.stream != nil && !req.path.hasPrefix("/v2/") { w.json(411, ["error": "length_required"]); return }
        if req.path.hasPrefix("/v1/pair/") {
            pairing?.handle(req, w)
            return
        }
        let v2 = Self.v2Paths.contains(req.path) || req.path.hasPrefix("/v2/firmware/")
        guard req.method == "GET" || req.method == "POST" || (v2 && req.method == "PUT") else {
            w.json(405, ["error": "method"]); req.stream?.drain(); return
        }
        guard req.path == "/v1/whoami" || req.path.hasPrefix("/a2a/v1/agents") || req.path.hasPrefix("/v1/cap/") || v2 else {
            w.json(404, ["error": "not found"]); req.stream?.drain(); return
        }
        guard let card = authenticate(req, w) else { req.stream?.drain(); return }
        _ = try? store.query("UPDATE cards SET last_seen = ?, last_ip = ? WHERE id = ?", [Date().timeIntervalSince1970, req.peer, card])
        lock.lock()
        let busy = active[card, default: 0] >= 4
        if !busy { active[card, default: 0] += 1 }
        lock.unlock()
        if busy { w.json(429, ["error": "too many concurrent requests", "retry_after": 1], headers: ["Retry-After": "1"]); return }
        defer {
            lock.lock()
            active[card, default: 1] -= 1
            lock.unlock()
            let short = req.target.replacingOccurrences(of: "bafy[a-z0-9]{50,}", with: "bafy…", options: .regularExpression)
            Log.info("gateway card=\(card) \(req.method) \(short) status=\(w.status) ms=\(Int(Date().timeIntervalSince(started) * 1000))")
        }
        let kind = self.kind(of: card) ?? "card"
        if v2 {
            handleV2(req, w, card: card, kind: kind)
            return
        }
        if req.path == "/v1/whoami" {
            let st = node.status()
            w.json(200, ["card": card, "kind": kind, "id": pairing?.gatewayID ?? "",
                         "node": ["aid": st.aid, "name": st.name, "hub": st.hub, "hub_state": st.hubState,
                                  "version": st.version], "gateway": "anet-local"])
            return
        }
        if req.path.hasPrefix("/v1/cap/") {
            capabilityCall(req, w, card: card)
            return
        }
        let own = localAID()
        let parts = req.path.split(separator: "/").map(String.init)  // a2a v1 agents <aid> ...
        if req.method == "GET" && parts.count == 3 {
            listAgents(req, w, own: own)
            return
        }
        if parts.count >= 5, parts[3] == own || parts[3] == "local" {
            if parts[4] == "jsonrpc" && req.method == "POST" {
                answerLocally(req, w, card: card)
            } else {
                w.json(404, ["error": "not found"])
            }
            return
        }
        passThrough(req, w)
    }

    func localAID() -> String {
        let aid = node.status().aid
        return aid.isEmpty ? "local" : aid
    }

    private func authenticate(_ req: HTTPServer.Request, _ w: ResponseWriter) -> String? {
        let card = (req.header("X-ANet-Card") ?? "").uppercased()
        let ts = req.header("X-ANet-Time") ?? ""
        let nonce = (req.header("X-ANet-Nonce") ?? "").lowercased()
        let sign = (req.header("X-ANet-Sign") ?? "").lowercased()
        var why: String?
        let secret = card.isEmpty ? nil : Secrets.get("card.\(card)").flatMap { Data(hex: $0) }
        if secret == nil {
            why = "card not enrolled"
        } else if let t = Double(ts), abs(t - Date().timeIntervalSince1970) <= Self.clockWindow {
            if nonce.range(of: "^[0-9a-f]{16,64}$", options: .regularExpression) == nil {
                why = "nonce"
            } else {
                // A chunked body has no length when the request is signed: "-1".
                let length = req.stream != nil ? "-1" : String(req.body.count)
                let message = [Self.signPrefix, req.method, req.target, ts, nonce, length].joined(separator: "\n")
                let mac = HMAC<SHA256>.authenticationCode(for: Data(message.utf8), using: SymmetricKey(data: secret!))
                if Data(mac).hex != sign { why = "signature" }
            }
        } else {
            why = "clock"
        }
        if why == nil {
            lock.lock()
            let now = Date()
            nonces = nonces.filter { $0.value > now }
            let key = "\(card):\(nonce)"
            if nonces[key] != nil { why = "nonce reused" } else { nonces[key] = now.addingTimeInterval(2 * Self.clockWindow) }
            lock.unlock()
        }
        if let why {
            Log.info("gateway refused card=\(card.isEmpty ? "-" : card) why=\(why) from=\(req.peer)")
            w.json(401, ["error": "unauthorized", "reason": why, "time": Int(Date().timeIntervalSince1970)],
                   headers: ["X-ANet-Time": String(Int(Date().timeIntervalSince1970))])
            return nil
        }
        return card
    }

    /// The node's directory, with this Mac listed first for what it serves.
    private func listAgents(_ req: HTTPServer.Request, _ w: ResponseWriter, own: String) {
        var agents: [JSONObject] = []
        if let (port, token) = node.a2aEndpoint(),
           let (status, data) = try? LoopbackHTTP.fetch(port: port, method: "GET", target: req.target,
                                                        headers: ["Authorization": "Bearer \(token)", "A2A-Version": "1.0"], timeout: 20),
           status == 200 {
            agents = (JSON.object(data)?["agents"] as? [JSONObject]) ?? []
        }
        if let skill = req.query["skill"], let spec = services.spec(forCapability: skill), services.scope(of: spec.key) != .off {
            let name = "ANet Local · \(Host.current().localizedName ?? "Mac")"
            agents.insert(["aid": own, "name": String(name.prefix(46)), "verification": "VERIFIED", "keyState": "fresh",
                           "charge": "free", "anet.local": true], at: 0)
        }
        w.json(200, ["agents": agents])
    }

    private func passThrough(_ req: HTTPServer.Request, _ w: ResponseWriter) {
        guard let (port, token) = node.a2aEndpoint() else { w.json(502, ["error": "node unavailable"]); return }
        var headers = ["Authorization": "Bearer \(token)"]
        for name in ["Content-Type", "Accept", "A2A-Version", "A2A-Extensions"] {
            if let v = req.header(name) { headers[name] = v }
        }
        do {
            try LoopbackHTTP.request(port: port, method: req.method, target: req.target, headers: headers, body: req.body,
                                     onHead: { head in
                                         var out: [String: String] = [:]
                                         for name in ["content-type", "content-length", "cache-control"] {
                                             if let v = head.headers[name] { out[name.capitalized] = v }
                                         }
                                         w.begin(head.status, headers: out)
                                     }, onBody: { w.write($0) })
        } catch {
            w.json(502, ["error": "node unavailable", "reason": "\(error)"])
        }
    }

    // MARK: /v2 (voice turns, card state, archive)

    private func handleV2(_ req: HTTPServer.Request, _ w: ResponseWriter, card: String, kind: String) {
        if kind != "card" && (Self.cardOnlyPaths.contains(req.path) || req.path.hasPrefix("/v2/firmware/")) {
            req.stream?.drain()
            w.json(403, ["error": "card_only", "detail": "this route serves ANet Cards"])
            return
        }
        if req.path.hasPrefix("/v2/firmware/") {
            serveFirmware(req, w, name: String(req.path.dropFirst("/v2/firmware/".count)))
            return
        }
        do {
            switch (req.method, req.path) {
            case ("POST", "/v2/voice/turn"): try voiceTurn(req, w, card: card, text: false)
            case ("POST", "/v2/text/turn"): try voiceTurn(req, w, card: card, text: true)
            case ("GET", "/v2/card/state"):
                w.json(200, states.fetch(card, since: req.query["rev"].flatMap { Int($0) }))
            case ("PUT", "/v2/card/state"):
                let data = try req.stream?.readAll(max: 64 << 10) ?? req.body
                guard let body = JSON.object(data) else { throw ServiceError(400, "bad_request") }
                if let aid = body.str("card_aid"), !aid.isEmpty { try setAID(card, aid) }
                if let inbox = body.obj("inbox") { try setInboxDeclaration(card, inbox) }
                w.json(200, try states.put(card, body))
            case ("POST", "/v2/archive"):
                let data = try req.stream?.readAll(max: 6 << 20) ?? req.body
                w.json(200, try archive.post(card: card, body: data))
                archive.onChange?()
            case ("POST", "/v2/device/forget"):
                // The device gives up its pairing (a phone that unpairs): the
                // same as revoking it on this Mac.
                req.stream?.drain()
                try revoke(card)
                w.json(200, ["ok": true])
            default:
                w.json(405, ["error": "method"])
                req.stream?.drain()
            }
        } catch let e as ServiceError {
            req.stream?.drain()
            w.json(e.status, e.body, headers: e.headers)
        } catch {
            req.stream?.drain()
            w.json(500, ["error": "internal"])
        }
    }

    /// GET /v2/firmware/ota.json and the images it names (docs/ota.rst).
    private func serveFirmware(_ req: HTTPServer.Request, _ w: ResponseWriter, name: String) {
        req.stream?.drain()
        guard req.method == "GET" else { w.json(405, ["error": "method"]); return }
        if name == "ota.json" {
            firmware.refreshIfDue()
            guard let data = firmware.manifest() else { w.json(404, ["error": "no_release"]); return }
            w.send(200, body: data, headers: ["Cache-Control": "no-store"])
            return
        }
        guard let url = firmware.file(name), let handle = try? FileHandle(forReadingFrom: url),
              let size = (try? FileManager.default.attributesOfItem(atPath: url.path)[.size]) as? Int else {
            w.json(404, ["error": "not_found"])
            return
        }
        defer { try? handle.close() }
        w.begin(200, headers: ["Content-Type": "application/octet-stream", "Content-Length": String(size)])
        while let chunk = try? handle.read(upToCount: 32 << 10), !chunk.isEmpty {
            w.write(chunk)
        }
    }

    /// POST /v1/cap/<capability>: one capability call with JSON in and out.
    /// The body is {"args": {…}, "files": [{"name", "mime", "data_b64"}]?}, or
    /// the arguments themselves when it has no "args" object. Errors are the
    /// service's own: {"error", "detail", "retry_after"?, "limit"?} with its
    /// status (403 not_allowed, 429 rate_limited with Retry-After, …).
    private func capabilityCall(_ req: HTTPServer.Request, _ w: ResponseWriter, card: String) {
        guard req.method == "POST" else { w.json(405, ["error": "method"]); return }
        let capability = String(req.path.dropFirst("/v1/cap/".count))
        guard services.spec(forCapability: capability) != nil else { w.json(404, ["error": "no_such_capability", "detail": capability]); return }
        guard let body = req.body.isEmpty ? [:] : JSON.object(req.body) else { w.json(400, ["error": "bad_request", "detail": "the body is not a JSON object"]); return }
        var args = body
        var files: [InputFile] = []
        if let a = body.obj("args") {
            args = a
            for f in (body["files"] as? [JSONObject]) ?? [] {
                guard let d = f.str("data_b64").flatMap({ Data(base64Encoded: $0) }) else {
                    w.json(400, ["error": "bad_file", "detail": "data_b64 is not base64"]); return
                }
                files.append(InputFile(name: f.str("name") ?? "file", mime: f.str("mime") ?? "application/octet-stream", data: d))
            }
        }
        let semaphore = DispatchSemaphore(value: 0)
        let box = CallBox()
        let services = self.services
        let task = Task.detached {
            do { box.outcome = .success(try await services.call(capability, args: args, files: files, caller: Caller(id: card, kind: .card))) }
            catch let e as ServiceError { box.outcome = .failure(e) }
            catch { box.outcome = .failure(ServiceError(500, "engine_failed", "\(error)")) }
            semaphore.signal()
        }
        semaphore.wait()
        _ = task
        switch box.outcome {
        case let .success(result)?: w.json(200, result)
        case let .failure(e)?: w.json(e.status, e.body, headers: e.headers)
        case nil: w.json(500, ["error": "no_answer"])
        }
    }

    final class CallBox: @unchecked Sendable { var outcome: Result<JSONObject, ServiceError>? }

    /// POST /v2/voice/turn (streamed audio) and /v2/text/turn: the answer is a
    /// chunked stream of frames (1 byte type, 3 bytes big-endian length, data).
    private func voiceTurn(_ req: HTTPServer.Request, _ w: ResponseWriter, card: String, text: Bool) throws {
        let caller = Caller(id: card, kind: .card)
        let clock = VoiceTurns.Clock()
        let params: VoiceParams
        var feed: AsyncStream<Data>.Continuation?
        let input: VoiceTurns.Input
        if text {
            let data = try req.stream?.readAll(max: 64 << 10) ?? req.body
            guard let body = JSON.object(data) else { throw ServiceError(400, "bad_request") }
            params = try VoiceParams.parse { body[$0] }
            guard let t = params.text?.trimmingCharacters(in: .whitespacesAndNewlines), !t.isEmpty else { throw ServiceError(400, "text_required") }
            guard t.count <= 2000 else { throw ServiceError(400, "text_too_long") }
            input = .text(t)
            clock.end()
        } else {
            params = try VoiceParams.parse { req.query[$0] }
            guard req.stream != nil || !req.body.isEmpty else { throw ServiceError(400, "audio_required") }
            let (pieces, cont) = AsyncStream<Data>.makeStream()
            feed = cont
            input = .audio(pieces, mulaw: true)
        }
        // The permission check and the limits, as for every other call (Services.call).
        let ticket = try services.admit("voice.turn/1", caller: caller, engine: "pipeline")
        defer { ticket?.done() }
        let started = Date()
        let sink = FrameSink(w)
        let finished = DispatchSemaphore(value: 0)
        let result = ResultBox()
        let voice = services.voice!
        Task.detached {
            result.summary = await voice.run(input, params: params, caller: caller, clock: clock, sink: sink)
            finished.signal()
        }
        if let feed { readAudio(req, into: feed, clock: clock) }
        finished.wait()
        sink.close()
        let s = result.summary ?? VoiceTurns.Summary()
        services.record("voice.turn/1", caller: caller, engine: "pipeline", started: started, ok: s.ok, bytesIn: clock.bytes,
                        bytesOut: w.bytesOut, units: s.sentences, error: s.error)
        func ms(_ v: Int?) -> String { v.map(String.init) ?? "-" }
        let audioFirst = sink.firstAudio.map { String(Int($0.timeIntervalSince(clock.inputEnded) * 1000)) } ?? "-"
        Log.info("voice turn card=\(card) mode=\(params.mode) readout=\(params.readout ? 1 : 0) input=\(text ? "text" : "audio") "
                 + "audio_in_ms=\(clock.bytes / 16) asr=\(s.asrEngine.isEmpty ? "-" : s.asrEngine) chat=\(s.chatEngine) decision=\(s.decision.isEmpty ? "-" : s.decision) "
                 + "sentences=\(s.sentences) audio_out_ms=\(s.audioMs) asr_ms=\(ms(s.ms.asr)) first_ms=\(ms(s.ms.first)) "
                 + "first_audio_ms=\(audioFirst) total_ms=\(s.ms.total)\(s.error.map { " error=\($0)" } ?? "")")
    }

    final class ResultBox: @unchecked Sendable { var summary: VoiceTurns.Summary? }

    /// Reads the streamed audio (raw mu-law; a 44-byte WAV header in front
    /// is accepted) and feeds it to the recogniser as it arrives. At most
    /// 120 s is recognised; the rest is read and discarded.
    private func readAudio(_ req: HTTPServer.Request, into feed: AsyncStream<Data>.Continuation, clock: VoiceTurns.Clock) {
        let limit = 16000 * 120
        var used = 0
        var head = Data()
        var checkedHeader = false
        func give(_ d: Data) {
            guard used < limit, !d.isEmpty else { return }
            let piece = d.prefix(limit - used)
            used += piece.count
            clock.add(piece.count)
            feed.yield(Data(piece))
            if used >= limit { feed.finish() }
        }
        do {
            if let stream = req.stream {
                while let piece = try stream.next() {
                    if !checkedHeader {
                        head.append(piece)
                        if head.count < 44 && head.prefix(4) == Data("RIFF".prefix(head.count).utf8) { continue }
                        checkedHeader = true
                        give(head.prefix(4) == Data("RIFF".utf8) && head.count >= 44 ? Data(head.dropFirst(44)) : head)
                        continue
                    }
                    give(piece)
                }
                if !checkedHeader { give(head) }
            } else {
                let body = req.body
                give(body.prefix(4) == Data("RIFF".utf8) && body.count >= 44 ? Data(body.dropFirst(44)) : body)
            }
            clock.end()
        } catch {
            Log.info("voice: audio upload broke off after \(clock.bytes) bytes: \(error)")
            clock.failed = true
            clock.end()
        }
        feed.finish()
    }

    // MARK: local agent (A2A JSON-RPC answered on this Mac)

    private func answerLocally(_ req: HTTPServer.Request, _ w: ResponseWriter, card: String) {
        let rpc = JSON.object(req.body) ?? [:]
        let id = rpc["id"] ?? 1
        let method = rpc.str("method") ?? ""
        let params = rpc.obj("params") ?? [:]
        if method == "GetTask" {
            lock.lock()
            let task = tasks[params.str("id") ?? ""]
            lock.unlock()
            if let task { w.json(200, ["jsonrpc": "2.0", "id": id, "result": task]) }
            else { w.json(200, ["jsonrpc": "2.0", "id": id, "error": ["code": -32001, "message": "TaskNotFoundError"]]) }
            return
        }
        guard method == "SendMessage" else {
            w.json(200, ["jsonrpc": "2.0", "id": id, "error": ["code": -32601, "message": "method not supported by the local agent"]])
            return
        }
        var skill: String?
        var args: JSONObject = [:]
        var texts: [String] = []
        var files: [InputFile] = []
        for part in (params.obj("message")?["parts"] as? [JSONObject]) ?? [] {
            if let d = part.obj("data"), let s = d.str("skill") {
                skill = s
                args = d.obj("args") ?? [:]
            } else if let t = part.str("text") {
                texts.append(t)
            } else if let raw = part.str("raw"), let data = Data(base64Encoded: raw) {
                files.append(InputFile(name: part.str("filename") ?? "file", mime: part.str("mediaType") ?? "application/octet-stream", data: data))
            }
        }
        // A text task to this Mac is a question for the personal model.
        var capability = skill
        if capability == nil && !texts.isEmpty {
            capability = "llm.chat/1"
            args = ["messages": [["role": "user", "content": texts.joined(separator: "\n")]], "max_tokens": 600]
        }
        guard let capability else {
            w.json(200, ["jsonrpc": "2.0", "id": id, "error": ["code": -32602, "message": "a capability call or text is required"]])
            return
        }
        let taskID = "lx_\(randomHex(12))"
        let started = Date()
        let semaphore = DispatchSemaphore(value: 0)
        var outcome: Result<JSONObject, ServiceError> = .failure(ServiceError(500, "no_answer"))
        Task {
            do { outcome = .success(try await services.call(capability, args: args, files: files, caller: Caller(id: card, kind: .card))) }
            catch let e as ServiceError { outcome = .failure(e) }
            catch { outcome = .failure(ServiceError(500, "engine_failed", "\(error)")) }
            semaphore.signal()
        }
        semaphore.wait()
        let ms = Int(Date().timeIntervalSince(started) * 1000)
        let stamp = ISO8601DateFormatter().string(from: Date())
        var task: JSONObject = ["id": taskID, "contextId": "ctx_\(randomHex(12))", "kind": "task"]
        switch outcome {
        case let .success(result):
            let parts: [JSONObject]
            if skill == nil {
                parts = [["text": result.str("text") ?? ""]]
            } else {
                parts = [["data": ["capability": capability, "status": "OK", "verifiable": false,
                                   "evidence": ["observed_state": JSON.string(result), "protocol": "local", "latency_ms": ms],
                                   "metrics": ["ms": ms]], "mediaType": "application/json"]]
            }
            task["status"] = ["state": "TASK_STATE_COMPLETED", "timestamp": stamp]
            task["artifacts"] = [["artifactId": "anet.result", "name": capability, "parts": parts]]
            task["metadata"] = ["anet.local": true, "anet.effect_status": "OK"]
        case let .failure(e):
            task["status"] = ["state": "TASK_STATE_FAILED", "timestamp": stamp,
                              "message": ["role": "ROLE_AGENT", "parts": [["text": e.description]]]]
            var meta: JSONObject = ["anet.local": true, "anet.reason": e.code]
            if let retry = e.retryAfter { meta["anet.retry_after"] = retry }
            task["metadata"] = meta
        }
        lock.lock()
        tasks[taskID] = task
        taskOrder.append(taskID)
        if taskOrder.count > 64 { tasks.removeValue(forKey: taskOrder.removeFirst()) }
        lock.unlock()
        w.json(200, ["jsonrpc": "2.0", "id": id, "result": ["task": task]])
    }
}

/// The events of a voice turn as frames of a chunked answer: type 0x01 is
/// one JSON event, type 0x02 is audio (16 kHz mono int16 PCM, little-endian)
/// of the latest "audio" event. Frames are written in order from one queue.
final class FrameSink: VoiceSink {
    static let maxAudioFrame = 4096
    private let w: ResponseWriter
    private let queue = DispatchQueue(label: "anetlocal.voice.frames")
    private var begun = false
    private(set) var firstAudio: Date?
    var gone: Bool { w.broken }

    init(_ w: ResponseWriter) { self.w = w }

    static func frame(_ type: UInt8, _ payload: Data) -> Data {
        let n = payload.count
        var d = Data([type, UInt8((n >> 16) & 0xFF), UInt8((n >> 8) & 0xFF), UInt8(n & 0xFF)])
        d.append(payload)
        return d
    }

    private func begin() {
        guard !begun else { return }
        begun = true
        w.beginChunked(200, headers: ["Content-Type": "application/vnd.anet.frames", "Cache-Control": "no-store"])
    }

    func send(_ event: JSONObject) {
        let f = Self.frame(1, JSON.data(event))
        queue.async { self.begin(); self.w.chunk(f) }
    }

    func sendAudio(_ index: Int, pcm: Data) {
        queue.async {
            self.begin()
            self.w.chunk(Self.frame(1, JSON.data(["t": "audio", "i": index, "rate": 16000, "fmt": "pcm16"])))
            var offset = 0
            while offset < pcm.count && !self.w.broken {
                let n = min(Self.maxAudioFrame, pcm.count - offset)
                self.w.chunk(Self.frame(2, pcm.subdata(in: offset..<offset + n)))
                if self.firstAudio == nil { self.firstAudio = Date() }
                offset += n
            }
            self.w.chunk(Self.frame(1, JSON.data(["t": "audio_end", "i": index])))
        }
    }

    /// Ends the answer after everything queued.
    func close() {
        queue.sync {
            self.begin()
            self.w.endChunks()
        }
    }
}

/// The node's calls into this Mac's capabilities, on a Unix socket that only
/// this user can reach, with a bearer token that only the node holds.
public final class CapabilityHost {
    let services: Services
    private var server: HTTPServer?
    public private(set) var token = ""
    /// The paired card with this AID, if any: the user's own card calling
    /// through the hub is served as the owner.
    public var ownCard: ((String) -> String?)?

    public init(services: Services) { self.services = services }

    public func start() throws {
        let tokenFile = Paths.capabilityToken
        if let t = try? String(contentsOf: tokenFile, encoding: .utf8), t.count >= 32 {
            token = t.trimmingCharacters(in: .whitespacesAndNewlines)
        } else {
            token = randomHex(32)
            try token.write(to: tokenFile, atomically: true, encoding: .utf8)
        }
        chmod(tokenFile.path, 0o600)
        let s = HTTPServer(address: .unix(path: Paths.capabilitySocket.path)) { [weak self] req, w in self?.handle(req, w) }
        try s.start()
        server = s
    }

    /// Closes the capability socket and removes its file.
    public func stop() {
        server?.stop()
        server = nil
    }

    private func handle(_ req: HTTPServer.Request, _ w: ResponseWriter) {
        guard req.method == "POST", req.path.hasPrefix("/v1/cap/") else { w.json(404, ["error": "not_found"]); return }
        guard req.header("Authorization") == "Bearer \(token)" else { w.json(401, ["error": "unauthorized"]); return }
        let capability = String(req.path.dropFirst("/v1/cap/".count))
        let body = JSON.object(req.body) ?? [:]
        var args = body
        var files: [InputFile] = []
        if let list = body["files"] as? [JSONObject], let a = body.obj("args"), services.spec(forCapability: capability)?.files != nil {
            args = a
            files = list.compactMap { f in
                guard let d = f.str("data_b64").flatMap({ Data(base64Encoded: $0) }) else { return nil }
                return InputFile(name: f.str("name") ?? "file", mime: f.str("mime") ?? "application/octet-stream", data: d)
            }
        }
        let callerAID = req.header("X-ANet-Caller") ?? ""
        var caller = callerAID.isEmpty ? Caller(id: "node", kind: .local) : Caller(id: callerAID, kind: .peer)
        if !callerAID.isEmpty, let card = ownCard?(callerAID) {
            caller = Caller(id: card, kind: .card)
            Log.info("capability \(capability) from card \(card) through the hub")
        }
        let semaphore = DispatchSemaphore(value: 0)
        var status = 200
        var answer: Any = [:]
        var retry: String?
        Task {
            do {
                answer = try await services.call(capability, args: args, files: files, caller: caller)
            } catch let e as ServiceError {
                // Busy or unavailable engines tell the caller to come back; so
                // does a limit, with the time after which the call may succeed.
                switch e.status {
                case 503: status = 503; retry = "30"
                case 429: status = 429; retry = String(e.retryAfter ?? 60)
                case 403: status = 403
                default: status = 400
                }
                var body: JSONObject = ["error": String(e.code.prefix(30))]
                if e.status == 429 { body["retry_after"] = e.retryAfter ?? 60 }
                answer = body
            } catch {
                status = 400
                answer = ["error": "engine_failed"]
            }
            semaphore.signal()
        }
        semaphore.wait()
        w.json(status, answer, headers: retry.map { ["Retry-After": $0] } ?? [:])
    }
}
