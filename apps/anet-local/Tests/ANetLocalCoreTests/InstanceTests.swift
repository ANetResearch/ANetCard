import Darwin
import XCTest
@testable import ANetLocalCore

/// Single instance, takeover and background mode (0.3.0).
///
/// Each test runs with its own run directory and a free loopback port as the
/// gateway port, so nothing here can reach the user's running ANet Local
/// (its sockets in ~/.anet-local/run, its gateway on 47300). The tests that
/// start the built executables pass the same isolation in their environment.
final class InstanceTests: XCTestCase {
    var run: URL!
    var port: UInt16 = 0
    private var savedRun: String?
    private var savedPort: String?
    private var servers: [HTTPServer] = []

    override func setUp() {
        _ = TestEnv.root
        run = TestEnv.root.appendingPathComponent("r-\(UUID().uuidString.prefix(6))")
        try? FileManager.default.createDirectory(at: run, withIntermediateDirectories: true)
        savedRun = ProcessInfo.processInfo.environment["ANETLOCAL_RUN"]
        savedPort = ProcessInfo.processInfo.environment["ANETLOCAL_GATEWAY_PORT"]
        setenv("ANETLOCAL_RUN", run.path, 1)
        port = Self.freePort()
        setenv("ANETLOCAL_GATEWAY_PORT", String(port), 1)
    }

    override func tearDown() {
        for s in servers { s.stop() }
        servers = []
        if let savedRun { setenv("ANETLOCAL_RUN", savedRun, 1) } else { unsetenv("ANETLOCAL_RUN") }
        if let savedPort { setenv("ANETLOCAL_GATEWAY_PORT", savedPort, 1) } else { unsetenv("ANETLOCAL_GATEWAY_PORT") }
    }

    /// A loopback port nobody listens on, away from the gateway's 47300.
    static func freePort() -> UInt16 {
        for p in UInt16(47_700)..<UInt16(47_800) {
            let fd = socket(AF_INET, SOCK_STREAM, 0)
            var addr = sockaddr_in()
            addr.sin_family = sa_family_t(AF_INET)
            addr.sin_port = p.bigEndian
            addr.sin_addr.s_addr = inet_addr("127.0.0.1")
            let ok = withUnsafePointer(to: &addr) {
                $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { Darwin.bind(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) }
            }
            close(fd)
            if ok == 0 { return p }
        }
        fatalError("no free port")
    }

    static func canBind(_ port: UInt16) -> Bool {
        let fd = socket(AF_INET, SOCK_STREAM, 0)
        defer { close(fd) }
        var addr = sockaddr_in()
        addr.sin_family = sa_family_t(AF_INET)
        addr.sin_port = port.bigEndian
        addr.sin_addr.s_addr = inet_addr("127.0.0.1")
        return withUnsafePointer(to: &addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { Darwin.bind(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) }
        } == 0
    }

    static func inode(_ path: String) -> ino_t? {
        var st = stat()
        return lstat(path, &st) == 0 ? st.st_ino : nil
    }

    var apiPath: String { run.appendingPathComponent("api.sock").path }
    var capPath: String { run.appendingPathComponent("anet-local.sock").path }
    var lockPath: String { run.appendingPathComponent("anet-local.lock").path }

    /// The listeners of an instance from before 0.3.0, which takes no lock:
    /// the API socket (GET /api/core), the capability socket and the gateway.
    func startOldInstance(api: Bool = true, capability: Bool = true, gateway: Bool = true) throws {
        if api {
            let s = HTTPServer(address: .unix(path: apiPath), sameUserOnly: true) { req, w in
                if req.path == "/api/core" {
                    w.json(200, ["api": "1.0", "app": ["name": "ANet Local", "version": "0.2.1"]])
                } else {
                    w.json(404, ["error": "not_found"])
                }
            }
            try s.start()
            servers.append(s)
        }
        if capability {
            let s = HTTPServer(address: .unix(path: capPath)) { _, w in w.json(401, ["error": "unauthorized"]) }
            try s.start()
            servers.append(s)
        }
        if gateway {
            let s = HTTPServer(address: .tcp(host: "127.0.0.1", port: port)) { req, w in
                if req.path == "/healthz" {
                    w.json(200, ["ok": true, "service": "anet-local-gateway", "id": "0badc0de"])
                } else {
                    w.json(401, ["error": "unauthorized"])
                }
            }
            try s.start()
            servers.append(s)
        }
    }

    // MARK: the lock

    func testLockExcludesASecondClaim() throws {
        guard case let .acquired(lock) = InstanceLock.claim(mode: .background, gatewayPort: port) else {
            return XCTFail("first claim")
        }
        XCTAssertTrue(lock.held)
        XCTAssertEqual(InstanceLock.readPID(lockPath), getpid())
        let text = String(decoding: FileManager.default.contents(atPath: lockPath) ?? Data(), as: UTF8.self)
        XCTAssertTrue(text.contains("\"mode\":\"background\""), text)
        XCTAssertTrue(text.contains("\"version\":\"\(Engine.version)\""), text)

        guard case let .running(other) = InstanceLock.claim(mode: .menubar, gatewayPort: port) else {
            return XCTFail("second claim must find the first")
        }
        XCTAssertEqual(other.evidence, "lock")
        XCTAssertEqual(other.pid, getpid())
        XCTAssertTrue(other.pidAlive)
        XCTAssertEqual(InstanceLock.readPID(lockPath), getpid(), "the second claim leaves the file alone")

        lock.release()
        lock.release()   // twice is fine
        XCTAssertNil(Self.inode(lockPath), "release removes the lock file")
        guard case let .acquired(again) = InstanceLock.claim(mode: .background, gatewayPort: port) else {
            return XCTFail("claim after release")
        }
        again.release()
    }

    /// Instances before 0.3.0 take no lock: their listeners are found instead,
    /// one at a time (the API socket also answers GET /api/core).
    func testInstanceWithoutLockIsFoundByItsListeners() throws {
        try startOldInstance(api: true, capability: false, gateway: false)
        guard case let .running(byAPI) = InstanceLock.claim(mode: .background, gatewayPort: port) else { return XCTFail("api socket") }
        XCTAssertEqual(byAPI.evidence, "api socket")
        XCTAssertEqual(byAPI.core?.obj("app")?.str("version"), "0.2.1")
        XCTAssertNil(Self.inode(lockPath), "a claim that backs off leaves no lock file")
        tearDownServers()

        try startOldInstance(api: false, capability: true, gateway: false)
        guard case let .running(byCap) = InstanceLock.claim(mode: .background, gatewayPort: port) else { return XCTFail("capability socket") }
        XCTAssertEqual(byCap.evidence, "capability socket")
        tearDownServers()

        // The instance whose sockets were replaced earlier still holds the gateway port.
        try startOldInstance(api: false, capability: false, gateway: true)
        guard case let .running(byPort) = InstanceLock.claim(mode: .background, gatewayPort: port) else { return XCTFail("gateway") }
        XCTAssertEqual(byPort.evidence, "gateway port")
        tearDownServers()

        guard case let .acquired(lock) = InstanceLock.claim(mode: .background, gatewayPort: port) else { return XCTFail("nobody runs") }
        lock.release()
    }

    func tearDownServers() {
        for s in servers { s.stop() }
        servers = []
    }

    // MARK: sockets

    /// A server never replaces the socket of a live listener; a socket file
    /// nobody listens on is replaced; stop() removes only its own file.
    func testLiveSocketIsNeverReplaced() throws {
        let path = run.appendingPathComponent("t.sock").path
        let first = HTTPServer(address: .unix(path: path)) { _, w in w.json(200, ["who": "first"]) }
        try first.start()
        let before = Self.inode(path)
        let second = HTTPServer(address: .unix(path: path)) { _, w in w.json(200, ["who": "second"]) }
        XCTAssertThrowsError(try second.start()) { error in
            XCTAssertEqual((error as? ServiceError)?.code, "socket_in_use")
        }
        XCTAssertEqual(Self.inode(path), before)
        XCTAssertTrue(InstanceLock.unixListening(path))
        first.stop()
        XCTAssertNil(Self.inode(path))

        // A stale socket file (its process ended without removing it).
        let fd = bindOnly(path)
        XCTAssertGreaterThanOrEqual(fd, 0)
        close(fd)
        XCTAssertNotNil(Self.inode(path))
        XCTAssertFalse(InstanceLock.unixListening(path))
        let third = HTTPServer(address: .unix(path: path)) { _, w in w.json(200, ["who": "third"]) }
        try third.start()
        XCTAssertTrue(InstanceLock.unixListening(path))

        // The path now belongs to another server: stopping the third leaves it.
        unlink(path)
        let fourth = HTTPServer(address: .unix(path: path)) { _, w in w.json(200, ["who": "fourth"]) }
        try fourth.start()
        let fourthInode = Self.inode(path)
        third.stop()
        XCTAssertEqual(Self.inode(path), fourthInode)
        XCTAssertTrue(InstanceLock.unixListening(path))
        fourth.stop()
        XCTAssertNil(Self.inode(path))
    }

    /// A client that connects and leaves at once used to end the server
    /// with SIGPIPE (macOS refuses SO_NOSIGPIPE on such a socket, and the
    /// server then wrote its "no answer" reply). The server now closes such a
    /// connection unanswered and keeps serving; this process survives.
    func testClientThatLeavesAtOnceDoesNotEndTheServer() throws {
        let path = run.appendingPathComponent("q.sock").path
        let unix = HTTPServer(address: .unix(path: path)) { _, w in w.json(200, ["ok": true]) }
        try unix.start()
        servers.append(unix)
        let tcp = HTTPServer(address: .tcp(host: "127.0.0.1", port: port)) { _, w in w.json(200, ["service": "anet-local-gateway"]) }
        try tcp.start()
        servers.append(tcp)
        for _ in 0..<20 {
            let fd = InstanceLock.unixConnect(path)
            XCTAssertGreaterThanOrEqual(fd, 0)
            close(fd)
            let t = socket(AF_INET, SOCK_STREAM, 0)
            var addr = sockaddr_in()
            addr.sin_family = sa_family_t(AF_INET)
            addr.sin_port = port.bigEndian
            addr.sin_addr.s_addr = inet_addr("127.0.0.1")
            _ = withUnsafePointer(to: &addr) {
                $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { connect(t, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) }
            }
            close(t)
        }
        usleep(300_000)
        XCTAssertTrue(InstanceLock.unixListening(path))
        XCTAssertTrue(InstanceLock.gatewayAnswers(port: port))
    }

    // MARK: takeover

    /// shutdown() releases the gateway port, removes both sockets and the
    /// lock, so that another instance can start at once.
    func testShutdownReleasesPortSocketsAndLock() throws {
        guard case let .acquired(lock) = InstanceLock.claim(mode: .background, gatewayPort: port) else { return XCTFail("claim") }
        let engine = try Engine(gatewayHost: "127.0.0.1")
        XCTAssertEqual(engine.gateway.port, port)
        let core = CoreProcess(lock: lock, engine: engine, mode: .background)
        try engine.gateway.start()
        try engine.capabilities.start()
        core.setAPISocket(true)
        XCTAssertTrue(InstanceLock.unixListening(apiPath))
        XCTAssertTrue(InstanceLock.unixListening(capPath))
        XCTAssertFalse(Self.canBind(port))
        XCTAssertEqual(InstanceLock.probeAPI(apiPath)?.str("mode"), "background")

        // quit answers first; relaunch is refused.
        let quit = core.quitAction {}
        XCTAssertThrowsError(try quit(["relaunch": true])) { XCTAssertEqual(($0 as? ServiceError)?.code, "relaunch_unsupported") }
        let answer = try quit(["relaunch": false])
        XCTAssertEqual(answer.int("pid"), Int(getpid()))
        XCTAssertEqual(answer.bool("relaunch"), false)

        core.shutdown(reason: "test")
        core.shutdown(reason: "twice")
        XCTAssertNil(Self.inode(apiPath))
        XCTAssertNil(Self.inode(capPath))
        XCTAssertNil(Self.inode(lockPath))
        XCTAssertTrue(Self.canBind(port), "the gateway port is free")
        guard case let .acquired(next) = InstanceLock.claim(mode: .background, gatewayPort: port) else { return XCTFail("takeover") }
        next.release()
    }

    // MARK: options and the API in each mode

    func testLaunchOptions() {
        XCTAssertEqual(LaunchOptions.parse([], environment: [:]).mode, .menubar)
        XCTAssertEqual(LaunchOptions.parse(["--background"], environment: [:]).mode, .background)
        XCTAssertEqual(LaunchOptions.parse([], environment: ["ANETLOCAL_BACKGROUND": "1"]).mode, .background)
        XCTAssertEqual(LaunchOptions.parse(["-psn_0_12345"], environment: [:]).command, .run)
        XCTAssertEqual(LaunchOptions.parse(["--version"], environment: [:]).command, .version)
        XCTAssertEqual(LaunchOptions.parse(["--version", "--help"], environment: [:]).command, .help)
        XCTAssertTrue(LaunchOptions.versionText(build: "202612111200").hasPrefix("ANet Local \(Engine.version) (build"))
        XCTAssertTrue(LaunchOptions.helpText.contains("--background"))
    }

    func testAPIInBackgroundAndMenuBarModes() throws {
        let engine = try Engine(gatewayHost: "127.0.0.1")
        let api = API(engine: engine)
        func get(_ path: String, _ query: [String: String] = [:]) -> (Int, JSONObject) {
            let (s, v) = api.handle(method: "GET", path: path, query: query, body: Data())
            return (s, v as? JSONObject ?? [:])
        }
        func post(_ path: String, _ body: JSONObject = [:]) -> (Int, JSONObject) {
            let (s, v) = api.handle(method: "POST", path: path, query: [:], body: JSON.data(body))
            return (s, v as? JSONObject ?? [:])
        }

        // Background: only quit and the login item; nothing that opens a window.
        engine.mode = .background
        engine.appActions = ["quit": { _ in ["ok": true] },
                             "login-item-state": { _ in ["enabled": false, "status": "notRegistered", "canEnable": false] }]
        var (status, core) = get("/api/core")
        XCTAssertEqual(status, 200)
        XCTAssertEqual(core.str("mode"), "background")
        var features = core["features"] as? [String] ?? []
        XCTAssertFalse(features.contains("ui"))
        for f in ["app.quit", "app.login-item", "attention", "changes", "permissions"] { XCTAssertTrue(features.contains(f), f) }
        let app = core.obj("app") ?? [:]
        XCTAssertEqual(app.int("pid"), Int(getpid()))
        XCTAssertEqual(app.str("version"), "0.3.0")
        XCTAssertNotNil(app.str("signature"))
        XCTAssertEqual(post("/api/app/open-settings").1.str("error"), "no_such_action")
        XCTAssertEqual(post("/api/app/open-system-settings", ["pane": "localNetwork"]).0, 404)
        XCTAssertEqual(get("/api/app/login-item").1.str("status"), "notRegistered")

        // Menu bar: "ui" is listed.
        engine.mode = .menubar
        (status, core) = get("/api/core")
        features = core["features"] as? [String] ?? []
        XCTAssertEqual(core.str("mode"), "menubar")
        XCTAssertTrue(features.contains("ui"))

        // A host without actions (the headless tool before it sets quit).
        engine.appActions = [:]
        features = get("/api/core").1["features"] as? [String] ?? []
        XCTAssertFalse(features.contains("app.quit"))
        XCTAssertEqual(get("/api/app/login-item").0, 404)

        // Permissions: each with a state; the local network also says where to allow it.
        let perms = get("/api/permissions").1
        XCTAssertNotNil(perms.obj("localNetwork")?.str("state"))
        XCTAssertEqual(perms.obj("localNetwork")?.str("settingsURL"), API.localNetworkPane)
        XCTAssertNotNil(perms.obj("speechRecognition")?.str("state"))
        XCTAssertEqual(perms.obj("keychain")?.str("backend"), "file")
        XCTAssertEqual(perms.obj("keychain")?.str("state"), "not used")

        // Attention: the node is not running in tests (no anet command).
        let attention = get("/api/attention").1
        let codes = (attention["items"] as? [JSONObject] ?? []).compactMap { $0.str("code") }
        XCTAssertTrue(codes.contains("node_not_running"), "\(codes)")

        // Changes: answers at once without `since`; waits for the next change with it.
        let seq = get("/api/changes").1.int("seq") ?? -1
        XCTAssertGreaterThanOrEqual(seq, 0)
        DispatchQueue.global().asyncAfter(deadline: .now() + 0.3) { engine.changed() }
        let started = Date()
        let changed = get("/api/changes", ["since": String(seq), "wait": "5"]).1
        XCTAssertEqual(changed.bool("changed"), true)
        XCTAssertGreaterThan(changed.int("seq") ?? 0, seq)
        XCTAssertLessThan(Date().timeIntervalSince(started), 4)
        let quiet = get("/api/changes", ["since": String(changed.int("seq") ?? 0), "wait": "0.2"]).1
        XCTAssertEqual(quiet.bool("changed"), false)
    }

    // MARK: the built executables

    /// The products next to the test bundle (swift test builds them).
    static func product(_ name: String) -> URL? {
        let dir = Bundle(for: InstanceTests.self).bundleURL.deletingLastPathComponent()
        let url = dir.appendingPathComponent(name)
        return FileManager.default.isExecutableFile(atPath: url.path) ? url : nil
    }

    /// Runs a built executable with this test's isolation (its own data and
    /// run directories, a loopback port as the gateway port, no anet command,
    /// no Inbox, secrets in a file, another discovery port); ends it by its
    /// PID if it is still running after `timeout` seconds.
    func runProduct(_ name: String, _ args: [String], extra: [String: String] = [:], timeout: TimeInterval = 20)
        throws -> (status: Int32, output: String, timedOut: Bool) {
        let exe = try XCTUnwrap(Self.product(name), "\(name) is not built next to the tests")
        let home = TestEnv.root.appendingPathComponent("p-\(UUID().uuidString.prefix(6))")
        var env = ProcessInfo.processInfo.environment
        env.removeValue(forKey: "ANETLOCAL_API_SOCKET")
        env.removeValue(forKey: "ANETLOCAL_BACKGROUND")
        env["ANETLOCAL_HOME"] = home.appendingPathComponent("support").path
        env["ANETLOCAL_RUN"] = run.path
        env["ANETLOCAL_LOG"] = home.appendingPathComponent("anetlocal.log").path
        env["ANETLOCAL_GATEWAY_PORT"] = String(port)
        env["ANETLOCAL_DISCOVERY_PORT"] = String(Self.freePort())
        env["ANETLOCAL_ANET"] = home.appendingPathComponent("no-anet").path
        env["ANET_DATA_DIR"] = home.appendingPathComponent("anet").path
        env["ANET_INBOX_DIR"] = home.appendingPathComponent("inbox").path
        env["ANETLOCAL_SECRETS_FILE"] = home.appendingPathComponent("secrets.json").path
        env["ANETLOCAL_KEYCHAIN_SERVICE"] = "cn.org.agentnetwork.anetlocal.test"
        env["ANETLOCAL_LEGACY_BRIDGE"] = home.appendingPathComponent("no-bridge.json").path
        for (k, v) in extra { env[k] = v }
        let p = Process()
        p.executableURL = exe
        p.arguments = args
        p.environment = env
        let pipe = Pipe()
        p.standardOutput = pipe
        p.standardError = pipe
        try p.run()
        let deadline = Date().addingTimeInterval(timeout)
        while p.isRunning && Date() < deadline { usleep(50_000) }
        var timedOut = false
        if p.isRunning {
            timedOut = true
            kill(p.processIdentifier, SIGTERM)   // our own child, by its PID
            p.waitUntilExit()
        }
        let out = String(decoding: pipe.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self)
        return (p.terminationStatus, out, timedOut)
    }

    /// The incident of 2026-12-11: a second copy started over SSH replaced the
    /// socket files of the running application, which lost the node. Now a
    /// second start, in either mode and of either executable, finds the
    /// running instance (here one from before 0.3.0, which takes no lock) and
    /// exits with status 0; the socket files keep their inodes and still
    /// reach the running instance.
    func testSecondStartLeavesARunningInstanceAlone() throws {
        try startOldInstance()
        let apiBefore = Self.inode(apiPath), capBefore = Self.inode(capPath)
        for (name, args, extra) in [("ANetLocal", ["--background"], [String: String]()),
                                    ("ANetLocal", [], ["ANETLOCAL_BACKGROUND": "1"]),
                                    ("anet-local-tool", ["serve"], [:])] {
            let r = try runProduct(name, args, extra: extra)
            XCTAssertFalse(r.timedOut, "\(name) \(args) kept running: \(r.output)")
            XCTAssertEqual(r.status, 0, r.output)
            XCTAssertTrue(r.output.contains("another instance is running"), r.output)
            XCTAssertTrue(r.output.contains("found by api socket"), r.output)
            XCTAssertEqual(Self.inode(apiPath), apiBefore, "\(name): api.sock replaced")
            XCTAssertEqual(Self.inode(capPath), capBefore, "\(name): anet-local.sock replaced")
            XCTAssertNil(Self.inode(lockPath), "\(name): left a lock file")
            XCTAssertEqual(InstanceLock.probeAPI(apiPath)?.obj("app")?.str("version"), "0.2.1")
            XCTAssertFalse(Self.canBind(port), "the gateway port stays with the running instance")
        }
    }

    /// The same against a 0.3.0 instance (the lock holder, here this test).
    func testSecondStartBacksOffFromTheLockHolder() throws {
        guard case let .acquired(lock) = InstanceLock.claim(mode: .background, gatewayPort: port) else { return XCTFail("claim") }
        defer { lock.release() }
        try startOldInstance(api: true, capability: true, gateway: false)
        let apiBefore = Self.inode(apiPath), lockBefore = Self.inode(lockPath)
        for (name, args) in [("ANetLocal", ["--background"]), ("ANetLocal", []), ("anet-local-tool", ["serve"])] {
            let r = try runProduct(name, args, extra: name == "ANetLocal" && args.isEmpty ? ["ANETLOCAL_BACKGROUND": "1"] : [:])
            XCTAssertFalse(r.timedOut, r.output)
            XCTAssertEqual(r.status, 0, r.output)
            XCTAssertTrue(r.output.contains("found by lock, pid \(getpid())"), r.output)
            XCTAssertEqual(Self.inode(apiPath), apiBefore)
            XCTAssertEqual(Self.inode(lockPath), lockBefore)
            XCTAssertEqual(InstanceLock.readPID(lockPath), getpid())
        }
    }

    /// --version and --help print and exit before anything is created.
    func testVersionAndHelpStartNothing() throws {
        try? FileManager.default.removeItem(at: run)
        let version = try runProduct("ANetLocal", ["--version"], timeout: 10)
        XCTAssertEqual(version.status, 0)
        XCTAssertEqual(version.output.trimmingCharacters(in: .whitespacesAndNewlines), "ANet Local \(Engine.version)")
        let help = try runProduct("ANetLocal", ["--help"], timeout: 10)
        XCTAssertEqual(help.status, 0)
        XCTAssertTrue(help.output.contains("--background"))
        XCTAssertFalse(FileManager.default.fileExists(atPath: run.path), "the run directory was created")
    }
}

/// A Unix socket bound at `path` that never listens (closing it leaves a stale file).
func bindOnly(_ path: String) -> Int32 {
    let fd = socket(AF_UNIX, SOCK_STREAM, 0)
    var addr = sockaddr_un()
    addr.sun_family = sa_family_t(AF_UNIX)
    let bytes = Array(path.utf8)
    withUnsafeMutableBytes(of: &addr.sun_path) { raw in
        for (i, b) in bytes.enumerated() { raw[i] = b }
        raw[bytes.count] = 0
    }
    let ok = withUnsafePointer(to: &addr) {
        $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { bind(fd, $0, socklen_t(MemoryLayout<sockaddr_un>.size)) }
    }
    if ok != 0 { close(fd); return -1 }
    return fd
}
