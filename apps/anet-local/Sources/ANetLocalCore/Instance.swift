import Darwin
import Foundation

/// How the process presents itself: the menu-bar application (status item,
/// panel, settings window) or the background core of ANet One (no status
/// item, no windows, no Dock icon, no alerts). `anet-local-tool serve`
/// counts as background.
public enum RunMode: String {
    case menubar, background
}

/// One running ANet Local per run directory (~/.anet-local/run).
///
/// A starting process claims the instance before it opens the store, binds
/// the gateway port or creates a socket. The claim is an exclusive flock(2)
/// on run/anet-local.lock, which the kernel drops when the process ends (the
/// descriptor is close-on-exec, so no child keeps it), so a crashed instance
/// leaves no stale claim; the file also records the holder's PID, version and
/// mode. Versions before 0.3.0 take no lock, so a starting process also looks
/// for a live listener on the API socket, the capability socket and the
/// gateway port, and backs off when one answers. A process that backs off
/// changes nothing: it creates no socket, binds no port and opens no store.
public final class InstanceLock {
    public static var path: URL { Paths.run.appendingPathComponent("anet-local.lock") }

    /// What a starting process found.
    public enum Claim {
        case acquired(InstanceLock)
        case running(RunningInstance)
    }

    /// The live instance a starting process backed off from.
    public struct RunningInstance {
        /// "lock", "api socket", "capability socket" or "gateway port".
        public var evidence: String
        /// The holder's PID as written in the lock file (nil for instances before 0.3.0).
        public var pid: Int32?
        /// Whether that PID names a live process.
        public var pidAlive: Bool
        /// The running instance's own GET /api/core, when its API socket answered.
        public var core: JSONObject?

        public var summary: String {
            var parts = ["found by \(evidence)"]
            if let pid { parts.append("pid \(pid)\(pidAlive ? "" : " (not alive)")") }
            if let app = core?.obj("app") {
                parts.append("version \(app.str("version") ?? "?")")
                if let mode = core?.str("mode") { parts.append("mode \(mode)") }
            }
            return parts.joined(separator: ", ")
        }
    }

    private var fd: Int32
    private let device: dev_t
    private let inode: ino_t
    public let path: String
    private let mutex = NSLock()

    private init(fd: Int32, device: dev_t, inode: ino_t, path: String) {
        self.fd = fd
        self.device = device
        self.inode = inode
        self.path = path
    }

    /// Claims the instance for this process, or reports the live one.
    public static func claim(mode: RunMode, gatewayPort: UInt16 = Gateway.configuredPort, version: String = Engine.version) -> Claim {
        let path = Self.path.path
        try? FileManager.default.createDirectory(at: Paths.run, withIntermediateDirectories: true,
                                                 attributes: [.posixPermissions: 0o700])
        for _ in 0..<5 {
            let fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0o600)
            guard fd >= 0 else { break }
            if flock(fd, LOCK_EX | LOCK_NB) != 0 {
                let busy = errno == EWOULDBLOCK
                close(fd)
                guard busy else { break }   // no locking here: rely on the listeners alone
                let pid = readPID(path)
                return .running(RunningInstance(evidence: "lock", pid: pid, pidAlive: pid.map(isAlive) ?? false,
                                                core: probeAPI(APISocket.path.path)))
            }
            // The holder before us may have removed the file between our
            // open and our flock: the lock is then on a file nobody else
            // will open. Start over on the file at the path.
            var mine = stat(), there = stat()
            guard fstat(fd, &mine) == 0, stat(path, &there) == 0, mine.st_dev == there.st_dev, mine.st_ino == there.st_ino else {
                close(fd)
                continue
            }
            let lock = InstanceLock(fd: fd, device: mine.st_dev, inode: mine.st_ino, path: path)
            // An instance from before 0.3.0 holds no lock: look for its listeners.
            if let found = liveListener(gatewayPort: gatewayPort) {
                lock.release()
                return .running(found)
            }
            lock.write(mode: mode, version: version)
            return .acquired(lock)
        }
        // The run directory cannot hold a lock file: rely on the listeners alone.
        if let found = liveListener(gatewayPort: gatewayPort) { return .running(found) }
        Log.info("instance: no lock file at \(path); starting without one")
        return .acquired(InstanceLock(fd: -1, device: 0, inode: 0, path: path))
    }

    /// Whether this process holds the lock file.
    public var held: Bool {
        mutex.lock(); defer { mutex.unlock() }
        return fd >= 0
    }

    /// Removes the lock file (only while it is still this process's file)
    /// and drops the lock. Safe to call more than once.
    public func release() {
        mutex.lock(); defer { mutex.unlock() }
        guard fd >= 0 else { return }
        var there = stat()
        if stat(path, &there) == 0, there.st_dev == device, there.st_ino == inode { unlink(path) }
        ftruncate(fd, 0)
        close(fd)
        fd = -1
    }

    private func write(mode: RunMode, version: String) {
        mutex.lock(); defer { mutex.unlock() }
        let info: JSONObject = ["pid": Int(getpid()), "version": version, "mode": mode.rawValue,
                                "started": Date().timeIntervalSince1970,
                                "executable": Bundle.main.executablePath ?? CommandLine.arguments.first ?? ""]
        let data = JSON.data(info) + Data("\n".utf8)
        ftruncate(fd, 0)
        _ = data.withUnsafeBytes { pwrite(fd, $0.baseAddress, data.count, 0) }
        fsync(fd)
    }

    /// The PID the lock file names, if any.
    public static func readPID(_ path: String = InstanceLock.path.path) -> Int32? {
        guard let data = FileManager.default.contents(atPath: path), let obj = JSON.object(data),
              let pid = obj.int("pid"), pid > 0 else { return nil }
        return Int32(pid)
    }

    static func isAlive(_ pid: Int32) -> Bool { kill(pid, 0) == 0 || errno == EPERM }

    // MARK: probes of an instance that takes no lock

    /// The first live listener of another instance: the API socket (asked
    /// for GET /api/core), the capability socket, or the gateway port
    /// (asked for GET /healthz on the loopback address).
    static func liveListener(gatewayPort: UInt16) -> RunningInstance? {
        let api = APISocket.path.path
        if unixListening(api) {
            return RunningInstance(evidence: "api socket", pid: nil, pidAlive: false, core: probeAPI(api))
        }
        if unixListening(Paths.capabilitySocket.path) {
            return RunningInstance(evidence: "capability socket", pid: nil, pidAlive: false, core: nil)
        }
        if gatewayAnswers(port: gatewayPort) {
            return RunningInstance(evidence: "gateway port", pid: nil, pidAlive: false, core: nil)
        }
        return nil
    }

    /// Whether a process accepts connections on the Unix socket at `path`.
    ///
    /// The probe sends a complete request and reads the answer before it
    /// closes: a server from before 0.3.0 that answers a client which has
    /// already gone receives SIGPIPE and ends, so a probe never connects and
    /// leaves at once.
    public static func unixListening(_ path: String) -> Bool {
        var st = stat()
        guard lstat(path, &st) == 0, (st.st_mode & S_IFMT) == S_IFSOCK else { return false }
        let fd = unixConnect(path)
        guard fd >= 0 else { return false }
        defer { close(fd) }
        _ = exchange(fd, "GET /healthz HTTP/1.1\r\nHost: local\r\nConnection: close\r\n\r\n")
        return true
    }

    /// A socket that never raises SIGPIPE (the option is set before connecting).
    static func quietSocket(_ domain: Int32) -> Int32 {
        let fd = socket(domain, SOCK_STREAM, 0)
        guard fd >= 0 else { return -1 }
        var noSigPipe: Int32 = 1
        guard setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &noSigPipe, socklen_t(MemoryLayout<Int32>.size)) == 0 else {
            close(fd)
            return -1
        }
        return fd
    }

    static func unixConnect(_ path: String) -> Int32 {
        let fd = quietSocket(AF_UNIX)
        guard fd >= 0 else { return -1 }
        var addr = sockaddr_un()
        addr.sun_family = sa_family_t(AF_UNIX)
        let bytes = Array(path.utf8)
        guard bytes.count < MemoryLayout.size(ofValue: addr.sun_path) else { close(fd); return -1 }
        withUnsafeMutableBytes(of: &addr.sun_path) { raw in
            for (i, b) in bytes.enumerated() { raw[i] = b }
            raw[bytes.count] = 0
        }
        let ok = withUnsafePointer(to: &addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { connect(fd, $0, socklen_t(MemoryLayout<sockaddr_un>.size)) }
        }
        if ok != 0 { close(fd); return -1 }
        return fd
    }

    /// GET /api/core on the API socket at `path`, within two seconds.
    public static func probeAPI(_ path: String) -> JSONObject? {
        let fd = unixConnect(path)
        guard fd >= 0 else { return nil }
        defer { close(fd) }
        guard let body = exchange(fd, "GET /api/core HTTP/1.1\r\nHost: local\r\nConnection: close\r\n\r\n") else { return nil }
        return JSON.object(body)
    }

    /// Whether an ANet Local gateway answers GET /healthz on 127.0.0.1:port.
    static func gatewayAnswers(port: UInt16) -> Bool {
        let fd = quietSocket(AF_INET)
        guard fd >= 0 else { return false }
        defer { close(fd) }
        var addr = sockaddr_in()
        addr.sin_family = sa_family_t(AF_INET)
        addr.sin_port = port.bigEndian
        addr.sin_addr.s_addr = inet_addr("127.0.0.1")
        // A non-blocking connect, so that a filtered port cannot hold the start.
        let flags = fcntl(fd, F_GETFL)
        _ = fcntl(fd, F_SETFL, flags | O_NONBLOCK)
        let rc = withUnsafePointer(to: &addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { connect(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) }
        }
        if rc != 0 {
            guard errno == EINPROGRESS else { return false }
            var pfd = pollfd(fd: fd, events: Int16(POLLOUT), revents: 0)
            guard poll(&pfd, 1, 1000) == 1 else { return false }
            var err: Int32 = 0
            var len = socklen_t(MemoryLayout<Int32>.size)
            guard getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0, err == 0 else { return false }
        }
        _ = fcntl(fd, F_SETFL, flags)
        guard let body = exchange(fd, "GET /healthz HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n") else { return false }
        return JSON.object(body)?.str("service") == "anet-local-gateway"
    }

    /// Sends a request and returns the response body (read to the end, at
    /// most 64 KB, within two seconds), so that the server never writes to
    /// a closed connection.
    private static func exchange(_ fd: Int32, _ request: String) -> Data? {
        var timeout = timeval(tv_sec: 2, tv_usec: 0)
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, socklen_t(MemoryLayout<timeval>.size))
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, socklen_t(MemoryLayout<timeval>.size))
        let bytes = Array(request.utf8)
        guard Darwin.write(fd, bytes, bytes.count) == bytes.count else { return nil }
        var buffer = Data()
        var chunk = [UInt8](repeating: 0, count: 8192)
        while buffer.count < 65536 {
            let n = read(fd, &chunk, chunk.count)
            if n <= 0 { break }
            buffer.append(chunk, count: n)
        }
        guard let end = buffer.range(of: Data("\r\n\r\n".utf8)) else { return nil }
        return Data(buffer[end.upperBound...])
    }
}

/// The command line of the application: `--background`, `--version`,
/// `--help`. Anything else is left to AppKit (for example `-psn_…` or
/// `-NSDocumentRevisionsDebugMode`).
public struct LaunchOptions: Equatable {
    public enum Command: Equatable { case run, version, help }
    public var command: Command = .run
    public var mode: RunMode = .menubar

    public init() {}

    public static func parse(_ arguments: [String], environment: [String: String] = ProcessInfo.processInfo.environment) -> LaunchOptions {
        var o = LaunchOptions()
        if let flag = environment["ANETLOCAL_BACKGROUND"], ["1", "true", "yes"].contains(flag.lowercased()) { o.mode = .background }
        for a in arguments {
            switch a {
            case "--background": o.mode = .background
            case "--version", "-V": if o.command == .run { o.command = .version }
            case "--help", "-h": o.command = .help
            default: break
            }
        }
        return o
    }

    public static func versionText(build: String? = Bundle.main.infoDictionary?["CFBundleVersion"] as? String) -> String {
        "ANet Local \(Engine.version)" + ((build ?? "").isEmpty ? "" : " (build \(build!))")
    }

    public static let helpText = """
    usage: ANetLocal [--background] [--version] [--help]

      --background  run as the background core of ANet One: no menu bar item, no
                    windows, no Dock icon, no alerts; the engines, the card gateway,
                    the capability socket and the API socket run as usual
                    (also ANETLOCAL_BACKGROUND=1)
      --version     print the version and exit
      --help        print this text and exit

    One instance runs per run directory (~/.anet-local/run). A start that finds a
    running instance (the lock file anet-local.lock, or a live API socket, capability
    socket or gateway) exits with status 0 and changes nothing. The running instance
    ends with POST /api/app/quit on the API socket, or with SIGTERM; either way it
    releases the gateway port, removes its sockets and the lock file, and exits.

    """
}

/// The parts of a running core that its host (the application or
/// anet-local-tool serve) shares: the instance lock, the engine, the API
/// and its socket, and an orderly shutdown that releases the port, the
/// sockets and the lock before the process exits.
public final class CoreProcess {
    public let lock: InstanceLock
    public let engine: Engine
    public let api: API
    private var apiServer: HTTPServer?
    private let mutex = NSLock()
    private var stopped = false
    private var signalSources: [DispatchSourceSignal] = []

    public init(lock: InstanceLock, engine: Engine, mode: RunMode) {
        self.lock = lock
        self.engine = engine
        engine.mode = mode
        api = API(engine: engine)
    }

    public var apiSocketOn: Bool {
        mutex.lock(); defer { mutex.unlock() }
        return apiServer != nil
    }

    /// Starts or stops the API socket (~/.anet-local/run/api.sock).
    public func setAPISocket(_ on: Bool) {
        mutex.lock(); defer { mutex.unlock() }
        if on, apiServer == nil, !stopped {
            do { apiServer = try APISocket.start(api) } catch { Log.info("api socket: \(error)") }
        } else if !on, let server = apiServer {
            server.stop()
            apiServer = nil
            Log.info("api socket: off")
        }
    }

    /// The `quit` action: answers first, then shuts down and exits with
    /// status 0. The application never starts itself again; `relaunch`
    /// may only be false.
    public func quitAction(_ terminate: @escaping () -> Void) -> (JSONObject) throws -> JSONObject {
        return { args in
            if args.bool("relaunch") == true {
                throw ServiceError(400, "relaunch_unsupported", "ANet Local does not start itself again; its host decides")
            }
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.2) { terminate() }
            return ["ok": true, "pid": Int(getpid()), "relaunch": false]
        }
    }

    /// Ends the engines (the gateway port, the capability socket, Bonjour,
    /// the discovery port and the local model server), the API socket and
    /// the lock, in that order. Safe to call more than once.
    public func shutdown(reason: String) {
        mutex.lock()
        if stopped { mutex.unlock(); return }
        stopped = true
        let server = apiServer
        apiServer = nil
        mutex.unlock()
        Log.info("stopping (\(reason))")
        engine.stop()
        server?.stop()
        lock.release()
        Log.info("stopped: gateway port, sockets and lock released")
        Log.flush()
    }

    /// SIGTERM, SIGINT and SIGHUP run `handler` on the main queue.
    public func onTerminationSignals(_ handler: @escaping (Int32) -> Void) {
        for sig in [SIGTERM, SIGINT, SIGHUP] {
            signal(sig, SIG_IGN)
            let source = DispatchSource.makeSignalSource(signal: sig, queue: .main)
            source.setEventHandler { handler(sig) }
            source.resume()
            signalSources.append(source)
        }
    }
}
