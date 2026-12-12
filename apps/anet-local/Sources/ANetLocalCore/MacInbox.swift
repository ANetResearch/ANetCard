import CryptoKit
import Darwin
import Foundation

/// HTTP/1.0 over a Unix socket: the local interfaces of programs on this Mac.
public enum UnixHTTP {
    public static func fetch(socket path: String, method: String, target: String, body: Data? = nil,
                             timeout: Int = 30) throws -> (Int, Data) {
        let fd = Darwin.socket(AF_UNIX, SOCK_STREAM, 0)
        guard fd >= 0 else { throw ServiceError(502, "socket") }
        defer { close(fd) }
        var tv = timeval(tv_sec: timeout, tv_usec: 0)
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))
        var noSigPipe: Int32 = 1
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &noSigPipe, socklen_t(MemoryLayout<Int32>.size))
        var addr = sockaddr_un()
        addr.sun_family = sa_family_t(AF_UNIX)
        let bytes = Array(path.utf8)
        guard bytes.count < MemoryLayout.size(ofValue: addr.sun_path) else { throw ServiceError(500, "socket_path_too_long") }
        withUnsafeMutableBytes(of: &addr.sun_path) { raw in
            for (i, b) in bytes.enumerated() { raw[i] = b }
            raw[bytes.count] = 0
        }
        let ok = withUnsafePointer(to: &addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { connect(fd, $0, socklen_t(MemoryLayout<sockaddr_un>.size)) }
        }
        guard ok == 0 else { throw ServiceError(503, "inbox_not_running", path) }
        var out = Data("\(method) \(target) HTTP/1.0\r\nHost: localhost\r\nContent-Type: application/json\r\nContent-Length: \(body?.count ?? 0)\r\n\r\n".utf8)
        if let body { out.append(body) }
        try out.withUnsafeBytes { buf in
            var offset = 0
            while offset < buf.count {
                let n = Darwin.write(fd, buf.baseAddress!.advanced(by: offset), buf.count - offset)
                if n <= 0 { throw ServiceError(502, "inbox_write") }
                offset += n
            }
        }
        var answer = Data()
        var chunk = [UInt8](repeating: 0, count: 16384)
        while true {
            let n = read(fd, &chunk, chunk.count)
            if n <= 0 { break }
            answer.append(chunk, count: n)
            if answer.count > 8 << 20 { throw ServiceError(502, "inbox_answer_too_large") }
        }
        guard let end = answer.range(of: Data("\r\n\r\n".utf8)) else { throw ServiceError(502, "inbox_no_answer") }
        let first = String(decoding: answer[answer.startIndex..<end.lowerBound], as: UTF8.self).components(separatedBy: "\r\n").first ?? ""
        let status = Int(first.split(separator: " ").dropFirst().first ?? "0") ?? 0
        return (status, Data(answer[end.upperBound...]))
    }
}

/// The ANet Inbox on this Mac (`anet-inbox serve`, a LaunchAgent written by
/// `anet-inbox install`).
///
/// - Its local interface (~/.anet-inbox/run/inbox.sock) feeds the menu bar
///   panel: this Inbox's requests and those of the Inboxes this Mac belongs
///   to as a desktop device.
/// - Its service declarations (~/.anet-inbox/service.d/*.json) are merged
///   by ANet Local, the only writer of the node's config.json on this Mac.
public enum MacInbox {
    public static var root: URL {
        if let d = ProcessInfo.processInfo.environment["ANET_INBOX_DIR"], !d.isEmpty { return URL(fileURLWithPath: d) }
        return Paths.home.appendingPathComponent(".anet-inbox")
    }
    public static var socket: URL { root.appendingPathComponent("run/inbox.sock") }
    static var dropInDir: URL { root.appendingPathComponent("service.d") }

    /// The Inbox is installed and serving.
    public static var running: Bool { (try? call("GET", "/v1/status", timeout: 3)) != nil }

    /// One call to the local interface; the answer's JSON.
    @discardableResult
    public static func call(_ method: String, _ target: String, _ body: JSONObject? = nil, timeout: Int = 30) throws -> Any {
        guard FileManager.default.fileExists(atPath: socket.path) else { throw ServiceError(503, "inbox_not_installed") }
        let (status, data) = try UnixHTTP.fetch(socket: socket.path, method: method, target: target,
                                                body: body.map { JSON.data($0) }, timeout: timeout)
        let value = JSON.parse(data)
        guard status == 200 else {
            let o = value as? JSONObject
            throw ServiceError(status == 0 ? 502 : status, o?.str("error") ?? "inbox_error", o?.str("message") ?? "")
        }
        return value ?? [:]
    }

    // MARK: service declarations

    /// One drop-in: capability entries for modules.service and their
    /// entries for inbound.public_capabilities.
    public struct DropIn {
        public var capabilities: [JSONObject]
        public var publicEntries: [JSONObject]
    }

    /// A capability entry belongs to the Inbox when its backend is under the
    /// Inbox's directory.
    static func isInbox(_ cap: JSONObject) -> Bool {
        (cap.str("url") ?? "").hasPrefix("unix://\(root.path)/")
    }

    /// The drop-ins, validated: a file must belong to this user and not be
    /// writable by others; an entry may only name a backend and a token file
    /// inside the Inbox's run directory; public entries only for the
    /// capabilities the same file declares, with known keys.
    public static func dropIns() -> DropIn {
        var out = DropIn(capabilities: [], publicEntries: [])
        let fm = FileManager.default
        guard safe(dropInDir), let names = try? fm.contentsOfDirectory(atPath: dropInDir.path) else { return out }
        let run = root.appendingPathComponent("run").path + "/"
        let capKeys: Set<String> = ["id", "url", "name", "description", "token_file", "timeout_ms", "tags"]
        let pubKeys: Set<String> = ["id", "allow_only", "per_caller_per_min", "per_caller_inflight", "max_args_bytes", "files", "discard"]
        for name in names.sorted() where name.hasSuffix(".json") {
            let file = dropInDir.appendingPathComponent(name)
            guard safe(file), let data = try? Data(contentsOf: file), data.count < 65536, let doc = JSON.object(data) else {
                Log.info("inbox: ignored \(name) (unreadable or not private)")
                continue
            }
            var ids = Set<String>()
            for var cap in doc["capabilities"] as? [JSONObject] ?? [] {
                cap = cap.filter { capKeys.contains($0.key) }
                guard let id = cap.str("id"), id.range(of: "^[a-z][a-z0-9_.-]{0,62}/[0-9]{1,3}$", options: .regularExpression) != nil,
                      let url = cap.str("url"), url.hasPrefix("unix://\(run)"), !url.contains(" "),
                      let token = cap.str("token_file"), token.hasPrefix(run), !token.contains("..") else {
                    Log.info("inbox: ignored an entry of \(name)")
                    continue
                }
                ids.insert(id)
                out.capabilities.append(cap)
            }
            for var pub in doc["public"] as? [JSONObject] ?? [] {
                pub = pub.filter { pubKeys.contains($0.key) }
                guard let id = pub.str("id"), ids.contains(id) else { continue }
                out.publicEntries.append(pub)
            }
        }
        return out
    }

    /// Owned by this user and not writable by group or others.
    static func safe(_ url: URL) -> Bool {
        var st = stat()
        guard lstat(url.path, &st) == 0 else { return false }
        return st.st_uid == getuid() && (st.st_mode & 0o022) == 0
    }

    /// Changes when a drop-in is added, changed or removed.
    public static func dropInSignature() -> String {
        let fm = FileManager.default
        guard let names = try? fm.contentsOfDirectory(atPath: dropInDir.path) else { return "" }
        return names.sorted().compactMap { name -> String? in
            guard let a = try? fm.attributesOfItem(atPath: dropInDir.appendingPathComponent(name).path) else { return nil }
            let t = (a[.modificationDate] as? Date)?.timeIntervalSince1970 ?? 0
            return "\(name):\(a[.size] ?? 0):\(t)"
        }.joined(separator: ";")
    }
}

/// Wake on the local network (firmware: wake.h). The Mac's Inbox learns of a
/// request within a second or two; the cards poll the hub every 20 s with the
/// screen on and every 180 s with it off. When a new request appears, ANet
/// Local sends each paired card on the network a signed datagram, and the
/// card fetches at once. The datagram carries no content.
public final class Waker {
    static let port: UInt16 = 47212
    let gateway: Gateway
    private var seen = Set<String>()
    private var running = false
    private let lock = NSLock()
    public private(set) var sent = 0
    public private(set) var lastNudge: Date?
    /// Called when the Inbox answers after it did not (and at the first answer).
    public var onInboxUp: (() -> Void)?

    init(gateway: Gateway) { self.gateway = gateway }

    /// The setting inbox.wakeCards (default on).
    public var enabled: Bool { gateway.store.setting("inbox.wakeCards") as? Bool ?? true }

    public func start() {
        lock.lock()
        defer { lock.unlock() }
        if running { return }
        running = true
        Thread.detachNewThread { [weak self] in self?.loop() }
    }

    private func loop() {
        var since: Int64 = 0
        var first = true
        while true {
            guard let panel = try? MacInbox.call("GET", "/v1/panel?since=\(since)&wait=25", timeout: 40) as? JSONObject else {
                Thread.sleep(forTimeInterval: 15)   // not installed or not running yet
                first = true
                continue
            }
            if first { onInboxUp?() }
            since = (panel["seq"] as? NSNumber)?.int64Value ?? since
            let waiting = (panel["asks"] as? [JSONObject] ?? []).filter { $0.str("state") == "waiting" }
            let ids = Set(waiting.compactMap { a -> String? in a.str("id").map { "\(a.str("inbox") ?? ""):\($0)" } })
            let fresh = ids.subtracting(seen)
            seen.formUnion(ids)
            if seen.count > 500 { seen = ids }
            // Requests already waiting when ANet Local started are not news.
            if !first && !fresh.isEmpty && enabled { nudgeAll() }
            first = false
        }
    }

    /// Sends a nudge to every paired card seen on the network in the last
    /// ten minutes.
    @discardableResult
    public func nudgeAll() -> Int {
        let rows = (try? gateway.store.query("SELECT id, last_ip, last_seen FROM cards WHERE last_ip != '' AND kind = 'card'")) ?? []
        let now = Date().timeIntervalSince1970
        var n = 0
        for r in rows {
            guard let id = r["id"] as? String, let ip = r["last_ip"] as? String,
                  now - ((r["last_seen"] as? NSNumber)?.doubleValue ?? 0) < 600,
                  let secret = Secrets.get("card.\(id)").flatMap({ Data(hex: $0) }) else { continue }
            if Self.send(card: id, ip: ip, secret: secret) { n += 1 }
        }
        lock.lock()
        sent += n
        lastNudge = Date()
        lock.unlock()
        Log.info("wake: nudged \(n) card(s)")
        return n
    }

    static func datagram(card: String, time: Int, nonce: String, secret: Data) -> String {
        let message = "ANETCARD-NUDGE\n\(card)\n\(time)\n\(nonce)"
        let mac = HMAC<SHA256>.authenticationCode(for: Data(message.utf8), using: SymmetricKey(data: secret))
        return "ANET1 NUDGE \(card) \(time) \(nonce) \(Data(mac).hex)"
    }

    static func send(card: String, ip: String, secret: Data) -> Bool {
        var nonceBytes = [UInt8](repeating: 0, count: 8)
        guard SecRandomCopyBytes(kSecRandomDefault, nonceBytes.count, &nonceBytes) == errSecSuccess else { return false }
        let text = datagram(card: card, time: Int(Date().timeIntervalSince1970), nonce: Data(nonceBytes).hex, secret: secret)
        let fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)
        guard fd >= 0 else { return false }
        defer { close(fd) }
        var addr = sockaddr_in()
        addr.sin_family = sa_family_t(AF_INET)
        addr.sin_port = port.bigEndian
        guard inet_pton(AF_INET, ip, &addr.sin_addr) == 1 else { return false }
        let bytes = Array(text.utf8)
        // Twice: a datagram can be lost while the card's radio dozes.
        var ok = false
        for attempt in 0..<2 {
            let n = withUnsafePointer(to: &addr) {
                $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                    sendto(fd, bytes, bytes.count, 0, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
                }
            }
            ok = ok || n == bytes.count
            if attempt == 0 { usleep(300_000) }
        }
        return ok
    }
}
