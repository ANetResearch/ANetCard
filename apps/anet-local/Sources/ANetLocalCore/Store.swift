import Foundation
import Security
import SQLite3

private let SQLITE_TRANSIENT = unsafeBitCast(-1, to: sqlite3_destructor_type.self)

/// One SQLite database for settings, usage, memory, recordings and cards.
/// Access is serialised on one queue.
public final class Store {
    private var db: OpaquePointer?
    private let queue = DispatchQueue(label: "anetlocal.store")

    public init(path: URL) throws {
        guard sqlite3_open_v2(path.path, &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nil) == SQLITE_OK else {
            throw ServiceError(500, "database", "cannot open \(path.path)")
        }
        chmod(path.path, 0o600)
        try exec("PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL; PRAGMA foreign_keys=ON;")
        try exec("""
        CREATE TABLE IF NOT EXISTS settings (key TEXT PRIMARY KEY, value TEXT NOT NULL);
        CREATE TABLE IF NOT EXISTS usage (
            id INTEGER PRIMARY KEY, at REAL NOT NULL, capability TEXT NOT NULL, caller TEXT NOT NULL,
            caller_kind TEXT NOT NULL, engine TEXT NOT NULL, ms INTEGER NOT NULL, ok INTEGER NOT NULL,
            bytes_in INTEGER NOT NULL, bytes_out INTEGER NOT NULL, units INTEGER NOT NULL DEFAULT 0, error TEXT);
        CREATE INDEX IF NOT EXISTS usage_at ON usage(at);
        CREATE TABLE IF NOT EXISTS memory (
            id INTEGER PRIMARY KEY, at REAL NOT NULL, text TEXT NOT NULL, kind TEXT NOT NULL DEFAULT 'note',
            source TEXT NOT NULL DEFAULT '', tags TEXT NOT NULL DEFAULT '', vector BLOB);
        CREATE VIRTUAL TABLE IF NOT EXISTS memory_fts USING fts5(text, content='memory', content_rowid='id', tokenize='trigram');
        CREATE TRIGGER IF NOT EXISTS memory_ai AFTER INSERT ON memory BEGIN
            INSERT INTO memory_fts(rowid, text) VALUES (new.id, new.text); END;
        CREATE TRIGGER IF NOT EXISTS memory_ad AFTER DELETE ON memory BEGIN
            INSERT INTO memory_fts(memory_fts, rowid, text) VALUES('delete', old.id, old.text); END;
        CREATE TABLE IF NOT EXISTS blobs (
            cid TEXT PRIMARY KEY, at REAL NOT NULL, name TEXT NOT NULL, mime TEXT NOT NULL, size INTEGER NOT NULL,
            source TEXT NOT NULL DEFAULT '', kind TEXT NOT NULL DEFAULT 'file');
        CREATE TABLE IF NOT EXISTS cards (
            id TEXT PRIMARY KEY, name TEXT NOT NULL DEFAULT '', enrolled REAL NOT NULL, last_seen REAL NOT NULL DEFAULT 0,
            last_ip TEXT NOT NULL DEFAULT '');
        """)
        // Later additions. The card's own ANet AID (sent when pairing).
        _ = try? exec("ALTER TABLE cards ADD COLUMN aid TEXT NOT NULL DEFAULT ''")
        // The kind of a paired device (0.2.1): "card" (every device paired
        // before), or "phone" (paired with a pairing offer).
        _ = try? exec("ALTER TABLE cards ADD COLUMN kind TEXT NOT NULL DEFAULT 'card'")
        // What a card's firmware declares to the ANet Inbox (0.3.3): JSON
        // {"contract", "features"} from its state document; '' for firmware
        // that declares nothing (0.5 and earlier).
        _ = try? exec("ALTER TABLE cards ADD COLUMN inbox TEXT NOT NULL DEFAULT ''")
        // The day quotas count a caller's calls of the last 24 hours (0.2.0).
        try exec("CREATE INDEX IF NOT EXISTS usage_caller ON usage(caller, at)")
        try exec("""
        CREATE TABLE IF NOT EXISTS card_state (
            card TEXT PRIMARY KEY, rev INTEGER NOT NULL, doc TEXT NOT NULL, meta TEXT NOT NULL DEFAULT '{}',
            updated REAL NOT NULL DEFAULT 0, synced REAL NOT NULL DEFAULT 0, seen INTEGER NOT NULL DEFAULT 0);
        CREATE TABLE IF NOT EXISTS messages (
            card TEXT NOT NULL, id TEXT NOT NULL, dir TEXT NOT NULL, peer TEXT NOT NULL DEFAULT '',
            peer_name TEXT NOT NULL DEFAULT '', kind TEXT NOT NULL, text TEXT NOT NULL DEFAULT '',
            text_source TEXT NOT NULL DEFAULT '', at REAL NOT NULL, state TEXT NOT NULL DEFAULT '',
            reply_to TEXT NOT NULL DEFAULT '', audio TEXT NOT NULL DEFAULT '', audio_ms INTEGER NOT NULL DEFAULT 0,
            extra TEXT NOT NULL DEFAULT '{}', received REAL NOT NULL, PRIMARY KEY (card, id));
        CREATE INDEX IF NOT EXISTS messages_peer ON messages(card, peer, at);
        CREATE INDEX IF NOT EXISTS messages_kind ON messages(kind, at);
        """)
    }

    deinit { sqlite3_close(db) }

    public func exec(_ sql: String) throws {
        try queue.sync {
            var err: UnsafeMutablePointer<CChar>?
            if sqlite3_exec(db, sql, nil, nil, &err) != SQLITE_OK {
                let message = err.map { String(cString: $0) } ?? "?"
                sqlite3_free(err)
                throw ServiceError(500, "database", message)
            }
        }
    }

    /// Runs a statement with bound values; returns the rows as dictionaries.
    @discardableResult
    public func query(_ sql: String, _ args: [Any?] = []) throws -> [[String: Any]] {
        try queue.sync {
            var stmt: OpaquePointer?
            guard sqlite3_prepare_v2(db, sql, -1, &stmt, nil) == SQLITE_OK else {
                throw ServiceError(500, "database", String(cString: sqlite3_errmsg(db)))
            }
            defer { sqlite3_finalize(stmt) }
            for (i, arg) in args.enumerated() {
                let index = Int32(i + 1)
                switch arg {
                case nil: sqlite3_bind_null(stmt, index)
                case let v as Int: sqlite3_bind_int64(stmt, index, Int64(v))
                case let v as Int64: sqlite3_bind_int64(stmt, index, v)
                case let v as Bool: sqlite3_bind_int64(stmt, index, v ? 1 : 0)
                case let v as Double: sqlite3_bind_double(stmt, index, v)
                case let v as String: sqlite3_bind_text(stmt, index, v, -1, SQLITE_TRANSIENT)
                case let v as Data:
                    _ = v.withUnsafeBytes { sqlite3_bind_blob(stmt, index, $0.baseAddress, Int32(v.count), SQLITE_TRANSIENT) }
                default: sqlite3_bind_text(stmt, index, "\(arg!)", -1, SQLITE_TRANSIENT)
                }
            }
            var rows: [[String: Any]] = []
            while true {
                let rc = sqlite3_step(stmt)
                if rc == SQLITE_DONE { break }
                guard rc == SQLITE_ROW else { throw ServiceError(500, "database", String(cString: sqlite3_errmsg(db))) }
                var row: [String: Any] = [:]
                for c in 0..<sqlite3_column_count(stmt) {
                    let name = String(cString: sqlite3_column_name(stmt, c))
                    switch sqlite3_column_type(stmt, c) {
                    case SQLITE_INTEGER: row[name] = Int(sqlite3_column_int64(stmt, c))
                    case SQLITE_FLOAT: row[name] = sqlite3_column_double(stmt, c)
                    case SQLITE_TEXT: row[name] = String(cString: sqlite3_column_text(stmt, c))
                    case SQLITE_BLOB:
                        let n = Int(sqlite3_column_bytes(stmt, c))
                        row[name] = n > 0 ? Data(bytes: sqlite3_column_blob(stmt, c), count: n) : Data()
                    default: break
                    }
                }
                rows.append(row)
            }
            return rows
        }
    }

    public var lastInsertID: Int { queue.sync { Int(sqlite3_last_insert_rowid(db)) } }

    // Settings: one JSON value per key.
    public func setting(_ key: String) -> Any? {
        guard let row = try? query("SELECT value FROM settings WHERE key = ?", [key]).first,
              let text = row["value"] as? String else { return nil }
        return JSON.parse(Data(text.utf8))
    }

    public func setSetting(_ key: String, _ value: Any) {
        _ = try? query("INSERT INTO settings(key, value) VALUES(?, ?) ON CONFLICT(key) DO UPDATE SET value = excluded.value",
                       [key, JSON.string(value)])
    }
}

/// Secrets (card keys, provider keys).
///
/// A build with a real signature keeps them in the login keychain, under one
/// service name. An ad hoc signed build (a development build) cannot: its
/// identity changes with every build, so keychain items made by one build
/// are locked to the next. Such builds keep secrets in an owner-only file in
/// Application Support, and the first properly signed build moves them into
/// the keychain (migrateFileToKeychain).
public enum Secrets {
    /// The keychain service of the items: cn.org.agentnetwork.anetlocal
    /// (ANETLOCAL_KEYCHAIN_SERVICE: another one, for isolated test runs).
    static let service = ProcessInfo.processInfo.environment["ANETLOCAL_KEYCHAIN_SERVICE"] ?? "cn.org.agentnetwork.anetlocal"
    private static let fileLock = NSLock()

    /// The file store: ANETLOCAL_SECRETS_FILE, else secrets.json in Application Support.
    static var file: URL {
        ProcessInfo.processInfo.environment["ANETLOCAL_SECRETS_FILE"].map { URL(fileURLWithPath: $0) }
            ?? Paths.support.appendingPathComponent("secrets.json")
    }

    /// Whether this process keeps secrets in the keychain.
    public static let useKeychain: Bool = {
        if ProcessInfo.processInfo.environment["ANETLOCAL_SECRETS_FILE"] != nil { return false }
        return CodeSignature.current == .team
    }()

    /// The last keychain operation that failed (status, operation), until one succeeds.
    private static var lastFailure: (OSStatus, String)?
    private static let stateLock = NSLock()

    private static func note(_ status: OSStatus, _ operation: String) {
        stateLock.lock(); defer { stateLock.unlock() }
        if status == errSecSuccess {
            lastFailure = nil
        } else if lastFailure?.0 != status {
            lastFailure = (status, operation)
            Log.info("keychain: \(operation) failed (\(status))")
        }
    }

    /// Whether the keychain works for this process: "ok"; "locked" when
    /// macOS refused an operation for lack of a user session (a process
    /// started over SSH instead of in the GUI session); "error <status>";
    /// "not used" with the file store. It reports what the operations so far
    /// met, so reading it never asks the user and changes nothing.
    public static var keychainState: String {
        guard useKeychain else { return "not used" }
        stateLock.lock(); defer { stateLock.unlock() }
        guard let (status, _) = lastFailure else { return "ok" }
        return status == errSecInteractionNotAllowed ? "locked" : "error \(status)"
    }

    /// Secrets still in the owner-only file (with the keychain: waiting to be moved into it).
    public static var fileItemCount: Int {
        fileLock.lock(); defer { fileLock.unlock() }
        return readFile().count
    }

    public static var backend: String { useKeychain ? "keychain" : "file" }

    private static func readFile() -> JSONObject {
        JSON.object((try? Data(contentsOf: file)) ?? Data()) ?? [:]
    }

    private static func writeFile(_ all: JSONObject) {
        if all.isEmpty { try? FileManager.default.removeItem(at: file); return }
        FileManager.default.createFile(atPath: file.path, contents: JSON.data(all), attributes: [.posixPermissions: 0o600])
        chmod(file.path, 0o600)
    }

    public static func get(_ account: String) -> String? {
        if useKeychain, let v = keychainGet(account) { return v }
        fileLock.lock(); defer { fileLock.unlock() }
        return readFile().str(account)
    }

    @discardableResult
    public static func set(_ account: String, _ value: String?) -> Bool {
        if useKeychain {
            let ok = keychainSet(account, value)
            if ok {
                fileLock.lock()
                var all = readFile()
                if all.removeValue(forKey: account) != nil { writeFile(all) }
                fileLock.unlock()
                return true
            }
            Log.info("keychain: cannot store \(account); keeping it in the owner-only file")
        }
        fileLock.lock(); defer { fileLock.unlock() }
        var all = readFile()
        if let value, !value.isEmpty { all[account] = value } else { all.removeValue(forKey: account) }
        writeFile(all)
        return true
    }

    public static func has(_ account: String) -> Bool { get(account) != nil }

    /// Moves secrets kept in the file into the keychain (signed builds).
    public static func migrateFileToKeychain() {
        guard useKeychain else { return }
        fileLock.lock(); defer { fileLock.unlock() }
        var all = readFile()
        guard !all.isEmpty else { return }
        var moved = 0
        for (account, value) in all {
            if let v = value as? String, keychainSet(account, v) {
                all.removeValue(forKey: account)
                moved += 1
            }
        }
        writeFile(all)
        Log.info("secrets: moved \(moved) item(s) into the keychain\(all.isEmpty ? "" : "; \(all.count) left in the file")")
    }

    private static func keychainGet(_ account: String) -> String? {
        let query: [String: Any] = [kSecClass as String: kSecClassGenericPassword, kSecAttrService as String: service,
                                    kSecAttrAccount as String: account, kSecReturnData as String: true,
                                    kSecMatchLimit as String: kSecMatchLimitOne]
        var item: CFTypeRef?
        let status = SecItemCopyMatching(query as CFDictionary, &item)
        if status != errSecItemNotFound { note(status, "read") }
        guard status == errSecSuccess, let data = item as? Data else { return nil }
        return String(data: data, encoding: .utf8)
    }

    private static func keychainSet(_ account: String, _ value: String?) -> Bool {
        let base: [String: Any] = [kSecClass as String: kSecClassGenericPassword, kSecAttrService as String: service,
                                   kSecAttrAccount as String: account]
        SecItemDelete(base as CFDictionary)
        guard let value, !value.isEmpty else { return true }
        var add = base
        add[kSecValueData as String] = Data(value.utf8)
        add[kSecAttrAccessible as String] = kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly
        add[kSecAttrLabel as String] = "ANet Local: \(account)"
        let status = SecItemAdd(add as CFDictionary, nil)
        note(status, "write")
        return status == errSecSuccess
    }
}

/// How this process is signed: "team" (a Developer ID or Apple Development
/// identity), "adhoc", or "unsigned".
public enum CodeSignature: String {
    case team, adhoc, unsigned

    public static let current: CodeSignature = {
        var code: SecCode?
        var staticCode: SecStaticCode?
        var info: CFDictionary?
        guard SecCodeCopySelf([], &code) == errSecSuccess, let code,
              SecCodeCopyStaticCode(code, [], &staticCode) == errSecSuccess, let staticCode,
              SecCodeCopySigningInformation(staticCode, SecCSFlags(rawValue: kSecCSSigningInformation), &info) == errSecSuccess,
              let dict = info as? [String: Any] else { return .unsigned }
        let flags = (dict[kSecCodeInfoFlags as String] as? NSNumber)?.uint32Value ?? 0
        if flags & 0x0002 != 0 { return .adhoc }   // kSecCodeSignatureAdhoc
        return dict[kSecCodeInfoTeamIdentifier as String] != nil ? .team : (dict[kSecCodeInfoIdentifier as String] != nil ? .adhoc : .unsigned)
    }()
}
