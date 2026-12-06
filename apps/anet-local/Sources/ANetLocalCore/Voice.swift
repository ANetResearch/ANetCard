import Foundation

// voice.turn/1: one voice turn on this Mac. Speech recognition, the routing
// decision, the answer (streamed and cut into sentences as it is written),
// and optionally the speech of each sentence, with the engines the user
// chose for speech.asr/1, llm.chat/1 and speech.tts/1. The routing prompt
// and its parsing are those of the card (firmware/main/voice.cc), so moving
// the decision from the card to the Mac does not change it.

/// The inputs of one turn besides the audio or text.
public struct VoiceParams {
    public var mode = "talk"          // talk | listen | conversation
    public var readout = false
    public var session = ""
    public var tz = TimeZone.current  // the card's offset
    public var now = Date()           // the card's clock
    public var text: String?          // text input (POST /v2/text/turn)

    public init() {}

    /// From query parameters or a JSON body; unknown values are refused.
    public static func parse(_ value: (String) -> Any?) throws -> VoiceParams {
        var p = VoiceParams()
        func string(_ k: String) -> String? {
            switch value(k) {
            case let s as String: return s
            case let n as NSNumber: return n.stringValue
            default: return nil
            }
        }
        if let m = string("mode"), !m.isEmpty {
            guard ["talk", "listen", "conversation"].contains(m) else { throw ServiceError(400, "bad_mode") }
            p.mode = m
        }
        if let r = string("readout"), !r.isEmpty {
            guard r == "0" || r == "1" || r == "true" || r == "false" else { throw ServiceError(400, "bad_readout") }
            p.readout = r == "1" || r == "true"
        }
        if let s = string("session") { p.session = String(s.prefix(64)) }
        if let tz = string("tz"), !tz.isEmpty {
            guard let zone = Self.zone(tz) else { throw ServiceError(400, "bad_tz") }
            p.tz = zone
        }
        if let n = string("now"), let t = Double(n), t > 1_600_000_000 { p.now = Date(timeIntervalSince1970: t) }
        if let t = string("text") { p.text = t }
        return p
    }

    /// "+08:00", "+0800", "-05:30".
    static func zone(_ text: String) -> TimeZone? {
        let t = text.trimmingCharacters(in: .whitespaces)
        guard let first = t.first, first == "+" || first == "-" else { return nil }
        let digits = t.dropFirst().replacingOccurrences(of: ":", with: "")
        guard digits.count == 4, let hh = Int(digits.prefix(2)), let mm = Int(digits.suffix(2)), hh <= 14, mm < 60 else { return nil }
        return TimeZone(secondsFromGMT: (first == "-" ? -1 : 1) * (hh * 3600 + mm * 60))
    }
}

/// Where the events of a turn go: framed chunks on the LAN, or one list
/// for a call through the hub.
public protocol VoiceSink: AnyObject {
    func send(_ event: JSONObject)
    /// One sentence's speech: 16 kHz mono int16 PCM, whole.
    func sendAudio(_ index: Int, pcm: Data)
    /// The receiver has gone; the turn stops.
    var gone: Bool { get }
}

/// The card's routing prompt and parsing, ported from firmware/main/voice.cc
/// (kRouterPrompt, Route, Field, ParseDue, FormatNow, AddTodo).
public enum VoiceRouter {
    public static func prompt(now: String, listen: Bool, modeText: String) -> String {
        "你是 ANet Card 的语音助手。ANet Card 是一张随身携带的语音卡片：用户对着卡片说话，你的回答由卡片上的小喇叭播放，"
            + "屏幕只能显示一两行字。现在是 \(now)。\n"
            + "判断用户最后一句话的意图，严格按以下格式输出，不要输出任何其他内容：\n"
            + "第一行只写一个词：conversation、todo、capture 或 ignore。\n"
            + "conversation：用户在向你提问或与你交谈。从第二行起直接写回答：口语化、简洁，一般一到两句，最多三句；"
            + "不要使用列表、标题、Markdown、表情或括号注释。不知道的事情如实说明。\n"
            + "todo：用户要你记下一件事，或在某个时间提醒他。第二行写 TITLE: 不超过十二个字的标题；"
            + "第三行写 DETAIL: 一句话说明；第四行写 DUE: 提醒时间，格式 YYYY-MM-DD HH:MM，没有明确时间写 -；"
            + "第五行写 SAY: 一句简短的口头确认，包含时间。\n"
            + "capture：用户不是在对你说话，而是在口述笔记、开会、讲课或与别人交谈，应当安静记录。\(listen ? "" : "当前模式下不要输出 capture。")\n"
            + "ignore：噪声、残句或无法理解的内容。\n"
            + "当前模式：\(modeText)。"
    }

    public static func modeText(_ mode: String) -> String {
        switch mode {
        case "talk": return "talk（用户按住按键对你说话）"
        case "listen": return "listen（用户轻触后开始说话，尚不确定是否在对你说话）"
        default: return "conversation（上一轮回答之后的追问）"
        }
    }

    /// "2026-12-06 周日 14:05" in the card's time zone.
    public static func formatNow(_ date: Date, tz: TimeZone) -> String {
        var cal = Calendar(identifier: .gregorian)
        cal.timeZone = tz
        let c = cal.dateComponents([.year, .month, .day, .hour, .minute, .weekday], from: date)
        let days = ["周日", "周一", "周二", "周三", "周四", "周五", "周六"]
        return String(format: "%04d-%02d-%02d %@ %02d:%02d", c.year ?? 0, c.month ?? 0, c.day ?? 0,
                      days[((c.weekday ?? 1) - 1) % 7], c.hour ?? 0, c.minute ?? 0)
    }

    static func isSpace(_ b: UInt8) -> Bool { b == 32 || (9...13).contains(b) }

    /// The decision word: the first whitespace-delimited word, at most 15
    /// bytes, lower-cased (sscanf "%15s" and tolower). complete is false
    /// while more text could still change it.
    public static func decision(_ answer: String, final: Bool) -> (word: String, end: Int, complete: Bool)? {
        let bytes = Array(answer.utf8)
        var i = 0
        while i < bytes.count && isSpace(bytes[i]) { i += 1 }
        guard i < bytes.count else { return final ? ("", bytes.count, true) : nil }
        var j = i
        while j < bytes.count && !isSpace(bytes[j]) && j - i < 15 { j += 1 }
        let complete = final || j < bytes.count
        guard complete else { return nil }
        let word = String(decoding: bytes[i..<j].map { (65...90).contains($0) ? $0 + 32 : $0 }, as: UTF8.self)
        return (word, j, true)
    }

    /// The body after the decision word (spaces, new lines and colons skipped).
    public static func body(_ answer: String, after end: Int) -> String {
        let bytes = Array(answer.utf8)
        var i = min(end, bytes.count)
        while i < bytes.count && (bytes[i] == 32 || bytes[i] == 10 || bytes[i] == 58) { i += 1 }
        return String(decoding: bytes[i...], as: UTF8.self)
    }

    /// The value after "NAME:" (or the full-width colon) at the start of a
    /// line, case-insensitive; at most size - 1 bytes. nil when absent.
    public static func field(_ text: String, _ name: String, size: Int) -> String? {
        let bytes = Array(text.utf8)
        let key = Array(name.lowercased().utf8)
        let fullColon = Array("：".utf8)
        var line = 0
        while line < bytes.count {
            while line < bytes.count && (bytes[line] == 32 || bytes[line] == 10) { line += 1 }
            if line + key.count <= bytes.count,
               bytes[line..<line + key.count].map({ (65...90).contains($0) ? $0 + 32 : $0 }) == key {
                var p = line + key.count
                var ok = true
                if p < bytes.count && bytes[p] == 58 { p += 1 }
                else if p + 3 <= bytes.count && Array(bytes[p..<p + 3]) == fullColon { p += 3 }
                else { ok = false }
                if ok {
                    while p < bytes.count && bytes[p] == 32 { p += 1 }
                    var end = p
                    while end < bytes.count && bytes[end] != 10 { end += 1 }
                    return truncate(String(decoding: bytes[p..<end], as: UTF8.self), bytes: size - 1)
                }
            }
            guard let nl = bytes[line...].firstIndex(of: 10) else { break }
            line = nl
        }
        return nil
    }

    /// At most n UTF-8 bytes, cut on a character boundary.
    public static func truncate(_ s: String, bytes n: Int) -> String {
        guard s.utf8.count > n else { return s }
        var out = ""
        for ch in s {
            if out.utf8.count + String(ch).utf8.count > n { break }
            out.append(ch)
        }
        return out
    }

    /// "YYYY-MM-DD HH:MM" in the card's zone, as Unix seconds; 0 when the
    /// text does not have that form (sscanf "%d-%d-%d %d:%d", then mktime).
    public static func parseDue(_ text: String, tz: TimeZone) -> Int {
        var s = Substring(text)
        func int() -> Int? {
            s = s.drop { $0 == " " || $0 == "\t" || $0 == "\n" }
            var digits = ""
            if let f = s.first, f == "-" || f == "+" { digits.append(f); s = s.dropFirst() }
            while let f = s.first, f.isASCII, f.isNumber { digits.append(f); s = s.dropFirst() }
            return Int(digits)
        }
        func lit(_ c: Character) -> Bool {
            guard s.first == c else { return false }
            s = s.dropFirst()
            return true
        }
        guard let y = int(), lit("-"), let mo = int(), lit("-"), let d = int(), let h = int(), lit(":"), let mi = int() else { return 0 }
        var cal = Calendar(identifier: .gregorian)
        cal.timeZone = tz
        guard let date = cal.date(from: DateComponents(year: y, month: mo, day: d, hour: h, minute: mi)) else { return 0 }
        let t = Int(date.timeIntervalSince1970)
        return t > 0 ? t : 0
    }
}

/// Cuts a streamed answer into sentences: after 。！？；!?; or a new line,
/// with closing quotes and brackets kept; a piece with fewer than four
/// letters or digits is joined to what follows; a run of 64 characters
/// without an end is cut after its last comma. A sentence end is taken only
/// once the next character has arrived (or at the end of the answer).
public struct SentenceSplitter {
    static let ends: Set<Character> = ["。", "！", "？", "；", "!", "?", ";", "\n"]
    static let closers: Set<Character> = ["”", "’", "\"", "'", "）", ")", "」", "』", "】", "》"]
    static let commas: Set<Character> = ["，", ",", "、", "：", ":"]
    public var minContent = 4
    public var softLimit = 64
    private var buf: [Character] = []

    public init() {}

    static func content(_ s: ArraySlice<Character>) -> Int { s.reduce(0) { $0 + ($1.isLetter || $1.isNumber ? 1 : 0) } }

    static func clean(_ s: ArraySlice<Character>) -> String {
        String(s).replacingOccurrences(of: "\n", with: " ").trimmingCharacters(in: .whitespacesAndNewlines)
    }

    public mutating func push(_ text: String) -> [String] {
        buf.append(contentsOf: text)
        return extract(final: false)
    }

    public mutating func flush() -> [String] { extract(final: true) }

    private mutating func extract(final: Bool) -> [String] {
        var out: [String] = []
        var start = 0
        var i = 0
        while i < buf.count {
            guard Self.ends.contains(buf[i]) else { i += 1; continue }
            var j = i + 1
            while j < buf.count && (Self.closers.contains(buf[j]) || (Self.ends.contains(buf[j]) && buf[j] != "\n")) { j += 1 }
            if j == buf.count && !final { break }
            if Self.content(buf[start..<j]) >= minContent {
                let s = Self.clean(buf[start..<j])
                if !s.isEmpty { out.append(s) }
                start = j
            }
            i = j
        }
        if !final && buf.count - start >= softLimit {
            var k = buf.count - 1
            while k > start && !Self.commas.contains(buf[k]) { k -= 1 }
            if k > start && Self.content(buf[start...k]) >= 8 {
                let s = Self.clean(buf[start...k])
                if !s.isEmpty { out.append(s) }
                start = k + 1
            }
        }
        if final {
            let s = Self.clean(buf[start...])
            if !s.isEmpty { out.append(s) }
            start = buf.count
        }
        buf.removeFirst(start)
        return out
    }
}

/// The routing answer as it streams in: when the decision word is complete,
/// a conversation's body goes to the sentence splitter at once; other
/// decisions wait for the whole answer.
public struct RouteStream {
    public enum Decision: String { case conversation, todo, capture, ignore }
    public let listen: Bool
    public private(set) var answer = ""
    public private(set) var word: String?
    private var wordEnd = 0
    private var streaming = false     // the reply is being passed on as it arrives
    private var fromStart = false     // the reply is the whole answer (no decision line)
    private var passed = 0            // UTF-8 bytes of the reply already passed on
    private var skipping = true       // still skipping the separators before the body

    public init(listen: Bool) { self.listen = listen }

    /// The decision as the card acts on it.
    public var decision: Decision? {
        guard let word else { return nil }
        switch word {
        case "todo": return .todo
        case "capture": return listen ? .capture : .ignore
        case "ignore": return .ignore
        default: return .conversation
        }
    }

    /// Adds text; returns reply text that can go to the splitter now.
    public mutating func push(_ t: String) -> String {
        answer += t
        if word == nil, let d = VoiceRouter.decision(answer, final: false) {
            word = d.word
            wordEnd = d.end
            if d.word == "conversation" { streaming = true; passed = d.end }
            else if decision == .conversation { streaming = true; fromStart = true; passed = 0; skipping = false }
        }
        return streaming ? take() : ""
    }

    /// The end of the answer: the rest of the reply.
    public mutating func finish() -> String {
        if word == nil, let d = VoiceRouter.decision(answer, final: true) {
            word = d.word
            wordEnd = d.end
            if d.word == "conversation" { streaming = true; passed = d.end }
            else if decision == .conversation { streaming = true; fromStart = true; passed = 0; skipping = false }
        }
        return streaming ? take() : ""
    }

    private mutating func take() -> String {
        let bytes = Array(answer.utf8)
        var i = passed
        if skipping && !fromStart {
            while i < bytes.count && (bytes[i] == 32 || bytes[i] == 10 || bytes[i] == 58) { i += 1 }
            if i < bytes.count { skipping = false }
        }
        // Pass whole characters only: stop before an incomplete UTF-8 sequence.
        var end = bytes.count
        var back = end - 1
        while back >= i && back >= 0 && bytes[back] & 0xC0 == 0x80 { back -= 1 }
        if back >= i && back >= 0 {
            let lead = bytes[back]
            let need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1
            if end - back < need { end = back }
        }
        guard end > i else { passed = i; return "" }
        passed = end
        return String(decoding: bytes[i..<end], as: UTF8.self)
    }

    /// The text after the decision word (for todo fields and the reply).
    public var body: String { VoiceRouter.body(answer, after: wordEnd) }

    /// The reply as the card shows it: the body after "conversation", else the whole answer.
    public var reply: String { word == "conversation" ? body : answer }
}

/// Runs voice turns and keeps each caller's conversation (six turns,
/// dropped after five minutes or when the card's session changes).
public final class VoiceTurns {
    struct History {
        var session: String
        var turns: [(user: Bool, text: String)] = []
        var at = Date()
    }

    public enum Input {
        case text(String)
        /// 16 kHz mono audio pieces as they arrive: G.711 mu-law, or int16 PCM.
        case audio(AsyncStream<Data>, mulaw: Bool)
    }

    /// When the input ended (set by the reader of a streamed body).
    public final class Clock {
        private let lock = NSLock()
        private var ended: Date?
        private var count = 0
        private var broken = false
        public init(ended: Date? = nil) { self.ended = ended }
        public func end(_ at: Date = Date()) { lock.lock(); if ended == nil { ended = at }; lock.unlock() }
        public var inputEnded: Date { lock.lock(); defer { lock.unlock() }; return ended ?? Date() }
        /// Audio bytes received.
        public func add(_ n: Int) { lock.lock(); count += n; lock.unlock() }
        public var bytes: Int { lock.lock(); defer { lock.unlock() }; return count }
        /// The input broke off (the card went away while sending).
        public var failed: Bool {
            get { lock.lock(); defer { lock.unlock() }; return broken }
            set { lock.lock(); broken = newValue; lock.unlock() }
        }
    }

    /// A counter shared with concurrently running tasks.
    final class Tally {
        private let lock = NSLock()
        private var value = 0
        func add(_ n: Int) { lock.lock(); value += n; lock.unlock() }
        var total: Int { lock.lock(); defer { lock.unlock() }; return value }
    }

    public struct Summary {
        public var ok = false
        public var decision = ""
        public var sentences = 0
        public var asrEngine = ""
        public var chatEngine = ""
        public var ms: (asr: Int?, first: Int?, total: Int) = (nil, nil, 0)
        public var audioMs = 0
        public var error: String?
    }

    static let historyTTL: TimeInterval = 300
    static let historyTurns = 6
    static let maxTokens = 400

    unowned let services: Services
    private var histories: [String: History] = [:]
    private let lock = NSLock()
    /// The name and AID this Mac reports as the source of answers.
    public var source: () -> (name: String, aid: String) = { (Host.current().localizedName ?? "Mac", "") }

    init(services: Services) { self.services = services }

    func history(for key: String, session: String) -> [(user: Bool, text: String)] {
        lock.lock(); defer { lock.unlock() }
        guard var h = histories[key] else { return [] }
        if h.session != session || Date().timeIntervalSince(h.at) > Self.historyTTL {
            h.turns = []
            h.session = session
            histories[key] = h
        }
        return h.turns
    }

    func remember(_ key: String, session: String, user: Bool, text: String) {
        lock.lock(); defer { lock.unlock() }
        var h = histories[key] ?? History(session: session)
        if h.session != session { h = History(session: session) }
        if h.turns.count == Self.historyTurns { h.turns.removeFirst() }
        h.turns.append((user, VoiceRouter.truncate(text, bytes: 255)))
        h.at = Date()
        histories[key] = h
        // Forget conversations nobody continued.
        histories = histories.filter { Date().timeIntervalSince($0.value.at) < Self.historyTTL * 2 }
    }

    static let messages: [String: String] = [
        "service_off": "这台 Mac 未启用语音对话所需的服务",
        "asr_failed": "识别失败",
        "chat_failed": "语音服务暂时不可用",
        "bad_audio": "音频格式不受支持",
        "audio_too_long": "录音过长",
    ]

    func fail(_ sink: VoiceSink, _ code: String, _ summary: inout Summary) {
        summary.error = code
        sink.send(["t": "error", "code": code, "message": Self.messages[code] ?? "语音服务暂时不可用"])
    }

    /// One turn. Events go to the sink in order; returns what happened.
    public func run(_ input: Input, params: VoiceParams, caller: Caller, clock: Clock, sink: VoiceSink) async -> Summary {
        var summary = Summary()
        let key = "\(caller.kind.rawValue):\(caller.id)"
        func since(_ d: Date = Date()) -> Int { max(0, Int(d.timeIntervalSince(clock.inputEnded) * 1000)) }

        // The services this turn uses must be on.
        var needed = ["chat"]
        if case .audio = input { needed.append("asr") }
        if needed.contains(where: { services.scope(of: $0) == .off }) {
            if case let .audio(stream, _) = input { for await _ in stream {} }
            fail(sink, "service_off", &summary)
            summary.ms.total = since()
            return summary
        }

        // 1. Recognition (started while the audio still arrives, when the engine can).
        let transcript: String
        switch input {
        case let .text(t):
            transcript = t.trimmingCharacters(in: .whitespacesAndNewlines)
        case let .audio(stream, mulaw):
            let engine = services.settings("asr").str("engine") ?? "apple"
            summary.asrEngine = engine
            let started = Date()
            do {
                transcript = try await services.transcribeStream(stream, mulaw: mulaw, engine: engine)
                let bytesIn = clock.bytes
                services.record("speech.asr/1", caller: caller, engine: engine, started: started, ok: true, bytesIn: bytesIn,
                                bytesOut: transcript.utf8.count, units: bytesIn / (mulaw ? 16000 : 32000), error: nil)
            } catch {
                let code = (error as? ServiceError)?.code ?? "engine_failed"
                services.record("speech.asr/1", caller: caller, engine: engine, started: started, ok: false, bytesIn: clock.bytes,
                                bytesOut: 0, units: 0, error: code)
                if clock.failed || sink.gone { summary.error = "input_failed"; return summary }
                Log.info("voice: recognition failed: \(error)")
                fail(sink, code == "audio_too_long" ? code : "asr_failed", &summary)
                summary.ms.total = since()
                return summary
            }
            if clock.failed || sink.gone { summary.error = "input_failed"; return summary }
            summary.ms.asr = since()
            sink.send(["t": "asr", "text": transcript])
        }

        // Nothing heard: the card treats it like noise.
        if transcript.isEmpty {
            summary.decision = "ignore"
            sink.send(["t": "route", "decision": "ignore"])
            return finish(sink, &summary, since())
        }

        // 2. Routing and the answer, streamed.
        let listen = params.mode == "listen"
        let system = VoiceRouter.prompt(now: VoiceRouter.formatNow(params.now, tz: params.tz), listen: listen,
                                        modeText: VoiceRouter.modeText(params.mode))
        var turns = history(for: key, session: params.session).map { ChatMessage(role: $0.user ? "user" : "assistant", text: $0.text) }
        turns.append(ChatMessage(role: "user", text: transcript))
        let chatEngine = services.settings("chat").str("engine") ?? "minimax"
        summary.chatEngine = chatEngine

        // Speech for each sentence, in order, as soon as it is written.
        let ttsEngine = services.settings("tts").str("engine") ?? "apple"
        let speak = params.readout && services.scope(of: "tts") != .off
        let (speechQueue, speechInput) = AsyncStream<(Int, String)>.makeStream()
        let audioMs = Tally()
        let speaker = Task {
            for await (i, text) in speechQueue {
                if sink.gone { continue }
                let started = Date()
                do {
                    let pcm = try await services.synthesize(text, engine: ttsEngine)
                    services.record("speech.tts/1", caller: caller, engine: ttsEngine, started: started, ok: true,
                                    bytesIn: text.utf8.count, bytesOut: pcm.count, units: text.count, error: nil)
                    audioMs.add(pcm.count / 32)
                    sink.sendAudio(i, pcm: pcm)
                } catch {
                    let code = (error as? ServiceError)?.code ?? "engine_failed"
                    services.record("speech.tts/1", caller: caller, engine: ttsEngine, started: started, ok: false,
                                    bytesIn: text.utf8.count, bytesOut: 0, units: 0, error: code)
                    Log.info("voice: speech for sentence \(i) failed: \(error)")
                }
            }
        }
        var index = 0
        func emit(_ sentences: [String]) {
            for s in sentences {
                if summary.ms.first == nil { summary.ms.first = since() }
                sink.send(["t": "sentence", "i": index, "text": s])
                if speak { speechInput.yield((index, s)) }
                index += 1
            }
        }

        var route = RouteStream(listen: listen)
        var splitter = SentenceSplitter()
        var routeSent = false
        func sendRoute() {
            guard !routeSent, let d = route.decision else { return }
            routeSent = true
            summary.decision = d.rawValue
            sink.send(["t": "route", "decision": d.rawValue])
        }
        let chatStarted = Date()
        var reply: ChatReply?
        var chatError: Error?
        do {
            reply = try await services.chatStream(engine: chatEngine, system: system, messages: turns, maxTokens: Self.maxTokens) { delta in
                if sink.gone { withUnsafeCurrentTask { $0?.cancel() }; return }
                let text = route.push(delta)
                sendRoute()
                if !text.isEmpty { emit(splitter.push(text)) }
            }
        } catch {
            chatError = error
        }
        let chatOK = chatError == nil && !route.answer.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
        services.record("llm.chat/1", caller: caller, engine: chatEngine, started: chatStarted, ok: chatOK,
                        bytesIn: system.utf8.count + turns.reduce(0) { $0 + $1.text.utf8.count }, bytesOut: route.answer.utf8.count,
                        units: (reply?.inputTokens ?? 0) + (reply?.outputTokens ?? 0),
                        error: chatOK ? nil : ((chatError as? ServiceError)?.code ?? (chatError == nil ? "empty_answer" : "engine_failed")))
        if sink.gone { speechInput.finish(); speaker.cancel(); summary.error = "gone"; return summary }
        guard chatOK else {
            if let chatError { Log.info("voice: chat failed: \(chatError)") }
            speechInput.finish()
            await speaker.value
            fail(sink, "chat_failed", &summary)
            summary.ms.total = since()
            return summary
        }
        let rest = route.finish()
        sendRoute()
        switch route.decision ?? .conversation {
        case .conversation:
            if !rest.isEmpty { emit(splitter.push(rest)) }
            emit(splitter.flush())
            let text = route.reply.trimmingCharacters(in: .whitespacesAndNewlines)
            remember(key, session: params.session, user: true, text: transcript)
            remember(key, session: params.session, user: false, text: text)
        case .todo:
            let body = route.body
            let title = VoiceRouter.field(body, "TITLE", size: 72) ?? ""
            let detail = VoiceRouter.field(body, "DETAIL", size: 160) ?? ""
            let dueText = VoiceRouter.field(body, "DUE", size: 40) ?? ""
            var say = VoiceRouter.field(body, "SAY", size: 200) ?? ""
            if say.isEmpty { say = "好的，记下了。" }
            let due = VoiceRouter.parseDue(dueText, tz: params.tz)
            let now = Int(params.now.timeIntervalSince1970)
            sink.send(["t": "todo", "title": title.isEmpty ? "待办" : title,
                       "detail": detail.isEmpty ? VoiceRouter.truncate(transcript, bytes: 159) : detail,
                       "due": due > now ? due as Any : NSNull(), "say": say])
            emit([say])
            remember(key, session: params.session, user: true, text: transcript)
            remember(key, session: params.session, user: false, text: say)
        case .capture, .ignore:
            break
        }
        speechInput.finish()
        await speaker.value
        summary.sentences = index
        summary.audioMs = audioMs.total
        return finish(sink, &summary, since())
    }

    private func finish(_ sink: VoiceSink, _ summary: inout Summary, _ total: Int) -> Summary {
        summary.ok = true
        summary.ms.total = total
        let src = source()
        sink.send(["t": "done", "source": ["kind": "local", "name": src.name, "aid": src.aid],
                   "ms": ["asr": summary.ms.asr.map { $0 as Any } ?? NSNull(), "first": summary.ms.first.map { $0 as Any } ?? NSNull(),
                          "total": total]])
        return summary
    }
}

/// The events of a turn collected into one result (calls through the hub):
/// speech as mu-law, base64, in the audio event itself.
final class CollectingSink: VoiceSink {
    private let lock = NSLock()
    private(set) var events: [JSONObject] = []
    var gone: Bool { false }

    func send(_ event: JSONObject) { lock.lock(); events.append(event); lock.unlock() }

    func sendAudio(_ index: Int, pcm: Data) {
        let e: JSONObject = ["t": "audio", "i": index, "rate": 16000, "fmt": "mulaw", "ms": pcm.count / 32,
                             "b64": Audio.muLawEncode(pcm).base64EncodedString()]
        lock.lock(); events.append(e); lock.unlock()
    }
}
