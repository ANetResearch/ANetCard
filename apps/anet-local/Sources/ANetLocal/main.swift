import ANetLocalCore
import AppKit
import ServiceManagement
import UniformTypeIdentifiers
import WebKit

/// ANet Local: the menu-bar application, or (with --background) the
/// background core of ANet One. In the menu bar the status item opens a
/// small panel and the settings window holds the rest; both are the same web
/// UI, served from the app bundle (anetlocal://app/) and talking to the
/// engine through a script message handler (window.webkit.messageHandlers.anet).
/// In the background there is no status item, no window, no Dock icon and no
/// alert: ANet One shows everything through the API socket.
final class AppDelegate: NSObject, NSApplicationDelegate, NSPopoverDelegate, NSWindowDelegate {
    let mode: RunMode
    let lock: InstanceLock
    var core: CoreProcess!
    var engine: Engine { core.engine }
    var api: API { core.api }
    var statusItem: NSStatusItem?
    var popover: NSPopover?
    var popoverView: WebPanel?
    var settingsWindow: NSWindow?
    var settingsView: WebPanel?
    private var lastPairingSessions = Set<String>()
    private var changeScheduled = false

    init(mode: RunMode, lock: InstanceLock) {
        self.mode = mode
        self.lock = lock
    }

    var background: Bool { mode == .background }

    func applicationDidFinishLaunching(_ notification: Notification) {
        NSApp.setActivationPolicy(background ? .prohibited : .accessory)
        let engine: Engine
        do {
            engine = try Engine()
        } catch {
            Log.info("cannot start: \(error)")
            lock.release()
            Log.flush()
            if !background {
                let alert = NSAlert()
                alert.messageText = "ANet Local 无法启动"
                alert.informativeText = "\(error)"
                alert.runModal()
            }
            exit(1)
        }
        core = CoreProcess(lock: lock, engine: engine, mode: mode)
        engine.appActions = background ? backgroundActions() : menuBarActions()
        core.onTerminationSignals { sig in
            Log.info("signal \(sig)")
            NSApp.terminate(nil)
        }
        // ANet One, scripts and operators drive the API over a Unix socket
        // that only this user can open. The background core always opens it;
        // the menu-bar application unless the setting is off
        // (ANETLOCAL_API_SOCKET turns it on in any case).
        core.setAPISocket(background || ProcessInfo.processInfo.environment["ANETLOCAL_API_SOCKET"] != nil
                          || engine.store.setting("app.apiSocket") as? Bool ?? true)

        if !background {
            engine.onChange = { [weak self] in self?.engineChanged() }
            let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
            if let button = item.button {
                button.image = StatusIcon.image()
                button.image?.accessibilityDescription = "ANet Local"
                button.action = #selector(togglePopover(_:))
                button.target = self
                button.sendAction(on: [.leftMouseUp, .rightMouseUp])
            }
            statusItem = item
            let view = WebPanel(api: api, route: "/panel", size: NSSize(width: 380, height: 580))
            let pop = NSPopover()
            pop.contentViewController = view
            pop.behavior = .transient
            pop.animates = false   // the page runs its own open transition
            pop.delegate = self
            pop.contentSize = NSSize(width: 380, height: 580)
            popoverView = view
            popover = pop
        }

        Log.info("mode: \(mode.rawValue); pid \(getpid()); \(Bundle.main.bundlePath)")
        engine.start()
        if !background, engine.store.setting("app.firstRun") == nil {
            engine.store.setSetting("app.firstRun", Date().timeIntervalSince1970)
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.6) { self.openSettings(page: "overview") }
        }
    }

    func applicationWillTerminate(_ notification: Notification) {
        core?.shutdown(reason: "terminate")
        if core == nil { lock.release() }
    }

    // MARK: actions

    /// The login item as SMAppService reports it for this bundle.
    func loginItemState() -> JSONObject {
        let status = SMAppService.mainApp.status
        let word: String
        switch status {
        case .enabled: word = "enabled"
        case .requiresApproval: word = "requiresApproval"
        case .notRegistered: word = "notRegistered"
        case .notFound: word = "notFound"
        @unknown default: word = "unknown"
        }
        return ["enabled": status == .enabled, "status": word, "canEnable": !background, "mode": mode.rawValue]
    }

    /// Registers or removes the login item. The background core only removes
    /// one (left by a standalone installation): ANet One starts it at login.
    func setLoginItem(_ args: JSONObject) throws -> JSONObject {
        guard let enabled = args.bool("enabled") else { throw ServiceError(400, "enabled_required") }
        if enabled && background {
            throw ServiceError(409, "login_item_managed_by_host", "the background core is started at login by ANet One")
        }
        do {
            if enabled { try SMAppService.mainApp.register() } else if SMAppService.mainApp.status != .notRegistered {
                try SMAppService.mainApp.unregister()
            }
        } catch {
            throw ServiceError(500, "login_item_failed", "\(error)")
        }
        return loginItemState()
    }

    /// Actions of the background core: quit and the login item; nothing that
    /// opens a window, shows a panel or uses the pasteboard.
    func backgroundActions() -> [String: (JSONObject) throws -> JSONObject] {
        [
            "quit": core.quitAction { NSApp.terminate(nil) },
            "login-item": { [weak self] args in
                guard let self else { throw ServiceError(500, "gone") }
                return try self.setLoginItem(args)
            },
            "login-item-state": { [weak self] _ in
                guard let self else { throw ServiceError(500, "gone") }
                return self.loginItemState()
            },
        ]
    }

    func menuBarActions() -> [String: (JSONObject) throws -> JSONObject] {
        var actions = backgroundActions()
        actions.merge([
            "open-settings": { [weak self] args in
                DispatchQueue.main.async { self?.openSettings(page: args.str("page")) }
                return ["ok": true]
            },
            "close-panel": { [weak self] _ in
                DispatchQueue.main.async { self?.popover?.performClose(nil) }
                return ["ok": true]
            },
            "reveal": { args in
                let path = args.str("path") ?? Paths.support.path
                DispatchQueue.main.async { NSWorkspace.shared.selectFile(path, inFileViewerRootedAtPath: "") }
                return ["ok": true]
            },
            "open-url": { args in
                guard let s = args.str("url"), let url = URL(string: s), ["https", "http"].contains(url.scheme ?? "") else {
                    throw ServiceError(400, "bad_url")
                }
                DispatchQueue.main.async { NSWorkspace.shared.open(url) }
                return ["ok": true]
            },
            // Opens one of a fixed set of System Settings panes.
            "open-system-settings": { args in
                let panes = [
                    "localNetwork": "x-apple.systempreferences:com.apple.preference.security?Privacy_LocalNetwork",
                    "loginItems": "x-apple.systempreferences:com.apple.LoginItems-Settings.extension",
                ]
                guard let s = panes[args.str("pane") ?? ""], let url = URL(string: s) else { throw ServiceError(400, "bad_pane") }
                DispatchQueue.main.async { NSWorkspace.shared.open(url) }
                return ["ok": true]
            },
            "copy": { args in
                let text = args.str("text") ?? ""
                DispatchQueue.main.async {
                    NSPasteboard.general.clearContents()
                    NSPasteboard.general.setString(text, forType: .string)
                }
                return ["ok": true]
            },
            // Turns the API socket on or off when the setting changes.
            "api-socket": { [weak self] args in
                guard let self else { throw ServiceError(500, "gone") }
                self.core.setAPISocket(args.bool("enabled") ?? true)
                return ["enabled": self.core.apiSocketOn]
            },
            // Reports the settings window's title band: the window buttons and
            // what a click at sample points would reach (for checks; read only).
            "window-geometry": { [weak self] _ in
                guard let self else { throw ServiceError(500, "gone") }
                var result: JSONObject = [:]
                let measure = {
                    if self.settingsWindow == nil { self.openSettings(page: nil) }
                    guard let window = self.settingsWindow, let frame = window.contentView?.superview else { return }
                    let h = frame.bounds.height
                    let rect = { (r: NSRect) -> [String: Int] in
                        ["x": Int(r.minX), "y": Int(h - r.maxY), "w": Int(r.width), "h": Int(r.height)]
                    }
                    var buttons: JSONObject = [:]
                    for (name, kind) in [("close", NSWindow.ButtonType.closeButton), ("minimize", .miniaturizeButton), ("zoom", .zoomButton)] {
                        if let b = window.standardWindowButton(kind) { buttons[name] = rect(b.convert(b.bounds, to: nil)) }
                    }
                    let w = frame.bounds.width
                    let samples: [(String, CGFloat, CGFloat)] = [
                        ("close button", 20, -1), ("band, left", 140, 10), ("band, middle", w / 2, 26),
                        ("band, right", w - 40, 44), ("below the band", w / 2, 70), ("bottom edge", w / 2, h - 8),
                    ]
                    var hits: [JSONObject] = []
                    for (name, x, y) in samples {
                        var p = NSPoint(x: x, y: h - y)
                        if y < 0, let b = buttons["close"] as? [String: Int] {
                            p = NSPoint(x: CGFloat(b["x"]! + b["w"]! / 2), y: h - CGFloat(b["y"]! + b["h"]! / 2))
                        }
                        let v = frame.hitTest(p)
                        hits.append(["at": name, "x": Int(p.x), "yFromTop": Int(h - p.y),
                                     "view": v.map { String(describing: type(of: $0)) } ?? "nil",
                                     "movesWindow": v?.mouseDownCanMoveWindow ?? false])
                    }
                    let band = (self.settingsWindow?.contentViewController as? TitleBarHost)?.band ?? 0
                    result = ["window": rect(window.frame.offsetBy(dx: -window.frame.minX, dy: -window.frame.minY)),
                              "contentLayout": rect(window.contentLayoutRect), "band": Int(band),
                              "buttons": buttons, "hits": hits, "visible": window.isVisible]
                }
                if Thread.isMainThread { measure() } else { DispatchQueue.main.sync(execute: measure) }
                return result
            },
            // Writes a PNG of the panel or the settings window (for checks).
            "snapshot": { [weak self] args in
                guard let self else { throw ServiceError(500, "gone") }
                let path = args.str("path") ?? Paths.run.appendingPathComponent("snapshot.png").path
                let surface = args.str("surface") ?? "panel"
                let done = DispatchSemaphore(value: 0)
                var result: JSONObject = [:]
                DispatchQueue.main.async {
                    let panel: WebPanel?
                    if surface == "settings" {
                        self.openSettings(page: args.str("page"))
                        panel = self.settingsView
                    } else {
                        self.showPopover()
                        panel = self.popoverView
                    }
                    // Entrance animations do not run in a window nobody looks at
                    // (screen locked, display asleep): show end states instead.
                    panel?.web?.evaluateJavaScript("window.__anetMotion && window.__anetMotion('off')")
                    DispatchQueue.main.asyncAfter(deadline: .now() + (args.double("delay") ?? 1.2)) {
                        guard let web = panel?.web else { done.signal(); return }
                        web.takeSnapshot(with: nil) { image, error in
                            web.evaluateJavaScript("window.__anetMotion && window.__anetMotion(null)")
                            if let image, let tiff = image.tiffRepresentation, let rep = NSBitmapImageRep(data: tiff),
                               let png = rep.representation(using: .png, properties: [:]) {
                                try? png.write(to: URL(fileURLWithPath: path))
                                result = ["path": path, "width": rep.pixelsWide, "height": rep.pixelsHigh]
                            } else {
                                result = ["error": "\(error.map { "\($0)" } ?? "no image")"]
                            }
                            done.signal()
                        }
                    }
                }
                _ = done.wait(timeout: .now() + 15)
                return result
            },
        ]) { _, new in new }
        return actions
    }

    func showPopover() {
        guard let popover, !popover.isShown, let button = statusItem?.button else { return }
        popover.show(relativeTo: button.bounds, of: button, preferredEdge: .minY)
        popoverView?.visible(true)
    }

    @objc func togglePopover(_ sender: Any?) {
        guard let statusItem, let popover else { return }
        if NSApp.currentEvent?.type == .rightMouseUp {
            let menu = NSMenu()
            menu.addItem(withTitle: "设置…", action: #selector(openSettingsMenu), keyEquivalent: ",").target = self
            menu.addItem(.separator())
            menu.addItem(withTitle: "退出 ANet Local", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
            statusItem.menu = menu
            statusItem.button?.performClick(nil)
            statusItem.menu = nil
            return
        }
        if popover.isShown {
            popover.performClose(sender)
        } else {
            showPopover()
            popover.contentViewController?.view.window?.makeKey()
        }
    }

    @objc func openSettingsMenu() { openSettings(page: nil) }

    func popoverDidClose(_ notification: Notification) { popoverView?.visible(false) }

    func openSettings(page: String?) {
        guard !background else { return }
        popover?.performClose(nil)
        if settingsWindow == nil {
            let size = NSSize(width: 960, height: 660)
            let window = NSWindow(contentRect: NSRect(origin: .zero, size: size),
                                  styleMask: [.titled, .closable, .miniaturizable, .resizable, .fullSizeContentView],
                                  backing: .buffered, defer: false)
            window.title = "ANet Local"
            window.titleVisibility = .hidden
            window.titlebarAppearsTransparent = true
            window.titlebarSeparatorStyle = .none
            // An empty unified toolbar makes the title bar a 52 pt band with
            // the window buttons centred in it, as in System Settings. The page
            // draws its top bar in that band; TitleBar (below) keeps the band
            // a native drag region over the web view.
            let toolbar = NSToolbar(identifier: "ANetLocalSettings")
            toolbar.displayMode = .iconOnly
            toolbar.allowsUserCustomization = false
            window.toolbar = toolbar
            window.toolbarStyle = .unified
            window.collectionBehavior.insert(.fullScreenNone)   // the green button zooms
            let band = max(28, (window.frame.height - window.contentLayoutRect.height).rounded())
            let view = WebPanel(api: api, route: "/settings", size: size, titleBar: band)
            window.contentViewController = TitleBarHost(content: view, band: band, size: size)
            window.minSize = NSSize(width: 820, height: 560)
            window.isReleasedWhenClosed = false
            window.setFrameAutosaveName("ANetLocalSettings")
            if window.frame.origin == .zero { window.center() }
            window.delegate = self
            settingsWindow = window
            settingsView = view
        }
        if let page { settingsView?.navigate(page: page) }
        NSApp.setActivationPolicy(.regular)
        settingsWindow?.makeKeyAndOrderFront(nil)
        NSApp.activate(ignoringOtherApps: true)
        settingsView?.visible(true)
    }

    func windowWillClose(_ notification: Notification) {
        settingsView?.visible(false)
        NSApp.setActivationPolicy(.accessory)
    }

    /// Something the UI shows changed: tell the visible pages (at most
    /// four times a second), and bring a card that asks to pair to the front.
    func engineChanged() {
        DispatchQueue.main.async { [self] in
            let sessions = (engine.pairing.state()["sessions"] as? [JSONObject] ?? [])
                .filter { !($0.bool("done") ?? false) && !($0.bool("rejected") ?? false) }
                .compactMap { $0.str("id") }
            let fresh = Set(sessions).subtracting(lastPairingSessions)
            lastPairingSessions = Set(sessions)
            if !fresh.isEmpty && !(settingsWindow?.isVisible ?? false) { showPopover() }
            guard !changeScheduled else { return }
            changeScheduled = true
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.25) { [self] in
                changeScheduled = false
                popoverView?.notifyChanged()
                settingsView?.notifyChanged()
            }
        }
    }
}

/// One web page of the UI.
final class WebPanel: NSViewController, WKScriptMessageHandlerWithReply, WKNavigationDelegate {
    let api: API
    let route: String
    let size: NSSize
    /// Height of the window's title bar band the page lays its top bar into
    /// (0: no title bar, as in the menu-bar panel).
    let titleBar: CGFloat
    var web: WKWebView!

    init(api: API, route: String, size: NSSize, titleBar: CGFloat = 0) {
        self.api = api
        self.route = route
        self.size = size
        self.titleBar = titleBar
        super.init(nibName: nil, bundle: nil)
    }

    required init?(coder: NSCoder) { fatalError() }

    override func loadView() {
        let config = WKWebViewConfiguration()
        config.setURLSchemeHandler(AssetScheme(), forURLScheme: "anetlocal")
        let controller = WKUserContentController()
        controller.addScriptMessageHandler(self, contentWorld: .page, name: "anet")
        controller.addUserScript(WKUserScript(source: "window.__ANET_LOCAL__ = { route: '\(route)', native: true, titleBar: \(Int(titleBar)) };",
                                              injectionTime: .atDocumentStart, forMainFrameOnly: true))
        config.userContentController = controller
        config.preferences.isElementFullscreenEnabled = false
        // Archived voice messages play when the user presses play; the audio
        // is fetched first, which WebKit would otherwise treat as autoplay.
        config.mediaTypesRequiringUserActionForPlayback = []
        web = WKWebView(frame: NSRect(origin: .zero, size: size), configuration: config)
        web.navigationDelegate = self
        web.setValue(false, forKey: "drawsBackground")
        web.allowsMagnification = false
        #if DEBUG
        if #available(macOS 13.3, *) { web.isInspectable = true }
        #endif
        if #available(macOS 13.3, *), ProcessInfo.processInfo.environment["ANETLOCAL_INSPECT"] != nil { web.isInspectable = true }
        view = web
        let start: URL
        if let dev = ProcessInfo.processInfo.environment["ANETLOCAL_UI_DEV"], let u = URL(string: dev + "#" + route) {
            start = u
        } else {
            start = URL(string: "anetlocal://app/index.html#\(route)")!
        }
        web.load(URLRequest(url: start))
    }

    private var loaded = false
    private var pendingPage: String?

    /// Shows a settings page ("cards", or a page and tab: "comms.tasks"); a
    /// request made while the document is still loading is applied once it
    /// has loaded (the page keeps one that comes before its settings view
    /// mounts).
    func navigate(page: String) {
        let safe = page.filter { $0.isASCII && ($0.isLetter || $0.isNumber || $0 == "-" || $0 == ".") }
        guard loaded else { pendingPage = safe; return }
        web?.evaluateJavaScript("window.__anetNavigate && window.__anetNavigate('\(safe)')")
    }

    func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) {
        loaded = true
        Log.info("ui: \(route) loaded\(pendingPage.map { ", showing \($0)" } ?? "")")
        if let page = pendingPage {
            pendingPage = nil
            navigate(page: page)
        }
    }

    func visible(_ on: Bool) {
        web?.evaluateJavaScript("window.__anetVisible && window.__anetVisible(\(on))")
    }

    func notifyChanged() {
        web?.evaluateJavaScript("window.__anetChanged && window.__anetChanged()")
    }

    /// window.webkit.messageHandlers.anet.postMessage({method, path, body})
    /// resolves to {status, body} with body as JSON text.
    func userContentController(_ userContentController: WKUserContentController, didReceive message: WKScriptMessage,
                               replyHandler: @escaping (Any?, String?) -> Void) {
        guard let msg = message.body as? [String: Any], let path = msg["path"] as? String else {
            replyHandler(nil, "bad message")
            return
        }
        let method = (msg["method"] as? String ?? "GET").uppercased()
        var body = Data()
        if let b = msg["body"] as? String { body = Data(b.utf8) }
        var query: [String: String] = [:]
        var clean = path
        if let q = path.firstIndex(of: "?") {
            clean = String(path[..<q])
            for pair in path[path.index(after: q)...].split(separator: "&") {
                let kv = pair.split(separator: "=", maxSplits: 1).map { String($0).removingPercentEncoding ?? String($0) }
                query[kv[0]] = kv.count > 1 ? kv[1] : ""
            }
        }
        DispatchQueue.global(qos: .userInitiated).async { [api] in
            let (status, value) = api.handle(method: method, path: clean, query: query, body: body)
            let text = JSON.string(value)
            DispatchQueue.main.async { replyHandler(["status": status, "body": text], nil) }
        }
    }

    /// Links to the web open in the browser; the page itself stays in the app.
    func webView(_ webView: WKWebView, decidePolicyFor action: WKNavigationAction,
                 decisionHandler: @escaping (WKNavigationActionPolicy) -> Void) {
        if let url = action.request.url, ["http", "https"].contains(url.scheme ?? ""),
           ProcessInfo.processInfo.environment["ANETLOCAL_UI_DEV"] == nil {
            NSWorkspace.shared.open(url)
            decisionHandler(.cancel)
            return
        }
        decisionHandler(.allow)
    }
}

/// The settings window's content: the web page fills the window (it runs
/// under the transparent title bar), and a native TitleBar view lies over the
/// top band of the page.
///
/// Why the band needs a native view: with a full-size content view and a
/// transparent title bar, AppKit hands a click in the title bar to the content
/// view under it when that view does not report mouseDownCanMoveWindow, and
/// WKWebView reports false. Without a view of our own on top, a click there
/// reaches the page and the window never moves. The views are laid out with
/// constraints because WKWebView is flipped: a frame computed in its
/// coordinates (as the earlier DragStrip was) lands at the bottom of the window.
final class TitleBarHost: NSViewController {
    let content: NSViewController
    let band: CGFloat
    let size: NSSize
    private(set) var bar: TitleBar!

    init(content: NSViewController, band: CGFloat, size: NSSize) {
        self.content = content
        self.band = band
        self.size = size
        super.init(nibName: nil, bundle: nil)
    }

    required init?(coder: NSCoder) { fatalError() }

    override func loadView() {
        let root = NSView(frame: NSRect(origin: .zero, size: size))
        addChild(content)
        let page = content.view
        page.translatesAutoresizingMaskIntoConstraints = false
        root.addSubview(page)
        let bar = TitleBar()
        bar.translatesAutoresizingMaskIntoConstraints = false
        root.addSubview(bar, positioned: .above, relativeTo: page)
        NSLayoutConstraint.activate([
            page.topAnchor.constraint(equalTo: root.topAnchor),
            page.bottomAnchor.constraint(equalTo: root.bottomAnchor),
            page.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            page.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            bar.topAnchor.constraint(equalTo: root.topAnchor),
            bar.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            bar.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            bar.heightAnchor.constraint(equalToConstant: band),
        ])
        self.bar = bar
        view = root
    }
}

/// The top band of the settings window: moves the window like a title bar.
/// It is transparent (the page draws the bar underneath) and takes every
/// mouse event in the band except over the window buttons.
final class TitleBar: NSView {
    override var mouseDownCanMoveWindow: Bool { true }
    /// A click on an inactive window's title bar moves it at once.
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    override func mouseDown(with event: NSEvent) {
        guard let window else { return }
        if event.clickCount == 2 {
            Self.doubleClick(window)
        } else {
            window.performDrag(with: event)
        }
    }

    /// The double-click action chosen in System Settings > Desktop & Dock.
    static func doubleClick(_ window: NSWindow) {
        let defaults = UserDefaults.standard
        let action = defaults.string(forKey: "AppleActionOnDoubleClick")
            ?? (defaults.bool(forKey: "AppleMiniaturizeOnDoubleClick") ? "Minimize" : "Maximize")
        switch action {
        case "Minimize": window.performMiniaturize(nil)
        case "None": break
        default: window.performZoom(nil)
        }
    }

    override func hitTest(_ point: NSPoint) -> NSView? {
        guard let window, let superview, frame.contains(point) else { return super.hitTest(point) }
        let local = convert(point, from: superview)
        for kind in [NSWindow.ButtonType.closeButton, .miniaturizeButton, .zoomButton] {
            if let b = window.standardWindowButton(kind), b.convert(b.bounds, to: self).insetBy(dx: -3, dy: -3).contains(local) {
                return nil
            }
        }
        return self
    }

    override func draw(_ dirtyRect: NSRect) {}
}

/// Serves the UI files from the app bundle (Resources/ui).
final class AssetScheme: NSObject, WKURLSchemeHandler {
    let root: URL = Bundle.main.resourceURL!.appendingPathComponent("ui", isDirectory: true)

    func webView(_ webView: WKWebView, start task: WKURLSchemeTask) {
        guard let url = task.request.url, url.host == "app" else {
            task.didFailWithError(URLError(.badURL))
            return
        }
        var path = url.path
        if path.isEmpty || path == "/" { path = "/index.html" }
        let file = root.appendingPathComponent(String(path.dropFirst())).standardizedFileURL
        guard file.path.hasPrefix(root.standardizedFileURL.path), let data = try? Data(contentsOf: file) else {
            let response = HTTPURLResponse(url: url, statusCode: 404, httpVersion: "HTTP/1.1", headerFields: [:])!
            task.didReceive(response)
            task.didReceive(Data())
            task.didFinish()
            return
        }
        let type = UTType(filenameExtension: file.pathExtension)?.preferredMIMEType ?? "application/octet-stream"
        let response = HTTPURLResponse(url: url, statusCode: 200, httpVersion: "HTTP/1.1",
                                       headerFields: ["Content-Type": type, "Content-Length": String(data.count),
                                                      "Cache-Control": "no-cache"])!
        task.didReceive(response)
        task.didReceive(data)
        task.didFinish()
    }

    func webView(_ webView: WKWebView, stop task: WKURLSchemeTask) {}
}

/// The status item image: the ANet smiley as a template image, from the
/// bundle (StatusIcon.svg, read natively from macOS 14), else drawn.
enum StatusIcon {
    static func image() -> NSImage {
        for name in ["StatusIcon.svg", "StatusIcon.pdf", "StatusIcon.png"] {
            if let url = Bundle.main.resourceURL?.appendingPathComponent(name), let img = NSImage(contentsOf: url) {
                img.size = NSSize(width: 18, height: 18)
                img.isTemplate = true
                return img
            }
        }
        let img = NSImage(size: NSSize(width: 18, height: 18), flipped: false) { rect in
            NSColor.black.setStroke()
            NSColor.black.setFill()
            let face = NSBezierPath(roundedRect: rect.insetBy(dx: 1.5, dy: 1.5), xRadius: 4.5, yRadius: 4.5)
            face.lineWidth = 1.6
            face.stroke()
            NSBezierPath(ovalIn: NSRect(x: 5.2, y: 9.6, width: 2.2, height: 2.6)).fill()
            NSBezierPath(ovalIn: NSRect(x: 10.6, y: 9.6, width: 2.2, height: 2.6)).fill()
            let smile = NSBezierPath()
            smile.move(to: NSPoint(x: 5.6, y: 6.6))
            smile.curve(to: NSPoint(x: 12.4, y: 6.6), controlPoint1: NSPoint(x: 7.2, y: 4.4), controlPoint2: NSPoint(x: 10.8, y: 4.4))
            smile.lineWidth = 1.5
            smile.lineCapStyle = .round
            smile.stroke()
            return true
        }
        img.isTemplate = true
        return img
    }
}

// The command line is handled before anything else: --version and --help
// print and exit, and a start that finds a running instance exits with
// status 0 before it touches a socket, the gateway port or the store.
let options = LaunchOptions.parse(Array(CommandLine.arguments.dropFirst()))
switch options.command {
case .version:
    print(LaunchOptions.versionText())
    exit(0)
case .help:
    print(LaunchOptions.versionText())
    print(LaunchOptions.helpText, terminator: "")
    exit(0)
case .run:
    break
}

let lock: InstanceLock
switch InstanceLock.claim(mode: options.mode) {
case .running(let other):
    let line = "ANet Local \(Engine.version) (\(options.mode.rawValue), pid \(getpid())): another instance is running (\(other.summary)); exiting without changes"
    Log.info(line)
    Log.flush()
    exit(0)
case .acquired(let held):
    lock = held
}

let app = NSApplication.shared
let delegate = AppDelegate(mode: options.mode, lock: lock)
app.delegate = delegate
app.run()
