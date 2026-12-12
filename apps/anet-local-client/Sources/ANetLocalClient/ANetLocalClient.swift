import CryptoKit
import Foundation

/// The client of ANet Local on the owner's phone: pairing with a pairing
/// offer, the choice of path, and calls to the computer's services.
///
/// ```swift
/// let client = ANetLocalClient(remote: myTransport)   // remote: optional
/// try await client.pair(uri: scannedText, deviceName: "iPhone", deviceAID: myAID)
/// let reply = try await client.chat("今天下午有什么安排？")
/// ```
///
/// Every call chooses its path: the local gateway when it answers (checked
/// at most every `recheckInterval` seconds, and after any failure), the
/// remote transport otherwise. A call whose connection to the gateway
/// cannot be opened moves to the remote path; a call that reached the
/// gateway is not repeated.
public actor ANetLocalClient {
    public struct Configuration: Sendable {
        public var path: PathPreference
        /// Look for the gateway with Bonjour (`_anet-gw._tcp`) besides the offer's addresses.
        public var useBonjour: Bool
        /// Seconds for one reachability check of an address, and for the Bonjour lookup.
        public var probeTimeout: TimeInterval
        public var browseTimeout: TimeInterval
        /// Seconds during which a found gateway is used without a new check.
        public var recheckInterval: TimeInterval
        /// Seconds to open a connection to the gateway.
        public var connectTimeout: TimeInterval
        /// Seconds for one capability call, and for one voice or text turn.
        public var callTimeout: TimeInterval
        public var turnTimeout: TimeInterval

        public init(path: PathPreference = .automatic, useBonjour: Bool = true, probeTimeout: TimeInterval = 1.0,
                    browseTimeout: TimeInterval = 2.0, recheckInterval: TimeInterval = 30, connectTimeout: TimeInterval = 5,
                    callTimeout: TimeInterval = 120, turnTimeout: TimeInterval = 180) {
            self.path = path
            self.useBonjour = useBonjour
            self.probeTimeout = probeTimeout
            self.browseTimeout = browseTimeout
            self.recheckInterval = recheckInterval
            self.connectTimeout = connectTimeout
            self.callTimeout = callTimeout
            self.turnTimeout = turnTimeout
        }
    }

    enum Route {
        case local(GatewayAddress)
        case remote(RemoteRoute)
    }

    struct RemoteRoute {
        let transport: any RemoteTransport
        let node: String
    }

    enum TurnInput: Sendable {
        case text(String)
        case audio(VoiceInput)
    }

    public nonisolated let configuration: Configuration
    private let store: any CredentialStore
    private var remote: (any RemoteTransport)?
    private var loaded = false
    private var credentials: DeviceCredentials?
    private var localAddress: GatewayAddress?
    private var localCheckedAt: Date?
    private var localFailedAt: Date?
    private var clockOffset = 0
    private var clockCheckedAt: Date?

    /// - Parameters:
    ///   - store: where the pairing is kept (the Keychain by default).
    ///   - remote: the app's ANet transport for calls away from the local network.
    public init(store: any CredentialStore = KeychainCredentialStore(), remote: (any RemoteTransport)? = nil,
                configuration: Configuration = Configuration()) {
        self.store = store
        self.remote = remote
        self.configuration = configuration
    }

    /// Sets or removes the remote transport (for example once the app's node has started).
    public func setRemoteTransport(_ transport: (any RemoteTransport)?) {
        remote = transport
    }

    // MARK: pairing

    /// The paired computer, or nil.
    public func pairedComputer() throws -> PairedComputer? {
        try load()?.computer
    }

    public func isPaired() -> Bool {
        ((try? load()) ?? nil) != nil
    }

    /// Pairs with the computer of a scanned pairing offer.
    /// - Parameters:
    ///   - uri: the text of the QR code (`anet-local://pair?…`).
    ///   - deviceName: the name the computer shows for this device when the
    ///     offer gave none (at most 40 characters).
    ///   - deviceAID: this device's own ANet AID. The computer puts it on its
    ///     node's allow list, which the remote path needs. May be empty.
    @discardableResult
    public func pair(uri: String, deviceName: String = "", deviceAID: String = "") async throws -> PairedComputer {
        try await pair(offer: PairingOffer(uri: uri), deviceName: deviceName, deviceAID: deviceAID)
    }

    /// Pairs with the computer of a pairing offer. A device paired before
    /// is replaced (the computer keeps one device per AID).
    @discardableResult
    public func pair(offer: PairingOffer, deviceName: String = "", deviceAID: String = "",
                     preferredDeviceID: String? = nil) async throws -> PairedComputer {
        guard deviceAID.isEmpty || PairingOffer.isAID(deviceAID) else {
            throw ANetLocalError.pairingFailed(code: "bad_card_aid", status: 0)
        }
        var candidates = offer.addresses.map { GatewayAddress.host($0, offer.port) }
        if !offer.host.isEmpty { candidates.append(.host(offer.host, offer.port)) }
        guard let address = await Discovery.locate(candidates: candidates, gatewayID: offer.gatewayID, bonjour: configuration.useBonjour,
                                                   probeTimeout: configuration.probeTimeout,
                                                   browseTimeout: configuration.browseTimeout) else {
            throw ANetLocalError.unreachable
        }
        let key = Curve25519.KeyAgreement.PrivateKey()
        let pub = hex(key.publicKey.rawRepresentation)
        var hello: [String: JSONValue] = [
            "pub": .string(pub), "kind": .string(offer.kind), "offer": .string(offer.id),
            "offer_proof": .string(PairingCrypto.offerProof(secret: offer.secret, offer: offer.id, devicePub: pub, aid: deviceAID)),
        ]
        if !deviceAID.isEmpty { hello["card_aid"] = .string(deviceAID) }
        let name = deviceName.trimmingCharacters(in: .whitespacesAndNewlines)
        if !name.isEmpty { hello["name"] = .string(String(name.prefix(40))) }
        if let preferredDeviceID, !preferredDeviceID.isEmpty { hello["card"] = .string(preferredDeviceID) }

        let (h1, b1) = try await post(address, "/v1/pair/hello", .object(hello))
        guard h1.status == 200 else { throw Self.pairingError(h1.status, b1) }
        let answer = try Self.json(b1)
        guard let session = answer["session"]?.stringValue, let computerPub = answer["pub"]?.stringValue,
              let computerKey = unhex(computerPub), computerKey.count == 32, let device = answer["card"]?.stringValue,
              let proof = answer["offer_proof"]?.stringValue else {
            throw ANetLocalError.invalidResponse("pairing answer")
        }
        let expected = PairingCrypto.offerAnswerProof(secret: offer.secret, offer: offer.id, session: session,
                                                      computerPub: computerPub, devicePub: pub)
        guard constantTimeEqual(expected, proof.lowercased()), (answer["id"]?.stringValue ?? offer.gatewayID) == offer.gatewayID else {
            throw ANetLocalError.gatewayNotAuthentic
        }
        let (secret, _) = try PairingCrypto.derive(key, computerKey: computerKey)
        let confirm: JSONValue = ["session": .string(session),
                                  "proof": .string(PairingCrypto.confirmProof(secret: secret, session: session))]
        let (h2, b2) = try await post(address, "/v1/pair/confirm", confirm)
        guard h2.status == 200 else { throw Self.pairingError(h2.status, b2) }
        let done = try Self.json(b2)
        guard done["ok"]?.boolValue == true else { throw ANetLocalError.invalidResponse("pairing confirmation") }

        let computer = PairedComputer(
            deviceID: device, kind: done["kind"]?.stringValue ?? offer.kind, gatewayID: offer.gatewayID,
            computerName: done["name"]?.stringValue ?? answer["name"]?.stringValue ?? offer.serviceName, nodeAID: offer.nodeAID,
            serviceName: offer.serviceName, host: offer.host, addresses: offer.addresses, port: offer.port,
            lastAddress: address.hostName, pairedAt: Date(), inbox: PairedInbox.confirmed(done))
        try save(DeviceCredentials(computer: computer, secret: secret))
        localAddress = address
        localCheckedAt = Date()
        localFailedAt = nil
        clockOffset = 0
        clockCheckedAt = nil
        return computer
    }

    /// Forgets the pairing on this device. With `notifyComputer`, the
    /// computer is asked first to revoke this device (when it can be reached
    /// on the local network; otherwise the owner revokes it there).
    public func unpair(notifyComputer: Bool = true) async throws {
        if notifyComputer, let creds = try? load(), let address = await localGateway(creds, refresh: false) {
            _ = try? await signed(creds, address, method: "POST", target: "/v2/device/forget", body: Data("{}".utf8), timeout: 5)
        }
        try store.remove()
        credentials = nil
        loaded = true
        localAddress = nil
        localCheckedAt = nil
        clockCheckedAt = nil
    }

    /// The path a call would take now; `refresh` checks the gateway again.
    public func reachability(refresh: Bool = false) async -> Reachability {
        guard let creds = try? load() else { return Reachability(path: nil, address: nil, checkedAt: Date()) }
        if configuration.path != .remoteOnly, let a = await localGateway(creds, refresh: refresh) {
            return Reachability(path: .local, address: a.description, checkedAt: localCheckedAt ?? Date())
        }
        if let r = remoteRoute(creds), await r.transport.isAvailable() {
            return Reachability(path: .remote, address: nil, checkedAt: Date())
        }
        return Reachability(path: nil, address: nil, checkedAt: Date())
    }

    // MARK: calls

    /// Calls any capability of the computer (`docs/anet-local.rst`, "能力").
    /// - Returns: the capability's JSON result.
    public func call(capability: String, args: JSONValue = [:], files: [ANetFile] = [],
                     timeout: TimeInterval? = nil) async throws -> JSONValue {
        try Self.json(try await callData(capability, args: args, files: files, timeout: timeout))
    }

    func callData(_ capability: String, args: JSONValue, files: [ANetFile], timeout: TimeInterval?) async throws -> Data {
        guard !capability.isEmpty, capability.count <= 64,
              capability.allSatisfy({ $0.isASCII && ($0.isLetter || $0.isNumber || "._-/".contains($0)) }) else {
            throw ANetLocalError.service(status: 400, code: "bad_capability", detail: capability)
        }
        let creds = try requireCredentials()
        let seconds = timeout ?? configuration.callTimeout
        switch try await route(creds) {
        case let .local(address):
            do {
                struct FileBody: Encodable {
                    let name: String, mime: String, data_b64: String
                }
                struct Body: Encodable {
                    let args: JSONValue
                    let files: [FileBody]?
                }
                let body = try JSONEncoder().encode(Body(args: args, files: files.isEmpty ? nil : files.map {
                    FileBody(name: $0.name, mime: $0.mime, data_b64: $0.data.base64EncodedString())
                }))
                let (head, data) = try await signed(creds, address, method: "POST", target: "/v1/cap/\(capability)", body: body,
                                                    timeout: seconds)
                guard head.status == 200 else { throw ANetLocalError.gateway(status: head.status, body: data, headers: head.headers) }
                return data
            } catch let failed as ConnectFailed {
                markLocalFailed()
                guard let r = remoteRoute(creds) else { throw failed.error }
                return try await remoteCall(r, capability, args, files, seconds)
            }
        case let .remote(r):
            return try await remoteCall(r, capability, args, files, seconds)
        }
    }

    /// A text turn: the answer as events (`docs/card-protocol.rst`, `voice.turn/1`).
    /// Cancelling the task that iterates the stream ends the turn on the computer.
    public nonisolated func textTurn(_ text: String, options: TurnOptions = TurnOptions()) -> AsyncThrowingStream<TurnEvent, any Error> {
        turn(.text(text), options)
    }

    /// A voice turn: the audio is sent while it is recorded (on the local
    /// path), and the answer arrives as events, sentence by sentence.
    public nonisolated func voiceTurn(audio: VoiceInput, options: TurnOptions = TurnOptions()) -> AsyncThrowingStream<TurnEvent, any Error> {
        turn(.audio(audio), options)
    }

    private nonisolated func turn(_ input: TurnInput, _ options: TurnOptions) -> AsyncThrowingStream<TurnEvent, any Error> {
        let (stream, continuation) = AsyncThrowingStream<TurnEvent, any Error>.makeStream()
        let task = Task { await self.runTurn(input, options, continuation) }
        continuation.onTermination = { _ in task.cancel() }
        return stream
    }

    private func runTurn(_ input: TurnInput, _ options: TurnOptions,
                         _ out: AsyncThrowingStream<TurnEvent, any Error>.Continuation) async {
        do {
            let creds = try requireCredentials()
            switch try await route(creds) {
            case let .local(address):
                do {
                    try await localTurn(creds, address, input, options, out)
                } catch let failed as ConnectFailed {
                    markLocalFailed()
                    guard let r = remoteRoute(creds) else { throw failed.error }
                    try await remoteTurn(r, input, options, out)
                }
            case let .remote(r):
                try await remoteTurn(r, input, options, out)
            }
            out.finish()
        } catch {
            out.finish(throwing: Self.publicError(error))
        }
    }

    private func localTurn(_ creds: DeviceCredentials, _ address: GatewayAddress, _ input: TurnInput, _ options: TurnOptions,
                           _ out: AsyncThrowingStream<TurnEvent, any Error>.Continuation) async throws {
        // A streamed upload cannot be sent twice: make sure the clocks agree first.
        if case .audio = input { try await syncClock(creds, address) }
        var request: HTTPRequest
        var upload: AsyncStream<Data>?
        switch input {
        case let .text(text):
            var body: [String: JSONValue] = ["text": .string(text), "mode": .string(options.mode.rawValue),
                                             "readout": .int(options.readout ? 1 : 0)]
            if let s = options.session { body["session"] = .string(s) }
            if let tz = options.tz { body["tz"] = .string(tz) }
            if let now = options.now { body["now"] = .int(Int(now.timeIntervalSince1970)) }
            request = HTTPRequest(method: "POST", target: "/v2/text/turn", headers: [("Content-Type", "application/json")],
                                  body: try JSONValue.object(body).encoded())
        case let .audio(audio):
            var query = "mode=\(options.mode.rawValue)&readout=\(options.readout ? 1 : 0)"
            if let s = options.session { query += "&session=\(Self.queryValue(s))" }
            if let tz = options.tz { query += "&tz=\(Self.queryValue(tz))" }
            if let now = options.now { query += "&now=\(Int(now.timeIntervalSince1970))" }
            request = HTTPRequest(method: "POST", target: "/v2/voice/turn?\(query)",
                                  headers: [("Content-Type", "application/octet-stream")], chunked: true)
            upload = mulawStream(audio)
        }
        for attempt in 0..<2 {
            let time = Int(Date().timeIntervalSince1970) + clockOffset
            request.headers.removeAll { $0.0.hasPrefix("X-ANet-") }
            request.headers += RequestSigning.headers(device: creds.computer.deviceID, secret: creds.secret, method: request.method,
                                                      target: request.target, time: time, nonce: RequestSigning.nonce(),
                                                      bodyLength: request.chunked ? nil : request.body?.count ?? 0)
            var decoder = TurnDecoder(path: .local)
            var head: HTTPHead?
            var rest = Data()
            for try await piece in HTTP.exchange(request, upload: upload, to: address, connectTimeout: configuration.connectTimeout,
                                                 timeout: configuration.turnTimeout) {
                switch piece {
                case let .head(h):
                    head = h
                    if h.status == 200 { noteLocalSuccess(address) }
                case let .body(d):
                    guard head?.status == 200 else { rest.append(d); continue }
                    for output in try decoder.push(d) {
                        switch output {
                        case let .event(e): out.yield(e)
                        case let .failure(code, message): throw ANetLocalError.turnFailed(code: code, message: message)
                        }
                    }
                }
            }
            guard let head else { throw ANetLocalError.invalidResponse("no answer") }
            if head.status == 200 {
                guard decoder.finished else { throw ANetLocalError.invalidResponse("the turn ended without its last event") }
                return
            }
            if attempt == 0, !request.chunked, adjustClock(status: head.status, body: rest, headers: head.headers) { continue }
            throw ANetLocalError.gateway(status: head.status, body: rest, headers: head.headers)
        }
    }

    private func remoteTurn(_ route: RemoteRoute, _ input: TurnInput, _ options: TurnOptions,
                            _ out: AsyncThrowingStream<TurnEvent, any Error>.Continuation) async throws {
        var args: [String: JSONValue] = ["mode": .string(options.mode.rawValue), "readout": .int(options.readout ? 1 : 0)]
        if let s = options.session { args["session"] = .string(s) }
        if let tz = options.tz { args["tz"] = .string(tz) }
        if let now = options.now { args["now"] = .int(Int(now.timeIntervalSince1970)) }
        var files: [ANetFile] = []
        switch input {
        case let .text(text):
            args["text"] = .string(text)
        case let .audio(audio):
            // The remote path takes the recording whole, as a WAV file (at most 120 s).
            var mulaw = Data()
            for await piece in mulawStream(audio) {
                mulaw.append(piece)
                if mulaw.count > 16000 * 120 { throw ANetLocalError.service(status: 413, code: "audio_too_long", detail: "") }
            }
            try Task.checkCancellation()
            files = [ANetFile(name: "turn.wav", mime: "audio/wav", data: AudioCodec.wav(mulaw: mulaw))]
        }
        let data = try await remoteCall(route, "voice.turn/1", .object(args), files, configuration.turnTimeout)
        guard let events = try Self.json(data)["events"]?.arrayValue else { throw ANetLocalError.invalidResponse("events") }
        var decoder = TurnDecoder(path: .remote)
        for e in events {
            for output in decoder.decode(e) {
                switch output {
                case let .event(event): out.yield(event)
                case let .failure(code, message): throw ANetLocalError.turnFailed(code: code, message: message)
                }
            }
        }
        guard decoder.finished else { throw ANetLocalError.invalidResponse("the turn ended without its last event") }
    }

    private func remoteCall(_ route: RemoteRoute, _ capability: String, _ args: JSONValue,
                            _ files: [ANetFile], _ timeout: TimeInterval) async throws -> Data {
        do {
            return try await route.transport.invoke(capability: capability, on: route.node, args: args, files: files, timeout: timeout)
        } catch let e as ANetLocalError {
            throw e
        } catch is CancellationError {
            throw ANetLocalError.cancelled
        } catch {
            throw ANetLocalError.remote(code: "transport_failed", detail: String(describing: error))
        }
    }

    // MARK: paths

    private func route(_ creds: DeviceCredentials) async throws -> Route {
        if configuration.path != .remoteOnly, let address = await localGateway(creds, refresh: false) {
            return .local(address)
        }
        if let r = remoteRoute(creds), await r.transport.isAvailable() {
            return .remote(r)
        }
        throw ANetLocalError.unreachable
    }

    private func remoteRoute(_ creds: DeviceCredentials) -> RemoteRoute? {
        guard configuration.path != .localOnly, let remote, !creds.computer.nodeAID.isEmpty else { return nil }
        return RemoteRoute(transport: remote, node: creds.computer.nodeAID)
    }

    /// The gateway's address: the one that answered within `recheckInterval`,
    /// or the first that answers now (last address, Bonjour, the offer's
    /// addresses and host name). After a failed check the next one waits
    /// `recheckInterval` seconds unless `refresh` is set.
    private func localGateway(_ creds: DeviceCredentials, refresh: Bool) async -> GatewayAddress? {
        let now = Date()
        if !refresh, let a = localAddress, let at = localCheckedAt, now.timeIntervalSince(at) < configuration.recheckInterval { return a }
        if !refresh, localAddress == nil, let failed = localFailedAt, now.timeIntervalSince(failed) < configuration.recheckInterval {
            return nil
        }
        let c = creds.computer
        var candidates: [GatewayAddress] = []
        if let a = localAddress { candidates.append(a) }
        if let last = c.lastAddress { candidates.append(.host(last, c.port)) }
        candidates += c.addresses.map { .host($0, c.port) }
        if !c.host.isEmpty { candidates.append(.host(c.host, c.port)) }
        let found = await Discovery.locate(candidates: candidates, gatewayID: c.gatewayID, bonjour: configuration.useBonjour,
                                           probeTimeout: configuration.probeTimeout, browseTimeout: configuration.browseTimeout)
        if let found {
            noteLocalSuccess(found)
        } else {
            markLocalFailed()
        }
        return found
    }

    private func noteLocalSuccess(_ address: GatewayAddress) {
        localAddress = address
        localCheckedAt = Date()
        localFailedAt = nil
        if let host = address.hostName, var creds = credentials, creds.computer.lastAddress != host {
            creds.computer.lastAddress = host
            try? save(creds)
        }
    }

    private func markLocalFailed() {
        localAddress = nil
        localCheckedAt = nil
        localFailedAt = Date()
    }

    // MARK: requests

    /// A signed request to the gateway. A refusal for the clock (401 with
    /// the gateway's time) adjusts the offset and is retried once.
    private func signed(_ creds: DeviceCredentials, _ address: GatewayAddress, method: String, target: String, body: Data?,
                        timeout: TimeInterval) async throws -> (HTTPHead, Data) {
        for attempt in 0..<2 {
            let time = Int(Date().timeIntervalSince1970) + clockOffset
            var headers = RequestSigning.headers(device: creds.computer.deviceID, secret: creds.secret, method: method, target: target,
                                                 time: time, nonce: RequestSigning.nonce(), bodyLength: body?.count ?? 0)
            if body != nil { headers.append(("Content-Type", "application/json")) }
            let request = HTTPRequest(method: method, target: target, headers: headers, body: body)
            let (head, data) = try await HTTP.send(request, to: address, connectTimeout: configuration.connectTimeout, timeout: timeout)
            if head.status != 401 { noteLocalSuccess(address) }
            if attempt == 0, adjustClock(status: head.status, body: data, headers: head.headers) { continue }
            if head.status != 401 { clockCheckedAt = Date() }
            return (head, data)
        }
        throw ANetLocalError.unauthorized(reason: "clock")
    }

    /// Checks the clock with a signed `GET /v1/whoami` (at most every ten minutes).
    private func syncClock(_ creds: DeviceCredentials, _ address: GatewayAddress) async throws {
        if let at = clockCheckedAt, Date().timeIntervalSince(at) < 600 { return }
        let (head, data) = try await signed(creds, address, method: "GET", target: "/v1/whoami", body: nil,
                                            timeout: configuration.connectTimeout + configuration.probeTimeout + 5)
        guard head.status == 200 else { throw ANetLocalError.gateway(status: head.status, body: data, headers: head.headers) }
    }

    /// For a 401 about the clock: takes the gateway's time; true when the request should be sent again.
    private func adjustClock(status: Int, body: Data, headers: [String: String]) -> Bool {
        guard status == 401, let json = try? JSONValue.decode(body), json["reason"]?.stringValue == "clock" else { return false }
        guard let server = json["time"]?.intValue ?? headers["x-anet-time"].flatMap({ Int($0) }) else { return false }
        clockOffset = server - Int(Date().timeIntervalSince1970)
        return true
    }

    private func post(_ address: GatewayAddress, _ target: String, _ body: JSONValue) async throws -> (HTTPHead, Data) {
        let request = HTTPRequest(method: "POST", target: target, headers: [("Content-Type", "application/json")],
                                  body: try body.encoded())
        do {
            return try await HTTP.send(request, to: address, connectTimeout: configuration.connectTimeout, timeout: 30)
        } catch let failed as ConnectFailed {
            throw failed.error
        }
    }

    // MARK: credentials

    private func load() throws -> DeviceCredentials? {
        if loaded { return credentials }
        if let data = try store.read() {
            credentials = try? JSONDecoder().decode(DeviceCredentials.self, from: data)
        }
        loaded = true
        return credentials
    }

    private func requireCredentials() throws -> DeviceCredentials {
        guard let creds = try load() else { throw ANetLocalError.notPaired }
        return creds
    }

    private func save(_ creds: DeviceCredentials) throws {
        try store.write(try JSONEncoder().encode(creds))
        credentials = creds
        loaded = true
    }

    // MARK: helpers

    static func json(_ data: Data) throws -> JSONValue {
        do { return try JSONValue.decode(data) } catch { throw ANetLocalError.invalidResponse("JSON") }
    }

    static func pairingError(_ status: Int, _ body: Data) -> ANetLocalError {
        let code = (try? JSONValue.decode(body))?["error"]?.stringValue ?? "http_\(status)"
        switch code {
        case "offer_used": return .offerUsed
        case "offer_expired": return .offerExpired
        case "no_such_offer": return .offerNotFound
        case "bad_offer_proof": return .offerRejected
        default: return .pairingFailed(code: code, status: status)
        }
    }

    static func publicError(_ error: any Error) -> any Error {
        if let failed = error as? ConnectFailed { return failed.error }
        if error is CancellationError { return ANetLocalError.cancelled }
        return error
    }

    /// Percent-encodes a query value (unreserved characters stay).
    static func queryValue(_ s: String) -> String {
        let allowed = CharacterSet(charactersIn: "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._~")
        return s.addingPercentEncoding(withAllowedCharacters: allowed) ?? s
    }
}
