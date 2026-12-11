import Foundation

/// A large language model that runs on this Mac with Apple's MLX: a private
/// Python environment with mlx-lm, a model in Application Support, and an
/// OpenAI-compatible server on loopback that only ANet Local starts and
/// stops (its own child process, recorded by PID).
public final class LocalLLM {
    public struct Model {
        public var id: String
        public var repo: String
        public var title: String
        public var size: String
        public var memoryGB: Double
    }

    public static let catalog: [Model] = [
        Model(id: "qwen3-4b", repo: "mlx-community/Qwen3-4B-Instruct-2507-4bit", title: "Qwen3 4B Instruct", size: "2.3 GB", memoryGB: 3.2),
        Model(id: "qwen3-1.7b", repo: "mlx-community/Qwen3-1.7B-4bit", title: "Qwen3 1.7B", size: "1.0 GB", memoryGB: 1.6),
        Model(id: "qwen3-8b", repo: "mlx-community/Qwen3-8B-4bit", title: "Qwen3 8B", size: "4.6 GB", memoryGB: 5.8),
    ]

    public enum State: String { case absent, installing, installed, starting, running, failed }

    public static let shared = LocalLLM()
    public let port: UInt16 = 47320
    private let lock = NSLock()
    private var process: Process?
    private var installer: Process?
    public private(set) var state: State = .absent
    public private(set) var detail = ""
    public private(set) var progress: Double = 0
    public private(set) var startedAt: Date?
    public var onChange: (() -> Void)?
    public var store: Store?

    var root: URL { Paths.support.appendingPathComponent("engines/mlx", isDirectory: true) }
    var venvPython: URL { root.appendingPathComponent("venv/bin/python") }
    var pidFile: URL { root.appendingPathComponent("server.pid") }
    var logFile: URL { Paths.home.appendingPathComponent("Library/Logs/ANetLocal-mlx.log") }
    func modelDir(_ m: Model) -> URL { Paths.models.appendingPathComponent(m.repo.replacingOccurrences(of: "/", with: "--"), isDirectory: true) }

    public var selected: Model {
        let id = (store?.setting("llm.model") as? String) ?? "qwen3-4b"
        return Self.catalog.first { $0.id == id } ?? Self.catalog[0]
    }

    public var mirror: String { (store?.setting("llm.mirror") as? String) ?? "https://hf-mirror.com" }
    /// Where models come from: "modelscope" (default; fast in mainland China)
    /// or "huggingface" (through llm.mirror).
    public var source: String { (store?.setting("llm.source") as? String) ?? "modelscope" }

    /// Downloads a model repository into a folder: resumable (HTTP Range),
    /// with each file checked against its published SHA-256 when the source
    /// gives one. Standard library only; runs in the engine's Python.
    static let downloader = #"""
    import fnmatch, hashlib, json, os, sys, time, urllib.parse, urllib.request
    repo, dest, source, endpoint = sys.argv[1:5]
    patterns = ["*.json", "*.safetensors", "*.txt", "*.model", "*.tiktoken", "*.jinja"]
    def open_url(url, start=0):
        headers = {"User-Agent": "anet-local"}
        if start:
            headers["Range"] = "bytes=%d-" % start
        return urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=60)
    if source == "modelscope":
        base = "https://modelscope.cn/api/v1/models/" + repo
        listing = json.load(open_url(base + "/repo/files?Revision=master&Recursive=true"))
        files = [(f["Path"], int(f.get("Size") or 0), f.get("Sha256") or "") for f in listing["Data"]["Files"] if f.get("Type") == "blob"]
        url_for = lambda p: base + "/repo?Revision=master&FilePath=" + urllib.parse.quote(p)
    else:
        info = json.load(open_url(endpoint.rstrip("/") + "/api/models/" + repo))
        files = [(f["rfilename"], 0, "") for f in info.get("siblings", [])]
        url_for = lambda p: endpoint.rstrip("/") + "/" + repo + "/resolve/main/" + urllib.parse.quote(p)
    files = [f for f in files if any(fnmatch.fnmatch(f[0], p) for p in patterns)]
    print("files", len(files), "bytes", sum(f[1] for f in files), flush=True)
    for path, size, sha in files:
        out = os.path.join(dest, path)
        os.makedirs(os.path.dirname(out) or dest, exist_ok=True)
        if os.path.exists(out) and (not size or os.path.getsize(out) == size):
            continue
        part = out + ".part"
        for attempt in range(8):
            have = os.path.getsize(part) if os.path.exists(part) else 0
            try:
                r = open_url(url_for(path), have)
                with open(part, "ab" if have and r.status == 206 else "wb") as f:
                    while True:
                        chunk = r.read(1 << 20)
                        if not chunk:
                            break
                        f.write(chunk)
                if size and os.path.getsize(part) != size:
                    raise IOError("short read")
                break
            except Exception as e:
                print("retry", path, e, flush=True)
                time.sleep(min(30, 2 * (attempt + 1)))
        else:
            sys.exit("download failed: " + path)
        if sha:
            h = hashlib.sha256()
            with open(part, "rb") as f:
                for block in iter(lambda: f.read(1 << 20), b""):
                    h.update(block)
            if h.hexdigest() != sha.lower():
                os.remove(part)
                sys.exit("checksum mismatch: " + path)
        os.replace(part, out)
        print("ok", path, flush=True)
    """#
    public var pypi: String { (store?.setting("llm.pypi") as? String) ?? "https://mirrors.aliyun.com/pypi/simple/" }

    public init() {}

    public func refresh() {
        lock.lock(); defer { lock.unlock() }
        if state == .installing || state == .starting || state == .running { return }
        let ready = FileManager.default.isExecutableFile(atPath: venvPython.path) && modelInstalled(selected)
        state = ready ? .installed : (state == .failed ? .failed : .absent)
    }

    public func modelInstalled(_ m: Model) -> Bool {
        let dir = modelDir(m)
        let files = (try? FileManager.default.contentsOfDirectory(atPath: dir.path)) ?? []
        return files.contains("config.json") && files.contains { $0.hasSuffix(".safetensors") } &&
            !FileManager.default.fileExists(atPath: dir.appendingPathComponent(".incomplete").path)
    }

    public func json() -> JSONObject {
        refresh()
        let m = selected
        return ["state": state.rawValue, "detail": detail, "progress": progress, "port": port,
                "model": ["id": m.id, "title": m.title, "repo": m.repo, "size": m.size, "memoryGB": m.memoryGB],
                "installedModels": Self.catalog.filter { modelInstalled($0) }.map(\.id),
                "catalog": Self.catalog.map { ["id": $0.id, "title": $0.title, "repo": $0.repo, "size": $0.size, "memoryGB": $0.memoryGB] },
                "runtimeInstalled": FileManager.default.isExecutableFile(atPath: venvPython.path),
                "startedAt": startedAt?.timeIntervalSince1970 ?? 0, "mirror": mirror, "source": source,
                "pid": process?.processIdentifier ?? 0]
    }

    private func set(_ s: State, _ d: String, progress p: Double? = nil) {
        lock.lock()
        state = s
        detail = d
        if let p { progress = p }
        lock.unlock()
        Log.info("mlx \(s.rawValue) \(d)")
        onChange?()
    }

    /// The Python that creates the private environment: 3.10 or newer when
    /// one is found, else the system Python.
    func basePython() -> String {
        let fm = FileManager.default
        var candidates = [Paths.home.appendingPathComponent(".local/bin/python3.13").path,
                          Paths.home.appendingPathComponent(".local/bin/python3.12").path,
                          "/opt/homebrew/bin/python3", "/usr/local/bin/python3"]
        let uvPythons = Paths.home.appendingPathComponent(".local/share/uv/python")
        for dir in (try? fm.contentsOfDirectory(atPath: uvPythons.path))?.sorted().reversed() ?? [] where dir.hasPrefix("cpython-3.1") {
            candidates.append(uvPythons.appendingPathComponent("\(dir)/bin/python3").path)
        }
        candidates.append("/usr/bin/python3")
        return candidates.first { fm.isExecutableFile(atPath: $0) } ?? "/usr/bin/python3"
    }

    /// Runs one installer step; output goes to the engine log.
    private func step(_ exe: String, _ args: [String], env: [String: String] = [:]) throws {
        let p = Process()
        p.executableURL = URL(fileURLWithPath: exe)
        p.arguments = args
        var e = ProcessInfo.processInfo.environment
        e.merge(env) { _, b in b }
        e["PIP_DISABLE_PIP_VERSION_CHECK"] = "1"
        p.environment = e
        FileManager.default.createFile(atPath: logFile.path, contents: nil)
        let log = try FileHandle(forWritingTo: logFile)
        log.seekToEndOfFile()
        p.standardOutput = log
        p.standardError = log
        lock.lock(); installer = p; lock.unlock()
        try p.run()
        p.waitUntilExit()
        lock.lock(); installer = nil; lock.unlock()
        guard p.terminationStatus == 0 else {
            throw ServiceError(500, "install_failed", "\((args.first ?? exe)) exited \(p.terminationStatus); see \(logFile.path)")
        }
    }

    /// Installs the runtime (once) and the selected model. Runs in the background.
    public func install(model: Model? = nil) {
        let m = model ?? selected
        lock.lock()
        if state == .installing { lock.unlock(); return }
        state = .installing
        lock.unlock()
        if let model { store?.setSetting("llm.model", model.id) }
        DispatchQueue.global(qos: .utility).async { [self] in
            do {
                try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
                if !FileManager.default.isExecutableFile(atPath: venvPython.path) {
                    set(.installing, "创建运行环境", progress: 0.05)
                    try step(basePython(), ["-m", "venv", root.appendingPathComponent("venv").path])
                    set(.installing, "安装 MLX 运行时", progress: 0.15)
                    try step(venvPython.path, ["-m", "pip", "install", "--quiet", "-i", pypi, "--upgrade", "pip"])
                    try step(venvPython.path, ["-m", "pip", "install", "--quiet", "-i", pypi, "mlx-lm", "huggingface_hub"])
                }
                if !modelInstalled(m) {
                    set(.installing, "下载模型 \(m.title)（\(m.size)）", progress: 0.3)
                    let dir = modelDir(m)
                    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
                    FileManager.default.createFile(atPath: dir.appendingPathComponent(".incomplete").path, contents: nil)
                    let watcher = DispatchSource.makeTimerSource(queue: .global())
                    watcher.schedule(deadline: .now() + 2, repeating: 2)
                    let target = Double(m.memoryGB) * 0.72 * 1e9
                    watcher.setEventHandler { [self] in
                        let bytes = Self.size(of: dir)
                        let fraction = min(0.98, 0.3 + 0.68 * Double(bytes) / target)
                        lock.lock(); progress = fraction
                        detail = "下载模型 \(m.title)：\(ByteCountFormatter.string(fromByteCount: Int64(bytes), countStyle: .file))"
                        lock.unlock()
                        onChange?()
                    }
                    watcher.resume()
                    defer { watcher.cancel() }
                    do {
                        try step(venvPython.path, ["-c", Self.downloader, m.repo, dir.path, source, mirror])
                    } catch where source == "modelscope" {
                        // The other source, once, before giving up.
                        set(.installing, "改从 Hugging Face 镜像下载 \(m.title)", progress: 0.3)
                        try step(venvPython.path, ["-c", Self.downloader, m.repo, dir.path, "huggingface", mirror])
                    }
                    try? FileManager.default.removeItem(at: dir.appendingPathComponent(".incomplete"))
                }
                set(.installed, "已安装 \(m.title)", progress: 1)
            } catch {
                set(.failed, "\(error)", progress: 0)
            }
        }
    }

    static func size(of dir: URL) -> Int {
        var total = 0
        if let e = FileManager.default.enumerator(at: dir, includingPropertiesForKeys: [.fileSizeKey]) {
            for case let u as URL in e { total += (try? u.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0 }
        }
        return total
    }

    /// Starts the model server and waits until it answers.
    public func start() throws {
        refresh()
        lock.lock()
        if state == .running || state == .starting { lock.unlock(); return }
        lock.unlock()
        let m = selected
        guard FileManager.default.isExecutableFile(atPath: venvPython.path), modelInstalled(m) else {
            throw ServiceError(409, "not_installed", "本机大模型尚未安装")
        }
        reapOrphan()
        set(.starting, "正在载入模型")
        let p = Process()
        p.executableURL = venvPython
        p.arguments = ["-m", "mlx_lm.server", "--model", modelDir(m).path, "--host", "127.0.0.1", "--port", String(port)]
        var env = ProcessInfo.processInfo.environment
        env["HF_HUB_OFFLINE"] = "1"
        p.environment = env
        FileManager.default.createFile(atPath: logFile.path, contents: nil)
        let log = try FileHandle(forWritingTo: logFile)
        log.seekToEndOfFile()
        p.standardOutput = log
        p.standardError = log
        p.terminationHandler = { [weak self] proc in
            guard let self else { return }
            try? FileManager.default.removeItem(at: self.pidFile)
            self.lock.lock()
            let wasRunning = self.process === proc
            if wasRunning { self.process = nil; self.startedAt = nil }
            self.lock.unlock()
            if wasRunning { self.set(.installed, "已停止（退出码 \(proc.terminationStatus)）") }
        }
        try p.run()
        lock.lock(); process = p; lock.unlock()
        try? "\(p.processIdentifier)".write(to: pidFile, atomically: true, encoding: .utf8)
        DispatchQueue.global().async { [self] in
            for _ in 0..<240 {
                Thread.sleep(forTimeInterval: 0.5)
                guard p.isRunning else { return }
                if let (code, _) = try? LoopbackHTTP.fetch(port: port, method: "GET", target: "/v1/models", timeout: 2), code == 200 {
                    // One short completion loads the weights and compiles the
                    // kernels, so the first real call is not the slow one.
                    set(.starting, "正在预热")
                    let warm = JSON.data(["model": modelDir(m).path, "max_tokens": 1,
                                          "messages": [["role": "user", "content": "你好"]]])
                    _ = try? LoopbackHTTP.fetch(port: port, method: "POST", target: "/v1/chat/completions",
                                                headers: ["Content-Type": "application/json"], body: warm, timeout: 120)
                    lock.lock(); startedAt = Date(); lock.unlock()
                    set(.running, "\(m.title) · 127.0.0.1:\(port)")
                    return
                }
            }
            set(.failed, "启动超时；见 \(logFile.path)")
        }
    }

    /// Ends a running installation step (our own child, by its PID).
    public func cancelInstall() {
        lock.lock()
        let p = installer
        lock.unlock()
        if let p, p.isRunning { p.terminate() }
    }

    /// Stops the server only when this process started one (at shutdown).
    public func stopIfRunning() {
        lock.lock()
        let running = process != nil
        lock.unlock()
        if running { stop() }
    }

    public func stop() {
        lock.lock()
        let p = process
        process = nil
        startedAt = nil
        lock.unlock()
        if let p, p.isRunning { p.terminate() }   // our own child, by its PID
        try? FileManager.default.removeItem(at: pidFile)
        set(.installed, "已停止")
    }

    /// A server left by an earlier run of ANet Local that ended without
    /// stopping it: ended by the PID recorded at its start, and only when
    /// that PID still runs this engine's server.
    func reapOrphan() {
        guard let text = try? String(contentsOf: pidFile, encoding: .utf8), let pid = Int32(text.trimmingCharacters(in: .whitespacesAndNewlines)),
              pid > 1 else { return }
        defer { try? FileManager.default.removeItem(at: pidFile) }
        let ps = Process()
        ps.executableURL = URL(fileURLWithPath: "/bin/ps")
        ps.arguments = ["-p", String(pid), "-o", "command="]
        let out = Pipe()
        ps.standardOutput = out
        try? ps.run()
        ps.waitUntilExit()
        let command = String(decoding: out.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self)
        if command.contains("mlx_lm.server") && command.contains(root.path) || command.contains("mlx_lm.server") && command.contains(Paths.models.path) {
            kill(pid, SIGTERM)
            Log.info("mlx: ended the server left by an earlier run (pid \(pid))")
        }
    }

    public var chatProvider: OpenAICompatible? {
        guard state == .running else { return nil }
        return OpenAICompatible(baseURL: "http://127.0.0.1:\(port)/v1", key: nil, model: modelDir(selected).path)
    }
}

extension OpenAICompatible {
    public init(baseURL: String, key: String?, model: String) {
        self.baseURL = baseURL
        self.key = key
        self.model = model
    }
}
