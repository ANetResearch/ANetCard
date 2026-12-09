import Foundation

/// Is this an ANet AID (base32 CID, "bafy…")?
public func isAID(_ s: String) -> Bool {
    s.count >= 40 && s.count <= 128 && s.hasPrefix("baf") && s.allSatisfy { ($0.isASCII && $0.isLowercase) || ($0.isASCII && $0.isNumber) }
}

/// The card state document (GET/PUT /v2/card/state): what the card shows and
/// how it behaves, kept on both sides. Every change raises the integer rev.
/// When the card writes from an older rev, its fields are merged one by one;
/// a field the Mac changed after that rev keeps the Mac's value.
public final class CardStates {
    public static let homeItems = ["messages", "records", "contacts", "todos", "ask", "today", "anet", "settings"]
    public static let defaultHome = ["messages", "records", "contacts", "todos"]
    public static let defaultPhrases = ["会后回你", "收到，谢谢", "稍等", "我同意"]
    /// screen_off_s applies on battery, screen_off_ac_s on external power; 0 keeps the screen on.
    public static let defaultSettings: JSONObject = ["readout": "never", "screen_off_s": 30, "screen_off_ac_s": 30,
                                                     "auto_lock_s": 300, "volume": 8, "network": "ask"]
    static let choices: [String: [String]] = [
        "readout": ["always", "screen_off", "never"],
        "network": ["ask", "allow", "deny"],
    ]
    static let numbers: [String: [Int]] = [
        "screen_off_s": [0, 15, 30, 60, 120, 300, 600],
        "screen_off_ac_s": [0, 15, 30, 60, 120, 300, 600],
        "auto_lock_s": [0, 60, 300, 900, 3600],
        "volume": Array(1...10),
    ]
    public static let maxContacts = 32
    public static let maxRemoved = 64
    public static let maxPhrases = 8
    public static let phraseChars = 12
    public static let nameChars = 16

    struct Row {
        var rev = 0
        var doc: JSONObject = [:]
        var fieldRev: [String: Int] = [:]
        var fieldSource: [String: String] = [:]
        var removed: [String: Int] = [:]   // deleted contacts (on the Mac or on the card): AID -> rev
        var updated: Double = 0
        var synced: Double = 0
        var seen = 0                       // the last rev the card received
    }

    let store: Store
    private let lock = NSLock()

    init(store: Store) { self.store = store }

    // MARK: storage

    func load(_ card: String) -> Row {
        var row = Row()
        if let r = try? store.query("SELECT rev, doc, meta, updated, synced, seen FROM card_state WHERE card = ?", [card]).first {
            row.rev = r["rev"] as? Int ?? 0
            row.doc = JSON.object(Data((r["doc"] as? String ?? "{}").utf8)) ?? [:]
            let meta = JSON.object(Data((r["meta"] as? String ?? "{}").utf8)) ?? [:]
            row.fieldRev = (meta.obj("rev") ?? [:]).compactMapValues { ($0 as? NSNumber)?.intValue }
            row.fieldSource = (meta.obj("src") ?? [:]).compactMapValues { $0 as? String }
            row.removed = (meta.obj("removed") ?? [:]).compactMapValues { ($0 as? NSNumber)?.intValue }
            row.updated = r["updated"] as? Double ?? 0
            row.synced = r["synced"] as? Double ?? 0
            row.seen = r["seen"] as? Int ?? 0
        }
        // Fill what is missing with the defaults.
        if row.doc["name"] == nil { row.doc["name"] = "" }
        if row.doc["home"] == nil { row.doc["home"] = Self.defaultHome }
        if row.doc["phrases"] == nil { row.doc["phrases"] = Self.defaultPhrases }
        var settings = Self.defaultSettings
        settings.merge(row.doc.obj("settings") ?? [:]) { _, b in b }
        row.doc["settings"] = settings
        if row.doc["contacts"] == nil { row.doc["contacts"] = [JSONObject]() }
        if row.doc["counts"] == nil { row.doc["counts"] = JSONObject() }
        return row
    }

    func save(_ card: String, _ row: Row) {
        // Keep the newest deletions.
        let removed = Dictionary(uniqueKeysWithValues: row.removed.sorted { $0.value > $1.value }.prefix(Self.maxRemoved).map { ($0.key, $0.value) })
        let meta: JSONObject = ["rev": row.fieldRev, "src": row.fieldSource, "removed": removed]
        _ = try? store.query("""
            INSERT INTO card_state(card, rev, doc, meta, updated, synced, seen) VALUES(?,?,?,?,?,?,?)
            ON CONFLICT(card) DO UPDATE SET rev = excluded.rev, doc = excluded.doc, meta = excluded.meta,
              updated = excluded.updated, synced = excluded.synced, seen = excluded.seen
            """, [card, row.rev, JSON.string(row.doc), JSON.string(meta), row.updated, row.synced, row.seen])
    }

    public func delete(_ card: String) {
        lock.lock(); defer { lock.unlock() }
        _ = try? store.query("DELETE FROM card_state WHERE card = ?", [card])
    }

    // MARK: views

    /// The document as the card receives it.
    func cardDoc(_ row: Row) -> JSONObject {
        var d = row.doc
        d["rev"] = row.rev
        d["updated"] = Int(row.updated)
        return d
    }

    /// The document as the Mac's UI shows it.
    public func view(_ card: String) -> JSONObject {
        lock.lock(); defer { lock.unlock() }
        let row = load(card)
        var d = cardDoc(row)
        d["card"] = card
        d["synced"] = Int(row.synced)
        d["pending"] = row.rev > row.seen
        return d
    }

    public func summary(_ card: String) -> (name: String, rev: Int, contacts: [JSONObject], pending: Bool) {
        lock.lock(); defer { lock.unlock() }
        let row = load(card)
        return (row.doc.str("name") ?? "", row.rev, row.doc["contacts"] as? [JSONObject] ?? [], row.rev > row.seen)
    }

    // MARK: validation

    static func name(_ v: Any) throws -> String {
        guard let s = v as? String else { throw ServiceError(400, "bad_name") }
        let t = s.trimmingCharacters(in: .whitespacesAndNewlines)
        guard t.count <= nameChars, !t.contains("\n") else { throw ServiceError(400, "bad_name", "at most \(nameChars) characters") }
        return t
    }

    static func home(_ v: Any) throws -> [String] {
        guard let a = v as? [String], a.count == 4, Set(a).count == 4, a.allSatisfy({ homeItems.contains($0) }) else {
            throw ServiceError(400, "bad_home", "four different items of \(homeItems.joined(separator: ", "))")
        }
        return a
    }

    static func phrases(_ v: Any) throws -> [String] {
        guard let a = v as? [String] else { throw ServiceError(400, "bad_phrases") }
        let t = a.map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }
        guard (1...maxPhrases).contains(t.count), t.allSatisfy({ (1...phraseChars).contains($0.count) && !$0.contains("\n") }) else {
            throw ServiceError(400, "bad_phrases", "1 to \(maxPhrases) phrases of 1 to \(phraseChars) characters")
        }
        return t
    }

    /// One setting; unknown settings of a newer card are kept as they are.
    static func setting(_ key: String, _ v: Any) throws -> Any {
        if let allowed = choices[key] {
            guard let s = v as? String, allowed.contains(s) else { throw ServiceError(400, "bad_settings", "\(key): \(allowed.joined(separator: "|"))") }
            return s
        }
        if let allowed = numbers[key] {
            // A JSON number arrives as NSNumber, and NSNumber 0 and 1 also pass
            // `is Bool`; only a real JSON true/false is a CFBoolean.
            guard let num = v as? NSNumber, CFGetTypeID(num) != CFBooleanGetTypeID(), allowed.contains(num.intValue) else {
                throw ServiceError(400, "bad_settings", "\(key): \(allowed.map(String.init).joined(separator: "|"))")
            }
            return num.intValue
        }
        guard key.count <= 32, key.allSatisfy({ $0.isASCII && ($0.isLetter || $0.isNumber || $0 == "_") }) else {
            throw ServiceError(400, "bad_settings", "key \(key)")
        }
        switch v {
        case let s as String where s.count <= 64: return s
        case let n as NSNumber: return n
        default: throw ServiceError(400, "bad_settings", "\(key): a string or a number")
        }
    }

    static func contacts(_ v: Any) throws -> [JSONObject] {
        guard let a = v as? [JSONObject], a.count <= maxContacts else {
            throw ServiceError(400, "bad_contacts", "at most \(maxContacts) contacts")
        }
        var out: [JSONObject] = []
        for c in a {
            guard let aid = c.str("aid"), isAID(aid) else { throw ServiceError(400, "bad_contacts", "aid") }
            let name = String((c.str("name") ?? "").prefix(32))
            let card = String((c.str("card") ?? "").prefix(32))
            let added = c.int("added") ?? 0
            out.removeAll { $0.str("aid") == aid }
            var entry: JSONObject = ["aid": aid, "name": name, "card": card, "added": added]
            // An ANet Inbox (an agent's node): the card lets it ask for decisions.
            if c.str("role") == "agent" { entry["role"] = "agent" }
            out.append(entry)
        }
        return out
    }

    /// The AIDs of contacts the card deleted (PUT "removed").
    static func removedList(_ v: Any) throws -> [String] {
        guard let a = v as? [String], a.count <= maxRemoved else {
            throw ServiceError(400, "bad_contacts", "removed: at most \(maxRemoved) AIDs")
        }
        // An entry that is not an AID names no contact here: it is skipped, not
        // a reason to refuse the rest of the card's state.
        var out: [String] = []
        for aid in a where isAID(aid) && !out.contains(aid) { out.append(aid) }
        return out
    }

    static func counts(_ v: Any) throws -> JSONObject {
        guard let o = v as? JSONObject, o.count <= 64 else { throw ServiceError(400, "bad_counts") }
        var out: JSONObject = [:]
        for (k, n) in o {
            // NSNumber 0 and 1 also match `is Bool`; only a JSON true/false is a CFBoolean.
            guard k.count <= 32, let num = n as? NSNumber, CFGetTypeID(num) != CFBooleanGetTypeID(), num.intValue >= 0 else {
                throw ServiceError(400, "bad_counts", k)
            }
            let i = num.intValue
            out[k] = i
        }
        return out
    }

    static func same(_ a: Any?, _ b: Any?) -> Bool {
        guard let a, let b else { return a == nil && b == nil }
        return JSON.string([a]) == JSON.string([b])
    }

    // MARK: the card

    /// GET from the card: the document, or {"rev", "unchanged": true} when
    /// the card already has this rev.
    public func fetch(_ card: String, since: Int?) -> JSONObject {
        lock.lock(); defer { lock.unlock() }
        var row = load(card)
        row.synced = Date().timeIntervalSince1970
        row.seen = row.rev
        save(card, row)
        if let since, since == row.rev { return ["rev": row.rev, "unchanged": true] }
        return cardDoc(row)
    }

    /// PUT from the card: {"rev": the rev its copy is based on, fields…,
    /// "removed": [AIDs of contacts deleted on the card]}.
    /// Returns the merged document, which the card keeps.
    public func put(_ card: String, _ body: JSONObject) throws -> JSONObject {
        lock.lock(); defer { lock.unlock() }
        var row = load(card)
        let base = body.int("rev") ?? 0
        let current = base >= row.rev
        // The card's value is taken unless the Mac changed the field after base.
        func takes(_ field: String) -> Bool {
            current || !(row.fieldSource[field] == "mac" && (row.fieldRev[field] ?? 0) > base)
        }
        var doc = row.doc
        var touched: [String] = []
        func set(_ field: String, _ key: String, _ value: Any) {
            guard takes(field), !Self.same(doc[key], value) else { return }
            doc[key] = value
            touched.append(field)
        }
        if let v = body["name"] { set("name", "name", try Self.name(v)) }
        if let v = body["home"] { set("home", "home", try Self.home(v)) }
        if let v = body["phrases"] { set("phrases", "phrases", try Self.phrases(v)) }
        if let v = body["settings"] {
            guard let o = v as? JSONObject, o.count <= 32 else { throw ServiceError(400, "bad_settings") }
            var settings = doc.obj("settings") ?? [:]
            for (k, value) in o {
                let clean = try Self.setting(k, value)
                guard takes("settings.\(k)"), !Self.same(settings[k], clean) else { continue }
                settings[k] = clean
                touched.append("settings.\(k)")
            }
            doc["settings"] = settings
        }
        if let v = body["counts"] { set("counts", "counts", try Self.counts(v)) }
        // Deletions made on the card: validated before anything is applied.
        let removed = try body["removed"].map(Self.removedList) ?? []
        if body["contacts"] != nil || !removed.isEmpty {
            var list: [JSONObject]
            if let v = body["contacts"] {
                list = try Self.contacts(v)
                // Contacts deleted after base (on the Mac, or by an earlier
                // write of the card) stay deleted.
                if !current { list.removeAll { (row.removed[$0.str("aid") ?? ""] ?? 0) > base } }
            } else {
                list = doc["contacts"] as? [JSONObject] ?? []
            }
            // A deletion on the card wins over any list in the same request.
            list.removeAll { removed.contains($0.str("aid") ?? "") }
            if !Self.same(doc["contacts"], list) {
                doc["contacts"] = list
                touched.append("contacts")
            }
        }
        let now = Date().timeIntervalSince1970
        if !touched.isEmpty {
            row.rev = max(row.rev, base) + 1
            for f in touched {
                row.fieldRev[f] = row.rev
                row.fieldSource[f] = "card"
            }
            row.doc = doc
            row.updated = now
        } else if base > row.rev {
            row.rev = base
        }
        // Each deletion is remembered at the new rev, as for a deletion on the
        // Mac, so a write based on an older rev cannot bring the contact back.
        for aid in removed { row.removed[aid] = max(row.removed[aid] ?? 0, row.rev) }
        row.synced = now
        row.seen = row.rev
        save(card, row)
        return cardDoc(row)
    }

    // MARK: the Mac

    /// An edit in ANet Local: {name?, home?, phrases?, settings?}.
    public func edit(_ card: String, _ patch: JSONObject) throws -> JSONObject {
        try mutate(card) { row, doc, touched in
            if let v = patch["name"] { let n = try Self.name(v); if !Self.same(doc["name"], n) { doc["name"] = n; touched.append("name") } }
            if let v = patch["home"] { let h = try Self.home(v); if !Self.same(doc["home"], h) { doc["home"] = h; touched.append("home") } }
            if let v = patch["phrases"] { let p = try Self.phrases(v); if !Self.same(doc["phrases"], p) { doc["phrases"] = p; touched.append("phrases") } }
            if let v = patch["settings"] {
                guard let o = v as? JSONObject else { throw ServiceError(400, "bad_settings") }
                var settings = doc.obj("settings") ?? [:]
                for (k, value) in o {
                    guard Self.choices[k] != nil || Self.numbers[k] != nil else { throw ServiceError(400, "bad_settings", "key \(k)") }
                    let clean = try Self.setting(k, value)
                    if !Self.same(settings[k], clean) { settings[k] = clean; touched.append("settings.\(k)") }
                }
                doc["settings"] = settings
            }
        }
        return view(card)
    }

    /// Adds or updates a contact on the Mac (an ANet Inbox after pairing); the
    /// card takes it when it next synchronises.
    public func addContact(_ card: String, _ contact: JSONObject) throws {
        guard let entry = try Self.contacts([contact]).first, let aid = entry.str("aid") else {
            throw ServiceError(400, "bad_contacts")
        }
        try mutate(card) { row, doc, touched in
            var list = doc["contacts"] as? [JSONObject] ?? []
            if let i = list.firstIndex(where: { $0.str("aid") == aid }) {
                var merged = list[i]
                for (k, v) in entry where k != "added" { merged[k] = v }
                guard !Self.same(list[i], merged) else { return }
                list[i] = merged
            } else {
                guard list.count < Self.maxContacts else { throw ServiceError(409, "contacts_full") }
                list.append(entry)
            }
            doc["contacts"] = list
            touched.append("contacts")
        } after: { row in
            row.removed[aid] = nil   // a contact deleted earlier may come back
        }
    }

    /// Deletes a contact on the Mac; the card drops it when it next synchronises.
    public func removeContact(_ card: String, aid: String) throws {
        var found = false
        try mutate(card) { row, doc, touched in
            var list = doc["contacts"] as? [JSONObject] ?? []
            let before = list.count
            list.removeAll { $0.str("aid") == aid }
            found = list.count != before
            guard found else { return }
            doc["contacts"] = list
            touched.append("contacts")
        } after: { row in
            row.removed[aid] = row.rev
            row.fieldSource["contacts"] = "card"   // a deletion is kept by its tombstone, not by the field
        }
        if !found { throw ServiceError(404, "no_such_contact") }
    }

    private func mutate(_ card: String, _ change: (inout Row, inout JSONObject, inout [String]) throws -> Void,
                        after: ((inout Row) -> Void)? = nil) throws {
        lock.lock(); defer { lock.unlock() }
        var row = load(card)
        var doc = row.doc
        var touched: [String] = []
        try change(&row, &doc, &touched)
        guard !touched.isEmpty else { return }
        row.rev += 1
        for f in touched {
            row.fieldRev[f] = row.rev
            row.fieldSource[f] = "mac"
        }
        row.doc = doc
        row.updated = Date().timeIntervalSince1970
        after?(&row)
        save(card, row)
    }
}
