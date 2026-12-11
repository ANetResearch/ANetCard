import Foundation
import XCTest
@testable import ANetLocalCore

/// The anet command runner, against small stand-in scripts.
final class NodeCommandTests: XCTestCase {
    var dir: URL!

    override func setUpWithError() throws {
        dir = FileManager.default.temporaryDirectory.appendingPathComponent("anet-cmd-\(UUID().uuidString)")
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    }

    override func tearDownWithError() throws {
        unsetenv("ANETLOCAL_ANET")
        try? FileManager.default.removeItem(at: dir)
    }

    /// A Node whose anet command is the given shell script.
    func node(_ script: String) throws -> Node {
        let url = dir.appendingPathComponent("anet")
        try ("#!/bin/sh\n" + script + "\n").write(to: url, atomically: true, encoding: .utf8)
        try FileManager.default.setAttributes([.posixPermissions: 0o755], ofItemAtPath: url.path)
        setenv("ANETLOCAL_ANET", url.path, 1)
        return Node()
    }

    func testDoctorReportIsUsedWhateverTheExitStatus() throws {
        // A warning with a brace on standard error, the report on standard output, status 3.
        let n = try node("""
        echo 'warning: {not json' >&2
        echo '{"schema":"anet.doctor/1","identity":{"present":true,"aid":"bafyA"},"checks":[{"id":"clock","status":"fail"}]}'
        exit 3
        """)
        let report = n.doctorReport()
        XCTAssertEqual(report.problem, "")
        XCTAssertEqual(report.json?.obj("identity")?.str("aid"), "bafyA")
    }

    func testDoctorProblemNamesTheReason() throws {
        let failing = try node("echo 'anet: data directory is locked by another process' >&2; exit 2")
        let report = failing.doctorReport()
        XCTAssertNil(report.json)
        XCTAssertEqual(report.problem, "anet doctor --json exited with status 2: anet: data directory is locked by another process")

        let silent = try node("exit 0")
        XCTAssertEqual(silent.doctorReport().problem, "anet doctor --json printed no JSON report")

        setenv("ANETLOCAL_ANET", dir.appendingPathComponent("missing").path, 1)
        XCTAssertTrue(Node().doctorReport().problem.hasPrefix("anet doctor --json could not be started"))
    }

    func testTimeLimitHoldsWithoutOutput() throws {
        let n = try node("sleep 30")
        let started = Date()
        let r = n.execute(["doctor", "--json"], timeout: 1)
        XCTAssertLessThan(Date().timeIntervalSince(started), 10)
        XCTAssertTrue(r.timedOut)
        XCTAssertEqual(Node.describe(r, command: "anet doctor --json"), "anet doctor --json did not finish within its time limit")
    }

    func testStreamsAreKeptApart() throws {
        let n = try node("echo out; echo err >&2; exit 0")
        let r = n.execute(["version"], timeout: 10)
        XCTAssertEqual(r.status, 0)
        XCTAssertEqual(r.stdout, "out\n")
        XCTAssertEqual(r.stderr, "err\n")
        let (code, combined) = n.run(["version"], timeout: 10)
        XCTAssertEqual(code, 0)
        XCTAssertEqual(combined, "out\n\nerr\n")
    }

    func testLargeOutputIsReadCompletely() throws {
        // More than a pipe buffer holds, so the command blocks unless the runner reads while it runs.
        let n = try node("i=0; while [ $i -lt 4000 ]; do echo 'line of forty characters for the buffer'; i=$((i+1)); done")
        let r = n.execute(["status"], timeout: 20)
        XCTAssertFalse(r.timedOut)
        XCTAssertEqual(r.stdout.split(separator: "\n").count, 4000)
    }
}
