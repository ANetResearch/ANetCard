import Foundation

/// A pairing offer of ANet Local, as its QR code carries it:
///
/// `anet-local://pair?v=1&k=phone&o=<offer>&s=<secret>&g=<gateway id>&n=<service name>&h=<host>&a=<IPv4,…>&p=<port>&aid=<node AID>&e=<expiry>`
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
    }

    /// Whether the offer has run out by this device's clock (the computer
    /// decides; a phone whose clock is wrong may still pair).
    public func isExpired(at now: Date = Date()) -> Bool { now >= expiresAt }

    public var description: String {
        "PairingOffer(\(id), kind: \(kind), gateway: \(gatewayID), port: \(port), addresses: \(addresses), expires: \(expiresAt))"
    }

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
