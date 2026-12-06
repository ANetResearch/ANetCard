import CryptoKit
import XCTest
@testable import ANetLocalCore

final class FirmwareTests: XCTestCase {
    private func manifest(_ version: String, file: String, data: Data) -> Data {
        let sha = SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
        return JSON.data(["app": ["version": version, "file": file, "size": data.count, "sha256": sha]])
    }

    func testServesOnlyNamedImages() throws {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent("fw-\(UUID().uuidString)")
        let store = FirmwareStore(dir: dir)
        defer { try? FileManager.default.removeItem(at: dir) }
        XCTAssertNil(store.manifest())
        let image = Data(repeating: 0xE9, count: 4096)
        try FileManager.default.createDirectory(at: dir.appendingPathComponent("0.4.1"), withIntermediateDirectories: true)
        try image.write(to: dir.appendingPathComponent("0.4.1/anet-card-app-0.4.1.bin"))
        try manifest("0.4.1", file: "0.4.1/anet-card-app-0.4.1.bin", data: image).write(to: dir.appendingPathComponent("ota.json"))
        XCTAssertNotNil(store.manifest())
        XCTAssertNotNil(store.file("0.4.1/anet-card-app-0.4.1.bin"))
        XCTAssertNil(store.file("ota.json"))
        XCTAssertNil(store.file("../ota.json"))
        XCTAssertNil(store.file("0.4.1/other.bin"))
    }

    func testRejectsUnsafeManifests() {
        let data = Data([1, 2, 3])
        XCTAssertNotNil(FirmwareStore.parse(manifest("0.4.1", file: "a.bin", data: data)))
        XCTAssertNil(FirmwareStore.parse(manifest("0.4.1", file: "../a.bin", data: data)))
        XCTAssertNil(FirmwareStore.parse(manifest("0.4.1", file: "/etc/a.bin", data: data)))
        XCTAssertNil(FirmwareStore.parse(manifest("", file: "a.bin", data: data)))
        XCTAssertNil(FirmwareStore.parse(JSON.data(["app": ["version": "1", "file": "a.bin", "size": 3, "sha256": "00"]])))
    }

    func testVersionOrder() {
        XCTAssertTrue(FirmwareStore.newer("0.4.10", than: "0.4.9"))
        XCTAssertTrue(FirmwareStore.newer("0.5", than: "0.4.9"))
        XCTAssertFalse(FirmwareStore.newer("0.4.0", than: "0.4"))
        XCTAssertFalse(FirmwareStore.newer("0.3.9", than: "0.4.0"))
    }
}
