import Foundation

/// The limits of one service for one class of callers (Local Core API 1.0,
/// service settings "limits"). 0 means "no limit".
public struct LimitSet: Equatable {
    public var perCallerPerMinute: Int
    public var perCallerPerDay: Int
    public var totalPerMinute: Int
    public var concurrent: Int

    public static let fields = ["perCallerPerMinute", "perCallerPerDay", "totalPerMinute", "concurrent"]
    /// The largest value a field may hold.
    public static let maximum = 1_000_000

    public init(perCallerPerMinute: Int = 0, perCallerPerDay: Int = 0, totalPerMinute: Int = 0, concurrent: Int = 0) {
        self.perCallerPerMinute = perCallerPerMinute
        self.perCallerPerDay = perCallerPerDay
        self.totalPerMinute = totalPerMinute
        self.concurrent = concurrent
    }

    /// Own cards are not limited.
    public static let cardDefault = LimitSet()
    /// Other ANet users: 6 a minute and 200 a day each, 30 a minute together, 2 at a time.
    public static let peerDefault = LimitSet(perCallerPerMinute: 6, perCallerPerDay: 200, totalPerMinute: 30, concurrent: 2)

    public static func defaults(for kind: CallerKind) -> LimitSet? {
        switch kind {
        case .card: return cardDefault
        case .peer: return peerDefault
        case .local: return nil
        }
    }

    public var unlimited: Bool { self == LimitSet() }

    public func json() -> JSONObject {
        ["perCallerPerMinute": perCallerPerMinute, "perCallerPerDay": perCallerPerDay,
         "totalPerMinute": totalPerMinute, "concurrent": concurrent]
    }

    func value(_ field: String) -> Int {
        switch field {
        case "perCallerPerMinute": return perCallerPerMinute
        case "perCallerPerDay": return perCallerPerDay
        case "totalPerMinute": return totalPerMinute
        default: return concurrent
        }
    }

    mutating func set(_ field: String, _ v: Int) {
        switch field {
        case "perCallerPerMinute": perCallerPerMinute = v
        case "perCallerPerDay": perCallerPerDay = v
        case "totalPerMinute": totalPerMinute = v
        default: concurrent = v
        }
    }

    /// These limits with the fields that `obj` gives replaced (other keys are ignored).
    public func merged(_ obj: JSONObject?) -> LimitSet {
        var out = self
        for field in Self.fields {
            if let v = obj?.int(field) { out.set(field, max(0, min(v, Self.maximum))) }
        }
        return out
    }

    /// Validates a patch: only known fields, each a whole number from 0 to `maximum`.
    /// Returns the fields given (a partial object).
    public static func validate(_ value: Any?, what: String) throws -> JSONObject {
        guard let obj = value as? JSONObject else { throw ServiceError(400, "bad_limits", "\(what) must be an object") }
        var out: JSONObject = [:]
        for (k, v) in obj {
            guard fields.contains(k) else { throw ServiceError(400, "bad_limits", "unknown field \(what).\(k)") }
            guard let n = v as? NSNumber, CFGetTypeID(n) != CFBooleanGetTypeID(), n.doubleValue == n.doubleValue.rounded(),
                  n.doubleValue >= 0, n.doubleValue <= Double(maximum) else {
                throw ServiceError(400, "bad_limits", "\(what).\(k) must be a whole number from 0 to \(maximum)")
            }
            out[k] = n.intValue
        }
        return out
    }
}

/// Counts calls per service and caller and decides whether one more may run
/// now. Minute windows and calls in progress are kept in memory; the day
/// quota is counted from the usage table (`dayCalls`), so that a restart does
/// not reset it. A call that is admitted holds a ticket until it has been
/// recorded; the ticket is released on every exit (also when dropped).
public final class RateLimiter {
    public final class Ticket {
        private var release: (() -> Void)?
        private let lock = NSLock()
        init(_ release: @escaping () -> Void) { self.release = release }
        /// Frees the call's place (idempotent).
        public func done() {
            lock.lock()
            let r = release
            release = nil
            lock.unlock()
            r?()
        }
        deinit { done() }
    }

    /// Why a call was turned away.
    public struct Refusal: Error {
        public let limit: String        // the LimitSet field that was reached
        public let retryAfter: Int      // seconds
    }

    private let now: () -> Date
    private let lock = NSLock()
    private var windows: [String: [Double]] = [:]   // admitted calls of the last minute
    private var running: [String: Int] = [:]        // calls in progress per service and class
    private var pending: [String: [Double]] = [:]   // start times of calls in progress per caller (not yet recorded)
    private var admitted = 0

    public init(now: @escaping () -> Date = Date.init) { self.now = now }

    /// Admits one call or throws a Refusal. `dayCalls` gives the start times
    /// (unix seconds, any order) of this caller's recorded calls of the
    /// service in the last 24 hours; it is only asked when there is a day quota.
    public func acquire(service: String, kind: CallerKind, caller: String, limits: LimitSet,
                        dayCalls: () -> [Double]) throws -> Ticket {
        let classKey = "\(service)|\(kind.rawValue)"
        let callerKey = "\(classKey)|\(caller)"
        lock.lock()
        defer { lock.unlock() }
        let t = now().timeIntervalSince1970
        func recent(_ key: String) -> [Double] {
            let kept = (windows[key] ?? []).filter { $0 > t - 60 }
            windows[key] = kept.isEmpty ? nil : kept
            return kept
        }
        func wait(_ seconds: Double) -> Int { max(1, Int(seconds.rounded(.up))) }

        if limits.concurrent > 0, running[classKey, default: 0] >= limits.concurrent {
            throw Refusal(limit: "concurrent", retryAfter: 1)
        }
        if limits.perCallerPerMinute > 0 {
            let w = recent(callerKey)
            if w.count >= limits.perCallerPerMinute {
                throw Refusal(limit: "perCallerPerMinute", retryAfter: wait(w[w.count - limits.perCallerPerMinute] + 60 - t))
            }
        }
        if limits.totalPerMinute > 0 {
            let w = recent(classKey)
            if w.count >= limits.totalPerMinute {
                throw Refusal(limit: "totalPerMinute", retryAfter: wait(w[w.count - limits.totalPerMinute] + 60 - t))
            }
        }
        if limits.perCallerPerDay > 0 {
            let all = (dayCalls().filter { $0 > t - 86400 } + (pending[callerKey] ?? [])).sorted()
            if all.count >= limits.perCallerPerDay {
                throw Refusal(limit: "perCallerPerDay", retryAfter: wait(all[all.count - limits.perCallerPerDay] + 86400 - t))
            }
        }
        windows[callerKey, default: []].append(t)
        windows[classKey, default: []].append(t)
        running[classKey, default: 0] += 1
        pending[callerKey, default: []].append(t)
        admitted += 1
        if admitted % 256 == 0 { prune(t) }
        return Ticket { [weak self] in self?.release(classKey: classKey, callerKey: callerKey, started: t) }
    }

    private func release(classKey: String, callerKey: String, started: Double) {
        lock.lock()
        defer { lock.unlock() }
        let n = running[classKey, default: 1] - 1
        running[classKey] = n > 0 ? n : nil
        if var p = pending[callerKey], let i = p.firstIndex(of: started) {
            p.remove(at: i)
            pending[callerKey] = p.isEmpty ? nil : p
        }
    }

    /// Drops minute windows that have run out.
    private func prune(_ t: Double) {
        for (k, v) in windows {
            let kept = v.filter { $0 > t - 60 }
            windows[k] = kept.isEmpty ? nil : kept
        }
    }

    /// Calls in progress for a service and class (tests and diagnostics).
    public func inProgress(service: String, kind: CallerKind) -> Int {
        lock.lock()
        defer { lock.unlock() }
        return running["\(service)|\(kind.rawValue)"] ?? 0
    }
}

/// One ANet user authorised to use a service (service settings "grants").
public struct Grant {
    public var aid: String
    public var label: String
    public var addedAt: Double
    public var expiresAt: Double?
    public var enabled: Bool
    /// Limits for this user only (fields given replace the peer class's).
    public var limits: JSONObject?

    public static let labelMax = 60

    public init(aid: String, label: String = "", addedAt: Double, expiresAt: Double? = nil, enabled: Bool = true,
                limits: JSONObject? = nil) {
        self.aid = aid
        self.label = label
        self.addedAt = addedAt
        self.expiresAt = expiresAt
        self.enabled = enabled
        self.limits = limits
    }

    public static func isAID(_ s: String) -> Bool { s.hasPrefix("bafy") && s.count > 40 && s.count <= 128 && s.allSatisfy { $0.isASCII && ($0.isLetter || $0.isNumber) } }

    /// "active", "disabled" or "expired".
    public func state(at now: Double) -> String {
        if !enabled { return "disabled" }
        if let e = expiresAt, e <= now { return "expired" }
        return "active"
    }

    public func active(at now: Double) -> Bool { state(at: now) == "active" }

    /// As stored.
    public func json() -> JSONObject {
        ["aid": aid, "label": label, "addedAt": addedAt, "expiresAt": expiresAt.map { $0 as Any } ?? NSNull(),
         "enabled": enabled, "limits": limits.map { $0 as Any } ?? NSNull()]
    }

    /// As stored (lenient: settings written by this app).
    public init?(stored obj: JSONObject) {
        guard let aid = obj.str("aid"), !aid.isEmpty else { return nil }
        self.aid = aid
        label = obj.str("label") ?? ""
        addedAt = obj.double("addedAt") ?? 0
        expiresAt = obj.double("expiresAt")
        enabled = obj.bool("enabled") ?? true
        limits = obj.obj("limits")
    }

    /// A grant from a client's object. `existing` supplies what the object leaves out;
    /// absent keys keep their value, and null clears expiresAt and limits.
    public static func parse(_ obj: JSONObject, existing: Grant?, now: Double) throws -> Grant {
        guard let raw = obj.str("aid") ?? existing?.aid else { throw ServiceError(400, "aid_required") }
        let aid = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard isAID(aid) else { throw ServiceError(400, "bad_aid", "an AID starts with bafy and is longer than 40 characters") }
        var g = existing ?? Grant(aid: aid, addedAt: now.rounded(.down))
        g.aid = aid
        if let v = obj["label"] {
            guard let s = v as? String else { throw ServiceError(400, "bad_label") }
            let clean = s.trimmingCharacters(in: .whitespacesAndNewlines).filter { !$0.isNewline }
            guard clean.count <= labelMax else { throw ServiceError(400, "bad_label", "at most \(labelMax) characters") }
            g.label = clean
        }
        if let v = obj["expiresAt"] {
            if v is NSNull {
                g.expiresAt = nil
            } else if let n = v as? NSNumber, CFGetTypeID(n) != CFBooleanGetTypeID(), n.doubleValue.isFinite, n.doubleValue > 0 {
                g.expiresAt = n.doubleValue
            } else {
                throw ServiceError(400, "bad_expires_at", "unix seconds or null")
            }
        }
        if let v = obj["enabled"] {
            guard let b = v as? Bool, CFGetTypeID(v as AnyObject) == CFBooleanGetTypeID() else { throw ServiceError(400, "bad_enabled") }
            g.enabled = b
        }
        if let v = obj["limits"] {
            if v is NSNull {
                g.limits = nil
            } else {
                let partial = try LimitSet.validate(v, what: "limits")
                g.limits = partial.isEmpty ? nil : partial
            }
        }
        return g
    }
}
