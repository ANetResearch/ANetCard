import Foundation

/// The path a call takes to the computer.
public enum GatewayPath: String, Sendable, Equatable {
    /// The ANet Local gateway on the local network (signed HTTP, port 47300).
    case local
    /// The computer's ANet node through the hub, with this device's own ANet identity.
    case remote
}

/// A file passed to a capability (an image, a recording, an attachment).
public struct ANetFile: Sendable, Equatable {
    public var name: String
    /// The media type, for example "image/jpeg" or "audio/wav".
    public var mime: String
    public var data: Data

    public init(name: String, mime: String, data: Data) {
        self.name = name
        self.mime = mime
        self.data = data
    }
}

/// Calls a capability of the paired computer through ANet, as the app's
/// own ANet node does it: an `anet.delegate/1` task to the computer's node
/// AID through the hub, signed with this device's identity. The app
/// implements this protocol with its node; ANetLocalClient decides when to
/// use it (when the local gateway cannot be reached).
///
/// The computer serves the call as one of the owner's devices when this
/// device's AID was given when pairing (`deviceAID`), because pairing puts
/// that AID on the node's allow list.
public protocol RemoteTransport: Sendable {
    /// Invokes `capability` on the node `node` with JSON arguments and files.
    /// - Returns: the provider's JSON result (the deliverable's
    ///   `evidence.observed_state`), as UTF-8 JSON text.
    /// - Throws: `ANetLocalError` for refusals the node or the computer
    ///   reports (build it with `ANetLocalError(remoteReason:detail:retryAfter:)`),
    ///   `CancellationError` when the task is cancelled, any other error otherwise.
    func invoke(capability: String, on node: String, args: JSONValue, files: [ANetFile], timeout: TimeInterval) async throws -> Data

    /// Whether the transport can be used now (for example, the app's node is
    /// registered with its hub). The default is true.
    func isAvailable() async -> Bool
}

extension RemoteTransport {
    public func isAvailable() async -> Bool { true }
}

/// Which paths the client may use.
public enum PathPreference: Sendable, Equatable {
    /// The local gateway when it answers, otherwise the remote transport.
    case automatic
    case localOnly
    case remoteOnly
}

/// Which path a call would take now.
public struct Reachability: Sendable, Equatable {
    /// nil when neither path is available.
    public let path: GatewayPath?
    /// The local gateway's address (address and port, or the Bonjour service) when `path` is local.
    public let address: String?
    public let checkedAt: Date
}
