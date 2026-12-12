import Foundation

/// Everything ANet Local runs, without its windows: the menu bar app and
/// the headless tool (anet-local-tool serve) both drive this.
public final class Engine {
    public static let version = "0.3.2"

    public let store: Store
    public let node: Node
    public let services: Services
    public let gateway: Gateway
    public let capabilities: CapabilityHost
    public let pairing: Pairing
    /// Wakes cards on the local network when the Mac's Inbox gets a request.
    public let waker: Waker
    /// Keeps the Mac's Inbox's device group in step with the paired devices.
    public let inboxDevices: InboxDevices
    public let llm = LocalLLM.shared
    public let started = Date()

    /// Actions only the host can do (quit; in the menu-bar application also
    /// windows and the login item); set by the host.
    public var appActions: [String: (JSONObject) throws -> JSONObject] = [:]
    /// Called (on any thread) when something the UI shows has changed.
    public var onChange: (() -> Void)?
    /// How the host presents itself (GET /api/core "mode"); set by the host.
    public var mode: RunMode = .background

    /// Counts changes of what the interface shows, for GET /api/changes.
    private let changeCondition = NSCondition()
    private var changeCount = 0
    private let stopLock = NSLock()
    private var stopped = false

    private let syncQueue = DispatchQueue(label: "anetlocal.sync")
    private var syncPending = false
    public private(set) var gatewayError: String?
    public private(set) var capabilityError: String?
    public private(set) var lastSync: (at: Date, error: String?)?

    /// gatewayHost: the address the gateway listens on (every interface;
    /// tests use the loopback address).
    public init(gatewayHost: String = "0.0.0.0") throws {
        try Paths.prepare()
        store = try Store(path: Paths.database)
        node = Node()
        services = Services(store: store, node: node)
        gateway = Gateway(store: store, node: node, services: services, bindHost: gatewayHost)
        capabilities = CapabilityHost(services: services)
        pairing = Pairing(gateway: gateway)
        waker = Waker(gateway: gateway)
        inboxDevices = InboxDevices(gateway: gateway)
        gateway.pairing = pairing
        llm.store = store
        services.onChange = { [weak self] in self?.scheduleSync(); self?.changed() }
        pairing.onChange = { [weak self] in self?.changed() }
        llm.onChange = { [weak self] in self?.changed() }
        // A paired card's AID goes on the node's allow list; its calls through
        // the hub are served as the owner's. The Mac's Inbox follows (after
        // the allow list, which its own change would otherwise anticipate).
        gateway.onCardsChanged = { [weak self] in self?.scheduleSync(); self?.inboxDevices.schedule(); self?.changed() }
        inboxDevices.onChange = { [weak self] in self?.changed() }
        pairing.inboxMembership = { [weak self] aid in self?.inboxDevices.membership(of: aid) }
        // The Inbox installed or started after ANet Local: its group catches up.
        waker.onInboxUp = { [weak self] in self?.inboxDevices.schedule() }
        gateway.archive.onChange = { [weak self] in self?.changed() }
        let gw = gateway
        capabilities.ownCard = { [weak gw] aid in gw?.card(forAID: aid) }
        let nd = node
        services.voice.source = { [weak nd] in (Host.current().localizedName ?? "Mac", nd?.cachedAID() ?? "") }
    }

    /// Something the interface shows has changed.
    public func changed() {
        changeCondition.lock()
        changeCount += 1
        changeCondition.broadcast()
        changeCondition.unlock()
        onChange?()
    }

    /// The change counter now.
    public var changeSequence: Int {
        changeCondition.lock(); defer { changeCondition.unlock() }
        return changeCount
    }

    /// Waits until the change counter passes `seq` or the time is up; returns the counter.
    public func waitForChange(after seq: Int, timeout: TimeInterval) -> Int {
        changeCondition.lock(); defer { changeCondition.unlock() }
        let deadline = Date().addingTimeInterval(timeout)
        while changeCount <= seq {
            if !changeCondition.wait(until: deadline) { break }
        }
        return changeCount
    }

    public func start() {
        Log.info("ANet Local \(Self.version) starting; data \(Paths.support.path); secrets in the \(Secrets.backend)")
        Secrets.migrateFileToKeychain()
        gateway.importLegacy()
        startGateway()
        do { try capabilities.start() } catch {
            capabilityError = "\(error)"
            Log.info("capability socket: \(error)")
        }
        pairing.startDiscovery()
        waker.start()
        watchInboxDeclarations()
        watchGrants()
        DispatchQueue.global(qos: .utility).async { [self] in
            node.ensureRunning()
            sync()
            // Once at start: devices paired, renamed or revoked while the
            // Inbox or ANet Local was not running.
            inboxDevices.schedule(after: 0.1)
            if services.scope(of: "intent") != .off, (try? IntentModel.shared.load()) != nil {
                Log.info("intent model loaded: \(IntentModel.shared.labels.count) labels")
            }
            if store.setting("llm.autostart") as? Bool == true { try? llm.start() }
            changed()
        }
    }

    /// Releases what the engine holds: the Bonjour advertisement and the
    /// discovery port, the local model server it started, the gateway port
    /// and the capability socket. Safe to call more than once.
    public func stop() {
        stopLock.lock()
        if stopped { stopLock.unlock(); return }
        stopped = true
        stopLock.unlock()
        pairing.stopDiscovery()
        llm.cancelInstall()
        llm.stopIfRunning()
        gateway.stop()
        capabilities.stop()
    }

    /// Port 47300 may be held by the earlier Python bridge, which ANet Local
    /// replaces: its launch agent is disabled and unloaded (it was installed
    /// by tools/anet_bridge/install_mac.sh), then the port is taken.
    private func startGateway() {
        do {
            try gateway.start()
            gateway.firmware.refreshIfDue()
            gatewayError = nil
            return
        } catch {
            gatewayError = "\(error)"
        }
        // The earlier bridge only ever held the standard port.
        guard gateway.port == Gateway.standardPort else {
            Log.info("gateway: cannot listen on \(gateway.port): \(gatewayError ?? "")")
            return
        }
        let label = "cn.org.agentnetwork.anetcard.bridge"
        let plist = Paths.home.appendingPathComponent("Library/LaunchAgents/\(label).plist")
        if FileManager.default.fileExists(atPath: plist.path) {
            let uid = getuid()
            for args in [["disable", "gui/\(uid)/\(label)"], ["bootout", "gui/\(uid)/\(label)"]] {
                let p = Process()
                p.executableURL = URL(fileURLWithPath: "/bin/launchctl")
                p.arguments = args
                try? p.run()
                p.waitUntilExit()
            }
            Log.info("gateway: disabled the earlier bridge launch agent \(label)")
            for _ in 0..<20 {
                Thread.sleep(forTimeInterval: 0.25)
                if (try? gateway.start()) != nil {
                    gatewayError = nil
                    store.setSetting("legacy.bridgeReplaced", Date().timeIntervalSince1970)
                    return
                }
            }
        }
        Log.info("gateway: cannot listen on \(gateway.port): \(gatewayError ?? "")")
    }

    // MARK: network sync

    /// Brings the node in line with the settings, shortly after they change.
    public func scheduleSync() {
        syncQueue.async { [self] in
            if syncPending { return }
            syncPending = true
            syncQueue.asyncAfter(deadline: .now() + 0.8) { [self] in
                syncPending = false
                sync()
            }
        }
    }

    /// Declares the capabilities, offers them as the settings say and
    /// updates the allow list; returns the problem, if any.
    @discardableResult
    public func sync() -> String? {
        syncLock.lock()
        defer { syncLock.unlock() }
        var problem: String?
        let offers = services.offers()
        let inbox = MacInbox.dropIns()
        do {
            try node.declare(offers: offers, socket: Paths.capabilitySocket, tokenFile: Paths.capabilityToken, extra: inbox.capabilities)
        } catch {
            problem = "declare: \(error)"
        }
        if problem == nil {
            let previous = Set((store.setting("inbox.publicIDs") as? [String]) ?? [])
            do {
                try node.publish(offers: offers, extra: inbox.publicEntries, previousExtra: previous)
                store.setSetting("inbox.publicIDs", inbox.publicEntries.compactMap { $0.str("id") }.sorted())
            } catch { problem = "publish: \(error)" }
        }
        if problem == nil {
            do { try syncPeers() } catch { problem = "peers: \(error)" }
        }
        lastSync = (Date(), problem)
        if let problem { Log.info("sync: \(problem)") }
        changed()
        return problem
    }
    private let syncLock = NSLock()

    /// POST /api/node/setup (see NodeSetup). One setup at a time.
    public func setupNode(hub: String?, name: String?) -> JSONObject {
        setupLock.lock()
        defer { setupLock.unlock() }
        Log.info("node setup: start")
        let result = NodeSetup.run(LiveNodeSetupHost(engine: self), hub: hub, name: name)
        let outcomes = (result["steps"] as? [JSONObject] ?? []).map { "\($0.str("id") ?? "")=\($0.str("outcome") ?? "")" }
        Log.info("node setup: \(outcomes.joined(separator: " "))")
        changed()
        return result
    }
    private let setupLock = NSLock()

    /// Peers that a "people" service names, and the AIDs of the paired
    /// cards, go on the node's allow list (control interface, POST
    /// /peers/allow); ANet Local removes only the ones it added itself.
    func syncPeers() throws {
        guard node.controlReachable() else { return }
        // Inboxes this Mac belongs to (as a desktop device) call its
        // message.send/1 with their requests.
        let upstreams = Set((store.setting("inbox.upstreams") as? [String]) ?? [])
        let wanted = services.allowedPeers().union(gateway.cardAIDs()).union(upstreams)
        let managed = Set((store.setting("network.managedPeers") as? [String]) ?? [])
        let listed = try node.control("/peers/list", [:])
        let allowed = Set((listed["allow"] as? [String] ?? []) + (listed["trust"] as? [String] ?? []))
        let plan = Self.peerPlan(wanted: wanted, allowed: allowed, managed: managed)
        var nowManaged = managed
        for aid in plan.allow.sorted() {
            try node.allowPeer(aid)
            nowManaged.insert(aid)
            Log.info("peers: allowed \(aid.suffix(8))")
        }
        for aid in plan.forget.sorted() {
            if plan.remove.contains(aid) { try node.removePeer(aid) }
            nowManaged.remove(aid)
            Log.info("peers: removed \(aid.suffix(8))")
        }
        store.setSetting("network.managedPeers", Array(nowManaged).sorted())
    }

    /// What syncPeers changes: AIDs to allow (wanted, not on the lists),
    /// AIDs ANet Local no longer wants (forget) and, among them, the ones to
    /// take off the node's list. Only AIDs that ANet Local put there itself
    /// (managed) are ever removed.
    static func peerPlan(wanted: Set<String>, allowed: Set<String>, managed: Set<String>)
        -> (allow: Set<String>, forget: Set<String>, remove: Set<String>) {
        let allow = wanted.subtracting(allowed)
        let forget = managed.subtracting(wanted)
        return (allow, forget, forget.intersection(allowed))
    }

    /// A grant that runs out leaves the allow list at the next sync: the
    /// set of active grants is checked every 30 s.
    private var grantSignature = ""
    private var grantTimer: DispatchSourceTimer?
    private func watchGrants() {
        grantSignature = services.grantSignature()
        let timer = DispatchSource.makeTimerSource(queue: syncQueue)
        timer.schedule(deadline: .now() + 30, repeating: 30)
        timer.setEventHandler { [weak self] in
            guard let self else { return }
            let sig = self.services.grantSignature()
            if sig != self.grantSignature {
                self.grantSignature = sig
                Log.info("grants: the active grants changed")
                self.scheduleSync()
            }
        }
        timer.resume()
        grantTimer = timer
    }

    /// The Inbox's declarations are merged when its service.d changes
    /// (`anet-inbox install` writes them there on a Mac with ANet Local).
    private var inboxSignature = ""
    private func watchInboxDeclarations() {
        inboxSignature = MacInbox.dropInSignature()
        let timer = DispatchSource.makeTimerSource(queue: syncQueue)
        timer.schedule(deadline: .now() + 5, repeating: 5)
        timer.setEventHandler { [weak self] in
            guard let self else { return }
            let sig = MacInbox.dropInSignature()
            if sig != self.inboxSignature {
                self.inboxSignature = sig
                Log.info("inbox: service declarations changed")
                self.scheduleSync()
            }
        }
        timer.resume()
        inboxTimer = timer
    }
    private var inboxTimer: DispatchSourceTimer?

    /// The addresses cards can use to reach the gateway.
    public func lanAddresses() -> [String] {
        var out: [String] = []
        var ifaddr: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&ifaddr) == 0, let first = ifaddr else { return out }
        defer { freeifaddrs(ifaddr) }
        for ptr in sequence(first: first, next: { $0.pointee.ifa_next }) {
            let ifa = ptr.pointee
            guard let addr = ifa.ifa_addr, addr.pointee.sa_family == UInt8(AF_INET) else { continue }
            let name = String(cString: ifa.ifa_name)
            guard name.hasPrefix("en") else { continue }
            var host = [CChar](repeating: 0, count: Int(NI_MAXHOST))
            if getnameinfo(addr, socklen_t(addr.pointee.sa_len), &host, socklen_t(host.count), nil, 0, NI_NUMERICHOST) == 0 {
                out.append(String(cString: host))
            }
        }
        return out
    }
}
