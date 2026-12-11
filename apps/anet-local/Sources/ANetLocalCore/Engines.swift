import AVFoundation
import Foundation
import NaturalLanguage
import Speech

// MARK: - Model providers (cloud or local servers)

/// A chat message; content is text, optionally with images (vision).
public struct ChatMessage {
    public var role: String
    public var text: String
    public var images: [(mime: String, data: Data)] = []
    public init(role: String, text: String, images: [(mime: String, data: Data)] = []) {
        self.role = role
        self.text = text
        self.images = images
    }
}

public struct ChatReply {
    public var text: String
    public var inputTokens: Int
    public var outputTokens: Int
    public var model: String
}

enum HTTPS {
    static let session: URLSession = {
        let c = URLSessionConfiguration.ephemeral
        c.timeoutIntervalForRequest = 120
        c.timeoutIntervalForResource = 300
        return URLSession(configuration: c)
    }()

    static func post(_ url: String, headers: [String: String], body: Data, type: String = "application/json") async throws -> (Int, Data) {
        guard let u = URL(string: url) else { throw ServiceError(500, "bad_provider_url", url) }
        var req = URLRequest(url: u)
        req.httpMethod = "POST"
        req.httpBody = body
        req.setValue(type, forHTTPHeaderField: "Content-Type")
        for (k, v) in headers { req.setValue(v, forHTTPHeaderField: k) }
        let (data, resp) = try await session.data(for: req)
        return ((resp as? HTTPURLResponse)?.statusCode ?? 0, data)
    }

    /// Posts and reads a server-sent event stream: onData gets the payload
    /// of each "data:" line as it arrives. A status other than 200 throws
    /// with the body's error message.
    static func streamEvents(_ url: String, headers: [String: String], body: Data, onData: (String) throws -> Bool) async throws {
        guard let u = URL(string: url) else { throw ServiceError(500, "bad_provider_url", url) }
        var req = URLRequest(url: u)
        req.httpMethod = "POST"
        req.httpBody = body
        req.setValue("application/json", forHTTPHeaderField: "Content-Type")
        req.setValue("text/event-stream", forHTTPHeaderField: "Accept")
        for (k, v) in headers { req.setValue(v, forHTTPHeaderField: k) }
        let (bytes, resp) = try await session.bytes(for: req)
        let status = (resp as? HTTPURLResponse)?.statusCode ?? 0
        guard status == 200 else {
            var data = Data()
            for try await b in bytes { data.append(b); if data.count > 65536 { break } }
            let obj = JSON.object(data) ?? [:]
            let message = obj.obj("error")?.str("message") ?? obj.obj("base_resp")?.str("status_msg") ?? "status \(status)"
            throw ServiceError(502, "provider_failed", message)
        }
        for try await line in bytes.lines {
            guard line.hasPrefix("data:") else { continue }
            let payload = line.dropFirst(5).trimmingCharacters(in: .whitespaces)
            if try !onData(payload) { break }
        }
    }
}

/// A chat model that can stream its answer.
public typealias ChatStream = (_ system: String, _ messages: [ChatMessage], _ maxTokens: Int,
                               _ onText: @escaping (String) -> Void) async throws -> ChatReply

/// MiniMax (api.minimax.cn): chat through its Anthropic-compatible interface,
/// speech synthesis (t2a_v2) and speech recognition.
public struct MiniMax {
    public static let base = "https://api.minimax.cn"
    public var key: String
    public var chatModel = "MiniMax-M3.1-Flash"
    public var speechModel = "speech-2.8-turbo"
    public var voice = "female-tianmei"
    public var effort = "low"

    public init?(settings: JSONObject) {
        guard let key = Secrets.get("provider.minimax.key"), !key.isEmpty else { return nil }
        self.key = key
        if let m = settings.str("chatModel"), !m.isEmpty { chatModel = m }
        if let v = settings.str("voice"), !v.isEmpty { voice = v }
        if let e = settings.str("effort"), ["low", "medium", "high"].contains(e) { effort = e }
    }

    public func chat(system: String, messages: [ChatMessage], maxTokens: Int) async throws -> ChatReply {
        let msgs: [JSONObject] = messages.map { m in
            if m.images.isEmpty { return ["role": m.role, "content": m.text] }
            var blocks: [JSONObject] = m.images.map {
                ["type": "image", "source": ["type": "base64", "media_type": $0.mime, "data": $0.data.base64EncodedString()]]
            }
            blocks.append(["type": "text", "text": m.text])
            return ["role": m.role, "content": blocks]
        }
        // The model reasons before it answers; low effort and a floor on the
        // budget keep a short request from ending before any text.
        var body: JSONObject = ["model": chatModel, "max_tokens": max(maxTokens, 256), "messages": msgs,
                                "output_config": ["effort": effort]]
        if !system.isEmpty { body["system"] = system }
        let (status, data) = try await HTTPS.post("\(Self.base)/anthropic/v1/messages",
                                                 headers: ["Authorization": "Bearer \(key)", "anthropic-version": "2023-06-01"],
                                                 body: JSON.data(body))
        let obj = JSON.object(data) ?? [:]
        guard status == 200 else {
            throw ServiceError(502, "provider_failed", (obj.obj("error")?.str("message")) ?? "minimax status \(status)")
        }
        let text = (obj["content"] as? [JSONObject] ?? []).compactMap { $0.str("type") == "text" ? $0.str("text") : nil }.joined()
        if text.isEmpty, obj.str("stop_reason") == "max_tokens" {
            throw ServiceError(502, "budget_exhausted", "the model used the whole token budget before answering")
        }
        let usage = obj.obj("usage") ?? [:]
        return ChatReply(text: text, inputTokens: usage.int("input_tokens") ?? 0, outputTokens: usage.int("output_tokens") ?? 0,
                         model: chatModel)
    }

    /// The same request as chat, answered as a stream: onText receives the
    /// answer's text as it is written (reasoning is not passed on).
    public func chatStream(system: String, messages: [ChatMessage], maxTokens: Int,
                           onText: @escaping (String) -> Void) async throws -> ChatReply {
        var body: JSONObject = ["model": chatModel, "max_tokens": max(maxTokens, 256), "stream": true,
                                "messages": messages.map { ["role": $0.role, "content": $0.text] },
                                "output_config": ["effort": effort]]
        if !system.isEmpty { body["system"] = system }
        var text = ""
        var inTokens = 0, outTokens = 0
        var stop = ""
        try await HTTPS.streamEvents("\(Self.base)/anthropic/v1/messages",
                                     headers: ["Authorization": "Bearer \(key)", "anthropic-version": "2023-06-01"],
                                     body: JSON.data(body)) { payload in
            guard let ev = JSON.object(Data(payload.utf8)) else { return true }
            switch ev.str("type") ?? "" {
            case "content_block_delta":
                if let d = ev.obj("delta"), d.str("type") == "text_delta", let t = d.str("text"), !t.isEmpty {
                    text += t
                    onText(t)
                }
            case "message_start":
                inTokens = ev.obj("message")?.obj("usage")?.int("input_tokens") ?? inTokens
            case "message_delta":
                outTokens = ev.obj("usage")?.int("output_tokens") ?? outTokens
                stop = ev.obj("delta")?.str("stop_reason") ?? stop
            case "message_stop":
                return false
            case "error":
                throw ServiceError(502, "provider_failed", ev.obj("error")?.str("message") ?? "stream error")
            default: break
            }
            return true
        }
        if text.isEmpty, stop == "max_tokens" {
            throw ServiceError(502, "budget_exhausted", "the model used the whole token budget before answering")
        }
        return ChatReply(text: text, inputTokens: inTokens, outputTokens: outTokens, model: chatModel)
    }

    /// Recognition while the audio is still arriving: the upload starts at
    /// once and each piece of G.711 mu-law (16 kHz mono) is sent as it comes
    /// (the WAV header declares an unbounded size, which the service accepts).
    public func transcribeStreaming(mulaw: AsyncStream<Data>) async throws -> String {
        let boundary = "anetlocal\(randomHex(8))"
        var input: InputStream?
        var output: OutputStream?
        Stream.getBoundStreams(withBufferSize: 65536, inputStream: &input, outputStream: &output)
        guard let input, let output else { throw ServiceError(500, "stream_failed") }
        var head = Data("--\(boundary)\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\nasr-1.0\r\n".utf8)
        head.append(Data("--\(boundary)\r\nContent-Disposition: form-data; name=\"file\"; filename=\"u.wav\"\r\nContent-Type: audio/wav\r\n\r\n".utf8))
        head.append(Audio.wavHeader(format: 7, bits: 8, dataSize: 0xFFFF_FFFF))
        let tail = Data("\r\n--\(boundary)--\r\n".utf8)
        // The writer blocks while the upload buffer is full: it runs on its
        // own thread, fed from the audio stream.
        let feed = BlockingFeed()
        output.open()
        Thread.detachNewThread {
            func put(_ d: Data) -> Bool {
                d.withUnsafeBytes { raw -> Bool in
                    var offset = 0
                    while offset < d.count {
                        let n = output.write(raw.baseAddress!.assumingMemoryBound(to: UInt8.self).advanced(by: offset), maxLength: d.count - offset)
                        if n <= 0 { return false }
                        offset += n
                    }
                    return true
                }
            }
            var ok = put(head)
            while ok, let piece = feed.take() { ok = put(piece) }
            if ok { _ = put(tail) }
            output.close()
        }
        let pump = Task {
            for await piece in mulaw { feed.put(piece) }
            feed.finish()
        }
        defer { pump.cancel(); feed.finish() }
        var req = URLRequest(url: URL(string: "\(Self.base)/v1/speech_to_text")!)
        req.httpMethod = "POST"
        req.httpBodyStream = input
        req.setValue("multipart/form-data; boundary=\(boundary)", forHTTPHeaderField: "Content-Type")
        req.setValue("Bearer \(key)", forHTTPHeaderField: "Authorization")
        let (data, resp) = try await HTTPS.session.data(for: req)
        let status = (resp as? HTTPURLResponse)?.statusCode ?? 0
        let obj = JSON.object(data) ?? [:]
        guard status == 200, let text = obj.str("text") else {
            throw ServiceError(502, "provider_failed", "minimax asr status \(status)")
        }
        return text
    }

    /// 16 kHz mono PCM (little-endian int16).
    public func speak(_ text: String, voice: String? = nil, speed: Double = 1.0) async throws -> Data {
        let body: JSONObject = ["model": speechModel, "text": text, "stream": false,
                                "voice_setting": ["voice_id": voice ?? self.voice, "speed": speed, "vol": 1.0, "pitch": 0],
                                "audio_setting": ["sample_rate": 16000, "format": "pcm", "channel": 1],
                                "language_boost": "auto"]
        let (status, data) = try await HTTPS.post("\(Self.base)/v1/t2a_v2", headers: ["Authorization": "Bearer \(key)"],
                                                 body: JSON.data(body))
        let obj = JSON.object(data) ?? [:]
        let code = obj.obj("base_resp")?.int("status_code") ?? -1
        guard status == 200, code == 0, let hex = obj.obj("data")?.str("audio"), let pcm = Data(hex: hex) else {
            throw ServiceError(502, "provider_failed", obj.obj("base_resp")?.str("status_msg") ?? "minimax tts status \(status)")
        }
        return pcm
    }

    public func transcribe(wav: Data) async throws -> String {
        let boundary = "anetlocal\(randomHex(8))"
        var body = Data()
        body.append(Data("--\(boundary)\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\nasr-1.0\r\n".utf8))
        body.append(Data("--\(boundary)\r\nContent-Disposition: form-data; name=\"file\"; filename=\"a.wav\"\r\nContent-Type: audio/wav\r\n\r\n".utf8))
        body.append(wav)
        body.append(Data("\r\n--\(boundary)--\r\n".utf8))
        let (status, data) = try await HTTPS.post("\(Self.base)/v1/speech_to_text", headers: ["Authorization": "Bearer \(key)"],
                                                 body: body, type: "multipart/form-data; boundary=\(boundary)")
        let obj = JSON.object(data) ?? [:]
        guard status == 200, let text = obj.str("text") else {
            throw ServiceError(502, "provider_failed", "minimax asr status \(status)")
        }
        return text
    }
}

/// Any server with the OpenAI chat completions interface: a cloud provider,
/// or a local model server such as Ollama or LM Studio.
public struct OpenAICompatible {
    public var baseURL: String
    public var key: String?
    public var model: String

    public init?(settings: JSONObject) {
        guard let base = settings.str("baseURL"), !base.isEmpty, let model = settings.str("model"), !model.isEmpty else { return nil }
        baseURL = base.hasSuffix("/") ? String(base.dropLast()) : base
        self.model = model
        key = Secrets.get("provider.openai.key")
    }

    /// A local server (the bundled MLX server): card turns need the answer
    /// without a reasoning pass, so thinking is switched off in the chat
    /// template. Cloud endpoints reject unknown parameters and never get it.
    var isLoopback: Bool {
        guard let host = URL(string: baseURL)?.host else { return false }
        return host == "127.0.0.1" || host == "localhost" || host == "::1"
    }

    public func chat(system: String, messages: [ChatMessage], maxTokens: Int) async throws -> ChatReply {
        var msgs: [JSONObject] = system.isEmpty ? [] : [["role": "system", "content": system]]
        for m in messages {
            if m.images.isEmpty {
                msgs.append(["role": m.role, "content": m.text])
            } else {
                var parts: [JSONObject] = [["type": "text", "text": m.text]]
                for img in m.images {
                    parts.append(["type": "image_url", "image_url": ["url": "data:\(img.mime);base64,\(img.data.base64EncodedString())"]])
                }
                msgs.append(["role": m.role, "content": parts])
            }
        }
        var headers: [String: String] = [:]
        if let key, !key.isEmpty { headers["Authorization"] = "Bearer \(key)" }
        var body: JSONObject = ["model": model, "messages": msgs, "max_tokens": maxTokens]
        if isLoopback { body["chat_template_kwargs"] = ["enable_thinking": false] }
        let (status, data) = try await HTTPS.post("\(baseURL)/chat/completions", headers: headers, body: JSON.data(body))
        let obj = JSON.object(data) ?? [:]
        guard status == 200, let choice = (obj["choices"] as? [JSONObject])?.first,
              let text = choice.obj("message")?.str("content") else {
            throw ServiceError(502, "provider_failed", obj.obj("error")?.str("message") ?? "status \(status)")
        }
        let usage = obj.obj("usage") ?? [:]
        // Reasoning models put their reasoning in <think> blocks; the caller gets the answer.
        let answer = text.replacingOccurrences(of: "<think>[\\s\\S]*?</think>", with: "", options: .regularExpression)
            .trimmingCharacters(in: .whitespacesAndNewlines)
        return ChatReply(text: answer, inputTokens: usage.int("prompt_tokens") ?? 0, outputTokens: usage.int("completion_tokens") ?? 0,
                         model: obj.str("model").map { ($0 as NSString).lastPathComponent } ?? model)
    }

    /// The same request as chat, streamed. A leading <think> block (reasoning
    /// models) is held back; the caller receives only the answer.
    public func chatStream(system: String, messages: [ChatMessage], maxTokens: Int,
                           onText: @escaping (String) -> Void) async throws -> ChatReply {
        var msgs: [JSONObject] = system.isEmpty ? [] : [["role": "system", "content": system]]
        for m in messages { msgs.append(["role": m.role, "content": m.text]) }
        var headers: [String: String] = [:]
        if let key, !key.isEmpty { headers["Authorization"] = "Bearer \(key)" }
        var answer = ""       // what onText received
        var pending = ""      // text before it is clear whether a think block opens the answer
        var inAnswer = false
        var usage: JSONObject = [:]
        var modelName = model
        func pass(_ t: String) {
            let out = answer.isEmpty ? String(t.drop { $0.isWhitespace }) : t
            guard !out.isEmpty else { return }
            answer += out
            onText(out)
        }
        var body: JSONObject = ["model": model, "messages": msgs, "max_tokens": maxTokens, "stream": true,
                                "stream_options": ["include_usage": true]]
        if isLoopback { body["chat_template_kwargs"] = ["enable_thinking": false] }
        try await HTTPS.streamEvents("\(baseURL)/chat/completions", headers: headers, body: JSON.data(body)) { payload in
            if payload == "[DONE]" { return false }
            guard let ev = JSON.object(Data(payload.utf8)) else { return true }
            if let u = ev.obj("usage") { usage = u }
            if let m = ev.str("model") { modelName = (m as NSString).lastPathComponent }
            guard let delta = (ev["choices"] as? [JSONObject])?.first?.obj("delta"), let t = delta.str("content"), !t.isEmpty else { return true }
            if inAnswer { pass(t); return true }
            pending += t
            let lead = String(pending.drop { $0.isWhitespace })
            if lead.hasPrefix("<think>") {
                guard let close = pending.range(of: "</think>") else { return true }
                inAnswer = true
                pass(String(pending[close.upperBound...]))
            } else if lead.count < 7 && "<think>".hasPrefix(lead) {
                return true   // may still become "<think>"
            } else {
                inAnswer = true
                pass(pending)
            }
            return true
        }
        if !inAnswer {
            // The stream ended inside a think block or before any answer.
            pass(pending.replacingOccurrences(of: "<think>[\\s\\S]*?(</think>|$)", with: "", options: .regularExpression))
        }
        let raw = answer.trimmingCharacters(in: .whitespacesAndNewlines)
        return ChatReply(text: raw, inputTokens: usage.int("prompt_tokens") ?? 0, outputTokens: usage.int("completion_tokens") ?? 0,
                         model: modelName)
    }

    /// Model servers on this Mac that answer on their usual ports.
    public static func discoverLocal() async -> [JSONObject] {
        var found: [JSONObject] = []
        for (name, base) in [("Ollama", "http://127.0.0.1:11434/v1"), ("LM Studio", "http://127.0.0.1:1234/v1")] {
            guard let url = URL(string: "\(base)/models") else { continue }
            var req = URLRequest(url: url)
            req.timeoutInterval = 1.5
            if let (data, resp) = try? await HTTPS.session.data(for: req), (resp as? HTTPURLResponse)?.statusCode == 200 {
                let models = ((JSON.object(data) ?? [:])["data"] as? [JSONObject] ?? []).compactMap { $0.str("id") }
                found.append(["name": name, "baseURL": base, "models": models])
            }
        }
        return found
    }
}

// MARK: - On-device engines (Apple frameworks)

/// Sentence embeddings from the NaturalLanguage framework (on device).
public final class AppleEmbedding {
    public static let shared = AppleEmbedding()
    private var model: NLEmbedding?
    private let lock = NSLock()
    public private(set) var loaded = false

    public var dimension: Int { model?.dimension ?? 0 }

    public func load() throws {
        lock.lock(); defer { lock.unlock() }
        if model != nil { return }
        guard let m = NLEmbedding.sentenceEmbedding(for: .simplifiedChinese) else {
            throw ServiceError(503, "engine_unavailable", "no Chinese sentence embedding on this Mac")
        }
        model = m
        loaded = true
    }

    public func unload() {
        lock.lock(); defer { lock.unlock() }
        model = nil
        loaded = false
    }

    public func vector(_ text: String) throws -> [Float] {
        try load()
        lock.lock(); defer { lock.unlock() }
        guard let v = model?.vector(for: text) else { throw ServiceError(422, "embedding_failed") }
        var out = v.map { Float($0) }
        let norm = sqrt(out.reduce(0) { $0 + $1 * $1 })
        if norm > 0 { out = out.map { $0 / norm } }
        return out
    }
}

/// Speech synthesis with the system voices (on device): 16 kHz mono PCM.
public final class AppleSpeech {
    public static func voices() -> [JSONObject] {
        AVSpeechSynthesisVoice.speechVoices().filter { $0.language.hasPrefix("zh") || $0.language.hasPrefix("en") }
            .map { ["id": $0.identifier, "name": $0.name, "language": $0.language, "quality": $0.quality.rawValue] }
    }

    public static func speak(_ text: String, voice: String?, rate: Double) async throws -> Data {
        let synth = AVSpeechSynthesizer()
        let utterance = AVSpeechUtterance(string: text)
        if let voice, let v = AVSpeechSynthesisVoice(identifier: voice) { utterance.voice = v }
        else { utterance.voice = AVSpeechSynthesisVoice(language: "zh-CN") }
        utterance.rate = Float(max(0.3, min(0.7, 0.5 * rate)))
        let target = AVAudioFormat(commonFormat: .pcmFormatInt16, sampleRate: 16000, channels: 1, interleaved: true)!
        return try await withCheckedThrowingContinuation { cont in
            var pcm = Data()
            var converter: AVAudioConverter?
            var finished = false
            synth.write(utterance) { buffer in
                guard let buf = buffer as? AVAudioPCMBuffer else { return }
                if buf.frameLength == 0 {
                    if !finished { finished = true; _ = synth; cont.resume(returning: pcm) }
                    return
                }
                if converter == nil { converter = AVAudioConverter(from: buf.format, to: target) }
                guard let converter else { return }
                let ratio = target.sampleRate / buf.format.sampleRate
                guard let out = AVAudioPCMBuffer(pcmFormat: target, frameCapacity: AVAudioFrameCount(Double(buf.frameLength) * ratio) + 64) else { return }
                var supplied = false
                var error: NSError?
                converter.convert(to: out, error: &error) { _, status in
                    if supplied { status.pointee = .noDataNow; return nil }
                    supplied = true
                    status.pointee = .haveData
                    return buf
                }
                if let ch = out.int16ChannelData {
                    pcm.append(Data(bytes: ch[0], count: Int(out.frameLength) * 2))
                }
            }
        }
    }
}

/// Speech recognition with the on-device transcriber (macOS 26 and later).
@available(macOS 26.0, *)
public enum AppleTranscriber {
    public static func available() async -> Bool {
        let installed = await SpeechTranscriber.installedLocales
        return installed.contains { $0.identifier(.bcp47) == "zh-CN" }
    }

    /// Downloads the on-device speech model for the locale when it is missing.
    public static func install(locale: String = "zh-CN") async throws {
        let transcriber = SpeechTranscriber(locale: Locale(identifier: locale), preset: .transcription)
        if let request = try await AssetInventory.assetInstallationRequest(supporting: [transcriber]) {
            try await request.downloadAndInstall()
        }
    }

    /// pcm: 16 kHz mono int16.
    public static func transcribe(pcm16k: Data, locale: String = "zh-CN") async throws -> String {
        let url = FileManager.default.temporaryDirectory.appendingPathComponent("anetlocal-\(randomHex(6)).wav")
        try Audio.wav(pcm16k: pcm16k).write(to: url)
        defer { try? FileManager.default.removeItem(at: url) }
        let file = try AVAudioFile(forReading: url)
        let transcriber = SpeechTranscriber(locale: Locale(identifier: locale), preset: .transcription)
        let analyzer = SpeechAnalyzer(modules: [transcriber])
        let collect = Task { () -> String in
            var text = ""
            for try await result in transcriber.results where result.isFinal {
                text += String(result.text.characters)
            }
            return text
        }
        if let last = try await analyzer.analyzeSequence(from: file) {
            try await analyzer.finalizeAndFinish(through: last)
        } else {
            await analyzer.cancelAndFinishNow()
        }
        return try await collect.value
    }
}

/// Recognition that runs while the audio arrives: pieces of 16 kHz mono
/// int16 PCM are analysed as they come; the final text is ready shortly
/// after the input ends.
@available(macOS 26.0, *)
public enum AppleStreamingTranscriber {
    public static func transcribe(pcm16k pieces: AsyncStream<Data>, locale: String = "zh-CN") async throws -> String {
        let transcriber = SpeechTranscriber(locale: Locale(identifier: locale), preset: .transcription)
        let analyzer = SpeechAnalyzer(modules: [transcriber])
        let source = AVAudioFormat(commonFormat: .pcmFormatInt16, sampleRate: 16000, channels: 1, interleaved: true)!
        let target = await SpeechAnalyzer.bestAvailableAudioFormat(compatibleWith: [transcriber], considering: source) ?? source
        let converter = target == source ? nil : AVAudioConverter(from: source, to: target)
        let (inputs, builder) = AsyncStream<AnalyzerInput>.makeStream()
        let collect = Task { () -> String in
            var text = ""
            for try await result in transcriber.results where result.isFinal {
                text += String(result.text.characters)
            }
            return text
        }
        do {
            try await analyzer.start(inputSequence: inputs)
            for await piece in pieces {
                let frames = AVAudioFrameCount(piece.count / 2)
                guard frames > 0, let buf = AVAudioPCMBuffer(pcmFormat: source, frameCapacity: frames) else { continue }
                buf.frameLength = frames
                piece.withUnsafeBytes { raw in
                    if let dst = buf.int16ChannelData?[0], let src = raw.baseAddress {
                        memcpy(dst, src, Int(frames) * 2)
                    }
                }
                guard let converter else { builder.yield(AnalyzerInput(buffer: buf)); continue }
                let ratio = target.sampleRate / source.sampleRate
                guard let out = AVAudioPCMBuffer(pcmFormat: target, frameCapacity: AVAudioFrameCount(Double(frames) * ratio) + 64) else { continue }
                var supplied = false
                var error: NSError?
                converter.convert(to: out, error: &error) { _, status in
                    if supplied { status.pointee = .noDataNow; return nil }
                    supplied = true
                    status.pointee = .haveData
                    return buf
                }
                if out.frameLength > 0 { builder.yield(AnalyzerInput(buffer: out)) }
            }
            builder.finish()
            try await analyzer.finalizeAndFinishThroughEndOfInput()
        } catch {
            builder.finish()
            await analyzer.cancelAndFinishNow()
            collect.cancel()
            throw error
        }
        return try await collect.value
    }
}

/// A queue of data pieces between an async producer and a thread that may
/// block (bound-stream writers).
final class BlockingFeed {
    private var items: [Data] = []
    private var done = false
    private let cond = NSCondition()

    func put(_ d: Data) {
        cond.lock(); items.append(d); cond.signal(); cond.unlock()
    }

    func finish() {
        cond.lock(); done = true; cond.broadcast(); cond.unlock()
    }

    /// The next piece, or nil once finished and empty.
    func take() -> Data? {
        cond.lock(); defer { cond.unlock() }
        while items.isEmpty && !done { cond.wait() }
        return items.isEmpty ? nil : items.removeFirst()
    }
}

// MARK: - Audio helpers

public enum Audio {
    /// Reads a WAV file (PCM 16-bit or G.711 mu-law, any channel count at
    /// 16 kHz) into 16 kHz mono int16 samples. The card's recordings declare
    /// unbounded sizes; the data then runs to the end of the file.
    public static func pcm16k(fromWAV data: Data) throws -> Data {
        guard data.count >= 44, data.prefix(4) == Data("RIFF".utf8) else { throw ServiceError(415, "unsupported_audio") }
        var offset = 12
        var format = 0, channels = 1, rate = 16000, bits = 16
        var pcm: Data?
        while offset + 8 <= data.count {
            let id = String(decoding: data[offset..<offset + 4], as: UTF8.self)
            let size = Int(data.u32(offset + 4))
            let start = offset + 8
            if id == "fmt " {
                format = Int(data.u16(start))
                channels = Int(data.u16(start + 2))
                rate = Int(data.u32(start + 4))
                bits = Int(data.u16(start + 14))
            } else if id == "data" {
                let end = size == 0xFFFF_FFFF || start + size > data.count ? data.count : start + size
                pcm = data.subdata(in: start..<end)
                break
            }
            offset = start + size + (size & 1)
        }
        guard var samples = pcm else { throw ServiceError(415, "unsupported_audio", "no data chunk") }
        if format == 7 && bits == 8 { samples = muLaw(samples) }
        else if !(format == 1 && bits == 16) { throw ServiceError(415, "unsupported_audio", "format \(format)/\(bits)") }
        if channels > 1 {
            var mono = Data(capacity: samples.count / channels)
            samples.withUnsafeBytes { raw in
                let s = raw.bindMemory(to: Int16.self)
                var i = 0
                while i + channels <= s.count {
                    var v = s[i]
                    mono.append(Data(bytes: &v, count: 2))
                    i += channels
                }
            }
            samples = mono
        }
        guard rate == 16000 else { throw ServiceError(415, "unsupported_audio", "sample rate \(rate)") }
        return samples
    }

    public static func muLaw(_ input: Data) -> Data {
        var out = Data(capacity: input.count * 2)
        for byte in input {
            let u = ~byte
            let sign = u & 0x80
            let exponent = Int((u >> 4) & 0x07)
            let mantissa = Int(u & 0x0F)
            var sample = ((mantissa << 3) + 0x84) << exponent
            sample -= 0x84
            var v = Int16(clamping: sign != 0 ? -sample : sample)
            out.append(Data(bytes: &v, count: 2))
        }
        return out
    }

    /// The audio of a voice turn: a WAV file (PCM16 or mu-law, 16 kHz) as
    /// int16 PCM, or raw G.711 mu-law bytes as they are. Returns the data
    /// and whether it is mu-law.
    public static func voiceInput(_ data: Data) throws -> (Data, Bool) {
        if data.count >= 12, data.prefix(4) == Data("RIFF".utf8) { return (try pcm16k(fromWAV: data), false) }
        return (data, true)
    }

    /// G.711 mu-law encoding of int16 samples (the inverse of muLaw).
    public static func muLawEncode(_ pcm: Data) -> Data {
        var out = Data(count: pcm.count / 2)
        pcm.withUnsafeBytes { raw in
            let s = raw.bindMemory(to: Int16.self)
            out.withUnsafeMutableBytes { o in
                for i in 0..<s.count { o[i] = muLawByte(s[i]) }
            }
        }
        return out
    }

    static func muLawByte(_ sample: Int16) -> UInt8 {
        let bias = 0x84, clip = 32635
        var v = Int(sample)
        let sign: Int = v < 0 ? 0x80 : 0
        if v < 0 { v = -v }
        v = min(v, clip) + bias
        var exponent = 7
        var mask = 0x4000
        while exponent > 0 && v & mask == 0 { exponent -= 1; mask >>= 1 }
        let mantissa = (v >> (exponent + 3)) & 0x0F
        return ~UInt8(sign | (exponent << 4) | mantissa)
    }

    /// A 44-byte WAV header for 16 kHz mono: format 1 (PCM, 16 bits) or 7
    /// (mu-law, 8 bits). dataSize 0xFFFFFFFF declares an unbounded stream.
    public static func wavHeader(format: UInt16, bits: UInt16, dataSize: UInt32) -> Data {
        var d = Data("RIFF".utf8)
        d.appendLE(dataSize == 0xFFFF_FFFF ? dataSize : 36 + dataSize)
        d.append(Data("WAVEfmt ".utf8))
        let block = UInt16(bits / 8)
        d.appendLE(UInt32(16)); d.appendLE(format); d.appendLE(UInt16(1))
        d.appendLE(UInt32(16000)); d.appendLE(UInt32(16000) * UInt32(block)); d.appendLE(block); d.appendLE(bits)
        d.append(Data("data".utf8))
        d.appendLE(dataSize)
        return d
    }

    /// A mu-law WAV file (16 kHz mono) around raw mu-law bytes.
    public static func wav(mulaw: Data) -> Data {
        var d = wavHeader(format: 7, bits: 8, dataSize: UInt32(mulaw.count))
        d.append(mulaw)
        return d
    }

    public static func wav(pcm16k: Data) -> Data {
        var d = Data("RIFF".utf8)
        d.appendLE(UInt32(36 + pcm16k.count))
        d.append(Data("WAVEfmt ".utf8))
        d.appendLE(UInt32(16)); d.appendLE(UInt16(1)); d.appendLE(UInt16(1))
        d.appendLE(UInt32(16000)); d.appendLE(UInt32(32000)); d.appendLE(UInt16(2)); d.appendLE(UInt16(16))
        d.append(Data("data".utf8))
        d.appendLE(UInt32(pcm16k.count))
        d.append(pcm16k)
        return d
    }
}

extension Data {
    func u16(_ at: Int) -> UInt16 { UInt16(self[at]) | UInt16(self[at + 1]) << 8 }
    func u32(_ at: Int) -> UInt32 { UInt32(u16(at)) | UInt32(u16(at + 2)) << 16 }
    mutating func appendLE<T: FixedWidthInteger>(_ v: T) {
        var le = v.littleEndian
        append(Data(bytes: &le, count: MemoryLayout<T>.size))
    }
}

// MARK: - Local intent model

/// The intent model's input: the on-device sentence embedding, joined with
/// hashed character unigrams and bigrams (both L2-normalised), so that cue
/// words ("提醒", "记一下") count as much as the overall meaning.
public enum IntentFeatures {
    public static let hashDims = 1024

    public static func vector(_ text: String) throws -> [Float] {
        let sentence = try AppleEmbedding.shared.vector(text)
        var grams = [Float](repeating: 0, count: hashDims)
        let chars = Array(text.lowercased().filter { !$0.isWhitespace && !$0.isPunctuation })
        for i in 0..<chars.count {
            grams[bucket(String(chars[i]))] += 1
            if i + 1 < chars.count { grams[bucket(String(chars[i...i + 1]))] += 1 }
        }
        let norm = sqrt(grams.reduce(0) { $0 + $1 * $1 })
        if norm > 0 { grams = grams.map { $0 / norm } }
        return sentence + grams
    }

    /// FNV-1a over UTF-8: stable across runs and machines.
    static func bucket(_ gram: String) -> Int {
        var h: UInt32 = 2_166_136_261
        for b in gram.utf8 { h = (h ^ UInt32(b)) &* 16_777_619 }
        return Int(h % UInt32(hashDims))
    }
}

/// A small intent classifier that runs on this Mac: a softmax layer over
/// IntentFeatures, distilled from the network's intent.classify service
/// (anet-local-tool distill, then train).
public final class IntentModel {
    public static let shared = IntentModel()
    public private(set) var labels: [String] = []
    private var weights: [[Float]] = []
    private var bias: [Float] = []
    public private(set) var info: JSONObject = [:]
    private let lock = NSLock()
    public var loaded: Bool { !labels.isEmpty }

    static var bundled: URL? { Bundle.main.url(forResource: "intent-model", withExtension: "json") }
    public static var file: URL { Paths.models.appendingPathComponent("intent-model.json") }

    public func load() throws {
        lock.lock(); defer { lock.unlock() }
        if !labels.isEmpty { return }
        let url = FileManager.default.fileExists(atPath: Self.file.path) ? Self.file : Self.bundled
        guard let url, let obj = JSON.object(try Data(contentsOf: url)),
              let labels = obj["labels"] as? [String], let w = obj["weights"] as? [[Double]], let b = obj["bias"] as? [Double] else {
            throw ServiceError(503, "engine_unavailable", "the local intent model is not installed")
        }
        try AppleEmbedding.shared.load()
        weights = w.map { $0.map(Float.init) }
        bias = b.map(Float.init)
        info = obj.obj("info") ?? [:]
        self.labels = labels
    }

    public func unload() {
        lock.lock(); defer { lock.unlock() }
        labels = []
        weights = []
        bias = []
    }

    public static func softmax(_ logits: [Float]) -> [Float] {
        let m = logits.max() ?? 0
        let e = logits.map { exp($0 - m) }
        let total = e.reduce(0, +)
        return e.map { $0 / total }
    }

    public func probabilities(_ x: [Float]) -> [Float] {
        var logits = [Float](repeating: 0, count: labels.count)
        for k in 0..<labels.count {
            var s = bias[k]
            let w = weights[k]
            for i in 0..<min(w.count, x.count) { s += w[i] * x[i] }
            logits[k] = s
        }
        return Self.softmax(logits)
    }

    public func classify(_ text: String) throws -> JSONObject {
        try load()
        let x = try IntentFeatures.vector(text)
        lock.lock()
        let p = probabilities(x).map(Double.init)
        let labels = self.labels
        lock.unlock()
        let best = p.indices.max { p[$0] < p[$1] } ?? 0
        var probs: JSONObject = [:]
        for (i, l) in labels.enumerated() { probs[l] = (p[i] * 10000).rounded() / 10000 }
        return ["mode": labels[best], "p": (p[best] * 10000).rounded() / 10000, "probs": probs,
                "meaning": Self.meanings[labels[best]] ?? "", "model": "anet-local-intent (on-device)"]
    }

    static let meanings = ["note": "记一下", "remind": "提醒", "recall": "回忆", "chat": "聊天",
                           "task": "任务", "reply": "回复", "app": "App 指令"]
}

/// The speech recognition permission (TCC) of this process, read without
/// asking: ANet Local never requests it, since the on-device transcriber
/// (SpeechAnalyzer, macOS 26) works without it; reported so that a host can
/// tell the owner where it stands.
public enum SpeechPermission {
    public static var state: String {
        switch SFSpeechRecognizer.authorizationStatus() {
        case .authorized: return "authorized"
        case .denied: return "denied"
        case .restricted: return "restricted"
        case .notDetermined: return "notDetermined"
        @unknown default: return "unknown"
        }
    }
}
