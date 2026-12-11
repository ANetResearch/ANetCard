import Foundation

/// The errors of ANetLocalClient. Refusals by the computer carry the code
/// the gateway returned (`code`), so that an app can show a precise message
/// or wait (`retryAfter`) before it tries again.
public enum ANetLocalError: Error, Sendable, Equatable {
    // Pairing
    /// No computer is paired with this device.
    case notPaired
    /// The text is not a pairing offer of ANet Local (the reason says which part).
    case invalidOffer(String)
    /// The pairing offer ran out (`offer_expired`); create a new one on the computer.
    case offerExpired
    /// The pairing offer has already paired a device (`offer_used`).
    case offerUsed
    /// The computer does not know the offer, or it was withdrawn (`no_such_offer`).
    case offerNotFound
    /// The computer refused the offer's proof (`bad_offer_proof`).
    case offerRejected
    /// The answer to the pairing request did not prove knowledge of the
    /// offer's secret: another device answered at the computer's address.
    case gatewayNotAuthentic
    /// Pairing failed for another reason (the gateway's code and HTTP status).
    case pairingFailed(code: String, status: Int)

    // Calls
    /// The computer no longer accepts this device (it was revoked there): pair again.
    case revoked
    /// The gateway refused the request's signature (401; the reason as the gateway gave it).
    case unauthorized(reason: String)
    /// The service is off or not open to this device (403 `not_allowed`).
    case notAllowed
    /// A grant for this caller has expired (403 `grant_expired`).
    case grantExpired
    /// A limit was reached (429 `rate_limited`); try again after `retryAfter` seconds.
    /// `limit` names the limit (for example `perCallerPerMinute`), when the gateway said.
    case rateLimited(retryAfter: Int, limit: String?)
    /// Any other answer of the service: HTTP status, the gateway's code and its detail text.
    case service(status: Int, code: String, detail: String)
    /// A voice or text turn ended with an `error` event (for example `asr_failed`);
    /// `message` is a short sentence that can be shown as it is.
    case turnFailed(code: String, message: String)

    // Paths
    /// Neither the local gateway nor a remote transport can reach the computer.
    case unreachable
    /// The call did not finish in time.
    case timedOut
    /// The call was cancelled.
    case cancelled
    /// The connection failed (a short description of the network error).
    case connection(String)
    /// The answer could not be read.
    case invalidResponse(String)
    /// The remote transport failed (its reason as a code and a detail text).
    case remote(code: String, detail: String)
    /// The Keychain refused an operation (the OSStatus).
    case keychain(Int32)

    /// The code of the error as the gateway names it (`not_allowed`,
    /// `grant_expired`, `rate_limited`, …), or a code of this package for
    /// errors the gateway did not send (`unreachable`, `timed_out`, …).
    public var code: String {
        switch self {
        case .notPaired: return "not_paired"
        case .invalidOffer: return "invalid_offer"
        case .offerExpired: return "offer_expired"
        case .offerUsed: return "offer_used"
        case .offerNotFound: return "no_such_offer"
        case .offerRejected: return "bad_offer_proof"
        case .gatewayNotAuthentic: return "gateway_not_authentic"
        case let .pairingFailed(code, _): return code
        case .revoked: return "revoked"
        case .unauthorized: return "unauthorized"
        case .notAllowed: return "not_allowed"
        case .grantExpired: return "grant_expired"
        case .rateLimited: return "rate_limited"
        case let .service(_, code, _): return code
        case let .turnFailed(code, _): return code
        case .unreachable: return "unreachable"
        case .timedOut: return "timed_out"
        case .cancelled: return "cancelled"
        case .connection: return "connection_failed"
        case .invalidResponse: return "invalid_response"
        case let .remote(code, _): return code
        case .keychain: return "keychain_failed"
        }
    }

    /// Seconds to wait before the same call may succeed, when the gateway said.
    public var retryAfter: Int? {
        if case let .rateLimited(seconds, _) = self { return seconds }
        if case let .service(status, _, _) = self, status == 503 { return 30 }
        return nil
    }

    /// Builds the error for a refusal that a remote transport received from
    /// the computer's node. `reason` is the code in the node's answer (the
    /// same codes as on the local path: `not_allowed`, `grant_expired`,
    /// `rate_limited`, …; the node's own, such as `files_count`, are kept).
    public init(remoteReason reason: String, detail: String = "", retryAfter: Int? = nil) {
        switch reason {
        case "not_allowed": self = .notAllowed
        case "grant_expired": self = .grantExpired
        case "rate_limited": self = .rateLimited(retryAfter: retryAfter ?? 60, limit: nil)
        case "cancelled": self = .cancelled
        default: self = .remote(code: reason, detail: detail)
        }
    }

    /// Maps a gateway answer that is not 200 to an error. `body` is the
    /// answer's JSON (`{"error", "detail"?, "retry_after"?, "limit"?, "reason"?}`).
    static func gateway(status: Int, body: Data, headers: [String: String]) -> ANetLocalError {
        let json = (try? JSONValue.decode(body)) ?? .null
        let code = json["error"]?.stringValue ?? ""
        let detail = json["detail"]?.stringValue ?? ""
        switch status {
        case 401:
            let reason = json["reason"]?.stringValue ?? ""
            return reason == "card not enrolled" ? .revoked : .unauthorized(reason: reason.isEmpty ? code : reason)
        case 403 where code == "not_allowed": return .notAllowed
        case 403 where code == "grant_expired": return .grantExpired
        case 429:
            let retry = json["retry_after"]?.intValue ?? headers["retry-after"].flatMap { Int($0) } ?? 1
            let limit = json["limit"]?.stringValue ?? (code == "rate_limited" ? nil : "device_concurrent")
            return .rateLimited(retryAfter: retry, limit: limit)
        case 499: return .cancelled
        default:
            return .service(status: status, code: code.isEmpty ? "http_\(status)" : code, detail: detail)
        }
    }
}

extension ANetLocalError: LocalizedError {
    public var errorDescription: String? {
        switch self {
        case .notPaired: return "No computer is paired with this device."
        case let .invalidOffer(why): return "The code is not a pairing offer of ANet Local (\(why))."
        case .offerExpired: return "The pairing offer has expired."
        case .offerUsed: return "The pairing offer has already been used."
        case .offerNotFound: return "The computer does not know this pairing offer."
        case .offerRejected: return "The computer refused the pairing offer."
        case .gatewayNotAuthentic: return "The device that answered is not the computer that created the offer."
        case let .pairingFailed(code, status): return "Pairing failed (\(code), HTTP \(status))."
        case .revoked: return "The computer no longer accepts this device. Pair it again."
        case let .unauthorized(reason): return "The computer refused the request (\(reason))."
        case .notAllowed: return "The service is not available to this device."
        case .grantExpired: return "The authorisation for this service has expired."
        case let .rateLimited(seconds, _): return "The service limit has been reached. Try again in \(seconds) s."
        case let .service(status, code, _): return "The service failed (\(code), HTTP \(status))."
        case let .turnFailed(_, message): return message
        case .unreachable: return "The computer cannot be reached."
        case .timedOut: return "The computer did not answer in time."
        case .cancelled: return "The call was cancelled."
        case let .connection(why): return "The connection failed (\(why))."
        case let .invalidResponse(why): return "The answer could not be read (\(why))."
        case let .remote(code, _): return "The remote call failed (\(code))."
        case let .keychain(status): return "The Keychain refused the operation (\(status))."
        }
    }
}
