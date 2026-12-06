import CryptoKit
import Foundation
#if canImport(Darwin)
import Darwin
#endif

/// Connects a card to this Mac without a cable or a key file.
///
/// 1. The card broadcasts "ANET1 GW? <card>" on UDP 47211; this Mac answers
///    "ANET1 GW <port> <open> <id> <name>" while pairing is open, or to a card
///    it already knows (so a card finds the Mac again after its address
///    changes; <id> is this gateway's stable id, <name> is for display).
/// 2. The card sends its X25519 key to POST /v1/pair/hello and receives this
///    Mac's key. Both sides derive the same six-digit code from the shared
///    secret and show it; a party in the middle would make the codes differ.
/// 3. The user confirms on the Mac and presses A on the card; the card proves
///    it holds the derived secret (POST /v1/pair/confirm). The card's request
///    secret is HKDF(shared, salt = card key | Mac key); it never travels.
public final class Pairing {
    public struct Session {
        public var id: String
        public var card: String
        public var cardKey: Data
        public var macKey: Data
        public var secret: Data
        public var code: String
        public var created: Date
        /// The card's own ANet AID (card_aid in the hello), if it sent one.
        public var cardAID = ""
        public var confirmedHere = false
        public var rejected = false
        public var done = false
    }

    let gateway: Gateway
    private var sessions: [String: Session] = [:]
    private let lock = NSLock()
    public private(set) var openUntil: Date?
    public private(set) var window: TimeInterval = 180
    private var udp: Int32 = -1
    public var onChange: (() -> Void)?
    /// The last discovery reply that could not be sent (macOS refuses local
    /// network traffic until the user allows it for this app).
    public private(set) var sendError: (Date, String)?
    /// Bonjour advertisement of the gateway, and whether macOS lets this
    /// app use the local network (it filters the cards' broadcasts until the
    /// user allows it).
    public let lanWatch: LocalNetworkWatch
    public private(set) var lastQuery: (Date, String, String)?   // when, card, from

    /// A stable id for this gateway (8 hex digits), made on first run.
    public let gatewayID: String

    public init(gateway: Gateway) {
        self.gateway = gateway
        if let id = gateway.store.setting("gateway.id") as? String, id.count == 8 {
            gatewayID = id
        } else {
            gatewayID = randomHex(4)
            gateway.store.setSetting("gateway.id", gatewayID)
        }
        lanWatch = LocalNetworkWatch(gatewayID: gatewayID, name: Self.displayName, port: gateway.port)
    }

    static var displayName: String { Host.current().localizedName ?? "Mac" }

    public var isOpen: Bool { (openUntil ?? .distantPast) > Date() }

    public func open(seconds: TimeInterval = 180) {
        lock.lock()
        openUntil = Date().addingTimeInterval(seconds)
        window = seconds
        sessions = sessions.filter { !$0.value.done && Date().timeIntervalSince($0.value.created) < 300 }
        lock.unlock()
        Log.info("pairing open for \(Int(seconds)) s")
        onChange?()
        lanWatch.setPairing(open: true)
        DispatchQueue.global(qos: .utility).asyncAfter(deadline: .now() + seconds + 0.5) { [weak self] in
            guard let self, !self.isOpen else { return }
            self.lanWatch.setPairing(open: false)
            self.onChange?()
        }
    }

    public func close() {
        lock.lock()
        openUntil = nil
        lock.unlock()
        lanWatch.setPairing(open: false)
        onChange?()
    }

    /// "allowed", "denied" or "unknown". A query that arrived from a card is
    /// proof of access; a reply that could not be sent is proof of the opposite.
    var lanState: String {
        if sendError != nil { return "denied" }
        if let q = lastQuery, Date().timeIntervalSince(q.0) < 600 { return "allowed" }
        return lanWatch.verdict.rawValue
    }

    public func state() -> JSONObject {
        lock.lock(); defer { lock.unlock() }
        return ["open": isOpen, "until": openUntil?.timeIntervalSince1970 ?? 0, "window": window,
                "localNetwork": ["ok": lanState != "denied", "state": lanState,
                                 "checked": lanWatch.since.timeIntervalSince1970,
                                 "error": sendError?.1 ?? lanWatch.detail,
                                 "lastQuery": lastQuery.map { ["at": $0.0.timeIntervalSince1970, "card": $0.1, "from": $0.2] } ?? [:]],
                "sessions": sessions.values.sorted { $0.created < $1.created }.map {
                    ["id": $0.id, "card": $0.card, "code": $0.code, "confirmed": $0.confirmedHere, "done": $0.done,
                     "rejected": $0.rejected, "created": $0.created.timeIntervalSince1970, "aid": $0.cardAID]
                }]
    }

    public func confirm(_ id: String, accept: Bool) throws {
        lock.lock()
        defer { lock.unlock(); onChange?() }
        guard var s = sessions[id] else { throw ServiceError(404, "no_such_session") }
        if accept { s.confirmedHere = true } else { s.rejected = true }
        sessions[id] = s
    }

    // MARK: UDP discovery

    public func startDiscovery(port: UInt16 = 47211) {
        udp = socket(AF_INET, SOCK_DGRAM, 0)
        guard udp >= 0 else { return }
        var yes: Int32 = 1
        setsockopt(udp, SOL_SOCKET, SO_REUSEADDR, &yes, socklen_t(MemoryLayout<Int32>.size))
        setsockopt(udp, SOL_SOCKET, SO_REUSEPORT, &yes, socklen_t(MemoryLayout<Int32>.size))
        var addr = sockaddr_in()
        addr.sin_family = sa_family_t(AF_INET)
        addr.sin_port = port.bigEndian
        addr.sin_addr.s_addr = INADDR_ANY
        let ok = withUnsafePointer(to: &addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { bind(udp, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) }
        }
        guard ok == 0 else { Log.info("discovery bind failed: \(String(cString: strerror(errno)))"); return }
        let fd = udp
        Thread.detachNewThread { [weak self] in
            var buf = [UInt8](repeating: 0, count: 512)
            while true {
                var from = sockaddr_in()
                var len = socklen_t(MemoryLayout<sockaddr_in>.size)
                let n = withUnsafeMutablePointer(to: &from) {
                    $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { recvfrom(fd, &buf, buf.count, 0, $0, &len) }
                }
                if n < 0 {
                    if errno == EINTR || errno == EAGAIN { continue }
                    Log.info("discovery stopped: \(String(cString: strerror(errno)))")
                    return
                }
                guard n > 0, let self else { continue }
                let text = String(decoding: buf[0..<n], as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines)
                let words = text.split(separator: " ").map(String.init)
                guard words.count >= 3, words[0] == "ANET1", words[1] == "GW?" else { continue }
                let card = words[2].uppercased()
                let known = Secrets.has("card.\(card)")
                guard self.isOpen || known else { continue }
                // The name ends the line; it is cut to 32 bytes on a character boundary.
                var name = ""
                for ch in Self.displayName where name.utf8.count + String(ch).utf8.count <= 32 { name.append(ch) }
                let reply = "ANET1 GW \(self.gateway.port) \(self.isOpen ? 1 : 0) \(self.gatewayID) \(name)"
                let sent = reply.withCString { p in
                    withUnsafePointer(to: &from) {
                        $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { sendto(fd, p, strlen(p), 0, $0, len) }
                    }
                }
                var addr = from.sin_addr
                var host = [CChar](repeating: 0, count: Int(INET_ADDRSTRLEN))
                inet_ntop(AF_INET, &addr, &host, socklen_t(INET_ADDRSTRLEN))
                let peer = String(cString: host)
                let firstOfKind = self.lastQuery.map { Date().timeIntervalSince($0.0) > 10 || $0.1 != card } ?? true
                self.lastQuery = (Date(), card, peer)
                if sent < 0 {
                    let why = String(cString: strerror(errno))
                    self.sendError = (Date(), why)
                    if firstOfKind { Log.info("discovery: cannot answer \(card) at \(peer): \(why) (local network access for ANet Local may be off)") }
                    self.onChange?()
                } else {
                    if self.sendError != nil { self.sendError = nil; self.onChange?() }
                    if firstOfKind { Log.info("discovery: answered \(card) at \(peer) (pairing \(self.isOpen ? "open" : "closed"))") }
                }
            }
        }
        Log.info("discovery listening on udp \(port)")
        lanWatch.onChange = { [weak self] in self?.onChange?() }
        lanWatch.start()
    }

    // MARK: HTTP (on the gateway port; not signed: this is how a card gets its secret)

    public static func code(cardKey: Data, macKey: Data, shared: Data) -> String {
        var h = SHA256()
        h.update(data: Data("ANET-PAIR-SAS-V1".utf8))
        h.update(data: cardKey)
        h.update(data: macKey)
        h.update(data: shared)
        let d = Array(h.finalize())
        let v = (UInt32(d[0]) << 24 | UInt32(d[1]) << 16 | UInt32(d[2]) << 8 | UInt32(d[3])) % 1_000_000
        return String(format: "%06u", v)
    }

    public static func secret(cardKey: Data, macKey: Data, shared: SharedSecret) -> Data {
        let key = shared.hkdfDerivedSymmetricKey(using: SHA256.self, salt: cardKey + macKey,
                                                 sharedInfo: Data("ANET-CARD-SECRET-V1".utf8), outputByteCount: 32)
        return key.withUnsafeBytes { Data($0) }
    }

    func handle(_ req: HTTPServer.Request, _ w: ResponseWriter) {
        guard req.method == "POST", let body = JSON.object(req.body) else { w.json(400, ["error": "bad_request"]); return }
        switch req.path {
        case "/v1/pair/hello":
            guard isOpen else { w.json(403, ["error": "pairing_closed"]); return }
            guard let card = body.str("card")?.uppercased(), card.range(of: "^[A-Z0-9_-]{1,32}$", options: .regularExpression) != nil,
                  let cardKey = body.str("pub").flatMap({ Data(hex: $0) }), cardKey.count == 32,
                  let peer = try? Curve25519.KeyAgreement.PublicKey(rawRepresentation: cardKey) else {
                w.json(400, ["error": "bad_key"]); return
            }
            // The card's AID: optional (earlier firmware does not send it), but
            // a malformed one is refused rather than ignored.
            let cardAID = body.str("card_aid") ?? ""
            guard cardAID.isEmpty || isAID(cardAID) else { w.json(400, ["error": "bad_card_aid"]); return }
            let mine = Curve25519.KeyAgreement.PrivateKey()
            let macKey = mine.publicKey.rawRepresentation
            guard let shared = try? mine.sharedSecretFromKeyAgreement(with: peer) else { w.json(400, ["error": "bad_key"]); return }
            let sharedBytes = shared.withUnsafeBytes { Data($0) }
            var s = Session(id: randomHex(8), card: card, cardKey: cardKey, macKey: macKey,
                            secret: Self.secret(cardKey: cardKey, macKey: macKey, shared: shared),
                            code: Self.code(cardKey: cardKey, macKey: macKey, shared: sharedBytes), created: Date())
            s.cardAID = cardAID
            lock.lock()
            if sessions.count > 16 { sessions.removeAll() }
            sessions[s.id] = s
            lock.unlock()
            Log.info("pairing hello card=\(card) session=\(s.id)\(cardAID.isEmpty ? "" : " aid=…\(cardAID.suffix(8))")")
            onChange?()
            w.json(200, ["session": s.id, "pub": macKey.hex, "name": Self.displayName, "id": gatewayID, "port": gateway.port])
        case "/v1/pair/confirm":
            lock.lock()
            let s = sessions[body.str("session") ?? ""]
            lock.unlock()
            guard var s else { w.json(404, ["error": "no_such_session"]); return }
            let mac = HMAC<SHA256>.authenticationCode(for: Data("ANET-PAIR-CONFIRM-V1\n\(s.id)".utf8), using: SymmetricKey(data: s.secret))
            guard Data(mac).hex == (body.str("proof") ?? "").lowercased() else { w.json(403, ["error": "bad_proof"]); return }
            if s.rejected { w.json(403, ["error": "rejected"]); return }
            if !s.confirmedHere { w.json(202, ["waiting": true]); return }
            do {
                try gateway.adopt(s.card, secret: s.secret.hex, aid: s.cardAID)
                s.done = true
                lock.lock()
                sessions[s.id] = s
                lock.unlock()
                Log.info("pairing done card=\(s.card)")
                onChange?()
                w.json(200, ["ok": true, "name": Self.displayName, "id": gatewayID])
            } catch {
                w.json(500, ["error": "store_failed"])
            }
        default:
            w.json(404, ["error": "not_found"])
        }
    }
}
