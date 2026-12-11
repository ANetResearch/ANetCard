import ANetLocalCore
import CryptoKit
import Foundation

/// anet-local-tool: ANet Local without its windows, for operators and tests.
let usage = """
usage: anet-local-tool <command> [arguments]

  serve                         run the engine headless; the UI API listens on ~/.anet-local/run/api.sock
                                (exits with status 0, changing nothing, when an instance is running)
  version                       print the version
  call CAPABILITY JSON [FILE…]  run one capability call on this Mac (FILE as path or path:mime)
  classify TEXT…                classify with the local intent model
  distill IN.txt OUT.jsonl      label utterances (one per line) with the network's intent.classify
  train IN.jsonl [OUT.json]     train the local intent model from distilled labels
  card-call URL CARD KEYFILE SKILL JSON
                                act as a card: signed directory lookup and capability call through a gateway
  pair-sim URL CARD [SECRET_OUT] [CARD_AID]
                                act as a card in the pairing handshake (X25519 + six-digit code);
                                CARD_AID is sent as the card's own ANet AID
"""

func fail(_ message: String) -> Never {
    FileHandle.standardError.write(Data("anet-local-tool: \(message)\n".utf8))
    exit(1)
}

func run<T>(_ work: @escaping () async throws -> T) throws -> T {
    let semaphore = DispatchSemaphore(value: 0)
    var outcome: Result<T, Error>!
    Task.detached {
        do { outcome = .success(try await work()) } catch { outcome = .failure(error) }
        semaphore.signal()
    }
    semaphore.wait()
    return try outcome.get()
}

func pretty(_ value: Any) -> String { String(decoding: JSON.data(value, pretty: true), as: UTF8.self) }

var args = Array(CommandLine.arguments.dropFirst())
guard let command = args.first else { print(usage); exit(2) }
args.removeFirst()

switch command {
case "version", "--version":
    print(LaunchOptions.versionText(build: nil))

case "serve":
    // The same instance rule as the application: a running instance (of
    // either) is never disturbed.
    let lock: InstanceLock
    switch InstanceLock.claim(mode: .background) {
    case .running(let other):
        Log.info("anet-local-tool serve (pid \(getpid())): another instance is running (\(other.summary)); exiting without changes")
        Log.flush()
        exit(0)
    case .acquired(let held):
        lock = held
    }
    let engine: Engine
    do { engine = try Engine() } catch {
        lock.release()
        fail("\(error)")
    }
    let core = CoreProcess(lock: lock, engine: engine, mode: .background)
    let stop: () -> Never = {
        core.shutdown(reason: "headless stop")
        exit(0)
    }
    engine.appActions["quit"] = core.quitAction { stop() }
    core.onTerminationSignals { sig in
        Log.info("signal \(sig)")
        stop()
    }
    core.setAPISocket(true)
    engine.start()
    Log.info("headless: API on \(APISocket.path.path)")
    withExtendedLifetime(core) { RunLoop.main.run() }

case "call":
    guard args.count >= 2, let callArgs = JSON.object(Data(args[1].utf8)) else { fail("call CAPABILITY JSON [FILE…]") }
    let engine = try Engine()
    var files: [InputFile] = []
    for spec in args.dropFirst(2) {
        let parts = spec.split(separator: ":", maxSplits: 1).map(String.init)
        let url = URL(fileURLWithPath: parts[0])
        guard let data = try? Data(contentsOf: url) else { fail("cannot read \(parts[0])") }
        let mime = parts.count > 1 ? parts[1] : (url.pathExtension == "wav" ? "audio/wav" : url.pathExtension == "png" ? "image/png" : "image/jpeg")
        files.append(InputFile(name: url.lastPathComponent, mime: mime, data: data))
    }
    let started = Date()
    do {
        var result = try run { try await engine.services.call(args[0], args: callArgs, files: files, caller: Caller(id: "tool", kind: .local)) }
        if let audio = result.str("audio_b64") {
            let out = URL(fileURLWithPath: "anet-local-tts.wav")
            try Audio.wav(pcm16k: Data(base64Encoded: audio) ?? Data()).write(to: out)
            result["audio_b64"] = "(\(audio.count) chars; written to \(out.path))"
        }
        if var vectors = result["vectors"] as? [[Double]] {
            vectors = vectors.map { Array($0.prefix(6)) }
            result["vectors"] = vectors.map { $0.map { ($0 * 1000).rounded() / 1000 } }
        }
        print(pretty(result))
        print("ms=\(Int(Date().timeIntervalSince(started) * 1000))")
    } catch {
        fail("\(error)")
    }

case "classify":
    guard !args.isEmpty else { fail("classify TEXT…") }
    _ = try Engine()
    for text in args {
        let started = Date()
        let r = try IntentModel.shared.classify(text)
        let ms = Date().timeIntervalSince(started) * 1000
        print("\(r.str("mode") ?? "?")\t\(r.double("p") ?? 0)\t\(String(format: "%.1f", ms)) ms\t\(text)")
    }

case "distill":
    guard args.count >= 2 else { fail("distill IN.txt OUT.jsonl") }
    let engine = try Engine()
    let lines = (try String(contentsOfFile: args[0], encoding: .utf8)).split(separator: "\n")
        .map { $0.trimmingCharacters(in: .whitespaces) }.filter { !$0.isEmpty && !$0.hasPrefix("#") }
    let outURL = URL(fileURLWithPath: args[1])
    var done = Set<String>()
    if let existing = try? String(contentsOf: outURL, encoding: .utf8) {
        for line in existing.split(separator: "\n") { if let t = JSON.object(Data(line.utf8))?.str("text") { done.insert(t) } }
    }
    if !FileManager.default.fileExists(atPath: outURL.path) { FileManager.default.createFile(atPath: outURL.path, contents: nil) }
    let out = try FileHandle(forWritingTo: outURL)
    out.seekToEndOfFile()
    let todo = lines.filter { !done.contains($0) }
    print("distill: \(todo.count) to label, \(done.count) already labelled")
    let lock = NSLock()
    var labelled = 0, failed = 0
    let queue = OperationQueue()
    queue.maxConcurrentOperationCount = 3
    for (i, text) in todo.enumerated() {
        queue.addOperation {
            for attempt in 0..<4 {
                do {
                    let r = try run { try await engine.services.forward("intent.classify", args: ["text": text], rotate: i + attempt) }
                    guard let probs = r.obj("probs") else { throw ServiceError(502, "no_probs") }
                    let line = JSON.string(["text": text, "mode": r.str("mode") ?? "", "p": r.double("p") ?? 0, "probs": probs,
                                            "via": r.str("via") ?? ""]) + "\n"
                    lock.lock()
                    out.write(Data(line.utf8))
                    labelled += 1
                    if labelled % 25 == 0 { print("distill: \(labelled)/\(todo.count)") }
                    lock.unlock()
                    return
                } catch {
                    Thread.sleep(forTimeInterval: Double(1 << attempt))
                }
            }
            lock.lock(); failed += 1; lock.unlock()
        }
    }
    queue.waitUntilAllOperationsAreFinished()
    print("distill: labelled \(labelled), failed \(failed)")

case "train":
    guard !args.isEmpty else { fail("train IN.jsonl [OUT.json]") }
    _ = try Engine()
    let labels = ["note", "remind", "recall", "chat", "task", "reply", "app"]
    var samples: [IntentTrainer.Sample] = []
    var counts: [String: Int] = [:]
    let started = Date()
    for line in try String(contentsOfFile: args[0], encoding: .utf8).split(separator: "\n") {
        guard let obj = JSON.object(Data(line.utf8)), let text = obj.str("text"), let probs = obj.obj("probs") else { continue }
        var target = labels.map { Float((probs[$0] as? Double) ?? (probs[$0] as? NSNumber)?.doubleValue ?? 0) }
        let total = target.reduce(0, +)
        guard total > 0.5 else { continue }
        target = target.map { $0 / total }
        samples.append(IntentTrainer.Sample(text: text, x: try IntentFeatures.vector(text), target: target))
        counts[obj.str("mode") ?? "?", default: 0] += 1
    }
    print("train: \(samples.count) samples \(counts.sorted { $0.key < $1.key }.map { "\($0.key)=\($0.value)" }.joined(separator: " ")); features in \(Int(Date().timeIntervalSince(started) * 1000)) ms")
    let t0 = Date()
    // ANETLOCAL_TRAIN="epochs,rate,decay" tunes the trainer.
    let tune = (ProcessInfo.processInfo.environment["ANETLOCAL_TRAIN"] ?? "").split(separator: ",").map(String.init)
    let result = IntentTrainer.train(samples, labels: labels,
                                     epochs: tune.count > 0 ? Int(tune[0]) ?? 600 : 600,
                                     rate: tune.count > 1 ? Float(tune[1]) ?? 0.02 : 0.02,
                                     decay: tune.count > 2 ? Float(tune[2]) ?? 1e-4 : 1e-4)
    print(String(format: "train: accuracy train %.3f, held-out %.3f (agreement with the teacher); %d ms", result.trainAccuracy,
                 result.testAccuracy, Int(Date().timeIntervalSince(t0) * 1000)))
    for (label, a) in result.agreement.sorted(by: { $0.key < $1.key }) { print(String(format: "  %-7@ %.3f", label as NSString, a)) }
    for c in result.confusions.prefix(12) { print("  miss: \(c)") }
    let outPath = args.count > 1 ? URL(fileURLWithPath: args[1]) : IntentModel.file
    let model: JSONObject = [
        "labels": labels,
        "weights": result.weights.map { $0.map { Double($0) } },
        "bias": result.bias.map { Double($0) },
        "features": ["embedding": "apple-nl-sentence-zh", "dimension": AppleEmbedding.shared.dimension, "hashDims": IntentFeatures.hashDims],
        "info": ["samples": samples.count, "heldOutAgreement": (result.testAccuracy * 1000).rounded() / 1000,
                 "trainAgreement": (result.trainAccuracy * 1000).rounded() / 1000, "teacher": "intent.classify (ANet network)",
                 "trained": ISO8601DateFormatter().string(from: Date())],
    ]
    try JSON.data(model).write(to: outPath, options: .atomic)
    print("train: wrote \(outPath.path)")

case "card-call":
    guard args.count >= 5 else { fail("card-call URL CARD KEYFILE SKILL JSON") }
    let base = args[0], card = args[1].uppercased()
    guard let key = (try? String(contentsOfFile: args[2], encoding: .utf8)).flatMap({ Data(hex: $0.trimmingCharacters(in: .whitespacesAndNewlines)) }) else {
        fail("cannot read a hex key from \(args[2])")
    }
    func signed(_ method: String, _ target: String, _ body: Data?) throws -> (Int, Data) {
        let ts = String(Int(Date().timeIntervalSince1970))
        let nonce = randomHex(16)
        let message = ["ANETCARD-HMAC-SHA256", method, target, ts, nonce, String(body?.count ?? 0)].joined(separator: "\n")
        let sign = Data(HMAC<SHA256>.authenticationCode(for: Data(message.utf8), using: SymmetricKey(data: key))).hex
        var req = URLRequest(url: URL(string: base + target)!)
        req.httpMethod = method
        req.httpBody = body
        req.timeoutInterval = 180
        for (k, v) in ["X-ANet-Card": card, "X-ANet-Time": ts, "X-ANet-Nonce": nonce, "X-ANet-Sign": sign,
                       "Content-Type": "application/json", "A2A-Version": "1.0"] { req.setValue(v, forHTTPHeaderField: k) }
        return try run {
            let (data, resp) = try await URLSession.shared.data(for: req)
            return ((resp as? HTTPURLResponse)?.statusCode ?? 0, data)
        }
    }
    let skill = args[3]
    let (s1, listing) = try signed("GET", "/a2a/v1/agents?skill=\(skill.addingPercentEncoding(withAllowedCharacters: .alphanumerics) ?? skill)&limit=12", nil)
    let agents = (JSON.object(listing)?["agents"] as? [JSONObject]) ?? []
    print("directory: status \(s1), \(agents.count) providers: \(agents.prefix(4).map { "\($0.str("name") ?? "?")\($0.bool("anet.local") == true ? " [local]" : "")" })")
    guard let aid = agents.first?.str("aid") else { fail("no provider") }
    let rpc: JSONObject = ["jsonrpc": "2.0", "id": 1, "method": "SendMessage", "params": [
        "message": ["role": "ROLE_USER", "messageId": "sim-\(randomHex(6))",
                    "parts": [["data": ["skill": skill, "args": JSON.object(Data(args[4].utf8)) ?? [:]]]]],
        "configuration": ["historyLength": 0]]]
    let t0 = Date()
    let (s2, answer) = try signed("POST", "/a2a/v1/agents/\(aid)/jsonrpc", JSON.data(rpc))
    let task = JSON.object(answer)?.obj("result")?.obj("task") ?? [:]
    let state = task.obj("status")?.str("state") ?? "?"
    var observed = ""
    for a in task["artifacts"] as? [JSONObject] ?? [] {
        for p in a["parts"] as? [JSONObject] ?? [] { observed = p.obj("data")?.obj("evidence")?.str("observed_state") ?? observed }
    }
    print("call: status \(s2) state \(state) ms \(Int(Date().timeIntervalSince(t0) * 1000)) local=\(task.obj("metadata")?.bool("anet.local") ?? false)")
    print(observed.isEmpty ? String(decoding: answer.prefix(600), as: UTF8.self) : String(observed.prefix(600)))

case "pair-sim":
    guard args.count >= 2 else { fail("pair-sim URL CARD [SECRET_OUT] [CARD_AID]") }
    let base = args[0], card = args[1].uppercased()
    let mine = Curve25519.KeyAgreement.PrivateKey()
    func post(_ path: String, _ body: JSONObject) throws -> (Int, JSONObject) {
        var req = URLRequest(url: URL(string: base + path)!)
        req.httpMethod = "POST"
        req.httpBody = JSON.data(body)
        req.setValue("application/json", forHTTPHeaderField: "Content-Type")
        return try run {
            let (data, resp) = try await URLSession.shared.data(for: req)
            return ((resp as? HTTPURLResponse)?.statusCode ?? 0, JSON.object(data) ?? [:])
        }
    }
    var helloBody: JSONObject = ["card": card, "pub": mine.publicKey.rawRepresentation.hex]
    if args.count > 3 { helloBody["card_aid"] = args[3] }
    let (s, hello) = try post("/v1/pair/hello", helloBody)
    guard s == 200, let session = hello.str("session"), let macPub = hello.str("pub").flatMap({ Data(hex: $0) }) else {
        fail("hello: status \(s) \(hello)")
    }
    let shared = try mine.sharedSecretFromKeyAgreement(with: try Curve25519.KeyAgreement.PublicKey(rawRepresentation: macPub))
    let cardKey = mine.publicKey.rawRepresentation
    let code = Pairing.code(cardKey: cardKey, macKey: macPub, shared: shared.withUnsafeBytes { Data($0) })
    let secret = Pairing.secret(cardKey: cardKey, macKey: macPub, shared: shared)
    print("pair: session \(session) with \(hello.str("name") ?? "?"); code \(code). Confirm it on the Mac.")
    let proof = Data(HMAC<SHA256>.authenticationCode(for: Data("ANET-PAIR-CONFIRM-V1\n\(session)".utf8), using: SymmetricKey(data: secret))).hex
    for _ in 0..<120 {
        let (st, r) = try post("/v1/pair/confirm", ["session": session, "proof": proof])
        if st == 200 {
            print("pair: done (\(r.str("name") ?? ""))")
            if args.count > 2 && args[2] != "-" {
                FileManager.default.createFile(atPath: args[2], contents: Data(secret.hex.utf8), attributes: [.posixPermissions: 0o600])
                print("pair: secret written to \(args[2])")
            }
            exit(0)
        }
        if st != 202 { fail("confirm: status \(st) \(r)") }
        Thread.sleep(forTimeInterval: 1)
    }
    fail("pair: not confirmed in time")

default:
    print(usage)
    exit(2)
}
