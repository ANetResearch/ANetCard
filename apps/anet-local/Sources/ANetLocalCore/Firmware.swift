import CryptoKit
import Foundation

/// Firmware updates for paired cards (docs/ota.rst). Cards fetch the manifest
/// at GET /v2/firmware/ota.json and the image it names at /v2/firmware/<file>,
/// signed like every gateway request. The copy lives in
/// Application Support/ANetLocal/firmware and is refreshed from the project's
/// web manifest, which mirrors the GitHub Release of each version. A newer
/// release replaces the local one only after its image has been downloaded
/// and its size and SHA-256 match the manifest; the card verifies the image
/// signature itself before installing it.
public final class FirmwareStore {
    /// The mainland mirror first, GitHub Pages after it (the same release).
    public static let webManifests = [URL(string: "https://agentnetwork.org.cn/card/firmware/ota.json")!,
                                      URL(string: "https://anetresearch.github.io/ANetCard/firmware/ota.json")!]
    static let refreshInterval: TimeInterval = 6 * 3600

    public let dir: URL
    private let queue = DispatchQueue(label: "cn.org.agentnetwork.anetlocal.firmware")
    private var lastRefresh = Date.distantPast
    private var refreshing = false

    public init(dir: URL = Paths.support.appendingPathComponent("firmware", isDirectory: true)) {
        self.dir = dir
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    }

    var manifestURL: URL { dir.appendingPathComponent("ota.json") }

    /// The local manifest, when it is valid and its images are present.
    public func manifest() -> Data? {
        guard let data = try? Data(contentsOf: manifestURL), let m = Self.parse(data),
              m.files.allSatisfy({ FileManager.default.fileExists(atPath: dir.appendingPathComponent($0).path) }) else {
            return nil
        }
        return data
    }

    /// An image the local manifest names; nothing else in the directory is served.
    public func file(_ name: String) -> URL? {
        guard let data = try? Data(contentsOf: manifestURL), let m = Self.parse(data), m.files.contains(name) else { return nil }
        let url = dir.appendingPathComponent(name)
        return FileManager.default.fileExists(atPath: url.path) ? url : nil
    }

    /// Checks the web manifest in the background, at most every few hours.
    public func refreshIfDue(force: Bool = false) {
        queue.async { [self] in
            guard !refreshing, force || Date().timeIntervalSince(lastRefresh) > Self.refreshInterval else { return }
            refreshing = true
            lastRefresh = Date()
            defer { refreshing = false }
            do {
                try refresh()
            } catch {
                Log.info("firmware: refresh failed: \(error)")
            }
        }
    }

    // MARK: - Manifest

    struct Image {
        let version: String
        let file: String
        let size: Int
        let sha256: String
    }

    struct Manifest {
        let app: Image
        let health: Image?
        var files: [String] { [app.file] + (health.map { [$0.file] } ?? []) }
    }

    /// {"app":{"version","file","size","sha256"}, "health":{…}}; file names are
    /// relative ("0.4.0/anet-card-app-0.4.0.bin"), without parent directories.
    static func parse(_ data: Data) -> Manifest? {
        guard let o = JSON.object(data), let appObject = o.obj("app"), let app = image(appObject) else { return nil }
        let health = o.obj("health").flatMap(image)
        return Manifest(app: app, health: health)
    }

    static func image(_ o: JSONObject) -> Image? {
        guard let version = o.str("version"), !version.isEmpty, let file = o.str("file"), let size = o.int("size"),
              size > 0, let sha = o.str("sha256"), sha.count == 64, sha.allSatisfy({ $0.isHexDigit && !$0.isUppercase }),
              !file.isEmpty, !file.hasPrefix("/"), !file.contains(".."), !file.contains(":") else { return nil }
        return Image(version: version, file: file, size: size, sha256: sha)
    }

    /// "0.4.10" > "0.4.9": numeric fields compared in order.
    static func newer(_ a: String, than b: String) -> Bool {
        let x = a.split(separator: ".").map { Int($0) ?? 0 }, y = b.split(separator: ".").map { Int($0) ?? 0 }
        for i in 0..<max(x.count, y.count) {
            let p = i < x.count ? x[i] : 0, q = i < y.count ? y[i] : 0
            if p != q { return p > q }
        }
        return false
    }

    // MARK: - Refresh

    private func refresh() throws {
        var lastError: Error = ServiceError(502, "no_source")
        for manifest in Self.webManifests {
            do {
                try refresh(from: manifest)
                return
            } catch {
                lastError = error
                Log.info("firmware: \(manifest.host ?? "?") failed: \(error)")
            }
        }
        throw lastError
    }

    private func refresh(from manifest: URL) throws {
        let remoteData = try Self.fetch(manifest, max: 64 << 10)
        guard let remote = Self.parse(remoteData) else { throw ServiceError(502, "bad_manifest") }
        if let local = (try? Data(contentsOf: manifestURL)).flatMap(Self.parse), !Self.newer(remote.app.version, than: local.app.version) {
            return
        }
        let base = manifest.deletingLastPathComponent()
        for image in [remote.app] + (remote.health.map { [$0] } ?? []) {
            let target = dir.appendingPathComponent(image.file)
            if let existing = try? Data(contentsOf: target), Self.matches(existing, image) { continue }
            let data = try Self.fetch(base.appendingPathComponent(image.file), max: 8 << 20)
            guard Self.matches(data, image) else { throw ServiceError(502, "image_mismatch", image.file) }
            try FileManager.default.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
            try data.write(to: target, options: .atomic)
        }
        try remoteData.write(to: manifestURL, options: .atomic)
        Log.info("firmware: release \(remote.app.version) ready for cards")
    }

    static func matches(_ data: Data, _ image: Image) -> Bool {
        data.count == image.size && SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined() == image.sha256
    }

    static func fetch(_ url: URL, max: Int) throws -> Data {
        var request = URLRequest(url: url, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: 60)
        request.setValue("ANetLocal", forHTTPHeaderField: "User-Agent")
        let done = DispatchSemaphore(value: 0)
        var result: Result<Data, Error> = .failure(ServiceError(502, "no_answer"))
        URLSession.shared.dataTask(with: request) { data, response, error in
            if let error { result = .failure(error) }
            else if let http = response as? HTTPURLResponse, http.statusCode != 200 {
                result = .failure(ServiceError(502, "http_\(http.statusCode)"))
            } else if let data, data.count <= max {
                result = .success(data)
            } else {
                result = .failure(ServiceError(502, "too_large"))
            }
            done.signal()
        }.resume()
        done.wait()
        return try result.get()
    }
}
