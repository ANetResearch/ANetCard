import Foundation
import XCTest
import ANetLocalClient

/// A check against an installed ANet Local, run by hand: only with
/// ANETLOCAL_LIVE_URI (the text of a pairing offer). Pairs on the local
/// path, makes one text call to a local capability (text.embed/1) and
/// prints the device id. The pairing stays (revoke it on the computer)
/// unless ANETLOCAL_LIVE_UNPAIR=1. ANETLOCAL_LIVE_AID is the device AID to
/// report. Nothing is stored: the credentials live in memory only.
final class LiveTests: XCTestCase {
    func testLivePairAndCall() async throws {
        let env = ProcessInfo.processInfo.environment
        guard let uri = env["ANETLOCAL_LIVE_URI"], !uri.isEmpty else { throw XCTSkip("ANETLOCAL_LIVE_URI is not set") }
        let client = ANetLocalClient(store: MemoryCredentialStore(),
                                     configuration: .init(path: .localOnly, useBonjour: false, probeTimeout: 2))
        let t0 = Date()
        let computer = try await client.pair(uri: uri, deviceName: "Test phone", deviceAID: env["ANETLOCAL_LIVE_AID"] ?? "")
        let pairMs = Int(Date().timeIntervalSince(t0) * 1000)
        let t1 = Date()
        let vectors = try await client.embed(["测试手机的调用"])
        let callMs = Int(Date().timeIntervalSince(t1) * 1000)
        let reach = await client.reachability()
        print("LIVE device=\(computer.deviceID) kind=\(computer.kind) pair_ms=\(pairMs) embed_dimension=\(vectors.dimension) "
              + "embed_ms=\(callMs) path=\(reach.path?.rawValue ?? "none")")
        XCTAssertEqual(computer.kind, "phone")
        XCTAssertGreaterThan(vectors.dimension, 0)
        if env["ANETLOCAL_LIVE_UNPAIR"] == "1" {
            try await client.unpair()
            print("LIVE unpaired")
        }
    }
}
