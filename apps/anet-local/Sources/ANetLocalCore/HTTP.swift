import Foundation
#if canImport(Darwin)
import Darwin
#endif

/// A small HTTP/1.x server on BSD sockets for a TCP port or a Unix socket.
/// Every connection carries one request and is closed after the answer, which
/// keeps streaming answers (server-sent events) simple: their end is the end
/// of the connection.
public final class HTTPServer {
    public enum Address: CustomStringConvertible {
        case tcp(host: String, port: UInt16)
        case unix(path: String)
        public var description: String {
            switch self {
            case let .tcp(host, port): return "\(host):\(port)"
            case let .unix(path): return "unix:\(path)"
            }
        }
    }

    public struct Request {
        public var method: String
        public var target: String          // path and query as sent
        public var path: String
        public var query: [String: String]
        public var headers: [String: String]  // lower-case names
        public var body: Data
        public var peer: String
        /// The body of a chunked request, read on demand (only on servers
        /// that accept chunked bodies; body is then empty).
        public var stream: BodyStream?
        public func header(_ name: String) -> String? { headers[name.lowercased()] }
    }

    public typealias Handler = (Request, ResponseWriter) -> Void

    private let address: Address
    private let handler: Handler
    private let maxBody: Int
    private let acceptsChunked: Bool
    private let sameUserOnly: Bool
    private var fd: Int32 = -1
    private let queue = DispatchQueue(label: "anetlocal.http", attributes: .concurrent)
    private var running = false
    /// The socket file this server bound (device, inode).
    private var boundFile: (dev_t, ino_t)?

    /// acceptsChunked: requests with a chunked body reach the handler with
    /// a BodyStream instead of a body (otherwise they are refused with 411).
    /// sameUserOnly (Unix sockets): connections from processes of another
    /// user id are closed at once (peer credential, getpeereid).
    public init(address: Address, maxBody: Int = 64 << 20, acceptsChunked: Bool = false, sameUserOnly: Bool = false,
                handler: @escaping Handler) {
        self.address = address
        self.handler = handler
        self.maxBody = maxBody
        self.acceptsChunked = acceptsChunked
        self.sameUserOnly = sameUserOnly
    }

    /// Whether the process at the other end of a Unix socket runs as this user.
    static func peerIsSameUser(_ client: Int32) -> Bool {
        var uid: uid_t = 0
        var gid: gid_t = 0
        return getpeereid(client, &uid, &gid) == 0 && uid == getuid()
    }

    public func start() throws {
        switch address {
        case let .tcp(host, port):
            fd = socket(AF_INET, SOCK_STREAM, 0)
            guard fd >= 0 else { throw ServiceError(500, "socket", String(cString: strerror(errno))) }
            var yes: Int32 = 1
            setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, socklen_t(MemoryLayout<Int32>.size))
            var addr = sockaddr_in()
            addr.sin_family = sa_family_t(AF_INET)
            addr.sin_port = port.bigEndian
            addr.sin_addr.s_addr = inet_addr(host)
            let ok = withUnsafePointer(to: &addr) {
                $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { bind(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) }
            }
            guard ok == 0 else {
                let message = String(cString: strerror(errno))
                close(fd)
                throw ServiceError(500, "bind", "\(address): \(message)")
            }
        case let .unix(path):
            // Never take over the socket of a live process (another instance,
            // or an earlier version that takes no instance lock): only a
            // socket file nobody listens on is replaced.
            var existing = stat()
            if lstat(path, &existing) == 0 {
                if InstanceLock.unixListening(path) { throw ServiceError(409, "socket_in_use", path) }
                unlink(path)
            }
            fd = socket(AF_UNIX, SOCK_STREAM, 0)
            guard fd >= 0 else { throw ServiceError(500, "socket", String(cString: strerror(errno))) }
            var addr = sockaddr_un()
            addr.sun_family = sa_family_t(AF_UNIX)
            let bytes = Array(path.utf8)
            guard bytes.count < MemoryLayout.size(ofValue: addr.sun_path) else { throw ServiceError(500, "socket_path_too_long") }
            withUnsafeMutableBytes(of: &addr.sun_path) { raw in
                for (i, b) in bytes.enumerated() { raw[i] = b }
                raw[bytes.count] = 0
            }
            let ok = withUnsafePointer(to: &addr) {
                $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { bind(fd, $0, socklen_t(MemoryLayout<sockaddr_un>.size)) }
            }
            guard ok == 0 else {
                let message = String(cString: strerror(errno))
                close(fd)
                throw ServiceError(500, "bind", "\(address): \(message)")
            }
            chmod(path, 0o600)
            var bound = stat()
            if lstat(path, &bound) == 0 { boundFile = (bound.st_dev, bound.st_ino) }
        }
        guard listen(fd, 64) == 0 else { throw ServiceError(500, "listen", String(cString: strerror(errno))) }
        running = true
        let listener = fd
        Thread.detachNewThread { [weak self] in
            while let self, self.running {
                var storage = sockaddr_storage()
                var len = socklen_t(MemoryLayout<sockaddr_storage>.size)
                let client = withUnsafeMutablePointer(to: &storage) {
                    $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { accept(listener, $0, &len) }
                }
                if client < 0 {
                    if errno == EINTR { continue }
                    if !self.running { break }
                    continue
                }
                // A write to a client that has gone raises SIGPIPE unless the
                // socket says otherwise. macOS refuses the option (EINVAL) on a
                // socket whose peer has already closed it (a client that
                // connects and leaves at once): such a connection is closed
                // unanswered, since writing to it would end this process.
                var noSigPipe: Int32 = 1
                if setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &noSigPipe, socklen_t(MemoryLayout<Int32>.size)) != 0 {
                    close(client)
                    continue
                }
                if self.sameUserOnly, case .unix = self.address, !Self.peerIsSameUser(client) {
                    Log.info("http: refused a connection from another user on \(self.address)")
                    close(client)
                    continue
                }
                if storage.ss_family == sa_family_t(AF_INET) {
                    // Streamed answers are many small writes: send each at once.
                    var noDelay: Int32 = 1
                    setsockopt(client, IPPROTO_TCP, TCP_NODELAY, &noDelay, socklen_t(MemoryLayout<Int32>.size))
                }
                let peer = Self.describe(&storage)
                self.queue.async { self.serve(client, peer: peer) }
            }
        }
        Log.info("http listening on \(address)")
    }

    public func stop() {
        running = false
        if fd >= 0 { shutdown(fd, SHUT_RDWR); close(fd); fd = -1 }
        // The socket file is removed only while it is still the one this
        // server bound (another process may have bound the path since).
        if case let .unix(path) = address, let mine = boundFile {
            var there = stat()
            if lstat(path, &there) == 0, there.st_dev == mine.0, there.st_ino == mine.1 { unlink(path) }
            boundFile = nil
        }
    }

    private static func describe(_ storage: inout sockaddr_storage) -> String {
        if storage.ss_family == sa_family_t(AF_INET) {
            return withUnsafePointer(to: &storage) {
                $0.withMemoryRebound(to: sockaddr_in.self, capacity: 1) { sin in
                    var buf = [CChar](repeating: 0, count: Int(INET_ADDRSTRLEN))
                    var a = sin.pointee.sin_addr
                    inet_ntop(AF_INET, &a, &buf, socklen_t(INET_ADDRSTRLEN))
                    return String(cString: buf)
                }
            }
        }
        return "local"
    }

    private func serve(_ client: Int32, peer: String) {
        var timeout = timeval(tv_sec: 30, tv_usec: 0)
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, socklen_t(MemoryLayout<timeval>.size))
        // A client that stops reading does not hold this thread forever.
        var sendTimeout = timeval(tv_sec: 60, tv_usec: 0)
        setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &sendTimeout, socklen_t(MemoryLayout<timeval>.size))
        let writer = ResponseWriter(fd: client)
        defer { writer.finish(); close(client) }
        var buffer = Data()
        var chunk = [UInt8](repeating: 0, count: 16384)
        var headerEnd: Range<Data.Index>?
        while headerEnd == nil {
            let n = read(client, &chunk, chunk.count)
            if n <= 0 { return }
            buffer.append(chunk, count: n)
            headerEnd = buffer.range(of: Data("\r\n\r\n".utf8))
            if headerEnd == nil && buffer.count > 65536 { writer.json(431, ["error": "headers_too_large"]); return }
        }
        guard let end = headerEnd,
              let head = String(data: buffer[buffer.startIndex..<end.lowerBound], encoding: .utf8) else { return }
        var lines = head.components(separatedBy: "\r\n")
        let requestLine = lines.removeFirst().split(separator: " ")
        guard requestLine.count >= 2 else { writer.json(400, ["error": "bad_request"]); return }
        var headers: [String: String] = [:]
        for line in lines {
            guard let colon = line.firstIndex(of: ":") else { continue }
            headers[line[..<colon].trimmingCharacters(in: .whitespaces).lowercased()] =
                line[line.index(after: colon)...].trimmingCharacters(in: .whitespaces)
        }
        var stream: BodyStream?
        var length = 0
        if let te = headers["transfer-encoding"] {
            guard acceptsChunked, te.lowercased() == "chunked", headers["content-length"] == nil else {
                writer.json(411, ["error": "length_required"]); return
            }
            if headers["expect"]?.lowercased() == "100-continue" { writer.interim("HTTP/1.1 100 Continue\r\n\r\n") }
            stream = BodyStream(fd: client, buffered: Data(buffer[end.upperBound...]), limit: maxBody)
        } else {
            length = Int(headers["content-length"] ?? "0") ?? -1
            guard length >= 0, length <= maxBody else { writer.json(413, ["error": "body_size"]); return }
        }
        var body = stream == nil ? buffer[end.upperBound...] : Data()[...]
        while body.count < length {
            let n = read(client, &chunk, min(chunk.count, length - body.count))
            if n <= 0 { return }
            body.append(contentsOf: chunk[0..<n])
        }
        let target = String(requestLine[1])
        var path = target
        var query: [String: String] = [:]
        if let q = target.firstIndex(of: "?") {
            path = String(target[..<q])
            for pair in target[target.index(after: q)...].split(separator: "&") {
                let kv = pair.split(separator: "=", maxSplits: 1).map { String($0).removingPercentEncoding ?? String($0) }
                query[kv[0]] = kv.count > 1 ? kv[1] : ""
            }
        }
        let request = Request(method: String(requestLine[0]), target: target, path: path, query: query, headers: headers,
                              body: Data(body.prefix(length)), peer: peer, stream: stream)
        handler(request, writer)
    }
}

/// Writes one answer: either whole (json/send) or as a stream (begin/write).
public final class ResponseWriter {
    private let fd: Int32
    private var started = false
    private var chunked = false
    private var ended = false
    public private(set) var status = 0
    public private(set) var bytesOut = 0
    /// A write failed: the client has gone (or stopped reading).
    public private(set) var broken = false

    init(fd: Int32) { self.fd = fd }

    static func reason(_ status: Int) -> String {
        switch status {
        case 200: return "OK"
        case 400: return "Bad Request"
        case 401: return "Unauthorized"
        case 403: return "Forbidden"
        case 404: return "Not Found"
        case 413: return "Payload Too Large"
        case 409: return "Conflict"
        case 429: return "Too Many Requests"
        case 500: return "Internal Server Error"
        case 502: return "Bad Gateway"
        case 503: return "Service Unavailable"
        default: return "Status"
        }
    }

    public func begin(_ status: Int, headers: [String: String]) {
        guard !started else { return }
        started = true
        self.status = status
        var head = "HTTP/1.1 \(status) \(Self.reason(status))\r\nConnection: close\r\n"
        for (k, v) in headers { head += "\(k): \(v)\r\n" }
        head += "\r\n"
        raw(Data(head.utf8))
    }

    public func write(_ data: Data) {
        raw(data)
        bytesOut += data.count
    }

    /// Starts an answer whose body is sent in chunks (chunk, then endChunks).
    public func beginChunked(_ status: Int, headers: [String: String]) {
        var all = headers
        all["Transfer-Encoding"] = "chunked"
        begin(status, headers: all)
        chunked = true
    }

    /// One chunk of a chunked answer, in a single write.
    public func chunk(_ data: Data) {
        guard chunked, !ended, !data.isEmpty else { return }
        var out = Data(String(data.count, radix: 16).utf8)
        out.append(contentsOf: [13, 10])
        out.append(data)
        out.append(contentsOf: [13, 10])
        raw(out)
        bytesOut += data.count
    }

    public func endChunks() {
        guard chunked, !ended else { return }
        ended = true
        raw(Data("0\r\n\r\n".utf8))
    }

    /// An interim answer (100 Continue) before the final one.
    func interim(_ text: String) { raw(Data(text.utf8)) }

    public func send(_ status: Int, body: Data, type: String = "application/json", headers: [String: String] = [:]) {
        var all = headers
        all["Content-Type"] = type
        all["Content-Length"] = String(body.count)
        begin(status, headers: all)
        write(body)
    }

    public func json(_ status: Int, _ value: Any, headers: [String: String] = [:]) {
        send(status, body: JSON.data(value), headers: headers)
    }

    func finish() {
        if !started { json(500, ["error": "no_answer"]) }
        if chunked { endChunks() }
    }

    private func raw(_ data: Data) {
        guard !broken else { return }
        data.withUnsafeBytes { buf in
            var offset = 0
            while offset < buf.count {
                let n = Darwin.write(fd, buf.baseAddress!.advanced(by: offset), buf.count - offset)
                if n <= 0 {
                    if n < 0 && errno == EINTR { continue }
                    broken = true
                    return
                }
                offset += n
            }
        }
    }
}

/// The body of a request sent with "Transfer-Encoding: chunked", read from
/// the connection as it arrives (an ANet Card streams audio while the user
/// speaks). Not thread-safe: one reader.
public final class BodyStream {
    private let fd: Int32
    private var buffer: Data
    private let limit: Int
    private var remaining = 0      // bytes left in the current chunk
    private var needCRLF = false   // the CRLF after a chunk's data
    public private(set) var finished = false
    public private(set) var total = 0

    init(fd: Int32, buffered: Data, limit: Int) {
        self.fd = fd
        self.buffer = buffered
        self.limit = limit
    }

    /// Reads more bytes from the connection into the buffer.
    private func fill() throws {
        var chunk = [UInt8](repeating: 0, count: 16384)
        while true {
            let n = read(fd, &chunk, chunk.count)
            if n > 0 { buffer.append(chunk, count: n); return }
            if n < 0 && errno == EINTR { continue }
            throw ServiceError(400, n == 0 ? "body_incomplete" : "body_timeout")
        }
    }

    private func line() throws -> String {
        while true {
            if let r = buffer.range(of: Data([13, 10])) {
                let text = String(decoding: buffer[buffer.startIndex..<r.lowerBound], as: UTF8.self)
                buffer.removeSubrange(buffer.startIndex..<r.upperBound)
                return text
            }
            guard buffer.count < 4096 else { throw ServiceError(400, "bad_chunk") }
            try fill()
        }
    }

    /// The next piece of the body (at most 64 KB), or nil at its end.
    public func next() throws -> Data? {
        if finished { return nil }
        while remaining == 0 {
            if needCRLF {
                guard try line().isEmpty else { throw ServiceError(400, "bad_chunk") }
                needCRLF = false
            }
            let head = try line()
            let sizeText = head.split(separator: ";", maxSplits: 1).first.map { $0.trimmingCharacters(in: .whitespaces) } ?? ""
            guard let size = Int(sizeText, radix: 16), size >= 0 else { throw ServiceError(400, "bad_chunk") }
            if size == 0 {
                while try !line().isEmpty {}   // trailers
                finished = true
                return nil
            }
            guard total + size <= limit else { throw ServiceError(413, "body_size") }
            remaining = size
            needCRLF = true
        }
        if buffer.isEmpty { try fill() }
        let n = min(remaining, buffer.count, 65536)
        let piece = Data(buffer.prefix(n))
        buffer.removeFirst(n)
        remaining -= n
        total += n
        return piece
    }

    /// The whole body (at most max bytes).
    public func readAll(max: Int) throws -> Data {
        var out = Data()
        while let piece = try next() {
            out.append(piece)
            if out.count > max { throw ServiceError(413, "body_size") }
        }
        return out
    }

    /// Reads and discards the rest of the body, within limits, so that an
    /// early answer reaches a client that is still sending.
    public func drain(maxBytes: Int = 4 << 20, seconds: TimeInterval = 40) {
        let deadline = Date().addingTimeInterval(seconds)
        var seen = 0
        while Date() < deadline, seen < maxBytes, let piece = try? next() { seen += piece.count }
    }
}

/// A plain HTTP client for loopback services (the node's control and A2A
/// interfaces): Host names the loopback address exactly and no proxy applies.
public enum LoopbackHTTP {
    public struct Head {
        public var status: Int
        public var headers: [String: String]
    }

    /// Sends one request; the answer's body is delivered in pieces to onBody.
    public static func request(host: String = "127.0.0.1", port: UInt16, method: String, target: String,
                               headers: [String: String], body: Data?, timeout: Int = 330,
                               onHead: (Head) -> Void, onBody: (Data) -> Void) throws {
        let fd = socket(AF_INET, SOCK_STREAM, 0)
        guard fd >= 0 else { throw ServiceError(502, "socket") }
        defer { close(fd) }
        var tv = timeval(tv_sec: timeout, tv_usec: 0)
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))
        var noSigPipe: Int32 = 1
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &noSigPipe, socklen_t(MemoryLayout<Int32>.size))
        var addr = sockaddr_in()
        addr.sin_family = sa_family_t(AF_INET)
        addr.sin_port = port.bigEndian
        addr.sin_addr.s_addr = inet_addr(host)
        let ok = withUnsafePointer(to: &addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { connect(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) }
        }
        guard ok == 0 else { throw ServiceError(502, "node_unreachable", "\(host):\(port)") }
        var head = "\(method) \(target) HTTP/1.0\r\nHost: \(host):\(port)\r\n"
        for (k, v) in headers { head += "\(k): \(v)\r\n" }
        head += "Content-Length: \(body?.count ?? 0)\r\n\r\n"
        var out = Data(head.utf8)
        if let body { out.append(body) }
        try out.withUnsafeBytes { buf in
            var offset = 0
            while offset < buf.count {
                let n = Darwin.write(fd, buf.baseAddress!.advanced(by: offset), buf.count - offset)
                if n <= 0 { throw ServiceError(502, "node_write") }
                offset += n
            }
        }
        var buffer = Data()
        var chunk = [UInt8](repeating: 0, count: 16384)
        var headDone = false
        while true {
            let n = read(fd, &chunk, chunk.count)
            if n <= 0 { break }
            if headDone {
                onBody(Data(chunk[0..<n]))
                continue
            }
            buffer.append(chunk, count: n)
            guard let end = buffer.range(of: Data("\r\n\r\n".utf8)) else { continue }
            let text = String(decoding: buffer[buffer.startIndex..<end.lowerBound], as: UTF8.self)
            var lines = text.components(separatedBy: "\r\n")
            let status = Int(lines.removeFirst().split(separator: " ").dropFirst().first ?? "0") ?? 0
            var hs: [String: String] = [:]
            for line in lines {
                guard let colon = line.firstIndex(of: ":") else { continue }
                hs[line[..<colon].lowercased()] = line[line.index(after: colon)...].trimmingCharacters(in: .whitespaces)
            }
            headDone = true
            onHead(Head(status: status, headers: hs))
            let rest = buffer[end.upperBound...]
            if !rest.isEmpty { onBody(Data(rest)) }
        }
        if !headDone { throw ServiceError(502, "node_no_answer") }
    }

    /// The whole answer in memory.
    public static func fetch(port: UInt16, method: String, target: String, headers: [String: String] = [:],
                             body: Data? = nil, timeout: Int = 60) throws -> (Int, Data) {
        var status = 0
        var data = Data()
        try request(port: port, method: method, target: target, headers: headers, body: body, timeout: timeout,
                    onHead: { status = $0.status }, onBody: { data.append($0) })
        return (status, data)
    }
}
