import Foundation
import Security

/// The computer this device is paired with, as the app may show it.
public struct PairedComputer: Sendable, Equatable, Codable {
    /// This device's id on the computer (the `X-ANet-Card` of its requests).
    public let deviceID: String
    /// This device's kind on the computer ("phone").
    public let kind: String
    /// The gateway's stable id.
    public let gatewayID: String
    /// The computer's name, as it gave it when pairing.
    public let computerName: String
    /// The AID of the computer's ANet node (for the remote path); may be empty.
    public let nodeAID: String
    /// The Bonjour instance name, host name, IPv4 addresses and port from the offer.
    public var serviceName: String
    public var host: String
    public var addresses: [String]
    public var port: UInt16
    /// The last address at which the gateway answered.
    public var lastAddress: String?
    public let pairedAt: Date
    /// What the computer said about its ANet Inbox when the pairing was confirmed (ANet Local 0.3.2); nil for an older ANet Local or
    /// a computer without an Inbox that takes devices.
    public var inbox: PairedInbox? = nil
}

/// The `inbox` of a `/v1/pair/confirm` answer (ANet Local 0.3.2): the computer's ANet Inbox and whether this device is now in its
/// device group. A device adopts the Inbox only when `member` is true and it gave its own AID when pairing.
public struct PairedInbox: Sendable, Equatable, Codable {
    public let aid: String
    public let name: String
    public let contract: String
    /// True: this device is in the Inbox's device group now. False: the device gave no AID, the Inbox refused, or it could not be
    /// written yet (ANet Local tries again at its next sync).
    public let member: Bool

    public init(aid: String, name: String, contract: String, member: Bool) {
        self.aid = aid; self.name = name; self.contract = contract; self.member = member
    }

    /// Reads the `inbox` object of a confirmation answer. nil when it is absent, not an object, or its `aid` is not an AID; a missing or
    /// non-boolean `member` reads as false, a missing name as empty.
    public static func confirmed(_ answer: JSONValue) -> PairedInbox? {
        guard let o = answer["inbox"]?.objectValue, let aid = o["aid"]?.stringValue, PairingOffer.isValidAID(aid) else { return nil }
        let name = OfferedInbox.clipped((o["name"]?.stringValue ?? "").trimmingCharacters(in: .whitespacesAndNewlines), bytes: 32)
        return PairedInbox(aid: aid, name: name, contract: o["contract"]?.stringValue ?? "", member: o["member"]?.boolValue ?? false)
    }
}

/// What the device keeps after pairing: the computer and the request secret.
struct DeviceCredentials: Sendable, Equatable, Codable {
    var computer: PairedComputer
    var secret: Data
}

/// Where the pairing is kept. The data is opaque (it contains the request
/// secret); implementations store and return it unchanged.
public protocol CredentialStore: Sendable {
    func read() throws -> Data?
    func write(_ data: Data) throws
    func remove() throws
}

/// Keeps the pairing in the Keychain as a generic password, readable after
/// the first unlock and only on this device (not in backups to other devices).
public struct KeychainCredentialStore: CredentialStore {
    public let service: String
    public let account: String
    public let accessGroup: String?

    public init(service: String = "cn.org.agentnetwork.anetlocal.client", account: String = "paired-computer",
                accessGroup: String? = nil) {
        self.service = service
        self.account = account
        self.accessGroup = accessGroup
    }

    private var query: [String: Any] {
        var q: [String: Any] = [kSecClass as String: kSecClassGenericPassword,
                                kSecAttrService as String: service,
                                kSecAttrAccount as String: account]
        if let accessGroup { q[kSecAttrAccessGroup as String] = accessGroup }
        #if os(macOS)
        q[kSecUseDataProtectionKeychain as String] = true
        #endif
        return q
    }

    public func read() throws -> Data? {
        var q = query
        q[kSecReturnData as String] = true
        q[kSecMatchLimit as String] = kSecMatchLimitOne
        var item: CFTypeRef?
        let status = SecItemCopyMatching(q as CFDictionary, &item)
        if status == errSecItemNotFound { return nil }
        guard status == errSecSuccess else { throw ANetLocalError.keychain(status) }
        return item as? Data
    }

    public func write(_ data: Data) throws {
        let update: [String: Any] = [kSecValueData as String: data]
        var status = SecItemUpdate(query as CFDictionary, update as CFDictionary)
        if status == errSecItemNotFound {
            var add = query
            add[kSecValueData as String] = data
            add[kSecAttrAccessible as String] = kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly
            status = SecItemAdd(add as CFDictionary, nil)
        }
        guard status == errSecSuccess else { throw ANetLocalError.keychain(status) }
    }

    public func remove() throws {
        let status = SecItemDelete(query as CFDictionary)
        guard status == errSecSuccess || status == errSecItemNotFound else { throw ANetLocalError.keychain(status) }
    }
}

/// Keeps the pairing in memory only: for tests and previews.
public final class MemoryCredentialStore: CredentialStore, @unchecked Sendable {
    private let lock = NSLock()
    private var data: Data?

    public init() {}

    public func read() throws -> Data? { lock.withLock { data } }
    public func write(_ data: Data) throws { lock.withLock { self.data = data } }
    public func remove() throws { lock.withLock { data = nil } }
}
