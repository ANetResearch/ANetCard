import CryptoKit
import Foundation
import SystemConfiguration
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
///
/// A phone pairs with a pairing offer instead of a window and a code: the
/// owner creates the offer on the Mac and the phone reads it from a QR code
/// (address, this node's AID and a one-time secret). The phone's hello and
/// the Mac's answer each carry an HMAC of their keys under the offer's
/// secret, which replaces the comparison of codes; an offer pairs one
/// device and lapses after a few minutes.
///
/// When the ANet Inbox on this Mac can take the phone, the offer also names
/// the Inbox (its AID, name and contract version), ANet Local adds the phone
/// to the Inbox's device group when it confirms the pairing, and the answer
/// says whether it did: the phone then adopts that Inbox without pairing
/// with it again (one QR code for both).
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
        /// Sessions of a pairing offer: the offer, the device's kind and name.
        public var offer = ""
        public var kind = "card"
        public var deviceName = ""
    }

    /// A one-time pairing offer for a phone. The secret stays in memory.
    public struct Offer {
        public var id: String
        public var kind: String
        public var name: String
        public var secret: Data
        public var created: Date
        public var expires: Date
        public var used: Date?
        public var device = ""
        public var withdrawn = false
        public var failures = 0

        public func state(at now: Date = Date()) -> String {
            if used != nil { return "used" }
            if withdrawn { return "withdrawn" }
            return now < expires ? "open" : "expired"
        }
    }

    /// The ANet Inbox on this Mac, as an offer names it.
    public struct OfferInbox: Equatable {
        public var aid: String
        public var name: String
        public var contract: String
        public init(aid: String, name: String, contract: String) {
            self.aid = aid
            self.name = name
            self.contract = contract
        }
    }

    /// Where the phone finds this Mac: put into the offer by the caller.
    public struct OfferContext {
        public var service: String
        public var host: String
        public var addresses: [String]
        public var port: UInt16
        public var nodeAID: String
        /// The Inbox the phone joins with the same offer; nil without one.
        public var inbox: OfferInbox?
        public init(service: String, host: String, addresses: [String], port: UInt16, nodeAID: String, inbox: OfferInbox? = nil) {
            self.service = service
            self.host = host
            self.addresses = addresses
            self.port = port
            self.nodeAID = nodeAID
            self.inbox = inbox
        }
    }

    public static let offerSeconds: ClosedRange<Double> = 60...600
    public static let offerDefaultSeconds: Double = 300
    static let maxOfferFailures = 5
    private var offers: [String: Offer] = [:]

    let gateway: Gateway
    private var sessions: [String: Session] = [:]
    private let lock = NSLock()
    public private(set) var openUntil: Date?
    public private(set) var window: TimeInterval = 180
    private var udp: Int32 = -1
    public var onChange: (() -> Void)?
    /// Adds a phone that has just paired (its AID) to the Inbox on this Mac
    /// and returns {aid, name, contract, member} for the answer, or nil when
    /// there is no Inbox it could join. Set by the engine.
    public var inboxMembership: ((String) -> JSONObject?)?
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

    /// The time; tests move it.
    var now: () -> Date = Date.init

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

    /// The Bonjour instance name of the gateway.
    public var serviceName: String { lanWatch.instanceName }

    /// This Mac's Bonjour host name ("Name.local"), or "" when it has none.
    public static var localHostName: String {
        guard let name = SCDynamicStoreCopyLocalHostName(nil) as String?, !name.isEmpty else { return "" }
        return name + ".local"
    }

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
                // Sessions of pairing offers need no code and no confirmation here: they are in "offers".
                "sessions": sessions.values.filter { $0.offer.isEmpty }.sorted { $0.created < $1.created }.map {
                    ["id": $0.id, "card": $0.card, "code": $0.code, "confirmed": $0.confirmedHere, "done": $0.done,
                     "rejected": $0.rejected, "created": $0.created.timeIntervalSince1970, "aid": $0.cardAID]
                },
                "offers": offerListLocked()]
    }

    // MARK: pairing offers (phones)

    /// Creates a pairing offer. Offers that ended more than ten minutes ago
    /// are dropped; at most eight are open at once (the oldest is withdrawn).
    public func makeOffer(kind: String, name: String = "", seconds: Double = Pairing.offerDefaultSeconds) throws -> Offer {
        guard kind == "phone" else { throw ServiceError(400, "bad_kind", "pairing offers are for phones") }
        let clean = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard clean.count <= 40 else { throw ServiceError(400, "bad_name", "at most 40 characters") }
        let span = min(max(seconds, Self.offerSeconds.lowerBound), Self.offerSeconds.upperBound)
        var secret = Data(count: 32)
        let ok = secret.withUnsafeMutableBytes { SecRandomCopyBytes(kSecRandomDefault, 32, $0.baseAddress!) }
        guard ok == errSecSuccess else { throw ServiceError(500, "random_failed") }
        let t = now()
        let offer = Offer(id: randomHex(4), kind: kind, name: clean, secret: secret, created: t, expires: t.addingTimeInterval(span))
        lock.lock()
        offers = offers.filter { $0.value.state(at: t) == "open" || t.timeIntervalSince(max($0.value.expires, $0.value.used ?? .distantPast)) < 600 }
        let open = offers.values.filter { $0.state(at: t) == "open" }.sorted { $0.created < $1.created }
        if open.count >= 8, let oldest = open.first { offers[oldest.id]?.withdrawn = true }
        offers[offer.id] = offer
        lock.unlock()
        Log.info("pairing offer \(offer.id) for a \(kind), \(Int(span)) s")
        onChange?()
        return offer
    }

    public func withdrawOffer(_ id: String) throws {
        lock.lock()
        defer { lock.unlock(); onChange?() }
        guard offers[id] != nil else { throw ServiceError(404, "no_such_offer") }
        offers[id]?.withdrawn = true
    }

    public func offer(_ id: String) -> Offer? {
        lock.lock(); defer { lock.unlock() }
        return offers[id]
    }

    /// The offers as the interface lists them: no secret.
    public func offerList() -> [JSONObject] {
        lock.lock(); defer { lock.unlock() }
        return offerListLocked()
    }

    private func offerListLocked() -> [JSONObject] {
        let t = now()
        return offers.values.sorted { $0.created > $1.created }.map { o in
            ["id": o.id, "kind": o.kind, "name": o.name, "createdAt": o.created.timeIntervalSince1970.rounded(.down),
             "expiresAt": o.expires.timeIntervalSince1970.rounded(.down), "state": o.state(at: t),
             "usedAt": o.used.map { $0.timeIntervalSince1970.rounded(.down) as Any } ?? NSNull(),
             "device": o.device.isEmpty ? NSNull() as Any : o.device as Any]
        }
    }

    /// The offer as created: everything a phone needs, as fields, as a
    /// compact URI and as a QR code of that URI (SVG).
    public func offerView(_ o: Offer, context c: OfferContext) -> JSONObject {
        let uri = Self.offerURI(o, gatewayID: gatewayID, context: c)
        return ["id": o.id, "kind": o.kind, "name": o.name, "secret": Self.base64url(o.secret),
                "createdAt": o.created.timeIntervalSince1970.rounded(.down), "expiresAt": o.expires.timeIntervalSince1970.rounded(.down),
                "seconds": Int(o.expires.timeIntervalSince(o.created).rounded()), "state": o.state(at: now()),
                "gateway": ["id": gatewayID, "service": c.service, "type": LocalNetworkWatch.serviceType, "host": c.host,
                            "addresses": c.addresses, "port": Int(c.port)],
                "node": ["aid": c.nodeAID],
                "inbox": c.inbox.map { ["aid": $0.aid, "name": $0.name, "contract": $0.contract] as JSONObject } ?? NSNull(),
                "uri": uri, "qr": QRCode.svg(uri) ?? ""]
    }

    /// anet-local://pair?v=1&k=phone&o=<offer>&s=<secret>&g=<gateway id>&n=<service>&h=<host>&a=<IPv4,…>&p=<port>&aid=<node AID>&e=<expiry>
    /// and, when the offer names the Inbox on this Mac, &ia=<Inbox AID>&in=<Inbox name>&ic=<contract>
    /// (after e; a phone that does not know them ignores them and pairs as before).
    public static func offerURI(_ o: Offer, gatewayID: String, context c: OfferContext) -> String {
        var items: [(String, String)] = [
            ("v", "1"), ("k", o.kind), ("o", o.id), ("s", base64url(o.secret)), ("g", gatewayID), ("n", c.service),
            ("h", c.host), ("a", c.addresses.joined(separator: ",")), ("p", String(c.port)), ("aid", c.nodeAID),
            ("e", String(Int(o.expires.timeIntervalSince1970))),
        ]
        if let inbox = c.inbox {
            items += [("ia", inbox.aid), ("in", inbox.name), ("ic", inbox.contract)]
        }
        var allowed = CharacterSet.alphanumerics.intersection(CharacterSet(charactersIn: Unicode.Scalar(0)...Unicode.Scalar(127)))
        allowed.insert(charactersIn: "-._~,")
        let query = items.map { "\($0.0)=\($0.1.addingPercentEncoding(withAllowedCharacters: allowed) ?? "")" }.joined(separator: "&")
        return "anet-local://pair?" + query
    }

    static func base64url(_ d: Data) -> String {
        d.base64EncodedString().replacingOccurrences(of: "+", with: "-").replacingOccurrences(of: "/", with: "_")
            .replacingOccurrences(of: "=", with: "")
    }

    /// The phone's proof in the hello: HMAC-SHA256 under the offer's secret.
    public static func offerProof(secret: Data, offer: String, devicePub: String, aid: String) -> String {
        let text = "ANET-PAIR-OFFER-V1\n\(offer)\n\(devicePub.lowercased())\n\(aid)"
        return Data(HMAC<SHA256>.authenticationCode(for: Data(text.utf8), using: SymmetricKey(data: secret))).hex
    }

    /// This Mac's proof in the answer: it knows the offer's secret too.
    public static func offerAnswerProof(secret: Data, offer: String, session: String, macPub: String, devicePub: String) -> String {
        let text = "ANET-PAIR-OFFER-MAC-V1\n\(offer)\n\(session)\n\(macPub.lowercased())\n\(devicePub.lowercased())"
        return Data(HMAC<SHA256>.authenticationCode(for: Data(text.utf8), using: SymmetricKey(data: secret))).hex
    }

    public func confirm(_ id: String, accept: Bool) throws {
        lock.lock()
        defer { lock.unlock(); onChange?() }
        guard var s = sessions[id] else { throw ServiceError(404, "no_such_session") }
        if accept { s.confirmedHere = true } else { s.rejected = true }
        sessions[id] = s
    }

    // MARK: UDP discovery

    /// The discovery port: ANETLOCAL_DISCOVERY_PORT, else 47211 (the cards' broadcast port).
    public static var discoveryPort: UInt16 {
        UInt16(ProcessInfo.processInfo.environment["ANETLOCAL_DISCOVERY_PORT"] ?? "") ?? 47211
    }

    /// Ends discovery: the Bonjour advertisement and browser, and the UDP port.
    public func stopDiscovery() {
        lanWatch.stop()
        if udp >= 0 {
            shutdown(udp, SHUT_RDWR)
            Darwin.close(udp)
            udp = -1
        }
    }

    public func startDiscovery(port: UInt16 = Pairing.discoveryPort) {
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
        case "/v1/pair/hello" where body.str("offer") != nil:
            offerHello(body, w)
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
            if !s.offer.isEmpty {
                offerConfirm(s, w)
                return
            }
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

    /// Checks an offer for a hello or a confirmation: (status, error) when it
    /// cannot be used now.
    private func offerRefusal(_ o: Offer?) -> (Int, String)? {
        guard let o, !o.withdrawn else { return (404, "no_such_offer") }
        switch o.state(at: now()) {
        case "used": return (410, "offer_used")
        case "expired": return (410, "offer_expired")
        default: return nil
        }
    }

    /// POST /v1/pair/hello with "offer": a phone with a pairing offer.
    private func offerHello(_ body: JSONObject, _ w: ResponseWriter) {
        let offerID = body.str("offer") ?? ""
        lock.lock()
        let o = offers[offerID]
        lock.unlock()
        if let (status, code) = offerRefusal(o) { w.json(status, ["error": code]); return }
        guard let o else { return }
        guard let pubHex = body.str("pub")?.lowercased(), let devKey = Data(hex: pubHex), devKey.count == 32,
              let peer = try? Curve25519.KeyAgreement.PublicKey(rawRepresentation: devKey) else {
            w.json(400, ["error": "bad_key"]); return
        }
        let kind = body.str("kind") ?? ""
        guard kind == o.kind else { w.json(400, ["error": "bad_kind"]); return }
        let aid = body.str("card_aid") ?? ""
        guard aid.isEmpty || isAID(aid) else { w.json(400, ["error": "bad_card_aid"]); return }
        let wanted = (body.str("card") ?? "").uppercased()
        guard wanted.isEmpty || wanted.range(of: "^[A-Z0-9_-]{1,32}$", options: .regularExpression) != nil else {
            w.json(400, ["error": "bad_card"]); return
        }
        // The proof binds the phone's key and AID to the offer's secret.
        let expected = Self.offerProof(secret: o.secret, offer: o.id, devicePub: pubHex, aid: aid)
        guard expected == (body.str("offer_proof") ?? "").lowercased() else {
            lock.lock()
            offers[o.id]?.failures += 1
            if (offers[o.id]?.failures ?? 0) >= Self.maxOfferFailures { offers[o.id]?.withdrawn = true }
            lock.unlock()
            Log.info("pairing offer \(o.id): wrong proof")
            onChange?()
            w.json(403, ["error": "bad_offer_proof"]); return
        }
        // The device id: the phone's earlier one (same AID), the one it asks
        // for when no other device has it, or a new one.
        var device = ""
        if !aid.isEmpty, let existing = gateway.card(forAID: aid) {
            guard gateway.kind(of: existing) == "phone" else { w.json(409, ["error": "card_aid_in_use"]); return }
            device = existing
        } else if !wanted.isEmpty, gateway.kind(of: wanted) == nil {
            device = wanted
        } else {
            repeat { device = "PH" + randomHex(3).uppercased() } while gateway.kind(of: device) != nil
        }
        let mine = Curve25519.KeyAgreement.PrivateKey()
        let macKey = mine.publicKey.rawRepresentation
        guard let shared = try? mine.sharedSecretFromKeyAgreement(with: peer) else { w.json(400, ["error": "bad_key"]); return }
        let sharedBytes = shared.withUnsafeBytes { Data($0) }
        var s = Session(id: randomHex(8), card: device, cardKey: devKey, macKey: macKey,
                        secret: Self.secret(cardKey: devKey, macKey: macKey, shared: shared),
                        code: Self.code(cardKey: devKey, macKey: macKey, shared: sharedBytes), created: now())
        s.cardAID = aid
        s.offer = o.id
        s.kind = o.kind
        let given = String((body.str("name") ?? "").trimmingCharacters(in: .whitespacesAndNewlines).prefix(40))
        s.deviceName = o.name.isEmpty ? given : o.name
        s.confirmedHere = true
        lock.lock()
        if sessions.count > 16 { sessions = sessions.filter { !$0.value.done && now().timeIntervalSince($0.value.created) < 300 } }
        sessions[s.id] = s
        lock.unlock()
        Log.info("pairing hello \(o.kind)=\(device) offer=\(o.id) session=\(s.id)\(aid.isEmpty ? "" : " aid=…\(aid.suffix(8))")")
        w.json(200, ["session": s.id, "pub": macKey.hex, "name": Self.displayName, "id": gatewayID, "port": gateway.port,
                     "card": device, "kind": o.kind,
                     "offer_proof": Self.offerAnswerProof(secret: o.secret, offer: o.id, session: s.id, macPub: macKey.hex, devicePub: pubHex)])
    }

    /// POST /v1/pair/confirm of an offer's session (the proof is checked):
    /// pairs the device unless the offer was used, withdrawn or ran out.
    private func offerConfirm(_ session: Session, _ w: ResponseWriter) {
        var s = session
        lock.lock()
        if s.done {
            lock.unlock()
            w.json(200, confirmAnswer(s))
            return
        }
        if let (status, code) = offerRefusal(offers[s.offer]) {
            lock.unlock()
            w.json(status, ["error": code]); return
        }
        // Taken before the store is written: a second confirmation of the same offer finds it used.
        offers[s.offer]?.used = now()
        offers[s.offer]?.device = s.card
        lock.unlock()
        do {
            try gateway.adopt(s.card, secret: s.secret.hex, aid: s.cardAID, kind: s.kind, name: s.deviceName)
        } catch let e as ServiceError {
            lock.lock()
            offers[s.offer]?.used = nil
            offers[s.offer]?.device = ""
            lock.unlock()
            w.json(e.status, e.body); return
        } catch {
            lock.lock()
            offers[s.offer]?.used = nil
            offers[s.offer]?.device = ""
            lock.unlock()
            w.json(500, ["error": "store_failed"]); return
        }
        s.done = true
        lock.lock()
        sessions[s.id] = s
        lock.unlock()
        Log.info("pairing done \(s.kind)=\(s.card) offer=\(s.offer)")
        onChange?()
        gateway.onCardsChanged?()
        w.json(200, confirmAnswer(s))
    }

    /// The answer to a confirmed offer: with "inbox" {aid, name, contract,
    /// member} when the Inbox on this Mac can take the phone. The phone is
    /// added before the answer (one short attempt); a failure leaves
    /// "member" false and never fails the pairing.
    private func confirmAnswer(_ s: Session) -> JSONObject {
        var answer: JSONObject = ["ok": true, "name": Self.displayName, "id": gatewayID, "card": s.card, "kind": s.kind]
        if s.kind == "phone", let inbox = inboxMembership?(s.cardAID) { answer["inbox"] = inbox }
        return answer
    }
}
