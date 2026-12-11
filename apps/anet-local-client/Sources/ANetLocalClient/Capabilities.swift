import Foundation

/// One message of a conversation for `chat`.
public struct ChatMessage: Sendable, Equatable {
    /// "system", "user" or "assistant".
    public var role: String
    public var content: String

    public init(role: String, content: String) {
        self.role = role
        self.content = content
    }

    public static func user(_ text: String) -> ChatMessage { ChatMessage(role: "user", content: text) }
    public static func assistant(_ text: String) -> ChatMessage { ChatMessage(role: "assistant", content: text) }
}

/// The answer of `llm.chat/1`.
public struct ChatReply: Sendable, Equatable {
    public let text: String
    public let model: String
    public let inputTokens: Int?
    public let outputTokens: Int?
}

/// The result of `text.summarize/1`.
public struct Summary: Sendable, Equatable {
    public let title: String
    public let summary: String
    /// At most three to-dos.
    public let todos: [String]
    public let model: String
}

/// The answer of `vision.understand/1`.
public struct ImageAnswer: Sendable, Equatable {
    public let text: String
    public let model: String
}

/// The result of `speech.asr/1`.
public struct Transcript: Sendable, Equatable {
    public let text: String
    public let audioMilliseconds: Int
    public let engine: String
}

/// The result of `speech.tts/1`: 16 kHz mono 16-bit little-endian PCM.
public struct SynthesizedSpeech: Sendable, Equatable {
    public let pcm16: Data
    public let sampleRate: Int
    public let audioMilliseconds: Int
    public let engine: String
}

/// The result of `intent.classify`.
public struct IntentResult: Sendable, Equatable {
    /// The most likely intent: note, remind, recall, chat, task, reply or app.
    public let mode: String
    public let probability: Double
    public let probabilities: [String: Double]
    public let meaning: String
}

/// The result of `text.embed/1`: one vector per text.
public struct Embeddings: Sendable, Equatable {
    public let vectors: [[Double]]
    public let dimension: Int
    public let model: String
}

/// One note found by `memory.recall/1`.
public struct MemoryItem: Sendable, Equatable {
    public let id: Int
    public let text: String
    public let kind: String
    public let at: Date
    public let score: Double
}

/// A file stored by `blob.put/1`, addressed by its content (`sha256-<hex>`).
public struct StoredBlob: Sendable, Equatable {
    public let cid: String
    public let size: Int
}

/// A file read by `blob.get/1`.
public struct Blob: Sendable, Equatable {
    public let cid: String
    public let name: String
    public let mime: String
    public let data: Data
}

/// One typed call for each capability of ANet Local (docs/anet-local.rst, "能力").
/// Each throws the errors of `call(capability:args:files:timeout:)`.
extension ANetLocalClient {
    /// `llm.chat/1`: an answer of the owner's chat model.
    public func chat(_ messages: [ChatMessage], system: String? = nil, maxTokens: Int? = nil,
                     timeout: TimeInterval? = nil) async throws -> ChatReply {
        var args: [String: JSONValue] = ["messages": .array(messages.map { ["role": .string($0.role), "content": .string($0.content)] })]
        if let system { args["system"] = .string(system) }
        if let maxTokens { args["max_tokens"] = .int(maxTokens) }
        let r = try await call(capability: "llm.chat/1", args: .object(args), timeout: timeout)
        guard let text = r["text"]?.stringValue else { throw ANetLocalError.invalidResponse("text") }
        return ChatReply(text: text, model: r["model"]?.stringValue ?? "", inputTokens: r["usage"]?["input_tokens"]?.intValue,
                         outputTokens: r["usage"]?["output_tokens"]?.intValue)
    }

    /// `llm.chat/1` with one question.
    public func chat(_ question: String, system: String? = nil, maxTokens: Int? = nil) async throws -> ChatReply {
        try await chat([.user(question)], system: system, maxTokens: maxTokens)
    }

    /// `text.summarize/1`: a title, a summary and at most three to-dos of a transcript or a long text.
    public func summarize(_ text: String) async throws -> Summary {
        let r = try await call(capability: "text.summarize/1", args: ["text": .string(text)])
        return Summary(title: r["title"]?.stringValue ?? "", summary: r["summary"]?.stringValue ?? "",
                       todos: r["todos"]?.arrayValue?.compactMap(\.stringValue) ?? [], model: r["model"]?.stringValue ?? "")
    }

    /// `vision.understand/1`: an answer about one to four images (JPEG, PNG, WebP or HEIC, at most 8 MB each).
    public func understandImages(_ images: [ANetFile], prompt: String? = nil) async throws -> ImageAnswer {
        let r = try await call(capability: "vision.understand/1", args: prompt.map { ["prompt": .string($0)] } ?? [:], files: images)
        guard let text = r["text"]?.stringValue else { throw ANetLocalError.invalidResponse("text") }
        return ImageAnswer(text: text, model: r["model"]?.stringValue ?? "")
    }

    /// `speech.asr/1`: the text of a WAV recording (16 kHz mono, PCM16 or µ-law).
    public func transcribe(wav: Data) async throws -> Transcript {
        let r = try await call(capability: "speech.asr/1", files: [ANetFile(name: "speech.wav", mime: "audio/wav", data: wav)])
        return Transcript(text: r["text"]?.stringValue ?? "", audioMilliseconds: r["audio_ms"]?.intValue ?? 0,
                          engine: r["engine"]?.stringValue ?? "")
    }

    /// `speech.tts/1`: speech for at most 2000 characters of text.
    public func synthesize(_ text: String, voice: String? = nil, speed: Double? = nil) async throws -> SynthesizedSpeech {
        var args: [String: JSONValue] = ["text": .string(text)]
        if let voice { args["voice"] = .string(voice) }
        if let speed { args["speed"] = .double(speed) }
        let r = try await call(capability: "speech.tts/1", args: .object(args))
        guard let b64 = r["audio_b64"]?.stringValue, let pcm = Data(base64Encoded: b64) else {
            throw ANetLocalError.invalidResponse("audio_b64")
        }
        return SynthesizedSpeech(pcm16: pcm, sampleRate: 16000, audioMilliseconds: r["audio_ms"]?.intValue ?? pcm.count / 32,
                                 engine: r["engine"]?.stringValue ?? "")
    }

    /// `intent.classify`: what a sentence is (a note, a reminder, a question about the past, …).
    public func classifyIntent(_ text: String) async throws -> IntentResult {
        let r = try await call(capability: "intent.classify", args: ["text": .string(text)])
        guard let mode = r["mode"]?.stringValue else { throw ANetLocalError.invalidResponse("mode") }
        let probs = (r["probs"]?.objectValue ?? [:]).compactMapValues(\.doubleValue)
        return IntentResult(mode: mode, probability: r["p"]?.doubleValue ?? 0, probabilities: probs,
                            meaning: r["meaning"]?.stringValue ?? "")
    }

    /// `text.embed/1`: sentence vectors of up to 64 texts.
    public func embed(_ texts: [String]) async throws -> Embeddings {
        let r = try await call(capability: "text.embed/1", args: ["texts": .array(texts.map { .string($0) })])
        let vectors = (r["vectors"]?.arrayValue ?? []).map { ($0.arrayValue ?? []).compactMap(\.doubleValue) }
        return Embeddings(vectors: vectors, dimension: r["dimension"]?.intValue ?? vectors.first?.count ?? 0,
                          model: r["model"]?.stringValue ?? "")
    }

    /// `memory.write/1`: keeps a note in the owner's memory on the computer; returns its id.
    @discardableResult
    public func remember(_ text: String, kind: String? = nil, tags: String? = nil) async throws -> Int {
        var args: [String: JSONValue] = ["text": .string(text)]
        if let kind { args["kind"] = .string(kind) }
        if let tags { args["tags"] = .string(tags) }
        let r = try await call(capability: "memory.write/1", args: .object(args))
        guard let id = r["id"]?.intValue else { throw ANetLocalError.invalidResponse("id") }
        return id
    }

    /// `memory.recall/1`: the notes that best answer a question (at most 20).
    public func recall(_ query: String, limit: Int? = nil) async throws -> [MemoryItem] {
        var args: [String: JSONValue] = ["query": .string(query)]
        if let limit { args["limit"] = .int(limit) }
        let r = try await call(capability: "memory.recall/1", args: .object(args))
        return (r["items"]?.arrayValue ?? []).compactMap { item in
            guard let id = item["id"]?.intValue else { return nil }
            return MemoryItem(id: id, text: item["text"]?.stringValue ?? "", kind: item["kind"]?.stringValue ?? "",
                              at: Date(timeIntervalSince1970: item["at"]?.doubleValue ?? 0), score: item["score"]?.doubleValue ?? 0)
        }
    }

    /// `blob.put/1`: stores a recording or an attachment (at most 64 MB) on the computer.
    public func putBlob(_ file: ANetFile, kind: String? = nil) async throws -> StoredBlob {
        let r = try await call(capability: "blob.put/1", args: kind.map { ["kind": .string($0)] } ?? [:], files: [file])
        guard let cid = r["cid"]?.stringValue else { throw ANetLocalError.invalidResponse("cid") }
        return StoredBlob(cid: cid, size: r["size"]?.intValue ?? file.data.count)
    }

    /// `blob.get/1`: reads a stored file back (files up to about 700 KB).
    public func getBlob(cid: String) async throws -> Blob {
        let r = try await call(capability: "blob.get/1", args: ["cid": .string(cid)])
        guard let b64 = r["data_b64"]?.stringValue, let data = Data(base64Encoded: b64) else {
            throw ANetLocalError.invalidResponse("data_b64")
        }
        return Blob(cid: r["cid"]?.stringValue ?? cid, name: r["name"]?.stringValue ?? "", mime: r["mime"]?.stringValue ?? "",
                    data: data)
    }
}
