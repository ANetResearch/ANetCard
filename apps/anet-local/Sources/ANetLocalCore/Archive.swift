import Foundation

/// Copies of the messages a card sends and receives (POST /v2/archive), kept
/// on this Mac for display and long-term storage. Voice is stored as a
/// mu-law WAV file in the content-addressed store.
///
/// Body: one line of JSON (the header), a line feed, then the audio bytes if
/// any. Posting the same id again updates the message (state, text, audio).
public final class Archive {
    static let kinds: Set<String> = ["text", "voice", "quick", "task", "answer"]
    static let states: Set<String> = ["sent", "delivered", "read", "failed", "received"]
    static let maxAudioSeconds = 300

    let store: Store
    let services: Services
    let states: CardStates

    init(store: Store, services: Services, states: CardStates) {
        self.store = store
        self.services = services
        self.states = states
    }

    // MARK: from the card

    public func post(card: String, body: Data) throws -> JSONObject {
        let nl = body.firstIndex(of: 10)
        let headText = nl.map { body[body.startIndex..<$0] } ?? body
        let audio = nl.map { Data(body[body.index(after: $0)...]) } ?? Data()
        guard let h = JSON.object(Data(headText)) else { throw ServiceError(400, "bad_header", "the first line must be a JSON object") }
        guard let id = h.str("id"), (1...64).contains(id.count),
              id.allSatisfy({ $0.isASCII && ($0.isLetter || $0.isNumber || "._:-".contains($0)) }) else { throw ServiceError(400, "bad_id") }
        let existing = try store.query("SELECT kind, audio, text FROM messages WHERE card = ? AND id = ?", [card, id]).first
        let now = Date().timeIntervalSince1970

        // A known message: an update (state, text, audio).
        if let existing {
            var sets: [String] = []
            var args: [Any?] = []
            if let st = h.str("state") {
                guard Self.states.contains(st) else { throw ServiceError(400, "bad_state") }
                sets.append("state = ?"); args.append(st)
            }
            if let t = h.str("text"), !t.isEmpty {
                guard t.count <= 4000 else { throw ServiceError(400, "bad_text") }
                sets.append("text = ?"); args.append(t)
                sets.append("text_source = 'card'")
            }
            if let n = h.str("peer_name") { sets.append("peer_name = ?"); args.append(String(n.prefix(32))) }
            var cid: String?
            if !audio.isEmpty {
                let (c, ms) = try storeAudio(card: card, id: id, h: h, audio: audio)
                cid = c
                sets.append("audio = ?"); args.append(c)
                sets.append("audio_ms = ?"); args.append(ms)
            }
            if !sets.isEmpty {
                args.append(contentsOf: [card, id])
                try store.query("UPDATE messages SET \(sets.joined(separator: ", ")) WHERE card = ? AND id = ?", args)
            }
            if cid != nil, existing["kind"] as? String == "voice", (h.str("text") ?? "").isEmpty,
               (existing["text"] as? String ?? "").isEmpty { transcribeLater(card: card, id: id) }
            let kept = cid ?? (existing["audio"] as? String ?? "")
            return ["ok": true, "id": id, "stored": "updated", "audio": kept.isEmpty ? NSNull() : kept]
        }

        guard let dir = h.str("dir"), dir == "in" || dir == "out" else { throw ServiceError(400, "bad_dir") }
        guard let kind = h.str("kind"), Self.kinds.contains(kind) else { throw ServiceError(400, "bad_kind") }
        guard let peer = h.str("peer"), (1...128).contains(peer.count) else { throw ServiceError(400, "bad_peer") }
        let text = h.str("text") ?? ""
        guard text.count <= 4000 else { throw ServiceError(400, "bad_text") }
        let state = h.str("state") ?? (dir == "out" ? "sent" : "received")
        guard Self.states.contains(state) else { throw ServiceError(400, "bad_state") }
        let at = h.double("at").flatMap { $0 > 1_600_000_000 ? $0 : nil } ?? now
        let replyTo = String((h.str("reply_to") ?? "").prefix(64))
        var extra: JSONObject = [:]
        if kind == "task" {
            guard let t = h.obj("task") else { throw ServiceError(400, "bad_task") }
            extra["task"] = ["title": String((t.str("title") ?? "").prefix(64)), "detail": String((t.str("detail") ?? "").prefix(500)),
                             "options": ((t["options"] as? [String]) ?? []).prefix(8).map { String($0.prefix(32)) },
                             "due": (t.int("due") ?? 0) > 0 ? t.int("due")! as Any : NSNull()]
        }
        if kind == "answer" {
            guard let a = h.obj("answer") else { throw ServiceError(400, "bad_answer") }
            extra["answer"] = ["answer": String((a.str("answer") ?? "").prefix(500)), "choice": a.int("choice").map { $0 as Any } ?? NSNull()]
        }
        var cid = ""
        var ms = 0
        if !audio.isEmpty { (cid, ms) = try storeAudio(card: card, id: id, h: h, audio: audio) }
        try store.query("""
            INSERT INTO messages(card, id, dir, peer, peer_name, kind, text, text_source, at, state, reply_to, audio, audio_ms, extra, received)
            VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)
            """, [card, id, dir, peer, String((h.str("peer_name") ?? "").prefix(32)), kind, text, text.isEmpty ? "" : "card", at, state,
                  replyTo, cid, ms, JSON.string(extra), now])
        if kind == "voice", text.isEmpty, !cid.isEmpty { transcribeLater(card: card, id: id) }
        return ["ok": true, "id": id, "stored": "new", "audio": cid.isEmpty ? NSNull() : cid]
    }

    /// The audio as a mu-law (or PCM) WAV file in the content-addressed store.
    private func storeAudio(card: String, id: String, h: JSONObject, audio: Data) throws -> (String, Int) {
        let voice = h.obj("voice") ?? [:]
        let fmt = voice.str("fmt") ?? "mulaw"
        guard voice.int("rate") ?? 16000 == 16000, fmt == "mulaw" || fmt == "pcm16" else {
            throw ServiceError(400, "bad_audio", "16 kHz mulaw or pcm16")
        }
        let ms = fmt == "mulaw" ? audio.count / 16 : audio.count / 32
        guard ms <= Self.maxAudioSeconds * 1000 else { throw ServiceError(413, "audio_too_long") }
        let wav = fmt == "mulaw" ? Audio.wav(mulaw: audio) : Audio.wav(pcm16k: audio)
        let r = try services.putBlob(InputFile(name: "\(id).wav", mime: "audio/wav", data: wav), source: card, kind: "message-voice")
        return (r.str("cid") ?? "", ms)
    }

    /// A voice message without text: transcribed on this Mac, when speech
    /// recognition is on.
    private func transcribeLater(card: String, id: String) {
        guard services.scope(of: "asr") != .off else { return }
        Task.detached { [self] in
            guard let row = try? store.query("SELECT audio FROM messages WHERE card = ? AND id = ?", [card, id]).first,
                  let cid = row["audio"] as? String, !cid.isEmpty,
                  let wav = try? Data(contentsOf: Paths.blobs.appendingPathComponent(cid)) else { return }
            do {
                let r = try await services.call("speech.asr/1", args: [:], files: [InputFile(name: "\(id).wav", mime: "audio/wav", data: wav)],
                                                caller: Caller(id: card, kind: .card))
                let text = r.str("text") ?? ""
                if !text.isEmpty {
                    _ = try? store.query("UPDATE messages SET text = ?, text_source = 'asr' WHERE card = ? AND id = ? AND text = ''",
                                         [text, card, id])
                    onChange?()
                }
            } catch {
                Log.info("archive: transcription of a voice message failed: \(error)")
            }
        }
    }

    public var onChange: (() -> Void)?

    // MARK: for the UI

    func cardNames() -> [String: String] {
        Dictionary(((try? store.query("SELECT id, name FROM cards")) ?? []).compactMap { r -> (String, String)? in
            guard let id = r["id"] as? String else { return nil }
            return (id, r["name"] as? String ?? "")
        }, uniquingKeysWith: { a, _ in a })
    }

    func contactName(card: String, aid: String) -> String {
        states.summary(card).contacts.first { $0.str("aid") == aid }?.str("name") ?? ""
    }

    func message(_ r: [String: Any]) -> JSONObject {
        let extra = JSON.object(Data((r["extra"] as? String ?? "{}").utf8)) ?? [:]
        var m: JSONObject = ["card": r["card"] ?? "", "id": r["id"] ?? "", "dir": r["dir"] ?? "", "peer": r["peer"] ?? "",
                             "peerName": r["peer_name"] ?? "", "kind": r["kind"] ?? "", "text": r["text"] ?? "",
                             "textSource": r["text_source"] ?? "", "at": r["at"] ?? 0, "state": r["state"] ?? "",
                             "replyTo": r["reply_to"] ?? "", "audio": !((r["audio"] as? String) ?? "").isEmpty,
                             "audioMs": r["audio_ms"] ?? 0]
        if let t = extra.obj("task") { m["task"] = t }
        if let a = extra.obj("answer") { m["answer"] = a }
        return m
    }

    func peerName(card: String, peer: String) -> String {
        let named = (try? store.query("""
            SELECT peer_name FROM messages WHERE card = ? AND peer = ? AND peer_name != '' ORDER BY at DESC LIMIT 1
            """, [card, peer]))?.first?["peer_name"] as? String
        return named ?? contactName(card: card, aid: peer)
    }

    public func conversations() -> [JSONObject] {
        let names = cardNames()
        let groups = (try? store.query("""
            SELECT card, peer, COUNT(*) AS n, SUM(CASE WHEN kind = 'voice' THEN 1 ELSE 0 END) AS v, MAX(at) AS last
            FROM messages GROUP BY card, peer ORDER BY last DESC LIMIT 200
            """)) ?? []
        return groups.compactMap { g in
            guard let card = g["card"] as? String, let peer = g["peer"] as? String,
                  let last = try? store.query("SELECT * FROM messages WHERE card = ? AND peer = ? ORDER BY at DESC, received DESC LIMIT 1",
                                              [card, peer]).first else { return nil }
            var m = message(last)
            let name = peerName(card: card, peer: peer)
            m["peerName"] = name
            return ["card": card, "cardName": names[card] ?? "", "peer": peer, "peerName": name,
                    "count": g["n"] ?? 0, "voice": g["v"] ?? 0, "last": m]
        }
    }

    public func thread(card: String, peer: String) -> JSONObject {
        let rows = (try? store.query("""
            SELECT * FROM (SELECT * FROM messages WHERE card = ? AND peer = ? ORDER BY at DESC LIMIT 500) ORDER BY at, received
            """, [card, peer])) ?? []
        let name = peerName(card: card, peer: peer)
        return ["card": card, "peer": peer, "peerName": name, "messages": rows.map { r -> JSONObject in
            var m = message(r)
            if (m["peerName"] as? String ?? "").isEmpty { m["peerName"] = name }
            return m
        }]
    }

    /// A voice message for playback: PCM16 WAV.
    public func audio(card: String, id: String) throws -> JSONObject {
        guard let row = try store.query("SELECT audio, audio_ms FROM messages WHERE card = ? AND id = ?", [card, id]).first,
              let cid = row["audio"] as? String, !cid.isEmpty else { throw ServiceError(404, "no_audio") }
        let wav = try Data(contentsOf: Paths.blobs.appendingPathComponent(cid))
        let pcm = try Audio.pcm16k(fromWAV: wav)
        return ["mime": "audio/wav", "data_b64": Audio.wav(pcm16k: pcm).base64EncodedString(), "ms": pcm.count / 32]
    }

    /// task.request items, with their answers.
    public func tasks() -> [JSONObject] {
        let names = cardNames()
        let rows = (try? store.query("SELECT * FROM messages WHERE kind = 'task' ORDER BY at DESC LIMIT 300")) ?? []
        return rows.map { r in
            let card = r["card"] as? String ?? ""
            let id = r["id"] as? String ?? ""
            let peer = r["peer"] as? String ?? ""
            let extra = JSON.object(Data((r["extra"] as? String ?? "{}").utf8)) ?? [:]
            let t = extra.obj("task") ?? [:]
            var answer: Any = NSNull()
            if let a = (try? store.query("""
                SELECT dir, at, extra, text FROM messages WHERE card = ? AND kind = 'answer' AND reply_to = ? ORDER BY at DESC LIMIT 1
                """, [card, id]))?.first {
                let ax = (JSON.object(Data((a["extra"] as? String ?? "{}").utf8)) ?? [:]).obj("answer") ?? [:]
                let text = ax.str("answer").flatMap { $0.isEmpty ? nil : $0 } ?? (a["text"] as? String ?? "")
                answer = ["text": text, "choice": ax["choice"] ?? NSNull(), "at": a["at"] ?? 0, "dir": a["dir"] ?? ""]
            }
            let stored = r["peer_name"] as? String ?? ""
            return ["card": card, "cardName": names[card] ?? "", "id": id, "dir": r["dir"] ?? "", "peer": peer,
                    "peerName": stored.isEmpty ? peerName(card: card, peer: peer) : stored,
                    "title": t["title"] ?? "", "detail": t["detail"] ?? "", "options": t["options"] ?? [String](),
                    "due": t["due"] ?? NSNull(), "at": r["at"] ?? 0, "state": r["state"] ?? "", "answer": answer]
        }
    }
}
