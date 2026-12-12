import XCTest
@testable import ANetLocalCore

final class InboxTests: XCTestCase {
    override class func setUp() { _ = TestEnv.root }

    /// The wake datagram the firmware checks (firmware/main/wake.h). The MAC
    /// was computed independently (Python hmac) for the key 00 01 … 1f.
    func testNudgeDatagram() {
        let key = Data((0..<32).map { UInt8($0) })
        let text = Waker.datagram(card: "B008", time: 1_700_000_000, nonce: "0011223344556677", secret: key)
        XCTAssertEqual(text, "ANET1 NUDGE B008 1700000000 0011223344556677 96c95087cbd626ef35a704b78ac22b1292aac1c4118708b93945884edcd7b41f")
    }

    /// Drop-ins: only entries whose backend and token are in the Inbox's run
    /// directory are taken, and public entries only for declared ids.
    func testDropInValidation() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent("inbox-\(UUID().uuidString)")
        let saved = ProcessInfo.processInfo.environment["ANET_INBOX_DIR"]
        setenv("ANET_INBOX_DIR", root.path, 1)
        defer {
            // Back to the test environment's Inbox directory, never the user's.
            if let saved { setenv("ANET_INBOX_DIR", saved, 1) } else { unsetenv("ANET_INBOX_DIR") }
            try? FileManager.default.removeItem(at: root)
        }
        let dir = root.appendingPathComponent("service.d")
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
        let run = root.appendingPathComponent("run").path
        let doc: JSONObject = [
            "capabilities": [
                ["id": "message.send/1", "url": "unix://\(run)/service.sock:/v1/cap/message.send/1", "token_file": "\(run)/service.token", "timeout_ms": 30000],
                ["id": "evil/1", "url": "unix:///tmp/other.sock:/x", "token_file": "\(run)/service.token"],
                ["id": "token/1", "url": "unix://\(run)/service.sock:/x", "token_file": "/etc/passwd"],
            ],
            "public": [
                ["id": "message.send/1", "allow_only": true, "unknown": 1],
                ["id": "evil/1", "allow_only": false],
            ],
        ]
        let file = dir.appendingPathComponent("inbox.json")
        try JSON.data(doc).write(to: file)
        chmod(file.path, 0o600)
        let d = MacInbox.dropIns()
        XCTAssertEqual(d.capabilities.compactMap { $0.str("id") }, ["message.send/1"])
        XCTAssertEqual(d.publicEntries.count, 1)
        XCTAssertNil(d.publicEntries[0]["unknown"])
        XCTAssertTrue(MacInbox.isInbox(d.capabilities[0]))
        // A file others may write is ignored.
        chmod(file.path, 0o666)
        XCTAssertTrue(MacInbox.dropIns().capabilities.isEmpty)
    }
}
