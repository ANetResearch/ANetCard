import CryptoKit
import XCTest
@testable import ANetLocalCore

final class CoreTests: XCTestCase {
    /// Both ends derive the same code and secret; another key gives another code.
    func testPairingIsSymmetric() throws {
        let card = Curve25519.KeyAgreement.PrivateKey()
        let mac = Curve25519.KeyAgreement.PrivateKey()
        let cardKey = card.publicKey.rawRepresentation
        let macKey = mac.publicKey.rawRepresentation
        let s1 = try card.sharedSecretFromKeyAgreement(with: mac.publicKey)
        let s2 = try mac.sharedSecretFromKeyAgreement(with: card.publicKey)
        let c1 = Pairing.code(cardKey: cardKey, macKey: macKey, shared: s1.withUnsafeBytes { Data($0) })
        let c2 = Pairing.code(cardKey: cardKey, macKey: macKey, shared: s2.withUnsafeBytes { Data($0) })
        XCTAssertEqual(c1, c2)
        XCTAssertEqual(c1.count, 6)
        XCTAssertEqual(Pairing.secret(cardKey: cardKey, macKey: macKey, shared: s1),
                       Pairing.secret(cardKey: cardKey, macKey: macKey, shared: s2))
        let intruder = Curve25519.KeyAgreement.PrivateKey()
        let s3 = try card.sharedSecretFromKeyAgreement(with: intruder.publicKey)
        XCTAssertNotEqual(c1, Pairing.code(cardKey: cardKey, macKey: intruder.publicKey.rawRepresentation,
                                           shared: s3.withUnsafeBytes { Data($0) }))
    }

    /// The signature the firmware computes (anet.cc): hex HMAC-SHA256 over the six lines.
    func testCardSignatureFormat() {
        let key = Data(repeating: 0x11, count: 32)
        let message = ["ANETCARD-HMAC-SHA256", "GET", "/v1/whoami", "1700000000", String(repeating: "a", count: 32), "0"]
            .joined(separator: "\n")
        let mac = Data(HMAC<SHA256>.authenticationCode(for: Data(message.utf8), using: SymmetricKey(data: key))).hex
        XCTAssertEqual(mac.count, 64)
        XCTAssertEqual(Data(hex: mac)?.count, 32)
    }

    /// Feature buckets must not change between runs or machines.
    func testFeatureHashIsStable() {
        XCTAssertEqual(IntentFeatures.bucket("提醒"), IntentFeatures.bucket("提醒"))
        XCTAssertTrue((0..<IntentFeatures.hashDims).contains(IntentFeatures.bucket("记")))
        // FNV-1a of "a" is 0xE40C292C.
        XCTAssertEqual(IntentFeatures.bucket("a"), Int(UInt32(0xE40C_292C) % UInt32(IntentFeatures.hashDims)))
    }

    func testWavRoundTripAndMuLaw() throws {
        var pcm = Data()
        for i in 0..<1600 { pcm.appendLE(Int16(truncatingIfNeeded: (i * 37) % 2000 - 1000)) }
        let wav = Audio.wav(pcm16k: pcm)
        XCTAssertEqual(try Audio.pcm16k(fromWAV: wav), pcm)
        // mu-law silence (0xFF) decodes to 0.
        XCTAssertEqual(Audio.muLaw(Data([0xFF])), Data([0, 0]))
    }

    func testTrainerSeparatesClusters() {
        var samples: [IntentTrainer.Sample] = []
        var rng = SplitMix(seed: 1)
        for i in 0..<120 {
            let label = i % 3
            var x = (0..<8).map { _ in Float(Double(rng.next() % 1000) / 1000.0 - 0.5) * 0.2 }
            x[label] += 1
            var t = [Float](repeating: 0, count: 3)
            t[label] = 1
            samples.append(IntentTrainer.Sample(text: "s\(i)", x: x, target: t))
        }
        let r = IntentTrainer.train(samples, labels: ["a", "b", "c"], epochs: 200, rate: 0.05)
        XCTAssertGreaterThan(r.testAccuracy, 0.95)
    }

    func testHexRoundTrip() {
        let d = Data([0, 1, 0xAB, 0xFF])
        XCTAssertEqual(d.hex, "0001abff")
        XCTAssertEqual(Data(hex: "0001abff"), d)
        XCTAssertNil(Data(hex: "abc"))
    }
}

final class JSONTests: XCTestCase {
    /// Numbers 0 and 1 parsed by Foundation must stay numbers.
    func testNumbersStayNumbers() throws {
        let text = #"{"a":0,"b":1,"c":true,"d":false,"e":2.5,"f":"x","g":[0,1,true],"h":18446744073709551615}"#
        let obj = try XCTUnwrap(JSON.object(Data(text.utf8)))
        let out = String(decoding: JSON.data(obj), as: UTF8.self)
        XCTAssertTrue(out.contains(#""a":0"#), out)
        XCTAssertTrue(out.contains(#""b":1"#), out)
        XCTAssertTrue(out.contains(#""c":true"#), out)
        XCTAssertTrue(out.contains(#""d":false"#), out)
        XCTAssertTrue(out.contains(#""g":[0,1,true]"#), out)
        XCTAssertTrue(out.contains(#""h":18446744073709551615"#), out)
    }

    func testScalarsAndUnsupportedValues() {
        XCTAssertEqual(String(decoding: JSON.data(true), as: UTF8.self), "true")
        XCTAssertEqual(String(decoding: JSON.data(["n": Double.nan]), as: UTF8.self), #"{"n":0}"#)
        XCTAssertEqual(String(decoding: JSON.data(["d": Data([1, 2])]), as: UTF8.self), #"{"d":"AQI="}"#)
    }
}
