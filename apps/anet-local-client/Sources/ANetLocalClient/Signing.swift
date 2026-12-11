import CryptoKit
import Foundation
import Security

/// The request signature of the card gateway (docs/card-protocol.rst,
/// "局域网绑定"): HMAC-SHA256 under the device's 32-byte secret over six
/// lines joined by "\n": `ANETCARD-HMAC-SHA256`, the method, the request
/// target exactly as sent (path and query), the time (Unix seconds), the
/// nonce (16–64 lower-case hex digits) and the body length (`-1` for a
/// chunked body). The signature is sent as lower-case hex.
public enum RequestSigning {
    public static let prefix = "ANETCARD-HMAC-SHA256"

    /// The signature (lower-case hex) of one request.
    /// - Parameter bodyLength: the body's length in bytes, or nil for a chunked body.
    public static func signature(secret: Data, method: String, target: String, time: Int, nonce: String, bodyLength: Int?) -> String {
        let message = [prefix, method, target, String(time), nonce, bodyLength.map(String.init) ?? "-1"].joined(separator: "\n")
        return hex(Data(HMAC<SHA256>.authenticationCode(for: Data(message.utf8), using: SymmetricKey(data: secret))))
    }

    /// The four headers of a signed request.
    public static func headers(device: String, secret: Data, method: String, target: String, time: Int, nonce: String,
                               bodyLength: Int?) -> [(String, String)] {
        [("X-ANet-Card", device), ("X-ANet-Time", String(time)), ("X-ANet-Nonce", nonce),
         ("X-ANet-Sign", signature(secret: secret, method: method, target: target, time: time, nonce: nonce, bodyLength: bodyLength))]
    }

    /// A fresh nonce: 16 random bytes as 32 hex digits.
    public static func nonce() -> String { hex(randomBytes(16)) }
}

/// The pairing handshake (docs/card-protocol.rst, "身份与配对"; the offer
/// proofs are those of a pairing offer).
enum PairingCrypto {
    /// The request secret and the six-digit code of a session: the code is
    /// SHA-256("ANET-PAIR-SAS-V1" | device key | computer key | shared secret)
    /// reduced mod 10^6; the secret is HKDF-SHA256(shared secret,
    /// salt = device key | computer key, info = "ANET-CARD-SECRET-V1").
    static func derive(_ key: Curve25519.KeyAgreement.PrivateKey, computerKey: Data) throws -> (secret: Data, code: String) {
        let peer = try Curve25519.KeyAgreement.PublicKey(rawRepresentation: computerKey)
        let shared = try key.sharedSecretFromKeyAgreement(with: peer)
        let deviceKey = key.publicKey.rawRepresentation
        let secret = shared.hkdfDerivedSymmetricKey(using: SHA256.self, salt: deviceKey + computerKey,
                                                    sharedInfo: Data("ANET-CARD-SECRET-V1".utf8), outputByteCount: 32)
            .withUnsafeBytes { Data($0) }
        var h = SHA256()
        h.update(data: Data("ANET-PAIR-SAS-V1".utf8))
        h.update(data: deviceKey)
        h.update(data: computerKey)
        shared.withUnsafeBytes { h.update(bufferPointer: $0) }
        let d = Array(h.finalize())
        let v = (UInt32(d[0]) << 24 | UInt32(d[1]) << 16 | UInt32(d[2]) << 8 | UInt32(d[3])) % 1_000_000
        return (secret, String(format: "%06u", v))
    }

    /// The device's proof that it holds the derived secret (POST /v1/pair/confirm).
    static func confirmProof(secret: Data, session: String) -> String {
        hmac(secret, "ANET-PAIR-CONFIRM-V1\n\(session)")
    }

    /// The device's proof in the hello: it read the offer.
    static func offerProof(secret: Data, offer: String, devicePub: String, aid: String) -> String {
        hmac(secret, "ANET-PAIR-OFFER-V1\n\(offer)\n\(devicePub.lowercased())\n\(aid)")
    }

    /// The computer's proof in its answer: it created the offer.
    static func offerAnswerProof(secret: Data, offer: String, session: String, computerPub: String, devicePub: String) -> String {
        hmac(secret, "ANET-PAIR-OFFER-MAC-V1\n\(offer)\n\(session)\n\(computerPub.lowercased())\n\(devicePub.lowercased())")
    }

    static func hmac(_ key: Data, _ text: String) -> String {
        hex(Data(HMAC<SHA256>.authenticationCode(for: Data(text.utf8), using: SymmetricKey(data: key))))
    }
}

/// Compares two strings in time that does not depend on where they differ.
func constantTimeEqual(_ a: String, _ b: String) -> Bool {
    let x = Array(a.utf8), y = Array(b.utf8)
    guard x.count == y.count else { return false }
    var diff: UInt8 = 0
    for i in x.indices { diff |= x[i] ^ y[i] }
    return diff == 0
}

func hex(_ d: Data) -> String {
    let digits = Array("0123456789abcdef".utf8)
    var out = [UInt8]()
    out.reserveCapacity(d.count * 2)
    for b in d {
        out.append(digits[Int(b >> 4)])
        out.append(digits[Int(b & 0x0F)])
    }
    return String(decoding: out, as: UTF8.self)
}

func unhex(_ s: String) -> Data? {
    let chars = Array(s.utf8)
    guard chars.count % 2 == 0 else { return nil }
    var out = Data(capacity: chars.count / 2)
    func v(_ c: UInt8) -> UInt8? {
        switch c {
        case 48...57: return c - 48
        case 97...102: return c - 87
        case 65...70: return c - 55
        default: return nil
        }
    }
    var i = 0
    while i < chars.count {
        guard let hi = v(chars[i]), let lo = v(chars[i + 1]) else { return nil }
        out.append(hi << 4 | lo)
        i += 2
    }
    return out
}

func randomBytes(_ n: Int) -> Data {
    var d = Data(count: n)
    let status = d.withUnsafeMutableBytes { SecRandomCopyBytes(kSecRandomDefault, n, $0.baseAddress!) }
    if status != errSecSuccess {
        // SecRandomCopyBytes does not fail in practice; fall back to the system generator.
        var g = SystemRandomNumberGenerator()
        d = Data((0..<n).map { _ in UInt8.random(in: 0...255, using: &g) })
    }
    return d
}
