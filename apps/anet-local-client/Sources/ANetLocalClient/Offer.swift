import Foundation

/// A pairing offer of ANet Local, as its QR code carries it:
///
/// `anet-local://pair?v=1&k=phone&o=<offer>&s=<secret>&g=<gateway id>&n=<service name>&h=<host>&a=<IPv4,…>&p=<port>&aid=<node AID>&e=<expiry>`
///
/// ANet Local 0.3.2 may add `&ia=<Inbox AID>&in=<Inbox name>&ic=<contract>`: the computer's ANet Inbox, which adds this device to its
/// device group when the pairing is confirmed (`inbox`).
///
/// The offer is valid for a few minutes and pairs one device. Its secret
/// is kept inside the package: `description` leaves it out.
public struct PairingOffer: Sendable, Equatable, CustomStringConvertible {
    public static let scheme = "anet-local"

    /// The offer format (1).
    public let version: Int
    /// The kind of device the offer is for ("phone").
    public let kind: String
    /// The offer's id on the computer.
    public let id: String
    /// The one-time secret (32 bytes).
    let secret: Data
    /// The gateway's stable id (the `id` in its Bonjour TXT record and in `/healthz`).
    public let gatewayID: String
    /// The Bonjour instance name of the gateway (`_anet-gw._tcp`).
    public let serviceName: String
    /// The computer's Bonjour host name (for example "Name.local"); may be empty.
    public let host: String
    /// The computer's IPv4 addresses on the local network.
    public let addresses: [String]
    /// The gateway's TCP port.
    public let port: UInt16
    /// The AID of the computer's ANet node; empty when the computer has none yet.
    public let nodeAID: String
    /// When the offer runs out (the computer's clock).
    public let expiresAt: Date
    /// The computer's ANet Inbox that joins with this offer (ANet Local 0.3.2), or nil: the three parameters are absent, incomplete,
    /// or name an AID or contract version this device cannot use.
    public let inbox: OfferedInbox?

    /// Reads an offer from the text of its QR code.
    /// - Throws: `ANetLocalError.invalidOffer` with the part that is wrong.
    public init(uri: String) throws {
        let text = uri.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let c = URLComponents(string: text) else { throw ANetLocalError.invalidOffer("not a URI") }
        guard c.scheme?.lowercased() == Self.scheme, c.host?.lowercased() == "pair" else {
            throw ANetLocalError.invalidOffer("not an anet-local pairing URI")
        }
        var q: [String: String] = [:]
        for item in c.queryItems ?? [] where q[item.name] == nil { q[item.name] = item.value ?? "" }
        guard let v = q["v"].flatMap({ Int($0) }) else { throw ANetLocalError.invalidOffer("v") }
        guard v == 1 else { throw ANetLocalError.invalidOffer("unsupported version \(v)") }
        version = v
        kind = q["k"] ?? ""
        guard kind == "phone" else { throw ANetLocalError.invalidOffer("k") }
        id = q["o"] ?? ""
        guard Self.isToken(id) else { throw ANetLocalError.invalidOffer("o") }
        guard let s = q["s"].flatMap(Self.base64url), s.count == 32 else { throw ANetLocalError.invalidOffer("s") }
        secret = s
        gatewayID = q["g"] ?? ""
        guard Self.isToken(gatewayID) else { throw ANetLocalError.invalidOffer("g") }
        serviceName = String((q["n"] ?? "").prefix(63))
        host = q["h"] ?? ""
        guard host.isEmpty || host.count <= 255 && !host.contains(where: { $0 == "/" || $0 == "@" || $0.isWhitespace }) else {
            throw ANetLocalError.invalidOffer("h")
        }
        let list = (q["a"] ?? "").split(separator: ",").map(String.init)
        guard list.allSatisfy(Self.isIPv4) else { throw ANetLocalError.invalidOffer("a") }
        addresses = list
        guard let p = q["p"].flatMap({ UInt16($0) }), p > 0 else { throw ANetLocalError.invalidOffer("p") }
        port = p
        nodeAID = q["aid"] ?? ""
        guard nodeAID.isEmpty || Self.isAID(nodeAID) else { throw ANetLocalError.invalidOffer("aid") }
        guard let e = q["e"].flatMap({ Int($0) }), e > 0 else { throw ANetLocalError.invalidOffer("e") }
        expiresAt = Date(timeIntervalSince1970: TimeInterval(e))
        guard !addresses.isEmpty || !host.isEmpty || !serviceName.isEmpty else {
            throw ANetLocalError.invalidOffer("no address")
        }
        // Never a reason to refuse the offer: without a usable Inbox the pairing is the 0.3.1 one.
        inbox = OfferedInbox(aid: q["ia"], name: q["in"], contract: q["ic"])
    }

    /// Whether the offer has run out by this device's clock (the computer
    /// decides; a phone whose clock is wrong may still pair).
    public func isExpired(at now: Date = Date()) -> Bool { now >= expiresAt }

    public var description: String {
        "PairingOffer(\(id), kind: \(kind), gateway: \(gatewayID), port: \(port), addresses: \(addresses), expires: \(expiresAt)"
            + (inbox.map { ", inbox: \($0.aid)" } ?? "") + ")"
    }

    /// Whether `s` has the form of an ANet AID (`baf`, lower-case base32, 40 to 128 characters): what `pair` accepts as the device AID.
    public static func isValidAID(_ s: String) -> Bool { isAID(s) }

    static func isToken(_ s: String) -> Bool {
        !s.isEmpty && s.count <= 32 && s.allSatisfy { $0.isASCII && ($0.isLetter || $0.isNumber || $0 == "-" || $0 == "_") }
    }

    static func isAID(_ s: String) -> Bool {
        s.count >= 40 && s.count <= 128 && s.hasPrefix("baf") && s.allSatisfy { $0.isASCII && ($0.isLowercase || $0.isNumber) }
    }

    static func isIPv4(_ s: String) -> Bool {
        let parts = s.split(separator: ".", omittingEmptySubsequences: false)
        return parts.count == 4 && parts.allSatisfy { p in
            !p.isEmpty && p.count <= 3 && p.allSatisfy(\.isASCII) && p.allSatisfy(\.isNumber) && (Int(p) ?? 256) <= 255
        }
    }

    static func base64url(_ s: String) -> Data? {
        guard !s.isEmpty, s.allSatisfy({ $0.isASCII && ($0.isLetter || $0.isNumber || $0 == "-" || $0 == "_") }) else { return nil }
        var t = s.replacingOccurrences(of: "-", with: "+").replacingOccurrences(of: "_", with: "/")
        while t.count % 4 != 0 { t.append("=") }
        return Data(base64Encoded: t)
    }
}

/// The computer's ANet Inbox named by a pairing offer (`ia`, `in`, `ic`; ANet Local 0.3.2).
public struct OfferedInbox: Sendable, Equatable {
    /// The Inbox's AID. On a computer with ANet One it usually equals the node AID; nothing relies on that.
    public let aid: String
    /// Its name (at most 32 bytes; ANet Local shortens a longer one).
    public let name: String
    /// The contract version it implements, for example "1.1".
    public let contract: String

    /// nil unless all three are present, `aid` is an AID, `name` is not empty and `contract` is 1.1 or a later 1.x.
    public init?(aid: String?, name: String?, contract: String?) {
        guard let aid, let name, let contract, PairingOffer.isAID(aid), Self.supports(contract) else { return nil }
        let n = Self.clipped(name.trimmingCharacters(in: .whitespacesAndNewlines), bytes: 32)
        guard !n.isEmpty else { return nil }
        self.aid = aid; self.name = n; self.contract = contract
    }

    /// Major version 1, minor 1 or later ("1.1", "1.2"): the contract with pull devices.
    public static func supports(_ contract: String) -> Bool {
        let p = contract.split(separator: ".", omittingEmptySubsequences: false)
        guard p.count == 2, p.allSatisfy({ !$0.isEmpty && $0.count <= 4 && $0.allSatisfy { $0.isASCII && $0.isNumber } }),
              let major = Int(p[0]), let minor = Int(p[1]) else { return false }
        return major == 1 && minor >= 1
    }

    /// The longest prefix of whole characters within `bytes` UTF-8 bytes.
    static func clipped(_ s: String, bytes: Int) -> String {
        var out = "", used = 0
        for ch in s {
            let n = String(ch).utf8.count
            if used + n > bytes { break }
            out.append(ch); used += n
        }
        return out
    }
}
