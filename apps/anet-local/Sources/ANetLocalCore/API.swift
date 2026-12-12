import Foundation

/// The interface the app's own UI uses (anetlocal://api/...). It is not on
/// the network: the app serves it to its web view, and the headless tool on
/// a Unix socket that only this user can open.
public final class API {
    let engine: Engine
    public init(engine: Engine) { self.engine = engine }

    var services: Services { engine.services }
    var store: Store { engine.store }

    /// The version of this interface (Local Core API). Within 1.x fields may
    /// be added; existing fields keep their meaning.
    public static let version = "1.0"
    /// What every build offers, for clients to check before they use it.
    public static let features = [
        "status", "services", "services.limits", "services.grants", "services.usage", "usage", "providers", "engines",
        "llm", "cards", "pairing", "contacts", "messages", "tasks", "storage", "node", "node.setup", "try", "settings",
        "inbox", "devices", "devices.pair-offer", "attention", "changes", "permissions", "inbox.devices",
    ]

    /// The features of this process: the common ones, "ui" in the menu-bar
    /// application, and the host's actions ("app.quit", "app.login-item").
    public var features: [String] {
        var out = Self.features
        if engine.mode == .menubar { out.append("ui") }
        if engine.appActions["quit"] != nil { out.append("app.quit") }
        if engine.appActions["login-item-state"] != nil { out.append("app.login-item") }
        return out
    }

    /// Answers one request: status and a JSON value.
    public func handle(method: String, path: String, query: [String: String], body: Data) -> (Int, Any) {
        let (status, value, _) = respond(method: method, path: path, query: query, body: body)
        return (status, value)
    }

    /// Answers one request: status, a JSON value and headers (Retry-After).
    public func respond(method: String, path: String, query: [String: String], body: Data) -> (Int, Any, [String: String]) {
        let parts = path.split(separator: "/").map(String.init)   // ["api", ...]
        guard parts.first == "api", parts.count >= 2 else { return (404, ["error": "not_found", "detail": ""], [:]) }
        let args = JSON.object(body) ?? [:]
        do {
            return (200, try route(method, Array(parts.dropFirst()), query, args), [:])
        } catch let e as ServiceError {
            return (e.status, e.body, e.headers)
        } catch {
            return (500, ["error": "internal", "detail": "\(error)"], [:])
        }
    }

    private func route(_ method: String, _ p: [String], _ query: [String: String], _ args: JSONObject) throws -> Any {
        let post = method == "POST"
        switch (p[0], p.count, post) {
        case ("core", 1, false): return core()
        case ("status", 1, false): return status()
        case ("services", 1, false): return ["services": serviceList()]
        case ("services", 2, false): return ["service": try serviceView(p[1])]
        case ("services", 2, true):
            try services.update(p[1], args)
            return ["services": serviceList(), "service": try serviceView(p[1])]
        case ("services", 3, false) where p[2] == "usage":
            _ = try serviceView(p[1])
            return services.usageByCaller(p[1], hours: Self.hours(query))
        case ("services", 3, true) where p[2] == "grants":
            // {aid, label?, expiresAt?, enabled?, limits?}: adds a grant or changes the AID's grant.
            let grant = try services.putGrant(p[1], args)
            return ["grant": Self.grantView(grant), "service": try serviceView(p[1])]
        case ("services", 5, true) where p[2] == "grants" && p[4] == "revoke":
            try services.revokeGrant(p[1], aid: p[3])
            return ["service": try serviceView(p[1])]
        case ("usage", 1, false): return services.usage(hours: Self.hours(query))
        case ("providers", 1, false): return providers()
        case ("providers", 2, true): try updateProvider(p[1], args); return providers()
        case ("providers", 3, true) where p[2] == "test": return try testProvider(p[1])
        case ("engines", 1, false): return engines()
        case ("engines", 3, true): try engineAction(p[1], p[2], args); return engines()
        case ("cards", 1, false), ("devices", 1, false): return cards()
        case ("devices", 2, true) where p[1] == "pair-offer":
            // {kind: "phone", name?, seconds?}: a one-time pairing offer (its secret is returned only here).
            let offer = try engine.pairing.makeOffer(kind: args.str("kind") ?? "", name: args.str("name") ?? "",
                                                     seconds: args.double("seconds") ?? Pairing.offerDefaultSeconds)
            return ["offer": engine.pairing.offerView(offer, context: offerContext())]
        case ("devices", 4, true) where p[1] == "pair-offer" && p[3] == "withdraw":
            try engine.pairing.withdrawOffer(p[2])
            return cards()
        case ("devices", 3, true) where p[2] == "revoke":
            _ = try pairedCard(p[1])
            try engine.gateway.revoke(p[1])
            return cards()
        case ("devices", 3, true) where p[2] == "rename":
            let id = try pairedCard(p[1])
            try store.query("UPDATE cards SET name = ? WHERE id = ?", [String((args.str("name") ?? "").prefix(40)), id])
            engine.inboxDevices.schedule()
            return cards()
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
            engine.inboxDevices.schedule()
            return cards()
        case ("cards", 3, false) where p[2] == "state":
            let card = try pairedCard(p[1])
            return engine.gateway.states.view(card)
        case ("cards", 3, true) where p[2] == "state":
            let card = try pairedCard(p[1])
            let view = try engine.gateway.states.edit(card, args)
            engine.changed()
            return view
        case ("contacts", 1, false): return contacts()
        case ("inbox", 2, true) where p[1] == "pair":
            // {"text": "anet-inbox:1;…", "cards": [ids]?}: joins an ANet Inbox for the paired cards.
            guard let text = args.str("text") else { throw ServiceError(400, "missing_text") }
            let result = try InboxLink(node: engine.node, gateway: engine.gateway).pair(text, cards: args["cards"] as? [String])
            engine.changed()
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
        // The paired devices in the Mac's Inbox's device group (0.3.2).
        case ("inbox", 2, false) where p[1] == "devices":
            return engine.inboxDevices.view
        case ("inbox", 3, true) where p[1] == "devices" && p[2] == "sync":
            return engine.inboxDevices.reconcile()
        case ("contacts", 3, true) where p[2] == "delete":
            let card = try pairedCard(p[1])
            guard let aid = args.str("aid") else { throw ServiceError(400, "aid_required") }
            try engine.gateway.states.removeContact(card, aid: aid)
            engine.changed()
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
        case ("node", 2, true) where p[1] == "setup":
            // {hub?, name?}: the steps that make this Mac a node on ANet (idempotent).
            var result = engine.setupNode(hub: args.str("hub"), name: args.str("name"))
            result["node"] = nodeInfo(refresh: true)
            return result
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
            let socketBefore = apiSocketEnabled
            let devicesBefore = engine.inboxDevices.enabled
            if let v = args["inbox.pairedDevices"], !(v is Bool) { throw ServiceError(400, "bad_setting", "inbox.pairedDevices") }
            for key in ["llm.autostart", "llm.mirror", "llm.pypi", "llm.source", "ui.reduceMotion", "app.apiSocket", "inbox.wakeCards",
                        "inbox.pairedDevices"] where args[key] != nil {
                store.setSetting(key, args[key]!)
            }
            if engine.inboxDevices.enabled != devicesBefore { engine.inboxDevices.schedule(after: 0.1) }
            if apiSocketEnabled != socketBefore, let action = engine.appActions["api-socket"] {
                _ = try action(["enabled": apiSocketEnabled])
            }
            if let login = args.bool("launchAtLogin"), let action = engine.appActions["login-item"] {
                _ = try action(["enabled": login])
            }
            return settings()
        case ("app", 2, false) where p[1] == "login-item":
            guard let action = engine.appActions["login-item-state"] else { throw ServiceError(404, "no_such_action") }
            return try action([:])
        case ("app", 2, true):
            guard let action = engine.appActions[p[1]] else { throw ServiceError(404, "no_such_action") }
            return try action(args)
        case ("permissions", 1, false): return permissions()
        case ("attention", 1, false): return ["items": attention(), "seq": engine.changeSequence]
        case ("changes", 1, false):
            // Long poll: answers when the change counter passes `since`, or after `wait` seconds (at most 30).
            let since = Int(query["since"] ?? "") ?? -1
            let wait = min(max(Double(query["wait"] ?? "") ?? 25, 0), 30)
            let seq = since < 0 ? engine.changeSequence : engine.waitForChange(after: since, timeout: wait)
            return ["seq": seq, "changed": since >= 0 && seq > since, "attention": attention()]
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

    /// The API socket is on unless the setting turns it off (default since 0.2.0).
    var apiSocketEnabled: Bool { store.setting("app.apiSocket") as? Bool ?? true }

    static func hours(_ query: [String: String]) -> Int { min(max(Int(query["hours"] ?? "24") ?? 24, 1), 24 * 90) }

    func core() -> JSONObject {
        let info = Bundle.main.infoDictionary ?? [:]
        return ["api": Self.version,
                "app": ["name": "ANet Local", "version": Engine.version,
                        "build": info["CFBundleVersion"] as? String ?? "",
                        "displayName": Self.displayName,
                        "bundleIdentifier": Bundle.main.bundleIdentifier ?? "",
                        "path": Bundle.main.bundleIdentifier != nil ? Bundle.main.bundlePath : "",
                        "executable": Bundle.main.executablePath ?? CommandLine.arguments.first ?? "",
                        "pid": Int(getpid()), "started": engine.started.timeIntervalSince1970,
                        "signature": CodeSignature.current.rawValue],
                "mode": engine.mode.rawValue,
                "platform": "macos", "os": ProcessInfo.processInfo.operatingSystemVersionString,
                "features": features]
    }

    /// The name the system shows for this application (permission prompts,
    /// System Settings): CFBundleDisplayName, "ANet One Core" since 0.3.0.
    static var displayName: String {
        (Bundle.main.object(forInfoDictionaryKey: "CFBundleDisplayName") as? String)
            ?? (Bundle.main.object(forInfoDictionaryKey: "CFBundleName") as? String) ?? "ANet Local"
    }

    // MARK: permissions and attention

    static let localNetworkPane = "x-apple.systempreferences:com.apple.preference.security?Privacy_LocalNetwork"
    static let speechPane = "x-apple.systempreferences:com.apple.preference.security?Privacy_SpeechRecognition"

    /// What macOS lets this process do, and what the owner has to do where it does not.
    func permissions() -> JSONObject {
        let name = Self.displayName
        let lan = engine.pairing.state().obj("localNetwork") ?? [:]
        let lanState = lan.str("state") ?? "unknown"
        let speech = SpeechPermission.state
        let asr = probes().1
        let keychain = Secrets.keychainState
        let waiting = Secrets.useKeychain ? Secrets.fileItemCount : 0
        return [
            "app": ["displayName": name, "bundleIdentifier": Bundle.main.bundleIdentifier ?? "",
                    "path": Bundle.main.bundlePath, "signature": CodeSignature.current.rawValue, "mode": engine.mode.rawValue],
            "localNetwork": [
                "state": lanState, "detail": lan.str("error") ?? "", "checked": lan["checked"] ?? 0, "needed": true,
                "settingsURL": Self.localNetworkPane,
                "instruction": lanState == "allowed" ? "" :
                    "在“系统设置 > 隐私与安全性 > 本地网络”中打开“\(name)”。未获准时，新卡片无法经局域网广播发现这台 Mac，手机无法经 Bonjour 找到它。",
            ],
            "speechRecognition": [
                "state": speech, "needed": false, "settingsURL": Self.speechPane,
                "onDevice": ["supported": ProcessInfo.processInfo.isOperatingSystemAtLeast(OperatingSystemVersion(majorVersion: 26, minorVersion: 0, patchVersion: 0)),
                             "installed": asr],
                "instruction": asr ? "" : "本机语音识别模型尚未安装：经 POST /api/engines/asr/install 安装。",
            ],
            "keychain": [
                "backend": Secrets.backend, "state": keychain, "service": Secrets.service, "fileItems": waiting,
                "instruction": keychain == "ok" && waiting == 0 ? "" :
                    "钥匙串当前无法使用（进程不是在登录后的图形会话中启动，例如经 SSH 启动）。密钥暂存于仅本用户可读的文件，"
                    + "钥匙串可用后的下一次启动时迁入；请由 ANet One 的启动代理启动 \(name)。",
            ],
        ]
    }

    /// What needs a decision or a fix, most urgent first: the items the
    /// overview and the menu-bar panel showed, for hosts without that UI.
    func attention() -> [JSONObject] {
        var items: [JSONObject] = []
        let pairing = engine.pairing.state()
        let sessions = (pairing["sessions"] as? [JSONObject] ?? []).filter {
            !($0.bool("done") ?? false) && !($0.bool("rejected") ?? false) && !($0.bool("confirmed") ?? false)
        }
        for s in sessions {
            let id = s.str("id") ?? ""
            items.append(["code": "pairing_request", "severity": "decision",
                          "title": "卡片 \(s.str("card") ?? "") 请求配对",
                          "detail": "核对卡片与此处显示的六位配对码，确认一致后完成配对。",
                          "session": s,
                          "actions": [["title": "确认", "method": "POST", "path": "/api/cards/pair/\(id)", "body": ["accept": true]],
                                      ["title": "拒绝", "method": "POST", "path": "/api/cards/pair/\(id)", "body": ["accept": false]]]])
        }
        let lan = pairing.obj("localNetwork") ?? [:]
        if lan.bool("ok") == false {
            items.append(["code": "local_network_denied", "severity": "problem",
                          "title": "\(Self.displayName) 尚未获准访问本地网络",
                          "detail": "未配对的卡片无法经局域网广播发现这台 Mac。请在系统设置的“隐私与安全性 > 本地网络”中允许 \(Self.displayName)。",
                          "settingsURL": Self.localNetworkPane, "actions": []])
        }
        let node = engine.node.status()
        if !node.running {
            items.append(["code": "node_not_running", "severity": "problem", "title": "ANet 节点未运行",
                          "detail": node.message.isEmpty ? "指定用户与所有人暂时无法调用本机服务。" : node.message,
                          "actions": [["title": "启动节点", "method": "POST", "path": "/api/node/start", "body": [:]]]])
        }
        if let error = engine.lastSync?.error, !error.isEmpty {
            items.append(["code": "sync_failed", "severity": "problem", "title": "服务设置未能写入节点", "detail": error,
                          "actions": [["title": "重新同步", "method": "POST", "path": "/api/node/sync", "body": [:]]]])
        }
        if let error = engine.gatewayError {
            items.append(["code": "gateway_not_listening", "severity": "problem", "title": "卡片网关未在监听",
                          "detail": error.isEmpty ? "端口不可用" : error, "actions": []])
        }
        if let error = engine.capabilityError {
            items.append(["code": "capability_socket_failed", "severity": "problem", "title": "能力接口未能启动",
                          "detail": error, "actions": []])
        }
        for svc in serviceList() where (svc.bool("enabled") ?? false) && !(svc.bool("ready") ?? true) {
            let note = svc.str("note") ?? ""
            items.append(["code": "service_not_ready", "severity": "problem", "service": svc.str("key") ?? "",
                          "title": "\(svc.str("title") ?? "")尚未就绪",
                          "detail": note.isEmpty ? "该服务所选的引擎当前不可用。" : note, "actions": []])
        }
        return items
    }

    static func grantView(_ g: Grant, now: Double = Date().timeIntervalSince1970) -> JSONObject {
        var v = g.json()
        v["state"] = g.state(at: now)
        return v
    }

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

    /// Calls of the last 24 hours per capability.
    func callCounts() -> [String: Int] {
        let since = Date().timeIntervalSince1970 - 86400
        return Dictionary(uniqueKeysWithValues: ((try? store.query(
            "SELECT capability, COUNT(*) AS n FROM usage WHERE at >= ? GROUP BY capability", [since])) ?? []).compactMap { r -> (String, Int)? in
                guard let c = r["capability"] as? String else { return nil }
                return (c, r["n"] as? Int ?? 0)
            })
    }

    func serviceList() -> [JSONObject] {
        let counts = callCounts()
        return serviceSpecs.map { serviceView($0, counts: counts) }
    }

    func serviceView(_ key: String) throws -> JSONObject {
        guard let spec = serviceSpecs.first(where: { $0.key == key }) else { throw ServiceError(404, "no_such_service") }
        return serviceView(spec, counts: callCounts())
    }

    func serviceView(_ spec: ServiceSpec, counts: [String: Int]) -> JSONObject {
        let s = services.settings(spec.key)
        let current = s.str("engine") ?? spec.engines[0]
        let (ready, note) = engineReady(current, service: spec.key)
        let now = Date().timeIntervalSince1970
        return ["key": spec.key, "title": spec.title, "summary": spec.summary, "capabilities": spec.capabilities,
                "engines": spec.engines.map { e -> JSONObject in
                    let (ok, why) = engineReady(e, service: spec.key)
                    return ["id": e, "title": engineTitles[e] ?? e, "ready": ok, "note": why]
                },
                "enabled": s.bool("enabled") ?? true, "scope": s.str("scope") ?? "mine", "engine": current,
                "peers": s["peers"] ?? [], "publicAllowed": spec.publicAllowed, "ready": ready, "note": note,
                "calls24h": spec.capabilities.reduce(0) { $0 + (counts[$1] ?? 0) },
                "limits": s["limits"] ?? [:],
                "limitDefaults": ["card": LimitSet.cardDefault.json(), "peer": LimitSet.peerDefault.json()],
                "grants": services.grants(spec.key).map { Self.grantView($0, now: now) }]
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
        engine.changed()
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
        engine.changed()
    }

    /// The paired devices. "cards" lists every device with its kind (cards
    /// and phones, as before 0.2.1 only cards); "devices" is the same list.
    func cards() -> JSONObject {
        let list = engine.gateway.cards()
        return ["cards": list, "devices": list, "pairing": engine.pairing.state(), "offers": engine.pairing.offerList(),
                "url": gatewayURL(), "addresses": engine.lanAddresses(), "port": engine.gateway.port]
    }

    /// Where a phone with a pairing offer finds this Mac.
    func offerContext() -> Pairing.OfferContext {
        Pairing.OfferContext(service: engine.pairing.serviceName, host: Pairing.localHostName, addresses: engine.lanAddresses(),
                             port: engine.gateway.port, nodeAID: engine.node.status().aid,
                             inbox: engine.inboxDevices.offerInbox())
    }

    /// A card id that is paired with this Mac (upper case).
    func pairedCard(_ id: String) throws -> String {
        let card = id.uppercased()
        guard (try store.query("SELECT id FROM cards WHERE id = ?", [card])).first != nil else { throw ServiceError(404, "no_such_card") }
        return card
    }

    func contacts() -> JSONObject {
        let rows = (try? store.query("SELECT id, name, aid FROM cards WHERE kind = 'card' ORDER BY id")) ?? []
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
                               "app.apiSocket": apiSocketEnabled, "apiSocketPath": APISocket.path.path,
                               "inbox.wakeCards": store.setting("inbox.wakeCards") as? Bool ?? true,
                               "inbox.pairedDevices": engine.inboxDevices.enabled,
                               "ui.reduceMotion": store.setting("ui.reduceMotion") as? Bool ?? false,
                               "dataDir": Paths.support.path, "log": Paths.log.path, "version": Engine.version,
                               "secretsBackend": Secrets.backend, "mode": engine.mode.rawValue]
        if let action = engine.appActions["login-item-state"], let r = try? action([:]) { out["launchAtLogin"] = r["enabled"] ?? false }
        return out
    }
}

/// The API on a Unix socket (~/.anet-local/run/api.sock, mode 600) for
/// ANet One, scripts and operators. Connections from another user id are
/// refused (the peer credential is checked on accept).
public enum APISocket {
    public static var path: URL { Paths.run.appendingPathComponent("api.sock") }

    public static func start(_ api: API) throws -> HTTPServer {
        let server = HTTPServer(address: .unix(path: path.path), sameUserOnly: true) { req, w in
            let (status, value, headers) = api.respond(method: req.method, path: req.path, query: req.query, body: req.body)
            w.json(status, value, headers: headers)
        }
        try server.start()
        return server
    }
}
