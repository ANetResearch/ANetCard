import Foundation
import Network
import dnssd

/// Advertises the card gateway on the local network as `_anet-gw._tcp`
/// (instance name: the Mac's name; TXT: v=1, id=<gateway id>, pair=0|1),
/// and tells whether macOS lets ANet Local use the local network.
///
/// The second follows from the first: macOS filters an app's Bonjour
/// browsing and its inbound broadcasts until the user allows local network
/// access, and reports a denial to a browser as `PolicyDenied`. So the app
/// browses for its own service type: finding its own advertisement means
/// access is allowed; `PolicyDenied`, or not seeing itself within 10 s of
/// the browser becoming ready, means it is not (yet). Browsing is also
/// what makes macOS ask the user. A browser that is waiting resumes by
/// itself once the user allows access.
public final class LocalNetworkWatch {
    public static let serviceType = "_anet-gw._tcp"

    public enum Verdict: String { case allowed, denied, unknown }

    private let queue = DispatchQueue(label: "anetlocal.bonjour")
    private var registration: DNSServiceRef?
    private var browser: NWBrowser?
    private let gatewayID: String
    private let name: String
    private let port: UInt16
    private var pairingOpen = false

    /// The instance name the gateway is advertised under (devices match
    /// the TXT id, which stays the same when Bonjour renames a duplicate).
    public var instanceName: String { name }

    public private(set) var verdict: Verdict = .unknown
    public private(set) var detail = ""
    public private(set) var since = Date()
    public var onChange: (() -> Void)?

    public init(gatewayID: String, name: String, port: UInt16) {
        self.gatewayID = gatewayID
        // A DNS-SD instance name is at most 63 bytes.
        var cut = ""
        for ch in name where cut.utf8.count + String(ch).utf8.count <= 63 { cut.append(ch) }
        self.name = cut.isEmpty ? "ANet Local" : cut
        self.port = port
    }

    public func start() {
        queue.async { [self] in
            advertise()
            browse()
        }
    }

    public func stop() {
        queue.sync {
            browser?.cancel()
            browser = nil
            if let registration { DNSServiceRefDeallocate(registration) }
            registration = nil
        }
    }

    /// Publishes whether a pairing window is open (TXT pair=1).
    public func setPairing(open: Bool) {
        queue.async { [self] in
            guard open != pairingOpen else { return }
            pairingOpen = open
            guard let registration else { return }
            let txt = txtRecord()
            let err = txt.withUnsafeBytes {
                DNSServiceUpdateRecord(registration, nil, 0, UInt16($0.count), $0.baseAddress, 0)
            }
            if err != kDNSServiceErr_NoError { Log.info("bonjour: TXT update failed (\(err))") }
        }
    }

    // MARK: -

    private func txtRecord() -> Data {
        var out = Data()
        for item in ["v=1", "id=\(gatewayID)", "pair=\(pairingOpen ? 1 : 0)"] {
            let bytes = Array(item.utf8.prefix(255))
            out.append(UInt8(bytes.count))
            out.append(contentsOf: bytes)
        }
        return out
    }

    private func advertise() {
        var ref: DNSServiceRef?
        let txt = txtRecord()
        let err = txt.withUnsafeBytes { raw in
            DNSServiceRegister(&ref, 0, 0, name, Self.serviceType, nil, nil, port.bigEndian,
                               UInt16(raw.count), raw.baseAddress,
                               { _, _, code, _, _, _, _ in
                                   if code != kDNSServiceErr_NoError { Log.info("bonjour: registration failed (\(code))") }
                               }, nil)
        }
        guard err == kDNSServiceErr_NoError, let ref else {
            Log.info("bonjour: cannot advertise the gateway (\(err))")
            return
        }
        DNSServiceSetDispatchQueue(ref, queue)
        registration = ref
        Log.info("bonjour: advertising \(Self.serviceType) \"\(name)\" on port \(port)")
    }

    private func browse() {
        let params = NWParameters()
        params.includePeerToPeer = false
        let b = NWBrowser(for: .bonjourWithTXTRecord(type: Self.serviceType, domain: "local."), using: params)
        b.stateUpdateHandler = { [weak self] state in
            guard let self else { return }
            Log.info("bonjour: browser \(state)")
            switch state {
            case .waiting(let error), .failed(let error):
                if case let .dns(code) = error, code == DNSServiceErrorType(kDNSServiceErr_PolicyDenied) {
                    self.set(.denied, "PolicyDenied")
                } else {
                    self.set(self.verdict == .allowed ? .allowed : .unknown, "\(error)")
                }
                if case .failed = state {
                    // Not a policy wait: start over a little later.
                    self.queue.asyncAfter(deadline: .now() + 30) { [weak self] in
                        guard let self else { return }
                        self.browser?.cancel()
                        self.browse()
                    }
                }
            case .ready:
                // This app always advertises itself, and a local
                // advertisement shows up in a local browse within a second.
                // macOS (27) does not always report PolicyDenied: it may hold
                // the advertisement and filter the results instead. So not
                // seeing ourselves after a while means the same thing.
                self.queue.asyncAfter(deadline: .now() + 10) { [weak self] in
                    guard let self, self.verdict != .allowed else { return }
                    self.set(.denied, "own advertisement not visible")
                }
            default:
                break
            }
        }
        b.browseResultsChangedHandler = { [weak self] results, _ in
            guard let self else { return }
            Log.info("bonjour: \(results.count) result(s): \(results.map { "\($0.endpoint)" }.joined(separator: ", "))")
            let mine = results.contains { result in
                if case let .bonjour(txt) = result.metadata, txt["id"] == self.gatewayID { return true }
                if case let .service(name, _, _, _) = result.endpoint, name == self.name { return true }
                return false
            }
            if mine { self.set(.allowed, "") }
        }
        browser = b
        b.start(queue: queue)
    }

    private func set(_ v: Verdict, _ why: String) {
        guard v != verdict || why != detail else { return }
        let changed = v != verdict
        verdict = v
        detail = why
        if changed {
            since = Date()
            Log.info("local network access: \(v.rawValue)\(why.isEmpty ? "" : " (\(why))")")
            onChange?()
        }
    }
}
