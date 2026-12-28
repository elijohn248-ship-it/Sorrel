import AppKit
import WebKit
import ScreenTime

final class SorrelWebView: WKWebView {
    weak var page: Page?
    private weak var identifiedScreenTimeController: STWebpageController?
    private(set) var screenTimeBundleIdentifier: String?

    /// WebKit creates its own Screen Time controller lazily. Explicitly identify its browser,
    /// rather than relying on inferred identity left over from an editor/helper launch.
    /// Keep WebKit's shield, URL, profile, recording and blocking decisions untouched.
    @discardableResult
    func bindScreenTimeIdentity() -> Bool? {
        let selector = NSSelectorFromString("_screenTimeWebpageController")
        guard responds(to: selector),
              let controller = perform(selector)?.takeUnretainedValue() as? STWebpageController,
              let identifier = Bundle.main.bundleIdentifier else { return nil }
        if identifiedScreenTimeController === controller { return screenTimeBundleIdentifier == identifier }
        identifiedScreenTimeController = controller
        screenTimeBundleIdentifier = nil
        do {
            try controller.setBundleIdentifier(identifier)
            screenTimeBundleIdentifier = identifier
            return true
        } catch {
            // Some systems do not register third-party browsers with Screen Time. Preserve the
            // original controller and its restrictions if macOS refuses the identity assignment.
            return false
        }
    }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        bindScreenTimeIdentity()
    }

    override func didAddSubview(_ subview: NSView) {
        super.didAddSubview(subview)
        // Screen Time configuration arrives asynchronously, sometimes after the last navigation
        // callback. Its native shield is then added here; bind after WebKit finishes installing it.
        DispatchQueue.main.async { [weak self] in self?.bindScreenTimeIdentity() }
    }

    /// Sorrel has tabs, not extra windows, so the page menu should say so.
    override func willOpenMenu(_ menu: NSMenu, with event: NSEvent) {
        let renames = [
            "WKMenuItemIdentifierOpenLinkInNewWindow": "Open Link in New Tab",
            "WKMenuItemIdentifierOpenImageInNewWindow": "Open Image in New Tab",
            "WKMenuItemIdentifierOpenFrameInNewWindow": "Open Frame in New Tab",
            "WKMenuItemIdentifierOpenMediaInNewWindow": "Open Video in New Tab",
        ]
        for item in menu.items {
            if let id = item.identifier?.rawValue, let title = renames[id] { item.title = title }
        }
        super.willOpenMenu(menu, with: event)
        // Test runs (SORREL_CTXDOWNLOADTEST): choose one item of the real menu, then close it.
        if isQuietTest, let pick = Self.testMenuPick {
            Self.testMenuSeen = menu.items.compactMap { $0.identifier?.rawValue }
            DispatchQueue.main.async {
                if let i = menu.items.firstIndex(where: { $0.identifier?.rawValue == pick }) { menu.performActionForItem(at: i) }
                menu.cancelTracking()
            }
        }
    }
    static var testMenuPick: String?
    static var testMenuSeen: [String] = []
}

/// One file being downloaded, or downloaded recently (finished ones from normal windows are remembered
/// across launches in `downloads.json`; private ones never are).
final class DownloadRecord {
    enum State { case running, done, failed }
    let file: URL
    var state: State = .running
    weak var download: WKDownload?
    var observation: NSKeyValueObservation?
    var fraction: Double = 0
    /// Bytes so far, and the expected size (0 = the server didn't say).
    var received: Int64 = 0
    var total: Int64 = 0
    let started: Date
    var finished: Date?
    var isPrivate = false
    /// For private downloads, the window's in-memory store so closing that window drops its rows from memory.
    weak var privateData: WKWebsiteDataStore?
    /// Stopped on purpose (so it reads "Cancelled", not "Didn't finish").
    var cancelled = false
    /// The window showed this download arriving (DownloadFlight), so no toasts are needed for it.
    var shownInWindow = false
    init(file: URL, started: Date = Date()) { self.file = file; self.started = started }

    /// What `downloads.json` keeps: just enough to list the file again.
    struct Saved: Codable { var path: String; var bytes: Int64; var finished: Date }
}

extension Notification.Name {
    static let sorrelDownloads = Notification.Name("sorrelDownloads")
}

// MARK: - Bundled pages

/// Pages bundled with the app (the welcome page) are addressed aureo://<name>. The app was Birch until
/// 2026-12-24, Sorrel until 2026-11-17 and Drift before that, so tabs saved earlier still say birch://, sorrel:// or
/// drift://: they load the same page.
enum BundledPage {
    static let prefix = "aureo://"
    static let oldPrefixes = ["birch://", "sorrel://", "drift://"]
    static func isBundled(_ address: String) -> Bool {
        address.hasPrefix(prefix) || oldPrefixes.contains { address.hasPrefix($0) }
    }
    /// An old-named bundled address under its current name; anything else unchanged.
    static func current(_ address: String) -> String {
        for old in oldPrefixes where address.hasPrefix(old) { return prefix + address.dropFirst(old.count) }
        return address
    }
}

// MARK: - Page (one live web view)

final class Page: NSObject {
    let webView: SorrelWebView
    let profileID: UUID?
    /// Private pages keep nothing: no history, no saved cookies, no icon cache.
    var isPrivate = false
    /// Opened by another page (window.open, a target=_blank link or form, a pop-up the person let through).
    /// Such a tab that only delivers a file is closed afterwards, as Safari does (`closeAfterDownload`).
    var openedByPage = false
    weak var item: Item?
    /// How extensions see this page while it is in a preview or a mini window. A tab's is on its `Item`.
    var extensionTab: ExtensionTab?
    /// Used by mini windows, which show a page that is not a tab yet.
    var onChange: ((Page) -> Void)?
    /// Native playback state, including media whose tab is muted. Keeps background music awake.
    var mediaIsPlaying = false { didSet { if oldValue { lastPlayed = Date() } } }
    /// When something last played here. Between two videos nothing plays for a moment; that is not the moment to sleep.
    private(set) var lastPlayed: Date?
    var favicon: NSImage?
    /// Pop-ups this page asked for and Aureo blocked (no recent click), newest last; the address box offers to
    /// open them or allow the site. Memory only; cleared when the page navigates.
    var blockedPopups: [(request: URLRequest, host: String)] = []
    /// Sites (the page or a frame on it) that asked for a blank window it meant to fill in itself, blocked the same
    /// way: nothing to open later, but the site panel offers to allow them. Memory only; cleared on navigation.
    var blockedBlankHosts: [String] = []
    /// How this page's last location question was answered (`Engine.askForLocation`). Only what WebKit itself
    /// still holds: a yes lasts until the page reloads or navigates, when this goes back to `.none`. Never saved,
    /// never used to answer: Aureo asks every time.
    enum LocationStatus: Equatable { case none, allowed, denied }
    var locationStatus: LocationStatus = .none
    private var observations: [NSKeyValueObservation] = []

    init(webView: SorrelWebView, profileID: UUID?) {
        self.webView = webView
        self.profileID = profileID
        super.init()
        webView.page = self
        observations = [
            webView.observe(\.title) { [weak self] _, _ in self?.changed() },
            webView.observe(\.url) { [weak self] _, _ in self?.addressReported() },
            webView.observe(\.isLoading) { [weak self] _, _ in self?.addressReported() },
            webView.observe(\.canGoBack) { [weak self] _, _ in self?.changed() },
            webView.observe(\.canGoForward) { [weak self] _, _ in self?.changed() },
        ]
    }

    /// A load the person started, which the address box may name while it loads.
    private(set) var personsLoad = PersonsLoad()
    /// Used only when WebKit can't say which page is on screen (`WKWebView.committedURL`).
    private(set) var settledURL: URL?

    /// Loads an address the person chose (typed, a favorite, history) or Aureo opened a tab for.
    /// `byPerson`: false for a load an extension asked for, which isn't named until it arrives.
    func load(_ url: URL, byPerson: Bool = true) {
        if byPerson { personsLoad.starts(url) }
        webView.load(URLRequest(url: url))
        changed()
    }

    /// Shows one of the pages bundled with Aureo.
    func loadBundled(_ file: URL) {
        personsLoad.starts(file)
        webView.loadFileURL(file, allowingReadAccessTo: file.deletingLastPathComponent())
        changed()
    }

    /// Starts the load WebKit just asked about again, changed by Aureo (https, no tracking, Chrome's identity).
    /// It stays whoever's it was. `persons` is read before the first load is cancelled, because cancelling ends it.
    func restart(_ request: URLRequest, persons: Bool) {
        if persons, let url = request.url { personsLoad.starts(url) }
        webView.load(request)
    }

    /// The main frame asked to go to `url`.
    func navigates(to url: URL, isRedirect: Bool) {
        // A window a page opened can be written into by that page before anything has loaded in it.
        personsLoad.navigates(to: url, isRedirect: isRedirect, hasPage: openedByPage || webView.committedURL != nil)
        changed()
    }

    /// A new page took over the main frame.
    func committed() {
        personsLoad.ends()
        // The two differ when another load is already being asked for. Then no address is certain, and the last page's
        // must not stay either: a blank page's name says nothing.
        let url = webView.url
        settledURL = url == webView.backForwardList.currentItem?.url ? url : URL(string: "about:blank")
        changed()
    }

    /// WebKit's address or loading state changed. With nothing loading, its address is the page's.
    private func addressReported() {
        if !webView.isLoading {
            personsLoad.ends()
            settledURL = webView.url
            // A load that never arrived may have switched blocking off for its own site: this page gets it back.
            if let host = webView.committedURL?.host { Blocker.shared.willNavigate(toHost: host, webView: webView) }
        }
        changed()
    }

    /// The address to show and save: the page on screen, or the person's own load on its way.
    /// Bundled pages keep their aureo:// name.
    var displayURL: String? {
        guard let u = personsLoad.url ?? webView.committedURL else { return nil }
        if u.isFileURL, let res = Bundle.main.resourceURL, u.path.hasPrefix(res.path) {
            return BundledPage.prefix + u.deletingPathExtension().lastPathComponent
        }
        if u.absoluteString == "about:blank" { return nil }
        return u.absoluteString
    }

    func changed() {
        webView.bindScreenTimeIdentity()
        if let item {
            if let u = displayURL {
                item.url = u
            } else if webView.committedURL?.absoluteString == "about:blank", item.url?.isEmpty == false {
                // Sent back to a blank page, which its opener can fill in: the last site's name must not stay.
                item.url = "about:blank"
            }
            if let t = webView.title, !t.isEmpty { item.title = t }
            Store.owning(item).itemChanged(item)
            Extensions.shared.tabChanged(item)
        } else if let extensionTab {
            Extensions.shared.previewChanged(extensionTab)
        }
        onChange?(self)
        SitePanel.pageChanged(self)
    }

    func teardown() {
        if PictureInPicture.shared.contains(webView) { PictureInPicture.shared.close() }
        observations.forEach { $0.invalidate() }
        observations = []
        onChange = nil
        webView.stopLoading()
        webView.navigationDelegate = nil
        webView.uiDelegate = nil
        webView.removeFromSuperview()
    }
}

// MARK: - Engine

final class Engine: NSObject, WKNavigationDelegate, WKUIDelegate, WKDownloadDelegate {
    static let shared = Engine()

    /// Called when a page asks for a new window (target=_blank, window.open).
    var onNewPage: ((_ newPage: Page, _ source: Page?) -> Void)?
    /// Called for cmd-click and middle-click.
    var onOpenInBackground: ((_ url: URL, _ source: Page?) -> Void)?
    var onPageClosed: ((Page) -> Void)?
    /// Called to show a link as a preview over the current page.
    var onPeek: ((_ url: URL, _ source: Page) -> Void)?
    var onToast: ((String) -> Void)?
    /// A download is about to join the list; true if the window shows it arriving (DownloadFlight).
    var onDownloadStarted: ((DownloadRecord, WKWebView?) -> Bool)?

    private var downloadDestinations: [ObjectIdentifier: URL] = [:]
    /// Recent downloads, newest first: this session's, plus finished ones remembered from earlier launches.
    private(set) lazy var downloads: [DownloadRecord] = loadSavedDownloads()
    private var downloadsFile: URL { Paths.support.appendingPathComponent("downloads.json") }
    private static let savedDownloadLimit = 30

    /// Starts a download directly (used by tests). Sorrel started it, so it doesn't ask.
    func startDownload(_ url: URL, in webView: WKWebView) {
        webView.startDownload(using: URLRequest(url: url)) { [weak self] download in
            self?.sorrelStartedDownloads.insert(ObjectIdentifier(download))
            download.delegate = self
        }
    }
    /// Downloads Sorrel itself started, which need no permission.
    private var sorrelStartedDownloads: Set<ObjectIdentifier> = []
    /// Sites allowed to start downloads without a click, until Sorrel quits (normal windows only).
    private var downloadGrants: Set<String> = []
    /// Per-private-window in-memory grants, discarded when that private window closes.
    private var privateDownloadGrants: [ObjectIdentifier: Set<String>] = [:]
    private var privateInsecureAllowed: [ObjectIdentifier: Set<String>] = [:]
    private var privateExternalGrants: [ObjectIdentifier: Set<String>] = [:]
    private var downloadPromptOpen = false

    private func privateStoreID(for webView: WKWebView?) -> ObjectIdentifier? {
        guard let webView, page(webView)?.isPrivate == true else { return nil }
        return ObjectIdentifier(webView.configuration.websiteDataStore)
    }

    private func isInsecureAllowed(_ host: String, in webView: WKWebView) -> Bool {
        if let pid = privateStoreID(for: webView) {
            return privateInsecureAllowed[pid]?.contains(host) == true
        }
        return insecureAllowed.contains(host)
    }

    private func allowInsecure(_ host: String, in webView: WKWebView) {
        if let pid = privateStoreID(for: webView) {
            privateInsecureAllowed[pid, default: []].insert(host)
        } else {
            insecureAllowed.insert(host)
        }
    }

    private func hasExternalGrant(_ key: String, in webView: WKWebView) -> Bool {
        if let pid = privateStoreID(for: webView) {
            return privateExternalGrants[pid]?.contains(key) == true
        }
        return externalGrants.contains(key)
    }

    private func grantExternal(_ key: String, in webView: WKWebView) {
        if let pid = privateStoreID(for: webView) {
            privateExternalGrants[pid, default: []].insert(key)
        } else {
            externalGrants.insert(key)
        }
    }

    private func hasDownloadGrant(_ site: String, in webView: WKWebView?) -> Bool {
        if let pid = privateStoreID(for: webView) {
            return privateDownloadGrants[pid]?.contains(site) == true
        }
        return downloadGrants.contains(site)
    }

    private func grantDownload(_ site: String, in webView: WKWebView?) {
        if let pid = privateStoreID(for: webView) {
            privateDownloadGrants[pid, default: []].insert(site)
        } else {
            downloadGrants.insert(site)
        }
    }

    /// Drops in-memory grants and finished download records belonging to a closed private window.
    func endPrivateSession(_ privateData: WKWebsiteDataStore) {
        let pid = ObjectIdentifier(privateData)
        privateDownloadGrants.removeValue(forKey: pid)
        privateInsecureAllowed.removeValue(forKey: pid)
        privateExternalGrants.removeValue(forKey: pid)
        let before = downloads.count
        downloads.removeAll { $0.isPrivate && ($0.privateData === privateData || $0.privateData == nil) && $0.state != .running }
        if downloads.count != before { downloadsChanged() }
    }
    // WebKit can report the opener on WKDownload.webView even when the download is in its new tab.
    private let downloadViews = NSMapTable<WKDownload, WKWebView>.weakToStrongObjects()
    private let rejectedDownloads = NSHashTable<WKDownload>.weakObjects()

    func clearFinishedDownloads() {
        downloads.removeAll { $0.state != .running }
        downloadsChanged(save: true)
    }

    /// Takes one entry off the list (the file stays where it is). A running download is cancelled first.
    func removeDownload(_ record: DownloadRecord) {
        if record.state == .running { record.download?.cancel { _ in } }
        downloads.removeAll { $0 === record }
        downloadsChanged(save: true)
    }

    /// Moves a finished download to the Trash and takes it off the list.
    func trashDownload(_ record: DownloadRecord) {
        guard record.state != .running else { return }
        try? FileManager.default.trashItem(at: record.file, resultingItemURL: nil)
        removeDownload(record)
    }

    private func downloadsChanged(save: Bool = false) {
        if save { saveDownloads() }
        NotificationCenter.default.post(name: .sorrelDownloads, object: nil)
    }

    private func loadSavedDownloads() -> [DownloadRecord] {
        guard let data = try? Data(contentsOf: downloadsFile) else { return [] }
        let decoder = JSONDecoder()
        decoder.dateDecodingStrategy = .iso8601
        guard let saved = try? decoder.decode([DownloadRecord.Saved].self, from: data) else { return [] }
        return saved.prefix(Self.savedDownloadLimit).map { s in
            let r = DownloadRecord(file: URL(fileURLWithPath: s.path), started: s.finished)
            r.state = .done
            r.fraction = 1
            r.received = s.bytes
            r.total = s.bytes
            r.finished = s.finished
            return r
        }
    }

    /// Only finished downloads from normal windows are written down; private ones leave no record.
    private func saveDownloads() {
        let saved = downloads.filter { $0.state == .done && !$0.isPrivate }.prefix(Self.savedDownloadLimit).map {
            DownloadRecord.Saved(path: $0.file.path, bytes: $0.received, finished: $0.finished ?? $0.started)
        }
        let encoder = JSONEncoder()
        encoder.dateEncodingStrategy = .iso8601
        if saved.isEmpty {
            try? FileManager.default.removeItem(at: downloadsFile)
        } else if let data = try? encoder.encode(Array(saved)) {
            try? data.write(to: downloadsFile, options: .atomic)
        }
    }

    /// Test hook: puts a stand-in entry on the list without downloading anything.
    func debugAddDownload(_ record: DownloadRecord) {
        downloads.insert(record, at: 0)
        downloadsChanged()
    }

    private func record(for download: WKDownload) -> DownloadRecord? { downloads.first { $0.download === download } }
    private var mediaGrants: [String: Bool] = [:]
    /// Downloads started from private pages: their files are still quarantined, but without the addresses.
    private var privateDownloads: Set<ObjectIdentifier> = []

    // HTTPS-first: plain http:// pages are tried over https:// first.
    /// Web view -> the http:// address currently being tried over https://.
    private var upgrades: [ObjectIdentifier: URL] = [:]
    /// Web view -> the http:// address offered by the "not secure" warning showing in it.
    private var insecureOffers: [ObjectIdentifier: (url: URL, key: String)] = [:]
    /// Web view -> the host that asked for a certificate (often from a smartcard) while its page was opening.
    private var certificateAsks: [ObjectIdentifier: String] = [:]
    /// Sites the person chose to open without encryption, until Sorrel quits.
    private var insecureAllowed: Set<String> = []
    /// Site + scheme pairs the person let open another app, until Sorrel quits.
    private var externalGrants: Set<String> = []
    private var externalPromptOpen = false
    /// Opened from a page without asking, but only when the person clicked the link.
    private static let quietExternalSchemes: Set<String> = ["mailto", "tel", "sms", "facetime", "facetime-audio"]

    /// The Chrome version the few sites in `Extensions.isChromeCompanionSite` and the Chrome Web Store see. Chrome's user agent carries only its
    /// major version, and a fixed number ages into sites' "update your browser" warnings, so it is
    /// counted from Chrome 142 (2025-10-28) at one release per 31 days: Chrome ships every 4 weeks with
    /// longer gaps at holidays, so this stays current or slightly behind, never ahead.
    static let chromeVersion: String = {
        let anchor = Date(timeIntervalSince1970: 1_761_609_600) // 2025-10-28 00:00 UTC
        let days = max(0, Int(Date().timeIntervalSince(anchor) / 86_400))
        return "\(142 + days / 31).0.0.0"
    }()
    static let chromeUserAgent = "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/\(chromeVersion) Safari/537.36"

    /// The Safari version Sorrel presents ("Version/<this> Safari/605.1.15"), so sites treat it exactly
    /// like the Safari on this Mac. It is read from the installed Safari, which always runs on the same
    /// system WebKit as Sorrel. It is NOT the macOS version: before macOS 26 the two differ (macOS 15.4
    /// ships Safari 18.4), and "Safari 15.4" got outdated-browser warnings (claude.ai wants Safari 17+).
    ///
    /// Safari (and with it the system WebKit) updates separately from macOS 14/15: a macOS 15 Mac can run
    /// Safari 26. So when Safari can't be read, the macOS-based guess is only a starting point, raised to
    /// what the WebKit actually loaded in this process implies (it never reports an older engine).
    static let safariVersion: String = resolveSafariVersion().version

    /// Where `safariVersion` came from, for the `SORREL_UATEST` hook.
    static func resolveSafariVersion() -> (version: String, source: String) {
        let env = ProcessInfo.processInfo.environment
        // Test builds only: pretend to be another macOS whose Safari can't be read (checks the fallback),
        // and optionally another loaded WebKit (`SORREL_FAKE_WEBKIT=20622.1.22`).
        let fakeOS = isTestProfile ? env["SORREL_FAKE_OS"].map { $0.split(separator: ".").compactMap { Int($0) } } : nil
        let fakeWebKit = isTestProfile ? env["SORREL_FAKE_WEBKIT"] : nil
        let floor = safariFloor(webKitVersion: fakeWebKit ?? loadedWebKitVersion())
        if fakeOS == nil, let (v, path) = installedSafariVersion() {
            if let floor, compareVersions(v, floor) < 0 { return (floor, "webkit (Safari read \(v) at \(path))") }
            return (v, path)
        }
        let os = ProcessInfo.processInfo.operatingSystemVersion
        var major = fakeOS?.first ?? os.majorVersion
        var minor = fakeOS.map { $0.count > 1 ? $0[1] : 0 } ?? os.minorVersion
        // There was no macOS 16: macOS 26 reports "16.x" to apps built for the 15.x SDK, which SwiftPM
        // records for Sorrel (Package.swift's 15.4 minimum). That made "Safari 16.0", below claude.ai's 17.
        if major == 16 { (major, minor) = (26, 0) }
        // macOS 26 and later share Safari's number; macOS 15.x shipped Safari 18.x.
        let guess = "\(major >= 26 ? major : major + 3).\(minor)"
        if let floor, compareVersions(guess, floor) < 0 { return (floor, "webkit (macOS guess \(guess))") }
        return (guess, "macOS")
    }

    /// The installed Safari's version and where it was read. `/Applications/Safari.app` is a symlink into
    /// the Safari cryptex, so the cryptex paths and Launch Services' answer are tried as well.
    private static func installedSafariVersion() -> (String, String)? {
        var paths = ["/Applications/Safari.app",
                     "/System/Cryptexes/App/System/Applications/Safari.app",
                     "/System/Volumes/Preboot/Cryptexes/App/System/Applications/Safari.app"]
        if let url = NSWorkspace.shared.urlForApplication(withBundleIdentifier: "com.apple.Safari") {
            paths.append(url.path)
        }
        for path in paths {
            let plist = URL(fileURLWithPath: path).appendingPathComponent("Contents/Info.plist")
            guard let data = try? Data(contentsOf: plist),
                  let info = try? PropertyListSerialization.propertyList(from: data, format: nil) as? [String: Any],
                  let v = info["CFBundleShortVersionString"] as? String,
                  v.range(of: #"^[0-9]{2,3}(\.[0-9]+){0,2}$"#, options: .regularExpression) != nil,
                  let major = Int(v.prefix { $0 != "." }), major >= 18 else { continue }
            return (v, path)
        }
        return nil
    }

    /// The loaded WebKit's version (e.g. 22625.2.8), straight from the framework's Mach-O header in
    /// memory, so no file read the sandbox could refuse.
    static func loadedWebKitVersion() -> String? {
        let packed = NSVersionOfRunTimeLibrary("WebKit")
        guard packed > 0 else { return nil }
        return "\(packed >> 16).\((packed >> 8) & 0xFF).\(packed & 0xFF)"
    }

    /// The lowest Safari version a WebKit build belongs to. The loaded framework reports its branch
    /// (625.2.8); its Info.plist adds a platform prefix (22625 = macOS 27 + branch 625). Branch 622
    /// shipped with Safari 26.0 on every macOS; later branches are left at 26.0 rather than guessed.
    static func safariFloor(webKitVersion: String?) -> String? {
        guard let first = webKitVersion?.split(separator: ".").first, let n = Int(first) else { return nil }
        let branch = n >= 1000 ? n % 1000 : n
        return (622..<1000).contains(branch) ? "26.0" : nil
    }

    /// Numeric comparison of dotted versions ("26.0" > "18.7").
    static func compareVersions(_ a: String, _ b: String) -> Int {
        let x = a.split(separator: ".").map { Int($0) ?? 0 }, y = b.split(separator: ".").map { Int($0) ?? 0 }
        for i in 0..<max(x.count, y.count) {
            let p = i < x.count ? x[i] : 0, q = i < y.count ? y[i] : 0
            if p != q { return p < q ? -1 : 1 }
        }
        return 0
    }

    // MARK: Creating pages

    /// Test runs keep cookies and site data in memory. WebKit files persistent data by app, not by
    /// profile folder, so a persistent store in a test would be the owner's real one.
    private static let testStore = WKWebsiteDataStore.nonPersistent()

    /// Where a space's cookies and site data live: its own store if it keeps separate logins, else the shared one.
    static func store(for profileID: UUID?) -> WKWebsiteDataStore {
        if isTestProfile { return testStore }
        return profileID.map { WKWebsiteDataStore(forIdentifier: $0) } ?? .default()
    }

    /// `privateData`: the store a private window's tabs share. A private page without one gets its own.
    func makeConfiguration(profileID: UUID?, isPrivate: Bool = false, privateData: WKWebsiteDataStore? = nil) -> WKWebViewConfiguration {
        let c = WKWebViewConfiguration()
        GeolocationProvider.shared.install(for: c)
        if isPrivate {
            c.websiteDataStore = privateData ?? .nonPersistent()
        } else {
            c.websiteDataStore = Self.store(for: profileID)
            // Extensions run on ordinary pages. Private windows stay out of their reach.
            c.webExtensionController = Extensions.shared.controller
        }
        Blocker.shared.register(c.userContentController, isPrivate: isPrivate)
        // Present as Safari so sites serve the same pages they serve Safari.
        c.applicationNameForUserAgent = "Version/\(Self.safariVersion) Safari/605.1.15"
        c.preferences.isElementFullscreenEnabled = true
        c.preferences.minimumFontSize = CGFloat(Settings.current.minimumFontSize)   // Settings ▸ Websites
        c.preferences.setValue(true, forKey: "developerExtrasEnabled")
        // WebKit drops a window a page opens long after the click without telling anyone. When Aureo can tell clicked
        // windows apart (`clickOpenedWindow`), it gets every request and blocks those itself, with a notice.
        c.preferences.javaScriptCanOpenWindowsAutomatically = Self.decidesPopups
        c.upgradeKnownHostsToHTTPS = true
        c.allowsAirPlayForMediaPlayback = true
        return c
    }

    /// Settings ▸ Websites changed: every open page takes the new minimum font size, and the new default zoom
    /// unless its site keeps a zoom of its own.
    func applyDisplaySettings() {
        let stores = [Store.profile] + AppDelegate.shared.privateWindows.map(\.store)
        let views = stores.flatMap(\.allTabs).compactMap { $0.item.page?.webView } + MiniWindowController.all.map { $0.page.webView }
        for wv in views {
            wv.configuration.preferences.minimumFontSize = CGFloat(Settings.current.minimumFontSize)
            let zoom = ZoomStore.shared.level(forHost: wv.committedURL?.host)
            if abs(wv.pageZoom - zoom) > 0.001 { wv.pageZoom = zoom }
        }
    }

    func makePage(profileID: UUID?, configuration: WKWebViewConfiguration? = nil, isPrivate: Bool = false,
                  privateData: WKWebsiteDataStore? = nil) -> Page {
        let cfg = configuration ?? makeConfiguration(profileID: profileID, isPrivate: isPrivate, privateData: privateData)
        let wv = SorrelWebView(frame: NSRect(x: 0, y: 0, width: 800, height: 600), configuration: cfg)
        wv.navigationDelegate = self
        wv.uiDelegate = self
        wv.allowsBackForwardNavigationGestures = true
        wv.allowsMagnification = true
        wv.isInspectable = true
        let page = Page(webView: wv, profileID: profileID)
        page.isPrivate = isPrivate
        return page
    }

    func ensurePage(for item: Item) -> Page {
        if let p = item.page { return p }
        let space = Store.owning(item).space(containing: item)
        // An extension's own pages (its settings, for instance) need the extension's configuration. Never in a
        // private window: that configuration carries the normal logins.
        let extensionConfig = item.isPrivate ? nil : item.url.flatMap { URL(string: $0) }.flatMap { Extensions.shared.configuration(forExtensionURL: $0) }
        if let extensionConfig, ProcessInfo.processInfo.environment["SORREL_EXTDIAG"] != nil {
            // Testing: record what goes wrong inside an extension's own page.
            let recorder = """
            window.__sorrelErrors = [];
            window.addEventListener('error', function (e) { __sorrelErrors.push('error: ' + (e.message || e.type) + ' @' + (e.filename || '').split('/').pop() + ':' + e.lineno); }, true);
            window.addEventListener('unhandledrejection', function (e) { __sorrelErrors.push('rejection: ' + String(e.reason && (e.reason.message || e.reason))); });
            ['error', 'warn'].forEach(function (k) { var o = console[k]; console[k] = function () { try { __sorrelErrors.push(k + ': ' + Array.prototype.map.call(arguments, function (a) { return (a && a.message) || String(a); }).join(' ').slice(0, 300)); } catch (x) {} return o.apply(console, arguments); }; });
            """
            extensionConfig.userContentController.addUserScript(
                WKUserScript(source: recorder, injectionTime: .atDocumentStart, forMainFrameOnly: false))
        }
        let p = makePage(profileID: space?.profileID, configuration: extensionConfig, isPrivate: item.isPrivate, privateData: item.privateData)
        p.item = item
        item.page = p
        if let saved = item.savedState {
            // Waking a sleeping tab: bring back its history and scroll position, which also reloads it.
            item.savedState = nil
            p.webView.interactionState = saved
            if p.webView.url == nil, let u = item.url, !u.isEmpty { load(u, in: p) }
        } else if let u = item.url, !u.isEmpty {
            load(u, in: p)
        }
        return p
    }

    func load(_ urlString: String, in page: Page, byPerson: Bool = true) {
        // Tabs saved before the renames still say birch://, sorrel:// or drift://.
        let urlString = BundledPage.current(urlString)
        if urlString.hasPrefix(BundledPage.prefix) {
            let name = String(urlString.dropFirst(BundledPage.prefix.count))
            // A plain name only: Bundle.url(forResource:) follows "../", which would reach files outside the app.
            if name.range(of: "^[a-z0-9-]+$", options: .regularExpression) != nil,
               let file = Bundle.main.url(forResource: name, withExtension: "html") {
                page.loadBundled(file)
            }
            return
        }
        guard let url = URL(string: urlString) else { return }
        page.load(url, byPerson: byPerson)
    }

    private func page(_ webView: WKWebView) -> Page? { (webView as? SorrelWebView)?.page }

    /// A clicked link gets a preview when it leads to a different site than the tab it is in,
    /// or when it is shift-clicked. Only real link clicks count: typed addresses, redirects,
    /// form submissions and script-opened windows (sign-in pop-ups) behave as usual.
    private func shouldPeek(_ url: URL, from page: Page?, action: WKNavigationAction) -> Bool {
        guard onPeek != nil, let page, let item = page.item, action.navigationType == .linkActivated,
              let scheme = url.scheme?.lowercased(), scheme == "http" || scheme == "https" else { return false }
        if action.modifierFlags.contains(.shift) { return true }
        let s = Settings.current
        // Search results open in the tab: every result leads to another site, so previews there only get in the way.
        var excluded = s.peekExcludedSites
        if let engine = URL(string: s.searchEngineURL.replacingOccurrences(of: "%s", with: "x"))?.host { excluded.append(engine) }
        if Site.host(page.webView.committedURL?.host, isIn: excluded) { return false }
        let home = Store.owning(item)
        let pinned = home.isPinned(item) || home.isFavorite(item)
        guard s.peekLinksFromAllTabs || (s.peekLinksFromPinnedTabs && pinned) else { return false }
        let here = page.webView.committedURL?.host ?? item.pinnedURL.flatMap { URL(string: $0)?.host }
        guard here != nil, url.host != nil else { return false }
        return !Site.same(here, url.host)
    }

    // MARK: Navigation

    /// WebKit asks here first: the answer is the one below, plus whether the page's own scripts may run.
    func webView(_ webView: WKWebView, decidePolicyFor navigationAction: WKNavigationAction, preferences: WKWebpagePreferences,
                 decisionHandler: @escaping (WKNavigationActionPolicy, WKWebpagePreferences) -> Void) {
        if navigationAction.targetFrame?.isMainFrame == true, let url = navigationAction.request.url, url.scheme?.hasPrefix("http") == true {
            let privateStore = SiteRules.privateStore(of: webView, isPrivate: page(webView)?.isPrivate ?? false)
            preferences.allowsContentJavaScript = !SiteRules.applies(.scriptsOff, to: url.host, privateStore: privateStore)
        }
        self.webView(webView, decidePolicyFor: navigationAction) { decisionHandler($0, preferences) }
    }

    func webView(_ webView: WKWebView, decidePolicyFor navigationAction: WKNavigationAction,
                 decisionHandler: @escaping (WKNavigationActionPolicy) -> Void) {
        guard let url = navigationAction.request.url else { decisionHandler(.allow); return }
        let scheme = (url.scheme ?? "").lowercased()
        let isMain = navigationAction.targetFrame?.isMainFrame ?? true
        // No target frame = the link opens a new tab. Whatever restarts a load (clean address, https, Chrome's
        // identity) is left to that tab's own first request: here it would replace the page the link is on.
        let loadsHere = isMain && navigationAction.targetFrame != nil
        let id = ObjectIdentifier(webView)

        if isMain, let mark = internalLoads[id], navigationAction.request.value(forHTTPHeaderField: Self.internalMark) == mark {
            // Sorrel's own error or warning page, shown under the failed site's address. Known by its mark, not by its
            // address: a page can ask for the same address, but can't put a header on a navigation.
            internalLoads[id] = nil
            decisionHandler(.allow)
            return
        }
        if scheme == Self.insecureContinueScheme {
            // "Continue to site" on Sorrel's own not-secure warning. Honoured only with the key written into that
            // warning, which no other page can read (`loadInternalPage`), while it is the page showing (its address is
            // the offered one); a page loaded after it can't use a leftover offer.
            decisionHandler(.cancel)
            if isMain, navigationAction.sourceFrame.isMainFrame, let offer = insecureOffers[id],
               url.absoluteString == Self.continueLink(offer.key),
               webView.committedURL?.absoluteString == offer.url.absoluteString,
               let target = insecureOffers.removeValue(forKey: id)?.url, let host = target.host?.lowercased() {
                allowInsecure(host, in: webView)
                upgrades[id] = nil
                page(webView)?.load(target)
            }
            return
        }
        if loadsHere { page(webView)?.navigates(to: url, isRedirect: Self.isRedirect(navigationAction)) }
        let persons = page(webView)?.personsLoad.url != nil
        if !["http", "https", "about", "blob", "data", "file", "javascript"].contains(scheme),
           !Extensions.shared.isExtensionURL(url) {
            // mailto:, zoommtg:, facetime: and friends belong to other apps. Pages must ask first.
            if isMain { openInOtherApp(url, from: webView, clicked: navigationAction.navigationType == .linkActivated) }
            decisionHandler(.cancel)
            return
        }
        if navigationAction.shouldPerformDownload {
            decisionHandler(.download)
            return
        }
        if isMain, Extensions.shared.isExtensionURL(url) {
            // An extension's own page in a tab: start its background first (Extensions.wakeBackground).
            Extensions.shared.wakeBackground(beforeLoading: url) { decisionHandler(.allow) }
            return
        }
        if isMain, scheme == "data" {
            // Pages may not send the whole tab to a data: address (a common way to fake a sign-in page).
            decisionHandler(.cancel)
            return
        }
        if loadsHere, scheme.hasPrefix("http") {
            // A site's blocking exception applies before its page loads if the person is going there. If the page sends
            // itself there, blocking follows the page on screen until the site answers (decidePolicyFor navigationResponse).
            let early = persons || Self.clickOpenedWindow(navigationAction) || !Blocker.shared.isExempt(url.host, in: webView)
            Blocker.shared.willNavigate(toHost: early ? url.host : webView.committedURL?.host, webView: webView)
            // A Chrome extension's own website expects Chrome. Everywhere else Sorrel stays Safari.
            let wantsChrome = Extensions.shared.isChromeCompanionSite(url)
            let isChrome = webView.customUserAgent == Self.chromeUserAgent
            if wantsChrome != isChrome {
                webView.customUserAgent = wantsChrome ? Self.chromeUserAgent : nil
                // Restart this load so the very first request already carries the right identity.
                if (navigationAction.request.httpMethod ?? "GET") == "GET" {
                    decisionHandler(.cancel)
                    page(webView)?.restart(navigationAction.request, persons: persons)
                    return
                }
            }
        }
        if navigationAction.navigationType == .linkActivated, scheme.hasPrefix("http") {
            let middle = navigationAction.buttonNumber == 2 || navigationAction.buttonNumber == 4
            if navigationAction.modifierFlags.contains(.command) || middle {
                onOpenInBackground?(url, page(webView))
                decisionHandler(.cancel)
                return
            }
            if isMain, let source = page(webView), shouldPeek(url, from: source, action: navigationAction) {
                onPeek?(url, source)
                decisionHandler(.cancel)
                return
            }
        }
        if loadsHere, scheme == "http", Settings.current.httpsFirst,
           (navigationAction.request.httpMethod ?? "GET") == "GET",
           let host = url.host?.lowercased(), Self.canUpgrade(url) || Self.testUpgrades(host), !isInsecureAllowed(host, in: webView) {
            decisionHandler(.cancel)
            if upgrades[id]?.host?.lowercased() == host {
                // The https:// version sent us straight back to http://: the site has no working secure version.
                showInsecureWarning(for: url, in: webView)
            } else {
                upgrades[id] = url
                var comps = URLComponents(url: url, resolvingAgainstBaseURL: false)
                comps?.scheme = "https"
                if comps?.port == 80 { comps?.port = nil }
                var req = navigationAction.request
                req.url = comps?.url ?? url
                page(webView)?.restart(req, persons: persons)
            }
            return
        }
        if loadsHere, Settings.current.stripTrackingParameters,
           (navigationAction.request.httpMethod ?? "GET") == "GET",
           navigationAction.navigationType == .linkActivated || navigationAction.navigationType == .other,
           let cleaned = URLCleaner.clean(url) {
            decisionHandler(.cancel)
            var req = navigationAction.request
            req.url = cleaned
            page(webView)?.restart(req, persons: persons)
            return
        }
        decisionHandler(.allow)
    }

    func webView(_ webView: WKWebView, decidePolicyFor navigationResponse: WKNavigationResponse,
                 decisionHandler: @escaping (WKNavigationResponsePolicy) -> Void) {
        if navigationResponse.isForMainFrame, let url = navigationResponse.response.url, url.scheme?.hasPrefix("http") == true {
            Blocker.shared.willNavigate(toHost: url.host, webView: webView)
        }
        if let http = navigationResponse.response as? HTTPURLResponse,
           let disposition = http.value(forHTTPHeaderField: "Content-Disposition"),
           disposition.lowercased().hasPrefix("attachment") {
            decisionHandler(.download)
            return
        }
        decisionHandler(navigationResponse.canShowMIMEType ? .allow : .download)
    }

    func webView(_ webView: WKWebView, navigationAction: WKNavigationAction, didBecome download: WKDownload) {
        downloadViews.setObject(webView, forKey: download)
        noteEmptyDownloadTab(webView, download)
        download.delegate = self
    }

    func webView(_ webView: WKWebView, navigationResponse: WKNavigationResponse, didBecome download: WKDownload) {
        downloadViews.setObject(webView, forKey: download)
        noteEmptyDownloadTab(webView, download)
        download.delegate = self
    }

    /// A tab another page opened just to deliver a file (learning sites such as D2L open one for each download)
    /// stays blank once the file starts downloading. Like Safari and Chrome, close it once the download has its
    /// answer (saved, or refused): after the approval question, which shows on that tab.
    private func noteEmptyDownloadTab(_ webView: WKWebView, _ download: WKDownload) {
        guard let p = page(webView), p.openedByPage, webView.backForwardList.currentItem == nil else { return }
        emptyDownloadTabs.setObject(webView, forKey: download)
    }
    private let emptyDownloadTabs = NSMapTable<WKDownload, WKWebView>.weakToWeakObjects()
    /// Test runs only: let a site download without the approval question (as if Allow was clicked once).
    func testAllowDownloads(from host: String) { if isQuietTest { downloadGrants.insert(host) } }

    private func closeAfterDownload(_ webView: WKWebView) {
        // Still nothing else in it (the opener may have sent it somewhere else meanwhile).
        // Still nothing shown in it (WebKit may still call it loading: the navigation is just becoming the download).
        guard let p = page(webView), webView.backForwardList.currentItem == nil else { return }
        onPageClosed?(p)
    }

    func webView(_ webView: WKWebView, didCommit navigation: WKNavigation!) {
        // An https:// upgrade that got this far worked.
        let id = ObjectIdentifier(webView)
        internalLoads[id] = nil
        certificateAsks[id] = nil
        page(webView)?.committed()
        let here = webView.committedURL
        // Blocking goes by the page that is here, whatever was asked for on the way.
        if let host = here?.host { Blocker.shared.willNavigate(toHost: host, webView: webView) }
        // Anything other than the not-secure warning itself ends its offer to continue.
        if let offer = insecureOffers[id], here?.absoluteString != offer.url.absoluteString { insecureOffers[id] = nil }
        YouTube.pageCommitted(webView)
        // A new page starts with a clean slate for dialogs and blocked pop-ups.
        dialogCounts[id] = nil
        if let p = page(webView), !p.blockedPopups.isEmpty || !p.blockedBlankHosts.isEmpty || p.locationStatus != .none {
            p.blockedPopups = []
            p.blockedBlankHosts = []
            p.locationStatus = .none
            p.changed()
        }
        silencedPages.remove(id)
        if let tried = upgrades[id], here?.scheme == "https", here?.host == tried.host { upgrades[id] = nil }
        // Each site remembers its own zoom level.
        let zoom = ZoomStore.shared.level(forHost: here?.host)
        if abs(webView.pageZoom - zoom) > 0.001 { webView.pageZoom = zoom }
    }

    func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) {
        guard let page = page(webView) else { return }
        if !page.isPrivate {
            if let url = webView.committedURL { History.shared.record(url: url, title: webView.title) }
            FaviconStore.shared.fetch(for: webView) { [weak page] image in
                guard let page, let image else { return }
                page.favicon = image
                page.changed()
            }
        }
        page.item?.lastActive = Date()
        page.changed()
    }

    /// Sites that ask for a name and password with the browser's own prompt (some school and library proxies).
    func webView(_ webView: WKWebView, didReceive challenge: URLAuthenticationChallenge,
                 completionHandler: @escaping (URLSession.AuthChallengeDisposition, URLCredential?) -> Void) {
        let method = challenge.protectionSpace.authenticationMethod
        if method == NSURLAuthenticationMethodClientCertificate {
            // The system still answers it (below); this only lets showError explain a refusal.
            certificateAsks[ObjectIdentifier(webView)] = challenge.protectionSpace.host.lowercased()
        }
        guard [NSURLAuthenticationMethodHTTPBasic, NSURLAuthenticationMethodHTTPDigest, NSURLAuthenticationMethodNTLM].contains(method),
              challenge.previousFailureCount < 3 else {
            completionHandler(.performDefaultHandling, nil)
            return
        }
        // Block cross-origin subresource HTTP auth prompts to prevent credential phishing. `url`, not `committedURL`:
        // a site being opened asks before its page is there. The question names the site that asks and only it gets
        // the answer, so a page holding another address here gains nothing.
        if let pageHost = webView.url?.host?.lowercased(), !pageHost.isEmpty,
           challenge.protectionSpace.host.lowercased() != pageHost {
            completionHandler(.cancelAuthenticationChallenge, nil)
            return
        }
        let alert = NSAlert()
        alert.messageText = "Sign in to \(challenge.protectionSpace.host)"
        let realm = challenge.protectionSpace.realm ?? ""
        if !challenge.protectionSpace.receivesCredentialSecurely {
            let warn = "Your password will be sent over an unencrypted connection."
            alert.informativeText = realm.isEmpty ? warn : "\(realm)\n\n\(warn)"
        } else {
            alert.informativeText = realm
        }
        let user = NSTextField(frame: NSRect(x: 0, y: 30, width: 260, height: 24))
        user.placeholderString = "Name"
        let pass = NSSecureTextField(frame: NSRect(x: 0, y: 0, width: 260, height: 24))
        pass.placeholderString = "Password"
        let box = NSView(frame: NSRect(x: 0, y: 0, width: 260, height: 54))
        box.addSubview(user)
        box.addSubview(pass)
        alert.accessoryView = box
        alert.addButton(withTitle: "Sign In")
        alert.addButton(withTitle: "Cancel")
        alert.window.initialFirstResponder = user
        user.nextKeyView = pass
        sheet(alert, for: webView) { response in
            if response == .alertFirstButtonReturn {
                completionHandler(.useCredential, URLCredential(user: user.stringValue, password: pass.stringValue,
                                                                persistence: .forSession))
            } else {
                completionHandler(.cancelAuthenticationChallenge, nil)
            }
        }
    }

    func webView(_ webView: WKWebView, didFailProvisionalNavigation navigation: WKNavigation!, withError error: Error) {
        showError(error, in: webView)
    }

    func webView(_ webView: WKWebView, didFail navigation: WKNavigation!, withError error: Error) {
        showError(error, in: webView)
    }

    private func showError(_ error: Error, in webView: WKWebView) {
        let e = error as NSError
        if e.domain == NSURLErrorDomain && e.code == NSURLErrorCancelled { return }
        if e.domain == "WebKitErrorDomain" && (e.code == 102 || e.code == 204) { return }
        let failing = (e.userInfo[NSURLErrorFailingURLErrorKey] as? URL) ?? webView.committedURL
        let id = ObjectIdentifier(webView)
        let askedForCertificate = certificateAsks.removeValue(forKey: id)
        if Self.needsCertificate(e, failingHost: failing?.host, askedBy: askedForCertificate) {
            upgrades[id] = nil
            showCertificateNeeded(for: failing, in: webView)
            return
        }
        // A plain http:// address Sorrel tried over https:// first, and the secure version failed.
        if let tried = upgrades[id], failing?.scheme == "https", failing?.host?.lowercased() == tried.host?.lowercased() {
            upgrades[id] = nil
            showInsecureWarning(for: tried, in: webView)
            return
        }
        func esc(_ s: String) -> String {
            s.replacingOccurrences(of: "&", with: "&amp;").replacingOccurrences(of: "<", with: "&lt;")
        }
        let html = """
        <!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width">
        <title>Can’t open page</title>
        <style>
        :root{color-scheme:light dark}
        body{font:15px -apple-system,system-ui;margin:0;min-height:100vh;display:grid;place-items:center;
             background:Canvas;color:CanvasText}
        main{max-width:460px;padding:32px}
        h1{font-size:22px;margin:0 0 8px}
        p{opacity:.7;line-height:1.5;margin:0 0 6px;overflow-wrap:anywhere}
        button{margin-top:16px;font:inherit;padding:7px 16px;border-radius:8px;border:1px solid GrayText;
               background:transparent;color:inherit}
        </style>
        <main><h1>Sorrel can’t open this page</h1>
        <p>\(esc(e.localizedDescription))</p>
        <p>\(esc(failing?.absoluteString ?? ""))</p>
        <button data-u="\(esc(failing?.absoluteString ?? "").replacingOccurrences(of: "\"", with: "&quot;"))"
                onclick="if(this.dataset.u)location.replace(this.dataset.u)">Try again</button></main>
        """
        loadInternalPage(html, baseURL: failing, in: webView)
    }

    /// The site wanted a certificate from this Mac and ended the connection without one. The system often reports
    /// that only as a lost connection, so those errors count just when this same site had asked for a certificate.
    static func needsCertificate(_ error: NSError, failingHost: String?, askedBy host: String?) -> Bool {
        guard error.domain == NSURLErrorDomain else { return false }
        switch error.code {
        case NSURLErrorClientCertificateRequired, NSURLErrorClientCertificateRejected:
            return true
        case NSURLErrorNetworkConnectionLost, NSURLErrorSecureConnectionFailed:
            return host != nil && failingHost?.lowercased() == host
        default:
            return false
        }
    }

    private func showCertificateNeeded(for url: URL?, in webView: WKWebView) {
        let address = Self.escapeHTML(url?.absoluteString ?? "")
        let html = """
        <!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width">
        <title>Smartcard or certificate needed</title>\(Self.pageStyle)
        <main><h1>This site needs a smartcard or certificate</h1>
        <p>It asked for a certificate to prove who you are, usually from a smartcard such as a government ID badge,
        and closed the connection because it didn’t accept one. Your internet connection is working.</p>
        <p>Sorrel can’t choose a certificate for a site yet. If you have a smartcard, connect it and open this page
        in Safari. If you don’t, look for another way to sign in on the site.</p>
        <p>\(address)</p>
        <button data-u="\(address)" onclick="if(this.dataset.u)location.replace(this.dataset.u)">Try again</button></main>
        """
        loadInternalPage(html, baseURL: url, in: webView)
    }

    // MARK: HTTPS-first

    static let insecureContinueScheme = "sorrel-insecure"
    private static func continueLink(_ key: String) -> String { "\(insecureContinueScheme):\(key)" }

    /// Ordinary websites only. Local names, IP addresses and unusual ports (routers, printers,
    /// development servers) are left on http://, as other browsers do.
    static func canUpgrade(_ url: URL) -> Bool {
        guard let host = url.host?.lowercased(), host.contains(".") else { return false }
        if let port = url.port, port != 80 { return false }
        let local = [".local", ".localhost", ".test", ".internal", ".lan", ".home", ".arpa", ".example", ".invalid"]
        if local.contains(where: { host.hasSuffix($0) }) { return false }
        if host.contains(":") || host.range(of: #"^[0-9.]+$"#, options: .regularExpression) != nil { return false }
        return true
    }

    /// Test runs: hosts under SORREL_UPGRADEHOST are tried over https although they are local (AddressTest.swift).
    private static func testUpgrades(_ host: String) -> Bool {
        guard isQuietTest, let suffix = ProcessInfo.processInfo.environment["SORREL_UPGRADEHOST"] else { return false }
        return host.hasSuffix("." + suffix)
    }

    /// Sorrel's own pages shown in place of a site (errors, warnings). Their load is let through untouched.
    /// Web view -> the mark its request carries. Nothing is sent: the page comes with the request.
    private var internalLoads: [ObjectIdentifier: String] = [:]
    private static let internalMark = "Aureo-Page"

    /// The page gets the failed address but not that site's origin (`sandbox`): otherwise a frame of the site, or the
    /// page that opened this window, could rewrite the warning or press its buttons.
    private func loadInternalPage(_ html: String, baseURL: URL?, in webView: WKWebView) {
        guard let baseURL, let response = HTTPURLResponse(url: baseURL, statusCode: 200, httpVersion: "HTTP/1.1", headerFields: [
            "Content-Type": "text/html; charset=utf-8", "Cache-Control": "no-store",
            "Content-Security-Policy": "sandbox allow-scripts; default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'",
        ]) else {
            webView.loadHTMLString(html, baseURL: nil)
            return
        }
        let mark = UUID().uuidString
        internalLoads[ObjectIdentifier(webView)] = mark
        var request = URLRequest(url: baseURL)
        request.setValue(mark, forHTTPHeaderField: Self.internalMark)
        webView.loadSimulatedRequest(request, response: response, responseData: Data(html.utf8))
    }

    private static func escapeHTML(_ s: String) -> String {
        s.replacingOccurrences(of: "&", with: "&amp;").replacingOccurrences(of: "<", with: "&lt;")
            .replacingOccurrences(of: ">", with: "&gt;").replacingOccurrences(of: "\"", with: "&quot;")
    }

    private static let pageStyle = """
    <style>
    :root{color-scheme:light dark}
    body{font:15px -apple-system,system-ui;margin:0;min-height:100vh;display:grid;place-items:center;
         background:Canvas;color:CanvasText}
    main{max-width:480px;padding:32px}
    h1{font-size:22px;margin:0 0 8px}
    p{opacity:.75;line-height:1.5;margin:0 0 8px;overflow-wrap:anywhere}
    button{margin:16px 8px 0 0;font:inherit;padding:7px 16px;border-radius:8px;border:1px solid GrayText;
           background:transparent;color:inherit}
    button.main{background:AccentColor;color:AccentColorText;border-color:AccentColor}
    </style>
    """

    /// The site has no working https:// version. Say so, and let the person choose.
    private func showInsecureWarning(for httpURL: URL, in webView: WKWebView) {
        let key = UUID().uuidString
        insecureOffers[ObjectIdentifier(webView)] = (httpURL, key)
        let host = Self.escapeHTML(httpURL.host ?? "This site")
        let html = """
        <!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width">
        <title>Not secure</title>\(Self.pageStyle)
        <main><h1>\(host) doesn’t offer a secure connection</h1>
        <p>Sorrel tried to open it with encryption (https) and couldn’t. If you continue, anyone on this
        network (café or campus Wi-Fi, for example) could see or change what you send and receive.</p>
        <p>Don’t type passwords or personal details on it.</p>
        <button class="main" onclick="history.length > 1 ? history.back() : window.close()">Go Back</button>
        <button onclick="location.href='\(Self.continueLink(key))'">Continue to \(host)</button></main>
        """
        loadInternalPage(html, baseURL: httpURL, in: webView)
    }

    // MARK: Other apps

    /// What a quiet test saw instead of a prompt.
    private(set) var lastExternalPrompt: String?

    /// A page wants to open another app (zoommtg:, vscode:, …). Clicked mail and phone links just go;
    /// everything else asks, once per site and app until Sorrel quits.
    private func openInOtherApp(_ url: URL, from webView: WKWebView, clicked: Bool) {
        let scheme = (url.scheme ?? "").lowercased()
        guard let app = NSWorkspace.shared.urlForApplication(toOpen: url) else {
            if clicked { onToast?("No app on this Mac opens \(scheme): links") }
            return
        }
        let site = webView.committedURL?.host?.lowercased() ?? ""
        let key = site + "|" + scheme
        if hasExternalGrant(key, in: webView) || (clicked && Self.quietExternalSchemes.contains(scheme)) {
            NSWorkspace.shared.open(url)
            return
        }
        // Background tabs and repeated requests don't get to put up a prompt.
        guard webView.window != nil, !externalPromptOpen else { return }
        let appName = FileManager.default.displayName(atPath: app.path).replacingOccurrences(of: ".app", with: "")
        let title = "Open \(appName)?"
        if isQuietTest { lastExternalPrompt = "\(title) [\(site)]"; return }   // testing: record, never open
        let alert = NSAlert()
        alert.messageText = title
        alert.informativeText = "\(site.isEmpty ? "This page" : site) wants to open \(appName) on your Mac."
        alert.addButton(withTitle: "Open")
        alert.addButton(withTitle: "Cancel")
        externalPromptOpen = true
        sheet(alert, for: webView) { [weak self] response in
            self?.externalPromptOpen = false
            guard response == .alertFirstButtonReturn else { return }
            self?.grantExternal(key, in: webView)
            NSWorkspace.shared.open(url)
        }
    }

    /// Web view -> when its page last crashed, to stop a page that keeps crashing from reloading forever.
    private var crashTimes: [ObjectIdentifier: [Date]] = [:]

    func webViewWebContentProcessDidTerminate(_ webView: WKWebView) {
        let id = ObjectIdentifier(webView)
        let recent = (crashTimes[id] ?? []).filter { Date().timeIntervalSince($0) < 60 } + [Date()]
        crashTimes[id] = recent
        if recent.count <= 2 {
            webView.reload()
        } else {
            crashTimes[id] = nil
            showError(NSError(domain: NSURLErrorDomain, code: NSURLErrorUnknown, userInfo: [
                NSLocalizedDescriptionKey: "This page stopped working several times in a row, so Aureo stopped reloading it."]),
                in: webView)
        }
    }

    // MARK: New windows

    func webView(_ webView: WKWebView, createWebViewWith configuration: WKWebViewConfiguration,
                 for navigationAction: WKNavigationAction, windowFeatures: WKWindowFeatures) -> WKWebView? {
        let source = page(webView)
        // A clicked "open in new window" link to another site becomes a preview instead.
        if let url = navigationAction.request.url, let source, shouldPeek(url, from: source, action: navigationAction) {
            onPeek?(url, source)
            return nil
        }
        if Self.decidesPopups, !Self.clickOpenedWindow(navigationAction) {
            // Opened without a recent click: often a site that waited on its server first (UWorld's account and
            // class links), sometimes an ad. Blocked as WebKit would, but the person is told and can open it.
            let host = navigationAction.sourceFrame.securityOrigin.host
            if !popupsAllowed(on: host, in: source) {
                if let source, webView.window != nil { blockedPopup(navigationAction.request, host: host, from: source) }
                return nil
            }
        }
        let newPage = makePage(profileID: source?.profileID, configuration: configuration,
                               isPrivate: source?.isPrivate ?? false)
        newPage.openedByPage = true
        onNewPage?(newPage, source)
        return newPage.webView
    }

    /// Whether WebKit's `_isUserInitiated` can be read. If a later WebKit drops it, Aureo leaves pop-up blocking
    /// to WebKit as before (silent), rather than guessing.
    static let decidesPopups = WKNavigationAction.instancesRespond(to: NSSelectorFromString("_isUserInitiated"))

    /// WebKit's own answer to "did a click (or key press) allow this window?": true within its gesture rules
    /// (the click itself, short timers, a quick fetch), false once that has run out (measured: 1.5 s later).
    static func clickOpenedWindow(_ action: WKNavigationAction) -> Bool { flag("_isUserInitiated", of: action) }

    /// Whether a server sent this load on. False if WebKit can't say: then a redirect counts as the page's own load.
    static func isRedirect(_ action: WKNavigationAction) -> Bool { flag("_isRedirect", of: action) }

    private static func flag(_ name: String, of action: WKNavigationAction) -> Bool {
        let sel = NSSelectorFromString(name)
        guard action.responds(to: sel) else { return false }
        typealias Getter = @convention(c) (AnyObject, Selector) -> Bool
        return unsafeBitCast(action.method(for: sel), to: Getter.self)(action, sel)
    }

    /// A blocked pop-up on a page that is on screen: the address box shows its site button, and the site panel
    /// drops out of it by itself, offering to open it (in a tab beside the source, with the source's logins: a
    /// copy of its configuration) or to allow the site from now on (SitePanel.swift).
    private func blockedPopup(_ request: URLRequest, host: String, from source: Page) {
        if Self.popupOpensSomething(request) {
            source.blockedPopups.append((request, host))
            if source.blockedPopups.count > 10 { source.blockedPopups.removeFirst() }
        } else {
            source.blockedBlankHosts.append(host)
            if source.blockedBlankHosts.count > 10 { source.blockedBlankHosts.removeFirst() }
        }
        source.changed()
        SitePanel.present(for: source, byItself: true)
    }

    /// False for a blank window the page meant to fill in itself: there is nothing to open later.
    private static func popupOpensSomething(_ request: URLRequest) -> Bool {
        request.url.map { !["", "about"].contains(($0.scheme ?? "").lowercased()) } ?? false
    }

    /// Opens a pop-up Aureo blocked, as a tab beside its source with a copy of the source's configuration (same
    /// logins; a private page's stays private). Taken off the source's blocked list.
    func openBlockedPopup(_ request: URLRequest, from source: Page) {
        if let i = source.blockedPopups.firstIndex(where: { $0.request == request }) {
            source.blockedPopups.remove(at: i)
            source.changed()
        }
        guard let cfg = source.webView.configuration.copy() as? WKWebViewConfiguration else { return }
        let newPage = makePage(profileID: source.profileID, configuration: cfg, isPrivate: source.isPrivate)
        newPage.openedByPage = true
        onNewPage?(newPage, source)
        newPage.webView.load(request)
    }

    /// Opens every pop-up `source` blocked, oldest first.
    func openBlockedPopups(from source: Page) {
        source.blockedPopups.map(\.request).forEach { openBlockedPopup($0, from: source) }
    }

    /// Whether pages on `host` may open windows without a fresh click (Settings ▸ Privacy ▸ Pop-ups allowed on).
    /// In a private window, per-window overrides in `SiteRules` take precedence and never touch `settings.json`.
    func popupsAllowed(on host: String?, in page: Page? = nil) -> Bool {
        let privateStore = page.flatMap { SiteRules.privateStore(of: $0.webView, isPrivate: $0.isPrivate) }
        return SiteRules.applies(.popupsAllowed, to: host, privateStore: privateStore)
    }

    /// Lets pages on `host` (and its subdomains) open pop-ups from now on.
    /// Private windows record this only in memory for that window's store.
    func allowPopups(on host: String, in page: Page? = nil) {
        let h = host.lowercased()
        guard !h.isEmpty else { return }
        if let page, let privateStore = SiteRules.privateStore(of: page.webView, isPrivate: page.isPrivate) {
            SiteRules.set(.popupsAllowed, true, for: h, privateStore: privateStore)
            return
        }
        guard !Site.host(h, isIn: Settings.current.popupAllowedSites) else { return }
        Settings.current.popupAllowedSites.append(h)
        Settings.current.save()
    }

    /// Blocks pop-ups on `host` again: removes every allow-list entry that covers it (the site itself or a
    /// parent domain written in the list, or the bare brand name).
    func blockPopups(on host: String, in page: Page? = nil) {
        let h = host.lowercased()
        guard !h.isEmpty else { return }
        if let page, let privateStore = SiteRules.privateStore(of: page.webView, isPrivate: page.isPrivate) {
            SiteRules.set(.popupsAllowed, false, for: h, privateStore: privateStore)
            return
        }
        Settings.current.popupAllowedSites.removeAll { Site.host(h, isIn: [$0]) }
        Settings.current.save()
    }

    func webViewDidClose(_ webView: WKWebView) {
        if let p = page(webView) { onPageClosed?(p) }
    }

    // MARK: Dialogs

    /// Shows a page's dialog as a sheet on its own window. A tab that isn't on screen gets an immediate "Cancel":
    /// an app-wide modal dialog would freeze all of Sorrel and appear over whatever site is in front.
    private func sheet(_ alert: NSAlert, for webView: WKWebView, completion: @escaping (NSApplication.ModalResponse) -> Void) {
        guard let window = webView.window else { completion(.cancel); return }
        alert.beginSheetModal(for: window, completionHandler: completion)
    }

    /// Dialogs each page has shown since it loaded, and pages the person silenced (until they navigate).
    private var dialogCounts: [ObjectIdentifier: Int] = [:]
    private var silencedPages: Set<ObjectIdentifier> = []

    /// alert/confirm/prompt: from the second dialog on, offer to stop this page showing more.
    private func pageDialog(_ alert: NSAlert, for webView: WKWebView, completion: @escaping (NSApplication.ModalResponse) -> Void) {
        let id = ObjectIdentifier(webView)
        if silencedPages.contains(id) { completion(.cancel); return }
        let shown = dialogCounts[id, default: 0]
        dialogCounts[id] = shown + 1
        if shown >= 1 {
            alert.showsSuppressionButton = true
            alert.suppressionButton?.title = "Don’t let this page show more dialogs"
        }
        sheet(alert, for: webView) { [weak self] response in
            if alert.showsSuppressionButton, alert.suppressionButton?.state == .on { self?.silencedPages.insert(id) }
            completion(response)
        }
    }

    func webView(_ webView: WKWebView, runJavaScriptAlertPanelWithMessage message: String,
                 initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping () -> Void) {
        let alert = NSAlert()
        alert.messageText = frame.request.url?.host ?? "This page says"
        alert.informativeText = message
        alert.addButton(withTitle: "OK")
        pageDialog(alert, for: webView) { _ in completionHandler() }
    }

    func webView(_ webView: WKWebView, runJavaScriptConfirmPanelWithMessage message: String,
                 initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping (Bool) -> Void) {
        let alert = NSAlert()
        alert.messageText = frame.request.url?.host ?? "This page says"
        alert.informativeText = message
        alert.addButton(withTitle: "OK")
        alert.addButton(withTitle: "Cancel")
        pageDialog(alert, for: webView) { completionHandler($0 == .alertFirstButtonReturn) }
    }

    func webView(_ webView: WKWebView, runJavaScriptTextInputPanelWithPrompt prompt: String, defaultText: String?,
                 initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping (String?) -> Void) {
        let alert = NSAlert()
        alert.messageText = frame.request.url?.host ?? "This page says"
        alert.informativeText = prompt
        let field = NSTextField(frame: NSRect(x: 0, y: 0, width: 280, height: 24))
        field.stringValue = defaultText ?? ""
        alert.accessoryView = field
        alert.addButton(withTitle: "OK")
        alert.addButton(withTitle: "Cancel")
        pageDialog(alert, for: webView) { completionHandler($0 == .alertFirstButtonReturn ? field.stringValue : nil) }
    }

    func webView(_ webView: WKWebView, runOpenPanelWith parameters: WKOpenPanelParameters,
                 initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping ([URL]?) -> Void) {
        // Hidden/background tabs cannot open an app-modal file picker over another tab.
        guard let window = webView.window else { completionHandler(nil); return }
        let panel = NSOpenPanel()
        panel.allowsMultipleSelection = parameters.allowsMultipleSelection
        panel.canChooseDirectories = parameters.allowsDirectories
        panel.canChooseFiles = true
        panel.beginSheetModal(for: window) { completionHandler($0 == .OK ? panel.urls : nil) }
    }

    func webView(_ webView: WKWebView, requestMediaCapturePermissionFor origin: WKSecurityOrigin,
                 initiatedByFrame frame: WKFrameInfo, type: WKMediaCaptureType,
                 decisionHandler: @escaping (WKPermissionDecision) -> Void) {
        let what: String
        switch type {
        case .camera: what = "camera"
        case .microphone: what = "microphone"
        case .cameraAndMicrophone: what = "camera and microphone"
        @unknown default: what = "camera or microphone"
        }
        // Keyed by who asks and which site they are embedded in, so a grant to a video-call site
        // doesn't carry over to another site that embeds it. Private windows always ask.
        let isPrivate = page(webView)?.isPrivate ?? true
        let key = "\(origin.protocol)://\(origin.host):\(origin.port)|\(webView.committedURL?.host ?? "")|\(what)"
        if !isPrivate, let granted = mediaGrants[key] {
            decisionHandler(granted ? .grant : .deny)
            return
        }
        guard webView.window != nil else { decisionHandler(.deny); return }   // hidden tabs can't ask
        let alert = NSAlert()
        let top = webView.committedURL?.host ?? origin.host
        alert.messageText = "Allow \(origin.host) to use your \(what)?"
        alert.informativeText = (top == origin.host ? "" : "It is part of \(top). ")
            + (isPrivate ? "In a private window Aureo asks every time." : "Aureo remembers this choice until you quit.")
        alert.addButton(withTitle: "Allow")
        alert.addButton(withTitle: "Don’t Allow")
        sheet(alert, for: webView) { [weak self] response in
            let granted = response == .alertFirstButtonReturn
            if !isPrivate { self?.mediaGrants[key] = granted }
            decisionHandler(granted ? .grant : .deny)
        }
    }

    // MARK: Location

    // WebKit asks through its private UI-delegate methods (the ones Safari implements). Without them every page
    // was silently refused. Off unless the person says yes: a hidden tab, a closed window or no answer all mean no.
    // Nothing is remembered: WebKit keeps a yes only for the page that asked, so a reload or the next visit asks
    // again. Same behaviour in private windows.
    // This one answers with a three-way WKPermissionDecision (prompt 0, grant 1, deny 2), not a Bool. It was typed
    // Bool until 2026-12-04: "Allow" (1) happened to mean grant, but "Don't Allow" (0) meant "prompt" (WebKit's own
    // alert) and could carry stray high bits, leaving the page hanging. Always answer grant or deny explicitly.
    @objc(_webView:requestGeolocationPermissionForOrigin:initiatedByFrame:decisionHandler:)
    func locationRequest(_ webView: WKWebView, origin: WKSecurityOrigin, frame: WKFrameInfo,
                         decisionHandler: @escaping (WKPermissionDecision) -> Void) {
        askForLocation(webView, asker: origin.host) { decisionHandler($0 ? .grant : .deny) }
    }

    /// Older WebKit spelling of the same question; WebKit uses the one above when both exist.
    @objc(_webView:requestGeolocationPermissionForFrame:decisionHandler:)
    func locationRequest(_ webView: WKWebView, frame: WKFrameInfo, decisionHandler: @escaping (Bool) -> Void) {
        askForLocation(webView, asker: frame.securityOrigin.host, decisionHandler)
    }

    /// Web view -> answers waiting on the location question showing in it (a page can ask again before answering).
    private var locationAsks: [ObjectIdentifier: [(Bool) -> Void]] = [:]
    /// Test runs: the last location question and what to answer it (never shows a sheet).
    private(set) var lastLocationPrompt: String?
    var debugLocationAnswer: Bool?
    private(set) var debugLocationAsks = 0

    private func askForLocation(_ webView: WKWebView, asker: String, _ decisionHandler: @escaping (Bool) -> Void) {
        let id = ObjectIdentifier(webView)
        if locationAsks[id] != nil { locationAsks[id]?.append(decisionHandler); return }
        guard webView.window != nil else { decisionHandler(false); return }   // hidden tabs can't ask
        let site = asker.isEmpty ? "This page" : asker
        let top = webView.committedURL?.host ?? asker
        let message = "Allow \(site) to use your location?"
        if isQuietTest {
            debugLocationAsks += 1
            lastLocationPrompt = message
            let finish = { [weak self] (granted: Bool) in
                decisionHandler(granted)
                self?.noteLocationAnswer(granted, in: webView)
            }
            if debugLocationAnswer == true { GeolocationProvider.shared.prepare(finish) } else { finish(false) }
            return
        }
        let alert = NSAlert()
        alert.messageText = message
        alert.informativeText = (top == asker || top.isEmpty ? "" : "It is part of \(top). ")
            + "It can use your location until you leave or reload the page. Aureo will ask again next time."
        alert.addButton(withTitle: "Don’t Allow")   // first button = Return key: the safe answer
        alert.addButton(withTitle: "Allow")
        locationAsks[id] = [decisionHandler]
        sheet(alert, for: webView) { [weak self] response in
            let finish = { (granted: Bool) in
                let waiting = self?.locationAsks.removeValue(forKey: id) ?? [decisionHandler]
                waiting.forEach { $0(granted) }
                self?.noteLocationAnswer(granted, in: webView)
            }
            // A yes waits for macOS's own one-time question about Aureo first: the page's timeout starts the
            // moment WebKit hears yes (GeolocationProvider.prepare).
            if response == .alertSecondButtonReturn { GeolocationProvider.shared.prepare(finish) } else { finish(false) }
        }
    }

    /// The site panel shows how the page's question was answered, for as long as WebKit keeps that answer
    /// (until the page reloads or navigates). Nothing else reads it.
    private func noteLocationAnswer(_ granted: Bool, in webView: WKWebView) {
        guard let p = page(webView) else { return }
        p.locationStatus = granted ? .allowed : .denied
        p.changed()
    }

    /// A yes in Aureo does nothing if macOS itself keeps Location Services from Aureo; say where to change it.
    /// Told by `GeolocationProvider` when a page that was allowed starts asking for positions.
    func warnMacLocationOff() {
        onToast?("Location is off for Aureo in System Settings ▸ Privacy & Security ▸ Location Services")
    }

    // MARK: Context-menu downloads

    /// "Download Image" and "Download Linked File" in the page's right-click menu. WebKit creates the download
    /// and hands it to this private UI-delegate method (the one Safari implements); without it the download had
    /// no delegate, never got a destination, and nothing happened (e.g. images in search results).
    /// The person chose the menu item, so it counts as clicked: no "allow downloads" question. Private pages'
    /// downloads stay private (`chooseDestination` reads the web view's page).
    @objc(_webView:contextMenuDidCreateDownload:)
    func contextMenuDidCreateDownload(_ webView: WKWebView, download: WKDownload) {
        downloadViews.setObject(webView, forKey: download)
        sorrelStartedDownloads.insert(ObjectIdentifier(download))
        download.delegate = self
    }

    // MARK: Downloads

    func download(_ download: WKDownload, decideDestinationUsing response: URLResponse,
                  suggestedFilename: String, completionHandler: @escaping (URL?) -> Void) {
        let emptyTab = emptyDownloadTabs.object(forKey: download)
        emptyDownloadTabs.removeObject(forKey: download)
        let finish: (URL?) -> Void = { [weak self] destination in
            completionHandler(destination)
            if let emptyTab { DispatchQueue.main.async { self?.closeAfterDownload(emptyTab) } }
        }
        // A download the person didn't click for needs their OK, once per site until Sorrel quits.
        let started = sorrelStartedDownloads.remove(ObjectIdentifier(download)) != nil
        let webView = downloadViews.object(forKey: download) ?? download.webView
        downloadViews.removeObject(forKey: download)
        // The page that asked; a tab with nothing in it yet (opened just for this file) has no address, so then
        // the address the file comes from.
        let site = [download.webView?.committedURL?.host, download.originatingFrame.securityOrigin.host, response.url?.host]
            .compactMap { $0?.lowercased() }.first { !$0.isEmpty } ?? ""
        if started || download.isUserInitiated || hasDownloadGrant(site, in: webView) {
            chooseDestination(for: download, in: webView, response: response, suggestedFilename: suggestedFilename, completionHandler: finish)
            return
        }
        let source = site.isEmpty ? "a page" : site
        guard let webView, webView.window != nil, !downloadPromptOpen, !isQuietTest else {
            // Hidden tabs and repeated requests don't get to ask (tests record it instead of asking).
            if isQuietTest { lastDownloadPrompt = "\(site): \(suggestedFilename)" }
            let message = downloadPromptOpen
                ? "Blocked an additional download while another is awaiting approval"
                : "Blocked a download from \(source) because its tab isn’t visible"
            rejectDownload(download, message: message, completionHandler: finish)
            return
        }
        let name = suggestedFilename.isEmpty ? "a file" : "“\(suggestedFilename)”"
        let alert = NSAlert()
        alert.messageText = "Allow \(site.isEmpty ? "this page" : site) to download files?"
        alert.informativeText = "It wants to save \(name) to your Downloads folder."
        alert.addButton(withTitle: "Allow")
        alert.addButton(withTitle: "Don’t Allow")
        downloadPromptOpen = true
        sheet(alert, for: webView) { [weak self] answer in
            guard let self else { finish(nil); return }
            self.downloadPromptOpen = false
            guard answer == .alertFirstButtonReturn else {
                let message = answer == .alertSecondButtonReturn ? "Download not allowed" : "Download cancelled"
                self.rejectDownload(download, message: message, completionHandler: finish)
                return
            }
            self.grantDownload(site, in: webView)
            self.chooseDestination(for: download, in: webView, response: response, suggestedFilename: suggestedFilename, completionHandler: finish)
        }
    }

    /// WebKit reports a nil destination as a failure. Keep Aureo's reason for refusing it on screen.
    private func rejectDownload(_ download: WKDownload, message: String, completionHandler: (URL?) -> Void) {
        rejectedDownloads.add(download)
        onToast?(message)
        completionHandler(nil)
    }

    /// What a quiet test saw instead of the download prompt.
    private(set) var lastDownloadPrompt: String?

    /// Strips control characters, Unicode BiDi overrides (RTLO spoofing), path separators, and leading dots.
    static func safeDownloadFilename(_ suggested: String) -> String {
        var scalars = String.UnicodeScalarView()
        for u in suggested.unicodeScalars {
            let v = u.value
            let isControl = v < 0x20 || v == 0x7F || (v >= 0x80 && v <= 0x9F)
            let isBidi = (v >= 0x202A && v <= 0x202E) || (v >= 0x2066 && v <= 0x2069)
                || v == 0x200E || v == 0x200F || v == 0x061C
            if isControl || isBidi { continue }
            if u == "/" || u == ":" { scalars.append("_") } else { scalars.append(u) }
        }
        var name = String(scalars).trimmingCharacters(in: .whitespacesAndNewlines)
        while name.hasPrefix(".") { name.removeFirst() }
        name = name.trimmingCharacters(in: .whitespacesAndNewlines)
        return name.isEmpty ? "download" : String(name.prefix(200))
    }

    private func chooseDestination(for download: WKDownload, in webView: WKWebView?, response: URLResponse,
                                   suggestedFilename: String, completionHandler: @escaping (URL?) -> Void) {
        var dir = Sandbox.downloads
        if let override = ProcessInfo.processInfo.environment["SORREL_DOWNLOADS"] {   // testing: never write to the real folder
            dir = URL(fileURLWithPath: override, isDirectory: true)
        }
        let name = Self.safeDownloadFilename(suggestedFilename)
        let ext = (name as NSString).pathExtension
        let stem = (name as NSString).deletingPathExtension
        var dest = dir.appendingPathComponent(name)
        var n = 2
        // A download that is still on its way may not have made its file yet: its name is taken all the same.
        // Compared as a Mac disk does, where "Report.pdf" and "report.pdf" are one file.
        func key(_ url: URL) -> String { url.path.precomposedStringWithCanonicalMapping.lowercased() }
        let promised = Set(downloadDestinations.values.map(key))
        while promised.contains(key(dest)) || FileManager.default.fileExists(atPath: dest.path) {
            dest = dir.appendingPathComponent(ext.isEmpty ? "\(stem) \(n)" : "\(stem) \(n).\(ext)")
            n += 1
        }
        downloadDestinations[ObjectIdentifier(download)] = dest
        let isPrivate = webView.flatMap({ page($0) })?.isPrivate == true
        if isPrivate { privateDownloads.insert(ObjectIdentifier(download)) }
        let record = DownloadRecord(file: dest)
        record.download = download
        record.isPrivate = isPrivate
        if isPrivate { record.privateData = webView?.configuration.websiteDataStore }
        record.total = max(0, response.expectedContentLength)
        record.observation = download.progress.observe(\.fractionCompleted) { [weak record] progress, _ in
            let value = progress.fractionCompleted
            let done = progress.completedUnitCount, total = progress.totalUnitCount
            DispatchQueue.main.async {
                guard let record else { return }
                record.received = done
                if total > 0 { record.total = total }
                guard abs(value - record.fraction) >= 0.01 || value >= 1 else { return }
                record.fraction = value
                NotificationCenter.default.post(name: .sorrelDownloads, object: nil)
            }
        }
        record.shownInWindow = onDownloadStarted?(record, webView) ?? false
        downloads.insert(record, at: 0)
        if downloads.count > 40 { downloads.removeLast() }
        NotificationCenter.default.post(name: .sorrelDownloads, object: nil)
        if !record.shownInWindow { onToast?("Downloading \(dest.lastPathComponent)…") }
        completionHandler(dest)
    }

    func downloadDidFinish(_ download: WKDownload) {
        guard let dest = downloadDestinations.removeValue(forKey: ObjectIdentifier(download)) else { return }
        let isPrivate = privateDownloads.remove(ObjectIdentifier(download)) != nil
        let source = download.originalRequest?.url
        let origin = download.webView?.committedURL
        // The row stays "downloading" until the file has its final marking, so it can't be opened half-way.
        DispatchQueue.global(qos: .utility).async {
            Self.requarantine(dest, source: source, origin: origin, isPrivate: isPrivate)
            DispatchQueue.main.async { [weak self] in self?.finishDownload(download, at: dest) }
        }
    }

    private func finishDownload(_ download: WKDownload, at dest: URL) {
        if let r = record(for: download) {
            r.state = .done
            r.observation = nil
            r.fraction = 1
            r.finished = Date()
            if let size = (try? dest.resourceValues(forKeys: [.fileSizeKey]))?.fileSize { r.received = Int64(size) }
            r.total = r.received
            downloadsChanged(save: true)
        }
        // The strip shows a finished download with a tick; other windows' downloads still get a toast.
        let rec = record(for: download)
        if rec?.shownInWindow != true { onToast?("Downloaded \(dest.lastPathComponent)") }
        // Never broadcast private download file paths system-wide.
        if rec?.isPrivate != true {
            DistributedNotificationCenter.default().post(
                name: Notification.Name("com.apple.DownloadFileFinished"), object: dest.path)
        }
    }

    /// Marks a downloaded file as coming from the internet, as Safari does. macOS then checks apps and
    /// installers with Gatekeeper and warns before opening them. Private downloads leave out the addresses,
    /// since macOS keeps a log of where quarantined files came from.
    ///
    /// Under the App Sandbox, the file WebKit writes arrives with macOS's "hard" quarantine (flags 0087: the 0x0004
    /// bit, which Safari's 0081/0083 never carry), which stops downloaded apps opening, and the sandbox refuses to
    /// change that marking (EPERM). So Aureo writes the bytes into a fresh file (which the sandbox marks 0082), gives
    /// it the download marking (result 0083, as Safari's) and swaps it into place. If anything fails, the original
    /// file stays as it was: still quarantined, only more strictly.
    private static func requarantine(_ file: URL, source: URL?, origin: URL?, isPrivate: Bool) {
        let before = quarantineFlags(file)
        let fm = FileManager.default
        let temp = file.deletingLastPathComponent().appendingPathComponent(".birch-\(UUID().uuidString).download")
        var ok = false
        defer {
            if !ok { try? fm.removeItem(at: temp) }
            if isQuietTest {
                FileHandle.standardError.write("download: quarantine before=\(before) after=\(quarantineFlags(file)) rewritten=\(ok)\n".data(using: .utf8)!)
            }
        }
        guard let input = try? FileHandle(forReadingFrom: file), fm.createFile(atPath: temp.path, contents: nil),
              let output = try? FileHandle(forWritingTo: temp) else { return }
        do {
            defer { try? input.close(); try? output.close() }
            while let chunk = try input.read(upToCount: 4 << 20), !chunk.isEmpty { try output.write(contentsOf: chunk) }
            try output.synchronize()
        } catch { return }
        // Keep the original's permissions (an executable stays executable).
        if let perms = (try? fm.attributesOfItem(atPath: file.path))?[.posixPermissions] {
            try? fm.setAttributes([.posixPermissions: perms], ofItemAtPath: temp.path)
        }
        var props: [String: Any] = (try? temp.resourceValues(forKeys: [.quarantinePropertiesKey]))?.quarantineProperties ?? [:]
        props[kLSQuarantineAgentNameKey as String] = "Aureo"
        props[kLSQuarantineTypeKey as String] = kLSQuarantineTypeWebDownload as String
        props[kLSQuarantineDataURLKey as String] = nil
        props[kLSQuarantineOriginURLKey as String] = nil
        if !isPrivate {
            if let source { props[kLSQuarantineDataURLKey as String] = source }
            if let origin, origin.scheme?.hasPrefix("http") == true { props[kLSQuarantineOriginURLKey as String] = origin }
        }
        var values = URLResourceValues()
        values.quarantineProperties = props
        var marked = temp
        // Never swap in a file that lost its quarantine: it must carry the download bit (0x0001).
        guard (try? marked.setResourceValues(values)) != nil,
              let flags = UInt32(quarantineFlags(temp), radix: 16), flags & 0x1 != 0 else { return }
        ok = rename(temp.path, file.path) == 0
    }

    /// The flags field of a file's quarantine attribute ("0083"), or "none".
    static func quarantineFlags(_ file: URL) -> String {
        var buf = [CChar](repeating: 0, count: 512)
        let n = getxattr(file.path, "com.apple.quarantine", &buf, buf.count - 1, 0, 0)
        guard n > 0 else { return "none" }
        return String(String(cString: buf).prefix { $0 != ";" })
    }

    func download(_ download: WKDownload, didFailWithError error: Error, resumeData: Data?) {
        downloadViews.removeObject(forKey: download)
        privateDownloads.remove(ObjectIdentifier(download))
        downloadDestinations.removeValue(forKey: ObjectIdentifier(download))
        if rejectedDownloads.contains(download) {
            rejectedDownloads.remove(download)
            return
        }
        let downloadRecord = record(for: download)
        if let downloadRecord {
            downloadRecord.state = .failed
            downloadRecord.observation = nil
            downloadRecord.finished = Date()
            NotificationCenter.default.post(name: .sorrelDownloads, object: nil)
        }
        if downloadRecord?.cancelled == true {
            onToast?("Download cancelled")
        } else {
            let error = error as NSError
            let stopped = error.domain == NSURLErrorDomain && error.code == NSURLErrorCancelled
            let reason = stopped ? "The transfer stopped before it finished." : error.localizedDescription
            onToast?("Download failed: \(reason)")
        }
    }
}
