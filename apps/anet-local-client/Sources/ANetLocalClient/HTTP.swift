import Foundation
import Network

/// Where the gateway can be reached: an address and port, or a Bonjour
/// service that Network resolves when it connects.
enum GatewayAddress: Sendable, Hashable, CustomStringConvertible {
    case host(String, UInt16)
    case service(name: String, type: String, domain: String)

    var endpoint: NWEndpoint {
        switch self {
        case let .host(h, p):
            return .hostPort(host: NWEndpoint.Host(h), port: NWEndpoint.Port(rawValue: p) ?? NWEndpoint.Port(integerLiteral: 47300))
        case let .service(name, type, domain):
            return .service(name: name, type: type, domain: domain, interface: nil)
        }
    }

    var hostHeader: String {
        switch self {
        case let .host(h, p): return h.contains(":") ? "[\(h)]:\(p)" : "\(h):\(p)"
        case .service: return "anet-local-gateway"
        }
    }

    /// The host of an address (nil for a Bonjour service).
    var hostName: String? {
        if case let .host(h, _) = self { return h }
        return nil
    }

    var description: String {
        switch self {
        case .host: return hostHeader
        case let .service(name, type, _): return "\(name).\(type)"
        }
    }
}

struct HTTPHead: Sendable, Equatable {
    var status: Int
    /// Header names in lower case.
    var headers: [String: String]
}

/// One request. The target is sent exactly as given (it is what the
/// signature covers); the gateway closes the connection after each answer.
struct HTTPRequest: Sendable {
    var method: String
    var target: String
    var headers: [(String, String)] = []
    /// A body of known length; nil without a body or with a chunked upload.
    var body: Data?
    /// The body is uploaded in chunks as it arrives (Transfer-Encoding: chunked).
    var chunked = false

    func head(host: String) -> Data {
        var s = "\(method) \(target) HTTP/1.1\r\nHost: \(host)\r\nConnection: close\r\n"
        for (k, v) in headers { s += "\(k): \(v)\r\n" }
        s += chunked ? "Transfer-Encoding: chunked\r\n" : "Content-Length: \(body?.count ?? 0)\r\n"
        s += "\r\n"
        return Data(s.utf8)
    }
}

/// A connection that was never established: the request was not sent, so
/// the caller may try another path.
struct ConnectFailed: Error {
    let error: ANetLocalError
}

enum HTTPPiece: Sendable {
    case head(HTTPHead)
    case body(Data)
}

/// Resumes a continuation once, whichever side comes first.
final class Once<T: Sendable>: @unchecked Sendable {
    private let lock = NSLock()
    private var continuation: CheckedContinuation<T, Never>?
    private var early: T?
    private var done = false

    func wait(_ c: CheckedContinuation<T, Never>) {
        lock.lock()
        if done, let v = early {
            early = nil
            lock.unlock()
            c.resume(returning: v)
        } else {
            continuation = c
            lock.unlock()
        }
    }

    @discardableResult
    func resume(_ value: T) -> Bool {
        lock.lock()
        guard !done else { lock.unlock(); return false }
        done = true
        if let c = continuation {
            continuation = nil
            lock.unlock()
            c.resume(returning: value)
        } else {
            early = value
            lock.unlock()
        }
        return true
    }
}

/// One TCP connection (Network framework). Errors are mapped to
/// `ANetLocalError`; when this side ends the connection (time-out,
/// cancellation) that reason wins over the network's.
final class HTTPConnection: @unchecked Sendable {
    private let connection: NWConnection
    private let queue = DispatchQueue(label: "cn.org.agentnetwork.anetlocal.client.connection")
    private let lock = NSLock()
    private var endReason: ANetLocalError?
    private var eof = false

    init(_ address: GatewayAddress) {
        let tcp = NWProtocolTCP.Options()
        tcp.noDelay = true
        let parameters = NWParameters(tls: nil, tcp: tcp)
        parameters.includePeerToPeer = false
        connection = NWConnection(to: address.endpoint, using: parameters)
    }

    /// Connects; fails with `.unreachable`-like errors when the gateway does
    /// not accept the connection within `timeout` seconds.
    func open(timeout: TimeInterval) async throws {
        let once = Once<ANetLocalError?>()
        let result: ANetLocalError? = await withTaskCancellationHandler {
            await withCheckedContinuation { (c: CheckedContinuation<ANetLocalError?, Never>) in
                once.wait(c)
                if Task.isCancelled { once.resume(.cancelled); return }
                connection.stateUpdateHandler = { [weak self] state in
                    switch state {
                    case .ready:
                        once.resume(nil)
                    case let .waiting(error), let .failed(error):
                        if once.resume(.connection(Self.describe(error))) { self?.connection.cancel() }
                    case .cancelled:
                        once.resume(self?.reason ?? .cancelled)
                    default:
                        break
                    }
                }
                connection.start(queue: queue)
                queue.asyncAfter(deadline: .now() + timeout) { [weak self] in
                    if once.resume(.timedOut) { self?.connection.cancel() }
                }
            }
        } onCancel: {
            if once.resume(.cancelled) { self.end(.cancelled) }
        }
        if let result { throw result }
    }

    /// Ends the connection after `seconds` with `.timedOut`.
    func arm(_ seconds: TimeInterval) {
        queue.asyncAfter(deadline: .now() + seconds) { [weak self] in self?.end(.timedOut) }
    }

    func write(_ data: Data) async throws {
        let error: ANetLocalError? = await withCheckedContinuation { c in
            connection.send(content: data, completion: .contentProcessed { [weak self] error in
                c.resume(returning: error.map { self?.reason ?? .connection(Self.describe($0)) })
            })
        }
        if let error { throw error }
    }

    /// The next bytes of the answer; nil when the gateway has closed the connection.
    func read() async throws -> Data? {
        if lock.withLock({ eof }) { return nil }
        let (data, error): (Data?, ANetLocalError?) = await withCheckedContinuation { c in
            connection.receive(minimumIncompleteLength: 1, maximumLength: 64 << 10) { [weak self] content, _, isComplete, error in
                if isComplete { self?.lock.withLock { self?.eof = true } }
                if let content, !content.isEmpty { c.resume(returning: (content, nil)); return }
                if isComplete { c.resume(returning: (nil, nil)); return }
                if let error { c.resume(returning: (nil, self?.reason ?? .connection(Self.describe(error)))); return }
                c.resume(returning: (Data(), nil))
            }
        }
        if let error { throw error }
        return data
    }

    /// Ends the connection, recording why (the first reason is kept).
    func end(_ reason: ANetLocalError) {
        lock.withLock { if endReason == nil { endReason = reason } }
        connection.cancel()
    }

    func close() { connection.cancel() }

    var reason: ANetLocalError? { lock.withLock { endReason } }

    /// The error to report for `error` raised while this connection was in use.
    func mapped(_ error: any Error) -> any Error {
        if error is ConnectFailed { return error }
        if let r = reason { return r }
        if let e = error as? ANetLocalError { return e }
        if error is CancellationError { return ANetLocalError.cancelled }
        return ANetLocalError.connection(String(describing: error))
    }

    static func describe(_ error: NWError) -> String {
        switch error {
        case let .posix(code): return "POSIX \(code.rawValue)"
        case let .dns(code): return "DNS \(code)"
        case let .tls(status): return "TLS \(status)"
        default: return "network error"
        }
    }
}

enum HTTP {
    /// One request and its answer as it arrives. With `upload`, the body is
    /// sent in chunks as the stream yields them, while the answer is read.
    /// A connection that cannot be opened ends the stream with `ConnectFailed`.
    static func exchange(_ request: HTTPRequest, upload: AsyncStream<Data>? = nil, to address: GatewayAddress,
                         connectTimeout: TimeInterval, timeout: TimeInterval) -> AsyncThrowingStream<HTTPPiece, any Error> {
        let (stream, continuation) = AsyncThrowingStream<HTTPPiece, any Error>.makeStream()
        let conn = HTTPConnection(address)
        let task = Task {
            do {
                try await conn.open(timeout: connectTimeout)
            } catch {
                conn.close()
                let e = (error as? ANetLocalError) ?? .connection(String(describing: error))
                continuation.finish(throwing: e == .cancelled ? e : ConnectFailed(error: e))
                return
            }
            conn.arm(timeout)
            var uploader: Task<Void, Never>?
            do {
                try await conn.write(request.head(host: address.hostHeader))
                if let body = request.body, !body.isEmpty { try await conn.write(body) }
                if request.chunked {
                    let source = upload ?? AsyncStream { $0.finish() }
                    uploader = Task {
                        do {
                            for await piece in source where !piece.isEmpty {
                                if Task.isCancelled { return }
                                try await conn.write(chunk(piece))
                            }
                            if !Task.isCancelled { try await conn.write(Data("0\r\n\r\n".utf8)) }
                        } catch {
                            // The reading side reports what went wrong.
                        }
                    }
                }
                var parser = ResponseParser()
                reading: while true {
                    let data = try await conn.read()
                    let events: [ResponseParser.Event]
                    if let data { events = try parser.feed(data) } else { events = try parser.finish() }
                    for event in events {
                        switch event {
                        case let .head(h): continuation.yield(.head(h))
                        case let .body(d): continuation.yield(.body(d))
                        case .end: break reading
                        }
                    }
                    if data == nil { break }
                }
                uploader?.cancel()
                conn.close()
                continuation.finish()
            } catch {
                uploader?.cancel()
                let e = conn.mapped(error)
                conn.close()
                continuation.finish(throwing: e)
            }
        }
        continuation.onTermination = { termination in
            if case .cancelled = termination {
                task.cancel()
                conn.end(.cancelled)
            }
        }
        return stream
    }

    /// One request and its whole answer (at most `maxBody` bytes).
    static func send(_ request: HTTPRequest, to address: GatewayAddress, connectTimeout: TimeInterval, timeout: TimeInterval,
                     maxBody: Int = 128 << 20) async throws -> (HTTPHead, Data) {
        var head: HTTPHead?
        var body = Data()
        for try await piece in exchange(request, to: address, connectTimeout: connectTimeout, timeout: timeout) {
            switch piece {
            case let .head(h): head = h
            case let .body(d):
                body.append(d)
                if body.count > maxBody { throw ANetLocalError.invalidResponse("answer too large") }
            }
        }
        guard let head else { throw ANetLocalError.invalidResponse("no answer") }
        return (head, body)
    }

    static func chunk(_ piece: Data) -> Data {
        var d = Data((String(piece.count, radix: 16) + "\r\n").utf8)
        d.append(piece)
        d.append(contentsOf: [13, 10])
        return d
    }
}

/// Reads an HTTP/1.1 answer: the head, then a body of known length, a
/// chunked body, or a body that ends with the connection. Interim answers
/// (1xx) are skipped.
struct ResponseParser {
    enum Event: Equatable {
        case head(HTTPHead)
        case body(Data)
        case end
    }

    private enum Mode { case length(Int), chunked, close }
    private enum ChunkState { case size, data(Int), dataEnd, trailer }

    private var buffer: [UInt8] = []
    private var head: HTTPHead?
    private var mode: Mode = .close
    private var chunk: ChunkState = .size
    private var ended = false
    static let maxHead = 64 << 10

    mutating func feed(_ data: Data) throws -> [Event] {
        buffer.append(contentsOf: data)
        var out: [Event] = []
        parsing: while !ended {
            guard let _ = head else {
                guard let end = headEnd() else {
                    if buffer.count > Self.maxHead { throw ANetLocalError.invalidResponse("head too large") }
                    break parsing
                }
                let text = String(decoding: buffer[0..<end], as: UTF8.self)
                buffer.removeFirst(end + 4)
                let h = try Self.parseHead(text)
                if (100..<200).contains(h.status) { continue }
                head = h
                out.append(.head(h))
                if h.headers["transfer-encoding"]?.lowercased().contains("chunked") == true {
                    mode = .chunked
                } else if let n = h.headers["content-length"].flatMap({ Int($0.trimmingCharacters(in: .whitespaces)) }), n >= 0 {
                    mode = .length(n)
                    if n == 0 { ended = true; out.append(.end) }
                } else {
                    mode = .close
                }
                continue
            }
            switch mode {
            case let .length(n):
                guard !buffer.isEmpty else { break parsing }
                let take = min(n, buffer.count)
                out.append(.body(Data(buffer[0..<take])))
                buffer.removeFirst(take)
                mode = .length(n - take)
                if n - take == 0 { ended = true; out.append(.end) }
            case .close:
                if !buffer.isEmpty {
                    out.append(.body(Data(buffer)))
                    buffer.removeAll()
                }
                break parsing
            case .chunked:
                switch chunk {
                case .size:
                    guard let line = takeLine() else { break parsing }
                    let digits = line.split(separator: ";").first.map { String($0).trimmingCharacters(in: .whitespaces) } ?? ""
                    guard let size = Int(digits, radix: 16), size >= 0 else { throw ANetLocalError.invalidResponse("chunk size") }
                    chunk = size == 0 ? .trailer : .data(size)
                case let .data(n):
                    guard !buffer.isEmpty else { break parsing }
                    let take = min(n, buffer.count)
                    out.append(.body(Data(buffer[0..<take])))
                    buffer.removeFirst(take)
                    chunk = n - take == 0 ? .dataEnd : .data(n - take)
                case .dataEnd:
                    guard let line = takeLine() else { break parsing }
                    guard line.isEmpty else { throw ANetLocalError.invalidResponse("chunk end") }
                    chunk = .size
                case .trailer:
                    guard let line = takeLine() else { break parsing }
                    if line.isEmpty { ended = true; out.append(.end) }
                }
            }
        }
        return out
    }

    /// The connection has closed: ends a body that runs to the close.
    mutating func finish() throws -> [Event] {
        if ended { return [] }
        guard head != nil else { throw ANetLocalError.invalidResponse("the connection closed before the answer") }
        if case .close = mode {
            ended = true
            return [.end]
        }
        throw ANetLocalError.invalidResponse("the connection closed in the middle of the answer")
    }

    private func headEnd() -> Int? {
        guard buffer.count >= 4 else { return nil }
        for i in 0...(buffer.count - 4) where buffer[i] == 13 && buffer[i + 1] == 10 && buffer[i + 2] == 13 && buffer[i + 3] == 10 {
            return i
        }
        return nil
    }

    private mutating func takeLine() -> String? {
        guard buffer.count >= 2 else { return nil }
        for i in 0...(buffer.count - 2) where buffer[i] == 13 && buffer[i + 1] == 10 {
            let line = String(decoding: buffer[0..<i], as: UTF8.self)
            buffer.removeFirst(i + 2)
            return line
        }
        if buffer.count > 4096 { buffer.removeAll() }
        return nil
    }

    static func parseHead(_ text: String) throws -> HTTPHead {
        let lines = text.components(separatedBy: "\r\n")
        let status = lines.first?.split(separator: " ", maxSplits: 2)
        guard let status, status.count >= 2, status[0].hasPrefix("HTTP/1."), let code = Int(status[1]) else {
            throw ANetLocalError.invalidResponse("status line")
        }
        var headers: [String: String] = [:]
        for line in lines.dropFirst() {
            guard let colon = line.firstIndex(of: ":") else { continue }
            headers[line[..<colon].lowercased()] = line[line.index(after: colon)...].trimmingCharacters(in: .whitespaces)
        }
        return HTTPHead(status: code, headers: headers)
    }
}
