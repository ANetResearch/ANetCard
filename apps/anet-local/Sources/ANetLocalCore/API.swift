import Foundation

/// The interface the app's own UI uses (anetlocal://api/...). It is not on
/// the network: the app serves it to its web view, and the headless tool on
/// a Unix socket that only this user can open.
public final class API {
    let engine: Engine
    public init(engine: Engine) { self.engine = engine }

    var services: Services { engine.services }
    var store: Store { engine.store }

    /// Answers one request: status and a JSON value.
    public func handle(method: String, path: String, query: [String: String], body: Data) -> (Int, Any) {
        let parts = path.split(separator: "/").map(String.init)   // ["api", ...]
        guard parts.first == "api", parts.count >= 2 else { return (404, ["error": "not_found"]) }
        let args = JSON.object(body) ?? [:]
        do {
            return (200, try route(method, Array(parts.dropFirst()), query, args))
        } catch let e as ServiceError {
            return (e.status, ["error": e.code, "detail": e.detail])
        } catch {
            return (500, ["error": "internal", "detail": "\(error)"])
        }
    }

    private func route(_ method: String, _ p: [String], _ query: [String: String], _ args: JSONObject) throws -> Any {
        let post = method == "POST"
        switch (p[0], p.count, post) {
        case ("status", 1, false): return status()
        case ("services", 1, false): return ["services": serviceList()]
        case ("services", 2, true): _ = try services.update(p[1], args); return ["services": serviceList()]
        case ("usage", 1, false): return services.usage(hours: min(max(Int(query["hours"] ?? "24") ?? 24, 1), 24 * 90))
        case ("providers", 1, false): return providers()
        case ("providers", 2, true): try updateProvider(p[1], args); return providers()
        case ("providers", 3, true) where p[2] == "test": return try testProvider(p[1])
        case ("engines", 1, false): return engines()
        case ("engines", 3, true): try engineAction(p[1], p[2], args); return engines()
        case ("cards", 1, false): return cards()
        case ("cards", 2, true) where p[1] == "pair":
            engine.pairing.open(seconds: TimeInterval(min(max(args.int("seconds") ?? 180, 30), 600)))
            return cards()
        case ("cards", 2, true) where p[1] == "enroll":
            guard let id = args.str("id") else { throw ServiceError(400, "id_required") }
            let secret = try engine.gateway.enroll(id, name: args.str("name") ?? "")
            return ["id": id.uppercased(), "secret": secret, "url": gatewayURL()]
        case ("cards", 3, true) where p[1] == "pair" && p[2] == "close": engine.pairing.close(); return cards()
        case ("cards", 3, true) where p[1] == "pair":
            try engine.pairing.confirm(p[2], accept: args.bool("accept") ?? false)
            return cards()
        case ("cards", 3, true) where p[2] == "revoke": try engine.gateway.revoke(p[1]); return cards()
        case ("cards", 3, true) where p[2] == "rename":
            try store.query("UPDATE cards SET name = ? WHERE id = ?", [String((args.str("name") ?? "").prefix(40)), p[1].uppercased()])
            return cards()
        case ("cards", 3, false) where p[2] == "state":
            let card = try pairedCard(p[1])
            return engine.gateway.states.view(card)
        case ("cards", 3, true) where p[2] == "state":
            let card = try pairedCard(p[1])
            let view = try engine.gateway.states.edit(card, args)
            engine.onChange?()
            return view
        case ("contacts", 1, false): return contacts()
        case ("inbox", 2, true) where p[1] == "pair":
            // {"text": "anet-inbox:1;…", "cards": [ids]?}: joins an ANet Inbox for the paired cards.
            guard let text = args.str("text") else { throw ServiceError(400, "missing_text") }
            let result = try InboxLink(node: engine.node, gateway: engine.gateway).pair(text, cards: args["cards"] as? [String])
            engine.onChange?()
            return result
        // The menu bar's requests: the Mac's Inbox and the Inboxes it belongs to.
        case ("inbox", 2, false) where p[1] == "panel":
            guard FileManager.default.fileExists(atPath: MacInbox.socket.path) else { return ["installed": false] }
            do {
                var panel = (try MacInbox.call("GET", "/v1/panel", timeout: 5) as? JSONObject) ?? [:]
                panel["installed"] = true
                return panel
            } catch let e as ServiceError {
                return ["installed": true, "running": false, "error": e.code]
            }
        case ("inbox", 2, true) where p[1] == "answer":
            // {"id", "inbox", "choice", "hold"}
            return try MacInbox.call("POST", "/v1/panel/answer", args)
        case ("inbox", 2, true) where p[1] == "send":
            // {"text", "inbox"}
            return try MacInbox.call("POST", "/v1/panel/send", args)
        case ("inbox", 2, true) where p[1] == "nudge":
            return ["cards": engine.waker.nudgeAll()]
        case ("contacts", 3, true) where p[2] == "delete":
            let card = try pairedCard(p[1])
            guard let aid = args.str("aid") else { throw ServiceError(400, "aid_required") }
            try engine.gateway.states.removeContact(card, aid: aid)
            engine.onChange?()
            return contacts()
        case ("messages", 1, false): return ["conversations": engine.gateway.archive.conversations()]
        case ("messages", 2, false) where p[1] == "thread":
            return engine.gateway.archive.thread(card: (query["card"] ?? "").uppercased(), peer: query["peer"] ?? "")
        case ("messages", 2, false) where p[1] == "audio":
            return try engine.gateway.archive.audio(card: (query["card"] ?? "").uppercased(), id: query["id"] ?? "")
        case ("tasks", 1, false): return ["tasks": engine.gateway.archive.tasks()]
        case ("storage", 1, false): return try storage()
        case ("storage", 2, true) where p[1] == "memory":
            guard let text = args.str("text"), !text.isEmpty else { throw ServiceError(400, "text_required") }
            _ = try services.remember(text: text, kind: args.str("kind") ?? "note", source: "app", tags: "")
            return try storage()
        case ("storage", 2, true) where p[1] == "recall":
            return ["items": try services.recall(args.str("query") ?? "", limit: 10)]
        case ("storage", 4, true) where p[1] == "memory" && p[3] == "delete":
            try store.query("DELETE FROM memory WHERE id = ?", [Int(p[2]) ?? -1])
            return try storage()
        case ("storage", 4, true) where p[1] == "blobs" && p[3] == "delete":
            let cid = p[2]
            guard cid.hasPrefix("sha256-"), cid.count == 71 else { throw ServiceError(400, "bad_cid") }
            try store.query("DELETE FROM blobs WHERE cid = ?", [cid])
            try? FileManager.default.removeItem(at: Paths.blobs.appendingPathComponent(cid))
            return try storage()
        case ("node", 1, false): return nodeInfo()
        case ("node", 2, true):
            switch p[1] {
            case "start": engine.node.ensureRunning()
            case "stop": engine.node.run(["stop"], timeout: 60); _ = engine.node.status(refresh: true)
            case "restart": engine.node.restart()
            case "sync": engine.sync()
            default: throw ServiceError(404, "not_found")
            }
            return nodeInfo(refresh: true)
        case ("try", 1, true):
            guard let cap = args.str("capability") else { throw ServiceError(400, "capability_required") }
            let files = (args["files"] as? [JSONObject] ?? []).compactMap { f -> InputFile? in
                guard let d = f.str("data_b64").flatMap({ Data(base64Encoded: $0) }) else { return nil }
                return InputFile(name: f.str("name") ?? "file", mime: f.str("mime") ?? "application/octet-stream", data: d)
            }
            let started = Date()
            let result = try wait { try await self.services.call(cap, args: args.obj("args") ?? [:], files: files,
                                                                  caller: Caller(id: "app", kind: .local)) }
            return ["result": result, "ms": Int(Date().timeIntervalSince(started) * 1000)]
        case ("settings", 1, false): return settings()
        case ("settings", 1, true):
            for key in ["llm.autostart", "llm.mirror", "llm.pypi", "llm.source", "ui.reduceMotion", "app.apiSocket", "inbox.wakeCards"] where args[key] != nil {
                store.setSetting(key, args[key]!)
            }
            if let login = args.bool("launchAtLogin"), let action = engine.appActions["login-item"] {
                _ = try action(["enabled": login])
            }
            return settings()
        case ("app", 2, true):
            guard let action = engine.appActions[p[1]] else { throw ServiceError(404, "no_such_action") }
            return try action(args)
        default:
            throw ServiceError(404, "not_found")
        }
    }

    /// Runs async work from this synchronous interface.
    func wait<T>(_ work: @escaping () async throws -> T) throws -> T {
        let semaphore = DispatchSemaphore(value: 0)
        var outcome: Result<T, Error>!
        Task.detached {
            do { outcome = .success(try await work()) } catch { outcome = .failure(error) }
            semaphore.signal()
        }
        semaphore.wait()
        return try outcome.get()
    }

    // MARK: views

    func gatewayURL() -> String { "http://\(engine.lanAddresses().first ?? "127.0.0.1"):\(engine.gateway.port)" }

    func status() -> JSONObject {
        let node = engine.node.status()
        let usage = services.usage(hours: 24)
        let cards = engine.gateway.cards()
        return [
            "version": Engine.version, "uptime": Int(Date().timeIntervalSince(engine.started)),
            "node": node.json(),
            "gateway": ["port": engine.gateway.port, "listening": engine.gatewayError == nil, "error": engine.gatewayError ?? "",
                        "addresses": engine.lanAddresses(), "url": gatewayURL()],
            "capabilitySocket": ["ok": engine.capabilityError == nil, "error": engine.capabilityError ?? ""],
            "sync": ["at": engine.lastSync?.at.timeIntervalSince1970 ?? 0, "error": engine.lastSync?.error ?? ""],
            "cards": cards,
            "usage": ["totals": usage["totals"] ?? [:], "series": usage["series"] ?? []],
            "services": serviceList(),
            "llm": engine.llm.json(),
            "pairing": engine.pairing.state(),
        ]
    }

    func engineReady(_ engine: String, service: String) -> (Bool, String) {
        switch engine {
        case "minimax": return Secrets.has("provider.minimax.key") ? (true, "") : (false, "未配置 MiniMax 密钥")
        case "openai": return OpenAICompatible(settings: services.provider("openai")) != nil ? (true, "") : (false, "未配置接口地址与模型")
        case "mlx":
            let llm = self.engine.llm
            llm.refresh()
            switch llm.state {
            case .running: return (true, "")
            case .installed: return (true, "调用时自动启动")
            case .starting, .installing: return (false, llm.detail)
            default: return (false, "本机大模型未安装")
            }
        case "network": return (self.engine.node.status().running, "")
        case "local" where service == "intent":
            return FileManager.default.fileExists(atPath: IntentModel.file.path) || IntentModel.bundled != nil
                ? (true, "") : (false, "本机意图模型未安装")
        default: return (true, "")
        }
    }

    func serviceList() -> [JSONObject] {
        let since = Date().timeIntervalSince1970 - 86400
        let counts = Dictionary(uniqueKeysWithValues: ((try? store.query(
            "SELECT capability, COUNT(*) AS n FROM usage WHERE at >= ? GROUP BY capability", [since])) ?? []).compactMap { r -> (String, Int)? in
                guard let c = r["capability"] as? String else { return nil }
                return (c, r["n"] as? Int ?? 0)
            })
        return serviceSpecs.map { spec in
            let s = services.settings(spec.key)
            let current = s.str("engine") ?? spec.engines[0]
            let (ready, note) = engineReady(current, service: spec.key)
            return ["key": spec.key, "title": spec.title, "summary": spec.summary, "capabilities": spec.capabilities,
                    "engines": spec.engines.map { e -> JSONObject in
                        let (ok, why) = engineReady(e, service: spec.key)
                        return ["id": e, "title": engineTitles[e] ?? e, "ready": ok, "note": why]
                    },
                    "enabled": s.bool("enabled") ?? true, "scope": s.str("scope") ?? "mine", "engine": current,
                    "peers": s["peers"] ?? [], "publicAllowed": spec.publicAllowed, "ready": ready, "note": note,
                    "calls24h": spec.capabilities.reduce(0) { $0 + (counts[$1] ?? 0) }]
        }
    }

    func providers() -> JSONObject {
        let mm = services.provider("minimax")
        let oa = services.provider("openai")
        let apple = services.provider("apple")
        return [
            "minimax": ["configured": Secrets.has("provider.minimax.key"), "chatModel": mm.str("chatModel") ?? "MiniMax-M3.1-Flash",
                        "voice": mm.str("voice") ?? "female-tianmei"],
            "openai": ["configured": OpenAICompatible(settings: oa) != nil, "hasKey": Secrets.has("provider.openai.key"),
                       "baseURL": oa.str("baseURL") ?? "", "model": oa.str("model") ?? ""],
            "apple": ["voice": apple.str("voice") ?? "", "voices": AppleSpeech.voices()],
        ]
    }

    func updateProvider(_ id: String, _ args: JSONObject) throws {
        guard ["minimax", "openai", "apple"].contains(id) else { throw ServiceError(404, "no_such_provider") }
        if let key = args.str("key") {
            guard key.count <= 512, !key.contains("\n") else { throw ServiceError(400, "bad_key") }
            guard Secrets.set("provider.\(id).key", key.trimmingCharacters(in: .whitespaces)) else { throw ServiceError(500, "keychain_failed") }
        }
        var s = services.provider(id)
        for field in ["chatModel", "voice", "baseURL", "model"] {
            if let v = args.str(field) { s[field] = v.trimmingCharacters(in: .whitespaces) }
        }
        if let base = s.str("baseURL"), !base.isEmpty {
            guard let u = URL(string: base), ["http", "https"].contains(u.scheme ?? "") else { throw ServiceError(400, "bad_url") }
        }
        store.setSetting("provider.\(id)", s)
        engine.onChange?()
    }

    func testProvider(_ id: String) throws -> JSONObject {
        let started = Date()
        let reply: String = try wait { [self] in
            switch id {
            case "minimax":
                guard let mm = MiniMax(settings: services.provider("minimax")) else { throw ServiceError(400, "provider_not_configured") }
                return try await mm.chat(system: "", messages: [ChatMessage(role: "user", text: "用一句话回答：一加一等于几？")], maxTokens: 60).text
            case "openai":
                guard let oa = OpenAICompatible(settings: services.provider("openai")) else { throw ServiceError(400, "provider_not_configured") }
                return try await oa.chat(system: "", messages: [ChatMessage(role: "user", text: "用一句话回答：一加一等于几？")], maxTokens: 60).text
            case "apple":
                let pcm = try await AppleSpeech.speak("测试语音合成。", voice: services.provider("apple").str("voice"), rate: 1)
                return "合成 \(pcm.count / 32) ms 音频"
            default: throw ServiceError(404, "no_such_provider")
            }
        }
        return ["ok": true, "reply": String(reply.prefix(200)), "ms": Int(Date().timeIntervalSince(started) * 1000)]
    }

    /// Probes of local model servers and speech assets, at most every 30 s.
    private var probeCache: (Date, [JSONObject], Bool)?
    private let probeLock = NSLock()

    func probes(refresh: Bool = false) -> ([JSONObject], Bool) {
        probeLock.lock()
        if !refresh, let c = probeCache, Date().timeIntervalSince(c.0) < 30 { probeLock.unlock(); return (c.1, c.2) }
        probeLock.unlock()
        let servers = (try? wait { await OpenAICompatible.discoverLocal() }) ?? []
        var asr = false
        if #available(macOS 26.0, *) { asr = (try? wait { await AppleTranscriber.available() }) ?? false }
        probeLock.lock()
        probeCache = (Date(), servers, asr)
        probeLock.unlock()
        return (servers, asr)
    }

    func engines() -> JSONObject {
        let intent = IntentModel.shared
        let intentInstalled = FileManager.default.fileExists(atPath: IntentModel.file.path) || IntentModel.bundled != nil
        let (servers, asr) = probes()
        return [
            "mlx": engine.llm.json(),
            "intent": ["installed": intentInstalled, "loaded": intent.loaded, "labels": intent.labels, "info": intent.info],
            "embedding": ["loaded": AppleEmbedding.shared.loaded, "dimension": AppleEmbedding.shared.dimension],
            "asr": ["installed": asr, "locale": "zh-CN", "supported": ProcessInfo.processInfo.isOperatingSystemAtLeast(OperatingSystemVersion(majorVersion: 26, minorVersion: 0, patchVersion: 0))],
            "tts": ["voices": AppleSpeech.voices().count],
            "servers": servers,
        ]
    }

    func engineAction(_ id: String, _ action: String, _ args: JSONObject) throws {
        switch (id, action) {
        case ("mlx", "install"):
            let model = args.str("model").flatMap { m in LocalLLM.catalog.first { $0.id == m } }
            engine.llm.install(model: model)
        case ("mlx", "select"):
            guard let m = args.str("model"), LocalLLM.catalog.contains(where: { $0.id == m }) else { throw ServiceError(400, "bad_model") }
            if engine.llm.state == .running { engine.llm.stop() }
            store.setSetting("llm.model", m)
        case ("mlx", "start"): try engine.llm.start()
        case ("mlx", "stop"): engine.llm.stop()
        case ("intent", "start"): try IntentModel.shared.load()
        case ("intent", "stop"): IntentModel.shared.unload()
        case ("embedding", "start"): try AppleEmbedding.shared.load()
        case ("embedding", "stop"): AppleEmbedding.shared.unload()
        case ("asr", "install"):
            guard #available(macOS 26.0, *) else { throw ServiceError(503, "engine_unavailable", "本机语音识别需要 macOS 26 或更新版本") }
            try wait { try await AppleTranscriber.install() }
            _ = probes(refresh: true)
        default: throw ServiceError(404, "no_such_action")
        }
        engine.onChange?()
    }

    func cards() -> JSONObject {
        ["cards": engine.gateway.cards(), "pairing": engine.pairing.state(), "url": gatewayURL(),
         "addresses": engine.lanAddresses(), "port": engine.gateway.port]
    }

    /// A card id that is paired with this Mac (upper case).
    func pairedCard(_ id: String) throws -> String {
        let card = id.uppercased()
        guard (try store.query("SELECT id FROM cards WHERE id = ?", [card])).first != nil else { throw ServiceError(404, "no_such_card") }
        return card
    }

    func contacts() -> JSONObject {
        let rows = (try? store.query("SELECT id, name, aid FROM cards ORDER BY id")) ?? []
        return ["cards": rows.map { r -> JSONObject in
            let id = r["id"] as? String ?? ""
            let st = engine.gateway.states.summary(id)
            return ["id": id, "name": r["name"] ?? "", "displayName": st.name, "aid": r["aid"] ?? "", "contacts": st.contacts]
        }]
    }

    func storage() throws -> JSONObject {
        let mem = try store.query("SELECT COUNT(*) AS n, COALESCE(SUM(LENGTH(text)), 0) AS chars FROM memory").first ?? [:]
        let blobs = try store.query("SELECT COUNT(*) AS n, COALESCE(SUM(size), 0) AS bytes FROM blobs").first ?? [:]
        let db = (try? FileManager.default.attributesOfItem(atPath: Paths.database.path)[.size] as? Int) ?? 0
        let items = try store.query("SELECT id, at, text, kind, source FROM memory ORDER BY id DESC LIMIT 50")
        let recordings = try store.query("SELECT cid, at, name, mime, size, source, kind FROM blobs ORDER BY at DESC LIMIT 50")
        let models = LocalLLM.size(of: Paths.models)
        return ["memory": ["count": mem["n"] ?? 0, "chars": mem["chars"] ?? 0],
                "blobs": ["count": blobs["n"] ?? 0, "bytes": blobs["bytes"] ?? 0],
                "database": db, "models": models, "path": Paths.support.path,
                "items": items, "recordings": recordings]
    }

    func nodeInfo(refresh: Bool = false) -> JSONObject {
        let st = engine.node.status(refresh: refresh)
        let inbound = engine.node.inbound()
        return ["status": st.json(), "binary": engine.node.binary, "dataDir": Paths.anetData.path,
                "policy": inbound["policy"] ?? "", "allow": inbound["allow"] ?? [], "trust": inbound["trust"] ?? [],
                "publicCapabilities": inbound["public_capabilities"] ?? [],
                "managedPeers": store.setting("network.managedPeers") ?? [],
                "socket": Paths.capabilitySocket.path,
                "sync": ["at": engine.lastSync?.at.timeIntervalSince1970 ?? 0, "error": engine.lastSync?.error ?? ""]]
    }

    func settings() -> JSONObject {
        var out: JSONObject = ["llm.autostart": store.setting("llm.autostart") as? Bool ?? false,
                               "llm.mirror": engine.llm.mirror, "llm.pypi": engine.llm.pypi, "llm.source": engine.llm.source,
                               "app.apiSocket": store.setting("app.apiSocket") as? Bool ?? false,
                               "inbox.wakeCards": store.setting("inbox.wakeCards") as? Bool ?? true,
                               "ui.reduceMotion": store.setting("ui.reduceMotion") as? Bool ?? false,
                               "dataDir": Paths.support.path, "log": Paths.log.path, "version": Engine.version,
                               "secretsBackend": Secrets.backend]
        if let action = engine.appActions["login-item-state"], let r = try? action([:]) { out["launchAtLogin"] = r["enabled"] ?? false }
        return out
    }
}
