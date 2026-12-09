import Foundation

/// Everything ANet Local runs, without its windows: the menu bar app and
/// the headless tool (anet-local-tool serve) both drive this.
public final class Engine {
    public static let version = "0.1.0"

    public let store: Store
    public let node: Node
    public let services: Services
    public let gateway: Gateway
    public let capabilities: CapabilityHost
    public let pairing: Pairing
    /// Wakes cards on the local network when the Mac's Inbox gets a request.
    public let waker: Waker
    public let llm = LocalLLM.shared
    public let started = Date()

    /// Actions only the app can do (windows, login item); set by the app.
    public var appActions: [String: (JSONObject) throws -> JSONObject] = [:]
    /// Called (on any thread) when something the UI shows has changed.
    public var onChange: (() -> Void)?

    private let syncQueue = DispatchQueue(label: "anetlocal.sync")
    private var syncPending = false
    public private(set) var gatewayError: String?
    public private(set) var capabilityError: String?
    public private(set) var lastSync: (at: Date, error: String?)?

    public init() throws {
        try Paths.prepare()
        store = try Store(path: Paths.database)
        node = Node()
        services = Services(store: store, node: node)
        gateway = Gateway(store: store, node: node, services: services)
        capabilities = CapabilityHost(services: services)
        pairing = Pairing(gateway: gateway)
        waker = Waker(gateway: gateway)
        gateway.pairing = pairing
        llm.store = store
        services.onChange = { [weak self] in self?.scheduleSync(); self?.changed() }
        pairing.onChange = { [weak self] in self?.changed() }
        llm.onChange = { [weak self] in self?.changed() }
        // A paired card's AID goes on the node's allow list; its calls through
        // the hub are served as the owner's.
        gateway.onCardsChanged = { [weak self] in self?.scheduleSync(); self?.changed() }
        gateway.archive.onChange = { [weak self] in self?.changed() }
        let gw = gateway
        capabilities.ownCard = { [weak gw] aid in gw?.card(forAID: aid) }
        let nd = node
        services.voice.source = { [weak nd] in (Host.current().localizedName ?? "Mac", nd?.cachedAID() ?? "") }
    }

    func changed() { onChange?() }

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
        DispatchQueue.global(qos: .utility).async { [self] in
            node.ensureRunning()
            sync()
            if services.scope(of: "intent") != .off, (try? IntentModel.shared.load()) != nil {
                Log.info("intent model loaded: \(IntentModel.shared.labels.count) labels")
            }
            if store.setting("llm.autostart") as? Bool == true { try? llm.start() }
            changed()
        }
    }

    public func stop() {
        pairing.lanWatch.stop()
        llm.cancelInstall()
        llm.stop()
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

    public func sync() {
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
    }

    /// Peers that a "people" service names, and the AIDs of the paired
    /// cards, go on the node's allow list (control interface, POST
    /// /peers/allow); ANet Local removes only the ones it added itself.
    func syncPeers() throws {
        guard node.controlReachable() else { return }
        // Inboxes this Mac belongs to (as a desktop device) call its
        // message.send/1 with their requests.
        let upstreams = Set((store.setting("inbox.upstreams") as? [String]) ?? [])
        let wanted = services.allowedPeers().union(gateway.cardAIDs()).union(upstreams)
        var managed = Set((store.setting("network.managedPeers") as? [String]) ?? [])
        let listed = try node.control("/peers/list", [:])
        let allowed = Set((listed["allow"] as? [String] ?? []) + (listed["trust"] as? [String] ?? []))
        for aid in wanted.subtracting(allowed) {
            try node.allowPeer(aid)
            managed.insert(aid)
            Log.info("peers: allowed \(aid.suffix(8))")
        }
        for aid in managed.subtracting(wanted) {
            if allowed.contains(aid) { try node.removePeer(aid) }
            managed.remove(aid)
            Log.info("peers: removed \(aid.suffix(8))")
        }
        store.setSetting("network.managedPeers", Array(managed).sorted())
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
