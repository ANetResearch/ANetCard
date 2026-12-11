import Foundation

/// Where ANet Local keeps its state. The ANet node keeps its own data in
/// ~/.anet (shared with the anet command line).
public enum Paths {
    public static var home: URL { FileManager.default.homeDirectoryForCurrentUser }

    /// ~/Library/Application Support/ANetLocal (no spaces: it is also the
    /// root of the Unix socket path, which the node parses from a URL).
    public static var support: URL {
        if let override = ProcessInfo.processInfo.environment["ANETLOCAL_HOME"] { return URL(fileURLWithPath: override) }
        return home.appendingPathComponent("Library/Application Support/ANetLocal", isDirectory: true)
    }
    public static var database: URL { support.appendingPathComponent("anetlocal.sqlite") }
    public static var blobs: URL { support.appendingPathComponent("blobs", isDirectory: true) }
    /// The capability socket and its token. Kept out of Application Support:
    /// the node takes the socket from a URL, which allows no spaces.
    public static var run: URL {
        if let override = ProcessInfo.processInfo.environment["ANETLOCAL_RUN"] { return URL(fileURLWithPath: override) }
        return home.appendingPathComponent(".anet-local/run", isDirectory: true)
    }
    public static var capabilitySocket: URL { run.appendingPathComponent("anet-local.sock") }
    public static var capabilityToken: URL { run.appendingPathComponent("cap.token") }
    public static var models: URL { support.appendingPathComponent("models", isDirectory: true) }
    public static var log: URL {
        if let override = ProcessInfo.processInfo.environment["ANETLOCAL_LOG"] { return URL(fileURLWithPath: override) }
        return home.appendingPathComponent("Library/Logs/ANetLocal.log")
    }
    public static var anetData: URL {
        if let dir = ProcessInfo.processInfo.environment["ANET_DATA_DIR"] { return URL(fileURLWithPath: dir) }
        return home.appendingPathComponent(".anet", isDirectory: true)
    }
    /// The bridge configuration of the earlier Python gateway, imported once:
    /// ANETLOCAL_LEGACY_BRIDGE, else ~/.config/anetcard/bridge.json. An
    /// instance with its own data directory (ANETLOCAL_HOME) imports nothing
    /// from the user's home unless ANETLOCAL_LEGACY_BRIDGE names a file.
    public static var legacyBridge: URL {
        let env = ProcessInfo.processInfo.environment
        if let override = env["ANETLOCAL_LEGACY_BRIDGE"] { return URL(fileURLWithPath: override) }
        if env["ANETLOCAL_HOME"] != nil { return support.appendingPathComponent("legacy-bridge/bridge.json") }
        return home.appendingPathComponent(".config/anetcard/bridge.json")
    }

    public static func prepare() throws {
        for dir in [support, blobs, run.deletingLastPathComponent(), run, models] {
            try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true,
                                                    attributes: [.posixPermissions: 0o700])
        }
        for dir in [support, run.deletingLastPathComponent(), run] {
            try? FileManager.default.setAttributes([.posixPermissions: 0o700], ofItemAtPath: dir.path)
        }
    }
}

public enum Log {
    private static let queue = DispatchQueue(label: "anetlocal.log")
    private static var handle: FileHandle? = {
        // Unit tests write to standard error only (not to the app's log),
        // unless ANETLOCAL_LOG names a file.
        if NSClassFromString("XCTestCase") != nil && ProcessInfo.processInfo.environment["ANETLOCAL_LOG"] == nil { return nil }
        let url = Paths.log
        try? FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        if !FileManager.default.fileExists(atPath: url.path) { FileManager.default.createFile(atPath: url.path, contents: nil) }
        let h = try? FileHandle(forWritingTo: url)
        h?.seekToEndOfFile()
        return h
    }()
    private static let formatter: DateFormatter = {
        let f = DateFormatter()
        f.dateFormat = "yyyy-MM-dd HH:mm:ss"
        return f
    }()

    /// Waits until the lines logged so far are written (before the process exits).
    public static func flush() {
        queue.sync {}
        try? handle?.synchronize()
    }

    public static func info(_ message: String) {
        let line = "\(formatter.string(from: Date())) \(message)\n"
        queue.async {
            FileHandle.standardError.write(line.data(using: .utf8)!)
            handle?.write(line.data(using: .utf8)!)
        }
    }
}

/// JSON as Foundation values: the API shapes are small and change often.
public typealias JSONObject = [String: Any]

public enum JSON {
    public static func parse(_ data: Data) -> Any? { try? JSONSerialization.jsonObject(with: data, options: [.fragmentsAllowed]) }
    public static func object(_ data: Data) -> JSONObject? { parse(data) as? JSONObject }
    /// Never raises: Foundation throws an Objective-C exception (not a Swift
    /// error) on values it cannot write, so they are made writable first.
    public static func data(_ value: Any, pretty: Bool = false) -> Data {
        var opts: JSONSerialization.WritingOptions = [.sortedKeys, .withoutEscapingSlashes, .fragmentsAllowed]
        if pretty { opts.insert(.prettyPrinted) }
        let clean = sanitize(value)
        guard JSONSerialization.isValidJSONObject([clean]) else { return Data("null".utf8) }
        return (try? JSONSerialization.data(withJSONObject: clean, options: opts)) ?? Data("null".utf8)
    }

    static func sanitize(_ value: Any) -> Any {
        switch value {
        case let v as [String: Any]: return v.mapValues { sanitize($0) }
        case let v as [Any]: return v.map { sanitize($0) }
        case let v as String: return v
        case let v as NSNumber:
            // Numbers parsed by Foundation are NSNumber, and 0 and 1 also cast
            // to Bool: only a real CFBoolean is a boolean.
            if CFGetTypeID(v) == CFBooleanGetTypeID() { return v.boolValue }
            return v.doubleValue.isFinite ? v : 0
        case let v as Data: return v.base64EncodedString()
        case let v as Date: return v.timeIntervalSince1970
        case is NSNull: return NSNull()
        default:
            let mirror = Mirror(reflecting: value)
            if mirror.displayStyle == .optional {
                if let inner = mirror.children.first?.value { return sanitize(inner) }
                return NSNull()
            }
            return String(describing: value)
        }
    }
    public static func string(_ value: Any) -> String { String(decoding: data(value), as: UTF8.self) }
}

extension Dictionary where Key == String, Value == Any {
    public func str(_ key: String) -> String? { self[key] as? String }
    public func int(_ key: String) -> Int? {
        if let v = self[key] as? Int { return v }
        if let v = self[key] as? Double { return Int(v) }
        if let v = self[key] as? NSNumber { return v.intValue }
        return nil
    }
    public func double(_ key: String) -> Double? {
        if let v = self[key] as? Double { return v }
        if let v = self[key] as? NSNumber { return v.doubleValue }
        return nil
    }
    public func bool(_ key: String) -> Bool? { self[key] as? Bool }
    public func obj(_ key: String) -> JSONObject? { self[key] as? JSONObject }
    public func arr(_ key: String) -> [Any]? { self[key] as? [Any] }
}

/// Errors that reach a caller as {"error": code}. Codes are lower-case
/// letters, digits and "_" (the node passes them on word for word).
public struct ServiceError: Error, CustomStringConvertible {
    public let status: Int
    public let code: String
    public let detail: String
    /// Seconds after which the same call may succeed (429 rate_limited).
    public let retryAfter: Int?
    /// Further fields of the error body (for example "limit" of a 429).
    public let fields: JSONObject
    public init(_ status: Int, _ code: String, _ detail: String = "", retryAfter: Int? = nil, fields: JSONObject = [:]) {
        self.status = status
        self.code = code
        self.detail = detail
        self.retryAfter = retryAfter
        self.fields = fields
    }
    public var description: String { detail.isEmpty ? code : "\(code): \(detail)" }
    /// The error as a JSON body: {"error", "detail", "retry_after"?, …fields}.
    public var body: JSONObject {
        var b = fields
        b["error"] = code
        b["detail"] = detail
        if let retryAfter { b["retry_after"] = retryAfter }
        return b
    }
    /// HTTP headers that go with the error (Retry-After).
    public var headers: [String: String] { retryAfter.map { ["Retry-After": String($0)] } ?? [:] }
}

public func randomHex(_ bytes: Int) -> String {
    var data = [UInt8](repeating: 0, count: bytes)
    _ = SecRandomCopyBytes(kSecRandomDefault, bytes, &data)
    return data.map { String(format: "%02x", $0) }.joined()
}

public extension Data {
    var hex: String { map { String(format: "%02x", $0) }.joined() }
    init?(hex: String) {
        guard hex.count % 2 == 0 else { return nil }
        var out = Data(capacity: hex.count / 2)
        var index = hex.startIndex
        while index < hex.endIndex {
            let next = hex.index(index, offsetBy: 2)
            guard let byte = UInt8(hex[index..<next], radix: 16) else { return nil }
            out.append(byte)
            index = next
        }
        self = out
    }
}
