import Foundation

/// How a turn is meant (docs/card-protocol.rst, `voice.turn/1`).
public enum TurnMode: String, Sendable {
    /// Push to talk (the default).
    case talk
    /// Listening after a tap: the speech may not be meant for the assistant.
    case listen
    /// A follow-up question in the same conversation.
    case conversation
}

/// The options of a voice or text turn.
public struct TurnOptions: Sendable, Equatable {
    public var mode: TurnMode
    /// Whether the computer speaks each sentence of the answer (audio events).
    public var readout: Bool
    /// The conversation: turns with the same session share up to six recent
    /// messages for five minutes; a new value starts a new conversation.
    public var session: String?
    /// The device's time zone and time, for times in the answer and in to-dos.
    public var timeZone: TimeZone?
    public var now: Date?

    public init(mode: TurnMode = .talk, readout: Bool = false, session: String? = nil, timeZone: TimeZone? = .current,
                now: Date? = Date()) {
        self.mode = mode
        self.readout = readout
        self.session = session.map { String($0.prefix(64)) }
        self.timeZone = timeZone
        self.now = now
    }

    /// "+08:00" for the time zone's current offset.
    var tz: String? {
        guard let timeZone else { return nil }
        let seconds = timeZone.secondsFromGMT(for: now ?? Date())
        let sign = seconds < 0 ? "-" : "+"
        let m = abs(seconds) / 60
        return String(format: "%@%02d:%02d", sign, m / 60, m % 60)
    }
}

/// The audio of a voice turn: 16 kHz mono, as G.711 µ-law bytes or as
/// 16-bit little-endian PCM (converted to µ-law before it is sent). The
/// stream ends when the user stops speaking.
public enum VoiceInput: Sendable {
    case mulaw(AsyncStream<Data>)
    case pcm16(AsyncStream<Data>)
}

/// What the assistant decided the speech was.
public enum TurnDecision: Sendable, Equatable {
    case conversation, todo, capture, ignore
    case other(String)

    init(_ raw: String) {
        switch raw {
        case "conversation": self = .conversation
        case "todo": self = .todo
        case "capture": self = .capture
        case "ignore": self = .ignore
        default: self = .other(raw)
        }
    }
}

/// A to-do the assistant took from the speech.
public struct TurnTodo: Sendable, Equatable {
    public let title: String
    public let detail: String
    /// The time the to-do is due; nil without one.
    public let due: Date?
    /// What the assistant says to confirm it (also sent as sentence 0).
    public let say: String
}

/// The end of a turn.
public struct TurnSummary: Sendable, Equatable {
    /// "local" or "network": where the computer ran the turn.
    public let sourceKind: String
    public let sourceName: String
    public let sourceAID: String
    /// Milliseconds from the end of the input to the transcript, the first
    /// sentence and the last event; nil when the turn had no such stage.
    public let asrMilliseconds: Int?
    public let firstMilliseconds: Int?
    public let totalMilliseconds: Int?
    /// The path the turn took from this device.
    public let path: GatewayPath
}

/// One event of a voice or text turn, in the order the computer sends them.
public enum TurnEvent: Sendable, Equatable {
    /// The recognised speech (voice turns only).
    case transcript(String)
    /// The decision, as soon as the model has written it.
    case decision(TurnDecision)
    case todo(TurnTodo)
    /// One sentence of the answer, numbered from 0.
    case sentence(index: Int, text: String)
    /// Audio of sentence `index`: 16 kHz mono 16-bit little-endian PCM. A
    /// sentence's audio may come in several pieces; `audioEnd` follows the last.
    case audio(index: Int, pcm16: Data)
    case audioEnd(index: Int)
    /// The turn is complete; the stream ends after this event.
    case done(TurnSummary)
}

/// Reads the frames of a turn's answer (`application/vnd.anet.frames`):
/// one byte type, three bytes big-endian length, then the content. Type 1
/// is a JSON event, type 2 audio of the latest `audio` event. The frames
/// do not follow the HTTP chunks; bytes are pushed as they arrive.
public struct FrameDecoder: Sendable {
    public enum Frame: Sendable, Equatable {
        case event(Data)
        case audio(Data)
        case unknown(type: UInt8, Data)
    }

    private var buffer: [UInt8] = []
    public static let maxFrame = 1 << 24

    public init() {}

    /// Bytes not yet part of a complete frame.
    public var pending: Int { buffer.count }

    public mutating func push(_ data: Data) -> [Frame] {
        buffer.append(contentsOf: data)
        var frames: [Frame] = []
        var offset = 0
        while buffer.count - offset >= 4 {
            let type = buffer[offset]
            let n = Int(buffer[offset + 1]) << 16 | Int(buffer[offset + 2]) << 8 | Int(buffer[offset + 3])
            guard buffer.count - offset - 4 >= n else { break }
            let payload = Data(buffer[(offset + 4)..<(offset + 4 + n)])
            switch type {
            case 1: frames.append(.event(payload))
            case 2: frames.append(.audio(payload))
            default: frames.append(.unknown(type: type, payload))
            }
            offset += 4 + n
        }
        if offset > 0 { buffer.removeFirst(offset) }
        return frames
    }

    /// One frame as the gateway writes it.
    public static func frame(type: UInt8, _ payload: Data) -> Data {
        let n = payload.count
        var d = Data([type, UInt8((n >> 16) & 0xFF), UInt8((n >> 8) & 0xFF), UInt8(n & 0xFF)])
        d.append(payload)
        return d
    }
}

/// Turns the events of a turn (JSON objects) into `TurnEvent`s, for the
/// frame stream of the local gateway and for the `{"events": […]}` result
/// of the remote path (whose audio is whole sentences of base64 µ-law).
struct TurnDecoder {
    enum Output: Equatable {
        case event(TurnEvent)
        case failure(code: String, message: String)
    }

    let path: GatewayPath
    private var frames = FrameDecoder()
    private var audioIndex: Int?
    private(set) var finished = false

    init(path: GatewayPath) { self.path = path }

    /// Bytes of the local frame stream.
    mutating func push(_ data: Data) throws -> [Output] {
        var out: [Output] = []
        for frame in frames.push(data) {
            switch frame {
            case let .event(json):
                guard let value = try? JSONValue.decode(json) else { throw ANetLocalError.invalidResponse("event") }
                out.append(contentsOf: decode(value))
            case let .audio(pcm):
                if let i = audioIndex { out.append(.event(.audio(index: i, pcm16: pcm))) }
            case .unknown:
                continue
            }
        }
        return out
    }

    /// One event object. `audio` events of the remote path carry their
    /// audio (`b64`, µ-law or PCM16) and need no `audio_end`.
    mutating func decode(_ e: JSONValue) -> [Output] {
        guard !finished, let t = e["t"]?.stringValue else { return [] }
        switch t {
        case "asr":
            return [.event(.transcript(e["text"]?.stringValue ?? ""))]
        case "route":
            return [.event(.decision(TurnDecision(e["decision"]?.stringValue ?? "conversation")))]
        case "todo":
            let due = e["due"]?.doubleValue.map { Date(timeIntervalSince1970: $0) }
            return [.event(.todo(TurnTodo(title: e["title"]?.stringValue ?? "", detail: e["detail"]?.stringValue ?? "",
                                          due: due, say: e["say"]?.stringValue ?? "")))]
        case "sentence":
            return [.event(.sentence(index: e["i"]?.intValue ?? 0, text: e["text"]?.stringValue ?? ""))]
        case "audio":
            let i = e["i"]?.intValue ?? 0
            guard let b64 = e["b64"]?.stringValue else {
                audioIndex = i
                return []
            }
            guard let raw = Data(base64Encoded: b64) else { return [] }
            let pcm = e["fmt"]?.stringValue == "pcm16" ? raw : AudioCodec.pcm16(fromMulaw: raw)
            return [.event(.audio(index: i, pcm16: pcm)), .event(.audioEnd(index: i))]
        case "audio_end":
            let i = e["i"]?.intValue ?? audioIndex ?? 0
            audioIndex = nil
            return [.event(.audioEnd(index: i))]
        case "done":
            finished = true
            let source = e["source"]
            let ms = e["ms"]
            return [.event(.done(TurnSummary(sourceKind: source?["kind"]?.stringValue ?? "", sourceName: source?["name"]?.stringValue ?? "",
                                             sourceAID: source?["aid"]?.stringValue ?? "", asrMilliseconds: ms?["asr"]?.intValue,
                                             firstMilliseconds: ms?["first"]?.intValue, totalMilliseconds: ms?["total"]?.intValue,
                                             path: path)))]
        case "error":
            finished = true
            return [.failure(code: e["code"]?.stringValue ?? "turn_failed", message: e["message"]?.stringValue ?? "")]
        default:
            return []
        }
    }
}

/// G.711 µ-law and WAV helpers for 16 kHz mono audio (the same coding as
/// the gateway and the cards).
public enum AudioCodec {
    /// µ-law bytes to 16-bit little-endian PCM.
    public static func pcm16(fromMulaw input: Data) -> Data {
        var out = Data(count: input.count * 2)
        out.withUnsafeMutableBytes { raw in
            let o = raw.bindMemory(to: Int16.self)
            for (i, byte) in input.enumerated() {
                let u = ~byte
                let sign = u & 0x80
                let exponent = Int((u >> 4) & 0x07)
                let mantissa = Int(u & 0x0F)
                let sample = (((mantissa << 3) + 0x84) << exponent) - 0x84
                o[i] = Int16(clamping: sign != 0 ? -sample : sample).littleEndian
            }
        }
        return out
    }

    /// 16-bit little-endian PCM to µ-law bytes (an odd last byte is ignored).
    public static func mulaw(fromPCM16 pcm: Data) -> Data {
        let count = pcm.count / 2
        var out = Data(count: count)
        pcm.withUnsafeBytes { raw in
            out.withUnsafeMutableBytes { o in
                for i in 0..<count {
                    let sample = Int16(bitPattern: UInt16(raw[2 * i]) | UInt16(raw[2 * i + 1]) << 8)
                    o[i] = mulawByte(sample)
                }
            }
        }
        return out
    }

    static func mulawByte(_ sample: Int16) -> UInt8 {
        let bias = 0x84, clip = 32635
        var v = Int(sample)
        let sign = v < 0 ? 0x80 : 0
        if v < 0 { v = -v }
        v = min(v, clip) + bias
        var exponent = 7
        var mask = 0x4000
        while exponent > 0 && v & mask == 0 {
            exponent -= 1
            mask >>= 1
        }
        let mantissa = (v >> (exponent + 3)) & 0x0F
        return ~UInt8(sign | (exponent << 4) | mantissa)
    }

    /// A WAV file around 16 kHz mono audio: µ-law (format 7, 8 bits) or PCM (format 1, 16 bits).
    public static func wav(mulaw: Data) -> Data { wav(format: 7, bits: 8, mulaw) }
    public static func wav(pcm16: Data) -> Data { wav(format: 1, bits: 16, pcm16) }

    static func wav(format: UInt16, bits: UInt16, _ samples: Data) -> Data {
        var d = Data("RIFF".utf8)
        func le32(_ v: UInt32) { withUnsafeBytes(of: v.littleEndian) { d.append(contentsOf: $0) } }
        func le16(_ v: UInt16) { withUnsafeBytes(of: v.littleEndian) { d.append(contentsOf: $0) } }
        let block = bits / 8
        le32(36 + UInt32(samples.count))
        d.append(Data("WAVEfmt ".utf8))
        le32(16); le16(format); le16(1)
        le32(16000); le32(16000 * UInt32(block)); le16(block); le16(bits)
        d.append(Data("data".utf8))
        le32(UInt32(samples.count))
        d.append(samples)
        return d
    }
}

/// Converts a PCM16 stream to µ-law as it arrives (a sample split across
/// two pieces is kept until its second byte comes).
func mulawStream(_ input: VoiceInput) -> AsyncStream<Data> {
    switch input {
    case let .mulaw(stream):
        return stream
    case let .pcm16(stream):
        let (out, continuation) = AsyncStream<Data>.makeStream()
        let task = Task {
            var carry = Data()
            for await piece in stream {
                var bytes = carry
                bytes.append(piece)
                let even = bytes.count & ~1
                continuation.yield(AudioCodec.mulaw(fromPCM16: bytes.prefix(even)))
                carry = bytes.count > even ? Data(bytes.suffix(1)) : Data()
            }
            continuation.finish()
        }
        continuation.onTermination = { _ in task.cancel() }
        return out
    }
}
