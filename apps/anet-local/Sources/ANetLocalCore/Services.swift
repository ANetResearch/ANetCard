import CryptoKit
import Foundation

/// Who is calling.
public enum CallerKind: String { case card, peer, local }

public struct Caller {
    public var id: String          // card id, peer AID, or "app"
    public var kind: CallerKind
    public init(id: String, kind: CallerKind) {
        self.id = id
        self.kind = kind
    }
}

public struct InputFile {
    public var name: String
    public var mime: String
    public var data: Data
    public init(name: String, mime: String, data: Data) {
        self.name = name
        self.mime = mime
        self.data = data
    }
}

/// A service as the user sees it: one or more capabilities that share an
/// engine choice and a sharing scope.
public struct ServiceSpec {
    public var key: String
    public var title: String
    public var summary: String
    public var capabilities: [String]
    public var engines: [String]           // in order of preference
    public var publicAllowed: Bool         // personal data is never public
    public var files: (count: Int, maxBytes: Int, types: [String])?
    public var tags: [String]
}

public let serviceSpecs: [ServiceSpec] = [
    ServiceSpec(key: "voice", title: "语音对话", summary: "一轮语音对话：识别、意图判断、回答与逐句朗读。",
                capabilities: ["voice.turn/1"], engines: ["pipeline"], publicAllowed: true,
                files: (1, 4 << 20, ["audio/wav", "audio/x-wav", "audio/wave", "audio/basic", "application/octet-stream"]),
                tags: ["speech", "voice", "llm"]),
    ServiceSpec(key: "chat", title: "对话模型", summary: "按个人配置调用大模型，回答问题与对话。",
                capabilities: ["llm.chat/1"], engines: ["minimax", "mlx", "openai", "network"], publicAllowed: true, files: nil,
                tags: ["llm", "chat"]),
    ServiceSpec(key: "summarize", title: "摘要与待办", summary: "把转写或长文整理为标题、摘要与待办。",
                capabilities: ["text.summarize/1"], engines: ["minimax", "mlx", "openai"], publicAllowed: true, files: nil,
                tags: ["llm", "summary"]),
    ServiceSpec(key: "vision", title: "图像理解", summary: "多模态模型理解图像并回答问题。",
                capabilities: ["vision.understand/1"], engines: ["minimax", "openai"], publicAllowed: true,
                files: (4, 8 << 20, ["image/jpeg", "image/png", "image/webp", "image/heic"]), tags: ["vision", "multimodal"]),
    ServiceSpec(key: "asr", title: "语音识别", summary: "音频转文字。本机识别不经过网络。",
                capabilities: ["speech.asr/1"], engines: ["apple", "minimax"], publicAllowed: true,
                files: (1, 32 << 20, ["audio/wav", "audio/x-wav", "audio/wave"]), tags: ["speech", "asr"]),
    ServiceSpec(key: "tts", title: "语音合成", summary: "文字转语音，16 kHz PCM。本机合成不经过网络。",
                capabilities: ["speech.tts/1"], engines: ["apple", "minimax"], publicAllowed: true, files: nil, tags: ["speech", "tts"]),
    ServiceSpec(key: "intent", title: "意图识别", summary: "判断一句话是记录、提醒、回忆、对话、任务、回复还是指令。",
                capabilities: ["intent.classify"], engines: ["local", "network"], publicAllowed: true, files: nil, tags: ["intent"]),
    ServiceSpec(key: "embed", title: "文本向量", summary: "本机句向量，用于检索与聚类。",
                capabilities: ["text.embed/1"], engines: ["apple"], publicAllowed: true, files: nil, tags: ["embedding"]),
    ServiceSpec(key: "memory", title: "个人记忆", summary: "保存笔记与事件，并按问题检索。数据只在本机。",
                capabilities: ["memory.write/1", "memory.recall/1"], engines: ["local"], publicAllowed: false, files: nil,
                tags: ["memory", "personal"]),
    ServiceSpec(key: "recordings", title: "录音存储", summary: "保存卡片录音与附件，内容寻址。数据只在本机。",
                capabilities: ["blob.put/1", "blob.get/1"], engines: ["local"], publicAllowed: false,
                files: (1, 64 << 20, ["audio/wav", "audio/x-wav", "audio/mpeg", "audio/mp4", "application/octet-stream"]),
                tags: ["storage", "personal"]),
]

public let engineTitles: [String: String] = [
    "minimax": "MiniMax", "mlx": "本机大模型（MLX）", "openai": "OpenAI 兼容接口", "apple": "本机（Apple）", "local": "本机模型", "network": "ANet 网络",
    "pipeline": "本机编排",
]

/// Runs capabilities, records usage, and keeps the service settings.
public final class Services {
    let store: Store
    let node: Node
    public var onChange: (() -> Void)?
    /// voice.turn/1: the turns and each caller's conversation.
    public private(set) var voice: VoiceTurns!

    /// Minute windows and calls in progress of the limits (design section 3).
    public let limiter: RateLimiter

    public init(store: Store, node: Node, limiter: RateLimiter = RateLimiter()) {
        self.store = store
        self.node = node
        self.limiter = limiter
        voice = VoiceTurns(services: self)
    }

    // MARK: settings

    /// The service's settings as stored (no defaults filled in).
    func stored(_ key: String) -> JSONObject { (store.setting("service.\(key)") as? JSONObject) ?? [:] }

    /// The effective settings: enabled, scope, engine, grants, peers (the
    /// AIDs of all grants) and limits (both classes, defaults filled in).
    public func settings(_ key: String) -> JSONObject {
        var s = stored(key)
        let spec = serviceSpecs.first { $0.key == key }
        if s["enabled"] == nil { s["enabled"] = true }
        if s["scope"] == nil { s["scope"] = Scope.mine.rawValue }
        if s["engine"] == nil { s["engine"] = spec?.engines.first ?? "local" }
        let list = grants(key)
        s["grants"] = list.map { $0.json() }
        s["peers"] = list.map(\.aid)
        let (card, peer) = limits(key)
        s["limits"] = ["card": card.json(), "peer": peer.json()]
        return s
    }

    /// The ANet users authorised for a service. Settings written before
    /// grants existed list AIDs in "peers": each becomes an enabled grant
    /// without an expiry (addedAt 0: not known).
    public func grants(_ key: String) -> [Grant] {
        let s = stored(key)
        if let list = s["grants"] as? [JSONObject] { return list.compactMap(Grant.init(stored:)) }
        return (s["peers"] as? [String] ?? []).map { Grant(aid: $0, addedAt: 0) }
    }

    /// The limits of a service for cards and for other ANet users.
    public func limits(_ key: String) -> (card: LimitSet, peer: LimitSet) {
        let l = stored(key).obj("limits")
        return (LimitSet.cardDefault.merged(l?.obj("card")), LimitSet.peerDefault.merged(l?.obj("peer")))
    }

    public static let maxGrants = 500

    /// Changes a service's settings. Keys: enabled, scope, engine, limits
    /// ({card?, peer?} with some of the four fields; null resets to the
    /// defaults), grants (the whole list) and peers (AIDs; kept for the
    /// earlier interface: new AIDs become grants, AIDs left out lose theirs).
    @discardableResult
    public func update(_ key: String, _ patch: JSONObject) throws -> JSONObject {
        guard let spec = serviceSpecs.first(where: { $0.key == key }) else { throw ServiceError(404, "no_such_service") }
        var s = stored(key)
        if s["enabled"] == nil { s["enabled"] = true }
        if s["scope"] == nil { s["scope"] = Scope.mine.rawValue }
        if s["engine"] == nil { s["engine"] = spec.engines.first ?? "local" }
        if let e = patch.bool("enabled") { s["enabled"] = e }
        if let scope = patch.str("scope") {
            guard let sc = Scope(rawValue: scope), sc != .off else { throw ServiceError(400, "bad_scope") }
            if sc == .public && !spec.publicAllowed { throw ServiceError(400, "personal_data_not_public", "\(spec.title)涉及个人数据，不能公开") }
            s["scope"] = sc.rawValue
        }
        if let engine = patch.str("engine") {
            guard spec.engines.contains(engine) else { throw ServiceError(400, "bad_engine") }
            s["engine"] = engine
        }
        if let value = patch["limits"] {
            if value is NSNull {
                s.removeValue(forKey: "limits")
            } else {
                guard let obj = value as? JSONObject else { throw ServiceError(400, "bad_limits", "limits must be an object or null") }
                var current = s.obj("limits") ?? [:]
                for (kind, v) in obj {
                    guard kind == "card" || kind == "peer" else { throw ServiceError(400, "bad_limits", "unknown caller class \(kind)") }
                    if v is NSNull { current.removeValue(forKey: kind); continue }
                    let partial = try LimitSet.validate(v, what: kind)
                    current[kind] = (current.obj(kind) ?? [:]).merging(partial) { _, new in new }
                }
                if current.isEmpty { s.removeValue(forKey: "limits") } else { s["limits"] = current }
            }
        }
        var list = grants(key)
        let now = Date().timeIntervalSince1970
        if let value = patch["grants"] {
            guard let items = value as? [JSONObject] else { throw ServiceError(400, "bad_grants", "grants must be a list of objects") }
            var out: [Grant] = []
            for item in items {
                let aid = (item.str("aid") ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
                guard !out.contains(where: { $0.aid == aid }) else { throw ServiceError(400, "duplicate_grant", aid) }
                out.append(try Grant.parse(item, existing: list.first { $0.aid == aid }, now: now))
            }
            list = out
        } else if let peers = patch["peers"] as? [String] {
            let clean = Set(peers.map { $0.trimmingCharacters(in: .whitespaces) }.filter(Grant.isAID))
            list = list.filter { clean.contains($0.aid) }
            for aid in clean.sorted() where !list.contains(where: { $0.aid == aid }) {
                list.append(Grant(aid: aid, addedAt: now.rounded(.down)))
            }
        }
        guard list.count <= Self.maxGrants else { throw ServiceError(400, "too_many_grants", "at most \(Self.maxGrants)") }
        s["grants"] = list.map { $0.json() }
        // "peers" as an earlier version reads it after a downgrade: who may call now.
        s["peers"] = list.filter { $0.active(at: now) }.map(\.aid).sorted()
        store.setSetting("service.\(key)", s)
        onChange?()
        return settings(key)
    }

    /// Adds a grant, or changes the one with the same AID (fields given in
    /// `obj` replace the grant's; absent fields keep their value).
    @discardableResult
    public func putGrant(_ key: String, _ obj: JSONObject) throws -> Grant {
        guard serviceSpecs.contains(where: { $0.key == key }) else { throw ServiceError(404, "no_such_service") }
        let aid = (obj.str("aid") ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        var list = grants(key)
        let index = list.firstIndex { $0.aid == aid }
        let grant = try Grant.parse(obj, existing: index.map { list[$0] }, now: Date().timeIntervalSince1970)
        if let index { list[index] = grant } else { list.append(grant) }
        try update(key, ["grants": list.map { $0.json() }])
        return grant
    }

    /// Removes the grant of an AID.
    public func revokeGrant(_ key: String, aid: String) throws {
        guard serviceSpecs.contains(where: { $0.key == key }) else { throw ServiceError(404, "no_such_service") }
        let list = grants(key)
        guard list.contains(where: { $0.aid == aid }) else { throw ServiceError(404, "no_such_grant") }
        try update(key, ["grants": list.filter { $0.aid != aid }.map { $0.json() }])
    }

    public func scope(of key: String) -> Scope {
        let s = stored(key)
        guard s.bool("enabled") ?? true else { return .off }
        return Scope(rawValue: s.str("scope") ?? "mine") ?? .mine
    }

    public func spec(forCapability id: String) -> ServiceSpec? { serviceSpecs.first { $0.capabilities.contains(id) } }

    /// The capabilities offered to the network (for the node's config).
    public func offers() -> [Node.Offer] {
        serviceSpecs.flatMap { spec -> [Node.Offer] in
            let sc = scope(of: spec.key)
            return spec.capabilities.map { Node.Offer(id: $0, name: spec.title, description: spec.summary, scope: sc,
                                                       files: spec.files, tags: spec.tags) }
        }
    }

    /// The AIDs of the active grants of every "people" service, for the
    /// node's allow list. Disabled and expired grants are left out, so the
    /// next sync takes them off the list (only if ANet Local put them there).
    public func allowedPeers(at now: Double = Date().timeIntervalSince1970) -> Set<String> {
        Set(serviceSpecs.filter { scope(of: $0.key) == .people }.flatMap { spec in
            grants(spec.key).filter { $0.active(at: now) }.map(\.aid)
        })
    }

    /// Changes when a grant is added, removed, disabled or runs out.
    public func grantSignature(at now: Double = Date().timeIntervalSince1970) -> String {
        allowedPeers(at: now).sorted().joined(separator: ",")
    }

    public func provider(_ id: String) -> JSONObject { (store.setting("provider.\(id)") as? JSONObject) ?? [:] }

    // MARK: calls

    /// Error codes of calls that were turned away before they ran.
    public static let refusalCodes = ["not_allowed", "grant_expired", "rate_limited"]

    /// Whether the caller may use the service, and with which limits (nil:
    /// none). Refusals: not_allowed (off, not shared with this caller, no
    /// grant or a disabled one) and grant_expired.
    func decide(_ spec: ServiceSpec, caller: Caller, now: Double) -> (refusal: String?, limits: LimitSet?) {
        let sc = scope(of: spec.key)
        if sc == .off { return ("not_allowed", nil) }
        switch caller.kind {
        case .local: return (nil, nil)
        case .card: return (nil, limits(spec.key).card)
        case .peer:
            let peer = limits(spec.key).peer
            let grant = grants(spec.key).first { $0.aid == caller.id }
            switch sc {
            case .public:
                // Anyone may call; an active grant carries its own limits.
                if let grant, grant.active(at: now) { return (nil, peer.merged(grant.limits)) }
                return (nil, peer)
            case .people:
                guard let grant else { return ("not_allowed", nil) }
                switch grant.state(at: now) {
                case "disabled": return ("not_allowed", nil)
                case "expired": return ("grant_expired", nil)
                default: return (nil, peer.merged(grant.limits))
                }
            default:
                return ("not_allowed", nil)
            }
        }
    }

    /// May this caller use the capability (limits aside)?
    public func admits(_ capability: String, caller: Caller) -> Bool {
        guard let spec = spec(forCapability: capability) else { return false }
        return decide(spec, caller: caller, now: Date().timeIntervalSince1970).refusal == nil
    }

    /// The permission check and the limits of one call, before its engine
    /// runs; shared by the capability host, the card gateway and the app.
    /// A refusal (403 not_allowed or grant_expired) and a limit (429
    /// rate_limited, with retry_after) are recorded as usage and thrown. The
    /// ticket holds the call's place: keep it until the call is recorded.
    public func admit(_ capability: String, caller: Caller, engine: String) throws -> RateLimiter.Ticket? {
        guard let spec = spec(forCapability: capability) else { throw ServiceError(404, "no_such_capability") }
        let started = Date()
        let (refusal, limits) = decide(spec, caller: caller, now: started.timeIntervalSince1970)
        if let code = refusal {
            // Kept in the usage record: the owner sees who was turned away.
            record(capability, caller: caller, engine: engine, started: started, ok: false, bytesIn: 0, bytesOut: 0,
                   units: 0, error: code)
            throw ServiceError(403, code)
        }
        guard let limits, !limits.unlimited else { return nil }
        do {
            return try limiter.acquire(service: spec.key, kind: caller.kind, caller: caller.id, limits: limits) {
                dayCalls(spec, caller: caller, since: started.timeIntervalSince1970 - 86400)
            }
        } catch let r as RateLimiter.Refusal {
            record(capability, caller: caller, engine: engine, started: started, ok: false, bytesIn: 0, bytesOut: 0,
                   units: 0, error: "rate_limited")
            throw ServiceError(429, "rate_limited", "\(spec.key): \(r.limit)", retryAfter: r.retryAfter, fields: ["limit": r.limit])
        }
    }

    /// Start times of the caller's calls of a service that ran (not turned away).
    func dayCalls(_ spec: ServiceSpec, caller: Caller, since: Double) -> [Double] {
        let caps = spec.capabilities.map { _ in "?" }.joined(separator: ",")
        let refused = Self.refusalCodes.map { _ in "?" }.joined(separator: ",")
        let rows = (try? store.query("""
            SELECT at FROM usage WHERE at > ? AND caller = ? AND caller_kind = ? AND capability IN (\(caps))
            AND (error IS NULL OR error NOT IN (\(refused)))
            """, [since, caller.id, caller.kind.rawValue] + spec.capabilities.map { $0 as Any? } + Self.refusalCodes.map { $0 as Any? })) ?? []
        return rows.compactMap { $0["at"] as? Double }
    }

    /// Runs one call and records it. args/files as the A2A capability call carried them.
    public func call(_ capability: String, args: JSONObject, files: [InputFile], caller: Caller) async throws -> JSONObject {
        guard let spec = spec(forCapability: capability) else { throw ServiceError(404, "no_such_capability") }
        let engine = settings(spec.key).str("engine") ?? spec.engines[0]
        let started = Date()
        let ticket = try admit(capability, caller: caller, engine: engine)
        // Released on every way out (result, error, cancellation), after the record.
        defer { ticket?.done() }
        let bytesIn = JSON.data(args).count + files.reduce(0) { $0 + $1.data.count }
        var units = 0
        do {
            let (result, u) = try await (runOverride ?? run)(capability, engine, args, files, caller)
            units = u
            let out = JSON.data(result).count
            record(capability, caller: caller, engine: engine, started: started, ok: true, bytesIn: bytesIn, bytesOut: out,
                   units: units, error: nil)
            return result
        } catch let e as ServiceError {
            record(capability, caller: caller, engine: engine, started: started, ok: false, bytesIn: bytesIn, bytesOut: 0,
                   units: 0, error: e.code)
            throw e
        } catch is CancellationError {
            record(capability, caller: caller, engine: engine, started: started, ok: false, bytesIn: bytesIn, bytesOut: 0,
                   units: 0, error: "cancelled")
            throw ServiceError(499, "cancelled")
        } catch {
            record(capability, caller: caller, engine: engine, started: started, ok: false, bytesIn: bytesIn, bytesOut: 0,
                   units: 0, error: "engine_failed")
            throw ServiceError(500, "engine_failed", "\(error)")
        }
    }

    /// Tests replace the engines with this.
    var runOverride: ((String, String, JSONObject, [InputFile], Caller) async throws -> (JSONObject, Int))?
    /// Tests replace the streamed chat of voice turns with this (system, messages, onText).
    var chatStreamOverride: ((String, [ChatMessage], @escaping (String) -> Void) async throws -> ChatReply)?

    func record(_ capability: String, caller: Caller, engine: String, started: Date, ok: Bool, bytesIn: Int,
                        bytesOut: Int, units: Int, error: String?) {
        let ms = Int(Date().timeIntervalSince(started) * 1000)
        _ = try? store.query("""
            INSERT INTO usage(at, capability, caller, caller_kind, engine, ms, ok, bytes_in, bytes_out, units, error)
            VALUES(?,?,?,?,?,?,?,?,?,?,?)
            """, [started.timeIntervalSince1970, capability, caller.id, caller.kind.rawValue, engine, ms, ok, bytesIn, bytesOut,
                  units, error])
        Log.info("call \(capability) caller=\(caller.kind.rawValue):\(caller.id.prefix(16)) engine=\(engine) ok=\(ok) ms=\(ms)\(error.map { " error=\($0)" } ?? "")")
    }

    private func chatEngine(_ engine: String) throws -> (String, [ChatMessage], Int) async throws -> ChatReply {
        switch engine {
        case "minimax":
            guard let mm = MiniMax(settings: provider("minimax")) else { throw ServiceError(503, "provider_not_configured", "MiniMax") }
            return mm.chat
        case "openai":
            guard let oa = OpenAICompatible(settings: provider("openai")) else { throw ServiceError(503, "provider_not_configured", "OpenAI") }
            return oa.chat
        case "mlx":
            return try mlxProvider().chat
        default:
            throw ServiceError(503, "engine_unavailable", engine)
        }
    }

    /// The local model, started on demand: the first call waits for it to load.
    private func mlxProvider() throws -> OpenAICompatible {
        let llm = LocalLLM.shared
        if llm.chatProvider == nil {
            try llm.start()
            let deadline = Date().addingTimeInterval(120)
            while llm.chatProvider == nil && Date() < deadline && llm.state == .starting { Thread.sleep(forTimeInterval: 0.25) }
        }
        guard let p = llm.chatProvider else { throw ServiceError(503, "engine_unavailable", "本机大模型未运行") }
        return p
    }

    // MARK: engines for voice turns (streamed where the engine can)

    /// The answer of the chat engine, streamed (a network provider answers whole).
    func chatStream(engine: String, system: String, messages: [ChatMessage], maxTokens: Int,
                    onText: @escaping (String) -> Void) async throws -> ChatReply {
        if let chatStreamOverride { return try await chatStreamOverride(system, messages, onText) }
        switch engine {
        case "minimax":
            guard let mm = MiniMax(settings: provider("minimax")) else { throw ServiceError(503, "provider_not_configured", "MiniMax") }
            return try await mm.chatStream(system: system, messages: messages, maxTokens: maxTokens, onText: onText)
        case "openai":
            guard let oa = OpenAICompatible(settings: provider("openai")) else { throw ServiceError(503, "provider_not_configured", "OpenAI") }
            return try await oa.chatStream(system: system, messages: messages, maxTokens: maxTokens, onText: onText)
        case "mlx":
            return try await mlxProvider().chatStream(system: system, messages: messages, maxTokens: maxTokens, onText: onText)
        case "network":
            let r = try await forward("llm.chat/1", args: ["system": system, "max_tokens": maxTokens,
                                                          "messages": messages.map { ["role": $0.role, "content": $0.text] }])
            let text = r.str("text") ?? ""
            if !text.isEmpty { onText(text) }
            return ChatReply(text: text, inputTokens: 0, outputTokens: 0, model: r.str("via") ?? "network")
        default:
            throw ServiceError(503, "engine_unavailable", engine)
        }
    }

    /// Recognition of audio that is still arriving (16 kHz mono pieces,
    /// mu-law or int16 PCM). Both engines start before the audio ends.
    func transcribeStream(_ pieces: AsyncStream<Data>, mulaw: Bool, engine: String) async throws -> String {
        func drain() async { for await _ in pieces {} }
        if engine == "minimax" {
            guard let mm = MiniMax(settings: provider("minimax")) else {
                await drain()
                throw ServiceError(503, "provider_not_configured", "MiniMax")
            }
            if mulaw { return try await mm.transcribeStreaming(mulaw: pieces) }
            return try await mm.transcribeStreaming(mulaw: AsyncStream { cont in
                Task { for await p in pieces { cont.yield(Audio.muLawEncode(p)) }; cont.finish() }
            })
        }
        guard #available(macOS 26.0, *) else {
            await drain()
            throw ServiceError(503, "engine_unavailable", "本机语音识别需要 macOS 26 或更新版本")
        }
        let pcm = mulaw ? AsyncStream { cont in
            Task { for await p in pieces { cont.yield(Audio.muLaw(p)) }; cont.finish() }
        } : pieces
        return try await AppleStreamingTranscriber.transcribe(pcm16k: pcm)
    }

    /// Speech for one sentence: 16 kHz mono int16 PCM.
    func synthesize(_ text: String, engine: String) async throws -> Data {
        if engine == "minimax" {
            guard let mm = MiniMax(settings: provider("minimax")) else { throw ServiceError(503, "provider_not_configured", "MiniMax") }
            return try await mm.speak(text)
        }
        return try await AppleSpeech.speak(text, voice: provider("apple").str("voice"), rate: 1.0)
    }

    private func run(_ capability: String, _ engine: String, _ args: JSONObject, _ files: [InputFile], _ caller: Caller) async throws -> (JSONObject, Int) {
        if engine == "network" { return (try await forward(capability, args: args), 1) }
        switch capability {
        case "llm.chat/1":
            let msgs = (args["messages"] as? [JSONObject] ?? []).map { ChatMessage(role: $0.str("role") ?? "user", text: $0.str("content") ?? "") }
            guard !msgs.isEmpty else { throw ServiceError(400, "messages_required") }
            let reply = try await chatEngine(engine)(args.str("system") ?? "", msgs, min(args.int("max_tokens") ?? 600, 4000))
            return (["text": reply.text, "model": reply.model, "usage": ["input_tokens": reply.inputTokens, "output_tokens": reply.outputTokens]],
                    reply.inputTokens + reply.outputTokens)
        case "text.summarize/1":
            guard let text = args.str("text"), !text.isEmpty else { throw ServiceError(400, "text_required") }
            let system = "整理下面的内容，严格输出 JSON：{\"title\": 不超过十二个字, \"summary\": 不超过八十个字, \"todos\": [最多三条待办，每条为字符串]}。不要输出其他内容。"
            let reply = try await chatEngine(engine)(system, [ChatMessage(role: "user", text: String(text.prefix(20000)))], 800)
            var result: JSONObject = ["model": reply.model]
            if let s = reply.text.firstIndex(of: "{"), let e = reply.text.lastIndex(of: "}"),
               let obj = JSON.object(Data(reply.text[s...e].utf8)) {
                result.merge(obj) { a, _ in a }
            } else {
                result["summary"] = reply.text
            }
            return (result, reply.inputTokens + reply.outputTokens)
        case "vision.understand/1":
            let images = files.filter { $0.mime.hasPrefix("image/") }
            guard !images.isEmpty else { throw ServiceError(400, "image_required") }
            let prompt = args.str("prompt") ?? "请描述这张图片，并指出其中的重要信息。"
            let reply = try await chatEngine(engine)("", [ChatMessage(role: "user", text: prompt, images: images.map { ($0.mime, $0.data) })], 800)
            return (["text": reply.text, "model": reply.model], reply.inputTokens + reply.outputTokens)
        case "speech.tts/1":
            guard let text = args.str("text"), !text.isEmpty, text.count <= 2000 else { throw ServiceError(400, "text_required") }
            let pcm: Data
            if engine == "minimax" {
                guard let mm = MiniMax(settings: provider("minimax")) else { throw ServiceError(503, "provider_not_configured", "MiniMax") }
                pcm = try await mm.speak(text, voice: args.str("voice"), speed: args.double("speed") ?? 1.0)
            } else {
                pcm = try await AppleSpeech.speak(text, voice: args.str("voice") ?? provider("apple").str("voice"), rate: args.double("speed") ?? 1.0)
            }
            return (["format": "pcm16k", "audio_ms": pcm.count / 32, "audio_b64": pcm.base64EncodedString(), "engine": engine], text.count)
        case "speech.asr/1":
            guard let file = files.first else { throw ServiceError(400, "audio_required") }
            let pcm = try Audio.pcm16k(fromWAV: file.data)
            let text: String
            if engine == "minimax" {
                guard let mm = MiniMax(settings: provider("minimax")) else { throw ServiceError(503, "provider_not_configured", "MiniMax") }
                text = try await mm.transcribe(wav: Audio.wav(pcm16k: pcm))
            } else if #available(macOS 26.0, *) {
                text = try await AppleTranscriber.transcribe(pcm16k: pcm)
            } else {
                throw ServiceError(503, "engine_unavailable", "本机语音识别需要 macOS 26 或更新版本")
            }
            return (["text": text, "audio_ms": pcm.count / 32, "engine": engine], pcm.count / 32000)
        case "intent.classify":
            guard let text = args.str("text"), !text.isEmpty else { throw ServiceError(400, "text_required") }
            let started = Date()
            var r = try IntentModel.shared.classify(String(text.prefix(500)))
            r["ms"] = (Date().timeIntervalSince(started) * 100000).rounded() / 100
            return (r, 1)
        case "text.embed/1":
            let texts = (args["texts"] as? [String]) ?? (args.str("text").map { [$0] } ?? [])
            guard !texts.isEmpty, texts.count <= 64 else { throw ServiceError(400, "text_required") }
            let vectors = try texts.map { try AppleEmbedding.shared.vector($0).map { Double($0) } }
            return (["vectors": vectors, "dimension": AppleEmbedding.shared.dimension, "model": "apple-nl-sentence-zh"], texts.count)
        case "memory.write/1":
            guard let text = args.str("text"), !text.isEmpty else { throw ServiceError(400, "text_required") }
            let id = try remember(text: text, kind: args.str("kind") ?? "note", source: caller.id, tags: args.str("tags") ?? "")
            return (["id": id], 1)
        case "memory.recall/1":
            guard let q = args.str("query"), !q.isEmpty else { throw ServiceError(400, "query_required") }
            return (["items": try recall(q, limit: min(args.int("limit") ?? 5, 20))], 1)
        case "blob.put/1":
            guard let file = files.first else { throw ServiceError(400, "file_required") }
            return (try putBlob(file, source: caller.id, kind: args.str("kind") ?? "recording"), file.data.count)
        case "blob.get/1":
            guard let cid = args.str("cid") else { throw ServiceError(400, "cid_required") }
            return (try getBlob(cid), 1)
        case "voice.turn/1":
            // Through the hub: the whole turn in one result (speech as mu-law).
            let params = try VoiceParams.parse { args[$0] }
            let clock = VoiceTurns.Clock()
            let input: VoiceTurns.Input
            if let file = files.first {
                let (audio, mulaw) = try Audio.voiceInput(file.data)
                guard audio.count <= (mulaw ? 1 : 2) * 16000 * 120 else { throw ServiceError(413, "audio_too_long") }
                clock.add(audio.count)
                input = .audio(AsyncStream { cont in
                    var offset = 0
                    while offset < audio.count {
                        let n = min(16000, audio.count - offset)
                        cont.yield(audio.subdata(in: offset..<offset + n))
                        offset += n
                    }
                    cont.finish()
                }, mulaw: mulaw)
            } else if let text = params.text, !text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty {
                input = .text(text)
            } else {
                throw ServiceError(400, "audio_or_text_required")
            }
            clock.end()
            let sink = CollectingSink()
            let summary = await voice.run(input, params: params, caller: caller, clock: clock, sink: sink)
            Log.info("voice turn caller=\(caller.kind.rawValue):\(caller.id.prefix(16)) via=hub decision=\(summary.decision) sentences=\(summary.sentences) total_ms=\(summary.ms.total)\(summary.error.map { " error=\($0)" } ?? "")")
            return (["events": sink.events], max(summary.sentences, 1))
        default:
            throw ServiceError(404, "no_such_capability")
        }
    }

    // MARK: memory (local vectors + full text)

    public func remember(text: String, kind: String, source: String, tags: String) throws -> Int {
        let vector = try? AppleEmbedding.shared.vector(text)
        let blob = vector.map { v in v.withUnsafeBufferPointer { Data(buffer: $0) } }
        try store.query("INSERT INTO memory(at, text, kind, source, tags, vector) VALUES(?,?,?,?,?,?)",
                        [Date().timeIntervalSince1970, text, kind, source, tags, blob])
        return store.lastInsertID
    }

    /// Hybrid recall: cosine similarity of on-device sentence vectors, plus
    /// the share of the query's character bigrams found in the note. Sentence
    /// vectors of short Chinese notes are close to one another; the literal
    /// overlap separates "评审会是哪天" from a note about a birthday.
    public func recall(_ query: String, limit: Int) throws -> [JSONObject] {
        let q = try AppleEmbedding.shared.vector(query)
        let grams = Self.bigrams(query)
        var scored: [(Int, Double, Double, [String: Any])] = []
        for row in try store.query("SELECT id, at, text, kind, source, vector FROM memory ORDER BY id DESC LIMIT 5000") {
            guard let id = row["id"] as? Int, let text = row["text"] as? String else { continue }
            var sim = 0.0
            if let data = row["vector"] as? Data, data.count == q.count * 4 {
                sim = Double(data.withUnsafeBytes { raw -> Float in
                    let v = raw.bindMemory(to: Float.self)
                    var s: Float = 0
                    for i in 0..<q.count { s += v[i] * q[i] }
                    return s
                })
            }
            let overlap = grams.isEmpty ? 0 : Double(grams.intersection(Self.bigrams(text)).count) / Double(grams.count)
            scored.append((id, sim + 0.35 * overlap, overlap, row))
        }
        return scored.sorted { $0.1 > $1.1 }.prefix(limit).map { id, score, overlap, r in
            ["id": id, "text": r["text"] ?? "", "kind": r["kind"] ?? "", "at": r["at"] ?? 0,
             "score": (score * 1000).rounded() / 1000, "overlap": (overlap * 100).rounded() / 100]
        }
    }

    static func bigrams(_ text: String) -> Set<String> {
        let chars = Array(text.lowercased().filter { !$0.isWhitespace && !$0.isPunctuation })
        guard chars.count > 1 else { return Set(chars.map(String.init)) }
        return Set((0..<chars.count - 1).map { String(chars[$0...$0 + 1]) })
    }

    // MARK: recordings (content-addressed files)

    public func putBlob(_ file: InputFile, source: String, kind: String) throws -> JSONObject {
        let cid = "sha256-" + SHA256.hash(data: file.data).map { String(format: "%02x", $0) }.joined()
        let url = Paths.blobs.appendingPathComponent(cid)
        if !FileManager.default.fileExists(atPath: url.path) {
            try file.data.write(to: url, options: [.atomic])
        }
        try store.query("INSERT OR IGNORE INTO blobs(cid, at, name, mime, size, source, kind) VALUES(?,?,?,?,?,?,?)",
                        [cid, Date().timeIntervalSince1970, file.name, file.mime, file.data.count, source, kind])
        return ["cid": cid, "size": file.data.count]
    }

    public func getBlob(_ cid: String) throws -> JSONObject {
        guard cid.hasPrefix("sha256-"), cid.count == 71,
              let row = try store.query("SELECT name, mime, size FROM blobs WHERE cid = ?", [cid]).first else {
            throw ServiceError(404, "no_such_blob")
        }
        let data = try Data(contentsOf: Paths.blobs.appendingPathComponent(cid))
        guard data.count <= 700_000 else { throw ServiceError(413, "blob_too_large_for_answer") }
        return ["cid": cid, "name": row["name"] ?? "", "mime": row["mime"] ?? "", "size": row["size"] ?? 0,
                "data_b64": data.base64EncodedString()]
    }

    // MARK: forwarding to providers on the network

    /// Calls another provider of the capability on ANet through the node.
    public func forward(_ capability: String, args: JSONObject, rotate: Int = 0) async throws -> JSONObject {
        guard let (port, token) = node.a2aEndpoint() else { throw ServiceError(503, "node_not_running") }
        let auth = ["Authorization": "Bearer \(token)", "A2A-Version": "1.0", "Content-Type": "application/json"]
        let own = node.status().aid
        let skill = capability.addingPercentEncoding(withAllowedCharacters: .urlQueryAllowed) ?? capability
        let (status, listing) = try LoopbackHTTP.fetch(port: port, method: "GET", target: "/a2a/v1/agents?skill=\(skill)&limit=12",
                                                       headers: auth, timeout: 15)
        guard status == 200 else { throw ServiceError(502, "directory_unavailable") }
        let agents = (JSON.object(listing)?["agents"] as? [JSONObject] ?? []).filter {
            $0.str("verification") == "VERIFIED" && ($0.str("charge") ?? "free") == "free" && $0.str("aid") != own
        }
        var lastError = ServiceError(502, "no_provider")
        let candidates = Array(agents.prefix(3))
        let order = candidates.isEmpty ? [] : (0..<candidates.count).map { candidates[($0 + rotate) % candidates.count] }
        for agent in order {
            guard let aid = agent.str("aid") else { continue }
            let body: JSONObject = ["jsonrpc": "2.0", "id": 1, "method": "SendMessage", "params": [
                "message": ["role": "ROLE_USER", "messageId": "anetlocal-\(randomHex(8))",
                            "parts": [["data": ["skill": capability, "args": args]]]],
                "configuration": ["historyLength": 0]]]
            let (st, data) = try LoopbackHTTP.fetch(port: port, method: "POST", target: "/a2a/v1/agents/\(aid)/jsonrpc",
                                                    headers: auth, body: JSON.data(body), timeout: 60)
            let task = (JSON.object(data)?.obj("result"))?.obj("task") ?? [:]
            guard st == 200, task.obj("status")?.str("state") == "TASK_STATE_COMPLETED" else {
                lastError = ServiceError(502, "provider_failed", agent.str("name") ?? aid)
                continue
            }
            for artifact in task["artifacts"] as? [JSONObject] ?? [] {
                for part in artifact["parts"] as? [JSONObject] ?? [] {
                    if let d = part.obj("data"), let observed = d.obj("evidence")?.str("observed_state"),
                       var obj = JSON.object(Data(observed.utf8)) {
                        obj["via"] = agent.str("name") ?? aid
                        return obj
                    }
                }
            }
        }
        throw lastError
    }

    // MARK: usage

    /// One service's usage by caller over the last `hours`: calls that ran
    /// (calls; failures among them), calls turned away (refused: not_allowed
    /// or grant_expired; limited: rate_limited), the average time and the
    /// units of the calls that ran, and the time of the caller's last attempt.
    public func usageByCaller(_ key: String, hours: Int) -> JSONObject {
        guard let spec = serviceSpecs.first(where: { $0.key == key }) else { return [:] }
        let since = Date().timeIntervalSince1970 - Double(hours * 3600)
        let caps = spec.capabilities.map { _ in "?" }.joined(separator: ",")
        let ran = "(error IS NULL OR error NOT IN ('not_allowed', 'grant_expired', 'rate_limited'))"
        let rows = (try? store.query("""
            SELECT caller, caller_kind,
                   SUM(CASE WHEN \(ran) THEN 1 ELSE 0 END) AS calls,
                   SUM(CASE WHEN \(ran) AND ok = 0 THEN 1 ELSE 0 END) AS failures,
                   SUM(CASE WHEN error IN ('not_allowed', 'grant_expired') THEN 1 ELSE 0 END) AS refused,
                   SUM(CASE WHEN error = 'rate_limited' THEN 1 ELSE 0 END) AS limited,
                   AVG(CASE WHEN \(ran) THEN ms END) AS avg_ms,
                   SUM(CASE WHEN \(ran) THEN units ELSE 0 END) AS units,
                   MAX(at) AS last_call
            FROM usage WHERE at >= ? AND capability IN (\(caps))
            GROUP BY caller, caller_kind ORDER BY calls DESC, last_call DESC LIMIT 200
            """, [since] + spec.capabilities.map { $0 as Any? })) ?? []
        let cardNames = Dictionary(((try? store.query("SELECT id, name FROM cards")) ?? []).compactMap { r -> (String, String)? in
            guard let id = r["id"] as? String else { return nil }
            return (id, r["name"] as? String ?? "")
        }, uniquingKeysWith: { a, _ in a })
        let now = Date().timeIntervalSince1970
        let grantList = grants(key)
        var totals: [String: Double] = [:]
        var weightedMs = 0.0
        let callers: [JSONObject] = rows.map { r in
            let caller = r["caller"] as? String ?? ""
            let kind = r["caller_kind"] as? String ?? ""
            let calls = r["calls"] as? Int ?? 0
            let avg = (r["avg_ms"] as? Double) ?? Double(r["avg_ms"] as? Int ?? 0)
            for f in ["calls", "failures", "refused", "limited", "units"] { totals[f, default: 0] += Double(r[f] as? Int ?? 0) }
            weightedMs += avg * Double(calls)
            var v: JSONObject = ["caller": caller, "kind": kind, "calls": calls, "failures": r["failures"] as? Int ?? 0,
                                 "refused": r["refused"] as? Int ?? 0, "limited": r["limited"] as? Int ?? 0,
                                 "avgMs": Int(avg.rounded()), "units": r["units"] as? Int ?? 0,
                                 "lastCall": (r["last_call"] as? Double) ?? Double(r["last_call"] as? Int ?? 0)]
            switch kind {
            case "card": v["name"] = cardNames[caller] ?? ""
            case "peer":
                let g = grantList.first { $0.aid == caller }
                v["name"] = g?.label ?? ""
                v["grant"] = g.map { $0.state(at: now) as Any } ?? NSNull()
            default: v["name"] = ""
            }
            return v
        }
        let calls = totals["calls"] ?? 0
        return ["key": key, "hours": hours, "since": since, "callers": callers,
                "totals": ["calls": Int(calls), "failures": Int(totals["failures"] ?? 0), "refused": Int(totals["refused"] ?? 0),
                           "limited": Int(totals["limited"] ?? 0), "units": Int(totals["units"] ?? 0),
                           "avgMs": calls > 0 ? Int((weightedMs / calls).rounded()) : 0]]
    }

    public func usage(hours: Int) -> JSONObject {
        let since = Date().timeIntervalSince1970 - Double(hours * 3600)
        let bucket = hours <= 24 ? 3600.0 : 86400.0
        let rows = (try? store.query("""
            SELECT CAST(at / ? AS INTEGER) AS b, COUNT(*) AS calls, SUM(1 - ok) AS failures, AVG(ms) AS avg_ms
            FROM usage WHERE at >= ? GROUP BY b ORDER BY b
            """, [bucket, since])) ?? []
        var series: [JSONObject] = []
        let first = Int(since / bucket) + 1
        let last = Int(Date().timeIntervalSince1970 / bucket)
        let byBucket = Dictionary(uniqueKeysWithValues: rows.compactMap { r -> (Int, [String: Any])? in
            guard let b = r["b"] as? Int else { return nil }
            return (b, r)
        })
        if first <= last {
            for b in first...last {
                let r = byBucket[b]
                series.append(["t": Double(b) * bucket, "calls": r?["calls"] as? Int ?? 0, "failures": r?["failures"] as? Int ?? 0])
            }
        }
        let byCap = (try? store.query("""
            SELECT capability, COUNT(*) AS calls, SUM(1 - ok) AS failures, AVG(ms) AS avg_ms, MAX(ms) AS max_ms,
                   SUM(bytes_in) AS bytes_in, SUM(bytes_out) AS bytes_out, SUM(units) AS units
            FROM usage WHERE at >= ? GROUP BY capability ORDER BY calls DESC
            """, [since])) ?? []
        let byCaller = (try? store.query("""
            SELECT caller, caller_kind, COUNT(*) AS calls, SUM(1 - ok) AS failures, MAX(at) AS last
            FROM usage WHERE at >= ? GROUP BY caller, caller_kind ORDER BY calls DESC LIMIT 50
            """, [since])) ?? []
        let totals = (try? store.query("""
            SELECT COUNT(*) AS calls, SUM(1 - ok) AS failures, AVG(ms) AS avg_ms FROM usage WHERE at >= ?
            """, [since]))?.first ?? [:]
        let recent = (try? store.query("""
            SELECT at, capability, caller, caller_kind, engine, ms, ok, error FROM usage ORDER BY id DESC LIMIT 30
            """)) ?? []
        return ["hours": hours, "series": series, "byCapability": byCap, "byCaller": byCaller, "recent": recent,
                "totals": ["calls": totals["calls"] as? Int ?? 0, "failures": totals["failures"] as? Int ?? 0,
                           "avgMs": Int((totals["avg_ms"] as? Double) ?? 0)]]
    }
}
