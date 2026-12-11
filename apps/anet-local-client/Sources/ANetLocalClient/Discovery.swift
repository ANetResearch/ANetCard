import Foundation
import Network

/// Finds the paired computer's gateway on the local network.
enum Discovery {
    static let serviceType = "_anet-gw._tcp"
    private static let queue = DispatchQueue(label: "cn.org.agentnetwork.anetlocal.client.bonjour")

    /// Whether the gateway at `address` answers `/healthz` as the gateway
    /// with this id (a gateway of an earlier version does not give its id
    /// and is accepted).
    static func probe(_ address: GatewayAddress, gatewayID: String, timeout: TimeInterval) async -> Bool {
        let request = HTTPRequest(method: "GET", target: "/healthz")
        guard let (head, body) = try? await HTTP.send(request, to: address, connectTimeout: timeout, timeout: timeout, maxBody: 4096),
              head.status == 200, let json = try? JSONValue.decode(body),
              json["service"]?.stringValue == "anet-local-gateway" else { return false }
        let id = json["id"]?.stringValue ?? ""
        return id.isEmpty || id == gatewayID
    }

    /// The Bonjour service of the gateway with this id (TXT `id`), or nil
    /// when none is seen within `timeout` seconds.
    static func browse(gatewayID: String, timeout: TimeInterval) async -> GatewayAddress? {
        let parameters = NWParameters()
        parameters.includePeerToPeer = false
        let browser = NWBrowser(for: .bonjourWithTXTRecord(type: serviceType, domain: nil), using: parameters)
        defer { browser.cancel() }
        let once = Once<GatewayAddress?>()
        return await withTaskCancellationHandler {
            await withCheckedContinuation { (c: CheckedContinuation<GatewayAddress?, Never>) in
                once.wait(c)
                if Task.isCancelled { once.resume(nil); return }
                browser.browseResultsChangedHandler = { results, _ in
                    for result in results {
                        guard case let .bonjour(txt) = result.metadata, txt["id"] == gatewayID,
                              case let .service(name, type, domain, _) = result.endpoint else { continue }
                        once.resume(.service(name: name, type: type, domain: domain))
                        return
                    }
                }
                browser.stateUpdateHandler = { state in
                    if case .failed = state { once.resume(nil) }
                }
                browser.start(queue: queue)
                queue.asyncAfter(deadline: .now() + timeout) { once.resume(nil) }
            }
        } onCancel: {
            once.resume(nil)
        }
    }

    /// The first address that answers as this gateway. The candidates and
    /// the Bonjour lookup are tried at the same time.
    static func locate(candidates: [GatewayAddress], gatewayID: String, bonjour: Bool, probeTimeout: TimeInterval,
                       browseTimeout: TimeInterval) async -> GatewayAddress? {
        var unique: [GatewayAddress] = []
        for c in candidates where !unique.contains(c) { unique.append(c) }
        guard !unique.isEmpty || bonjour else { return nil }
        return await withTaskGroup(of: GatewayAddress?.self) { group in
            for c in unique {
                group.addTask { await probe(c, gatewayID: gatewayID, timeout: probeTimeout) ? c : nil }
            }
            if bonjour {
                group.addTask {
                    guard let found = await browse(gatewayID: gatewayID, timeout: browseTimeout) else { return nil }
                    return await probe(found, gatewayID: gatewayID, timeout: probeTimeout) ? found : nil
                }
            }
            for await result in group {
                if let result {
                    group.cancelAll()
                    return result
                }
            }
            return nil
        }
    }
}
