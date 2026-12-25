import AppKit

// MARK: - Test mode

/// True for automated test runs (SORREL_SNAPSHOT is set). Test runs stay in the background:
/// no Dock icon, no taking focus, window opened behind everything else. SORREL_LOUD turns this off.
let isQuietTest: Bool = {
    let env = ProcessInfo.processInfo.environment
    return env["SORREL_SNAPSHOT"] != nil && env["SORREL_LOUD"] == nil
}()

/// Brings Sorrel to the front, except during quiet test runs.
func bringAppForward() {
    if !isQuietTest { NSApp.activate(ignoringOtherApps: true) }
}

/// Hands memory that has been freed back to macOS straight away.
/// Loading an extension's rules allocates a lot briefly; once that work is done the freed pages
/// otherwise stay charged to Sorrel until the system comes under memory pressure.
func releaseFreedMemory() {
    if ProcessInfo.processInfo.environment["SORREL_NO_RELIEF"] != nil { return }   // testing: measure without it
    malloc_zone_pressure_relief(nil, 0)
}

/// True when a test run points at a scratch profile (SORREL_HOME).
let isTestProfile: Bool = !(ProcessInfo.processInfo.environment["SORREL_HOME"] ?? "").isEmpty

/// True for build/SorrelTest.app (bundle id app.sorrel.browser.test): its own container, preferences and
/// site data, so nothing a test does can reach the owner's. Every test run uses it (see CLAUDE.md, Testing).
let isTestBuild: Bool = Bundle.main.bundleIdentifier?.hasSuffix(".test") == true

// MARK: - Sandbox

/// Sorrel runs in the macOS App Sandbox (Resources/Sorrel.entitlements). Inside it, the home folder that
/// Foundation reports (NSHomeDirectory, homeDirectoryForCurrentUser, ~/Library) is the app's container,
/// ~/Library/Containers/<bundle id>/Data. Use these for anything that means the person's real folders.
enum Sandbox {
    static let isOn = ProcessInfo.processInfo.environment["APP_SANDBOX_CONTAINER_ID"] != nil
    /// The person's real home folder, inside or outside the sandbox.
    static let realHome: URL = {
        if let pw = getpwuid(getuid()), let dir = pw.pointee.pw_dir {
            return URL(fileURLWithPath: String(cString: dir), isDirectory: true)
        }
        return FileManager.default.homeDirectoryForCurrentUser
    }()
    /// ~/Downloads by its real path (in the container it is a symlink; Finder and icons want the real one).
    static var downloads: URL {
        FileManager.default.urls(for: .downloadsDirectory, in: .userDomainMask)[0].resolvingSymlinksInPath()
    }
}

// MARK: - Paths

enum Paths {
    /// The profile folder's name in Application Support. The test build uses its own name as well, so even an
    /// unsandboxed copy of it can never open the owner's profile.
    static let profileName = isTestBuild ? "Sorrel Test" : "Sorrel"
    static let support: URL = {
        let base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
        var dir = base.appendingPathComponent(profileName, isDirectory: true)
        // SORREL_HOME points a test run at a throwaway folder instead of the real profile.
        if let override = ProcessInfo.processInfo.environment["SORREL_HOME"], !override.isEmpty {
            dir = URL(fileURLWithPath: override, isDirectory: true)
        }
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        return dir
    }()
    static var state: URL { support.appendingPathComponent("state.json") }
    /// Never silently discard a file that could not be read: a copy stays beside it as
    /// "<name>.unreadable-<unix seconds>.json" before anything overwrites it.
    static func keepUnreadable(_ file: URL) {
        guard FileManager.default.fileExists(atPath: file.path) else { return }
        let name = file.deletingPathExtension().lastPathComponent
        let backup = support.appendingPathComponent("\(name).unreadable-\(Int(Date().timeIntervalSince1970)).json")
        try? FileManager.default.copyItem(at: file, to: backup)
    }
    static var archive: URL { support.appendingPathComponent("archive.json") }
    static var zoom: URL { support.appendingPathComponent("zoom.json") }
    static var history: URL { support.appendingPathComponent("history.json") }
    static var settings: URL { support.appendingPathComponent("settings.json") }
    static var keybindings: URL { support.appendingPathComponent("keybindings.json") }
    static var keybindingDefaults: URL { support.appendingPathComponent("keybindings.default.json") }
    static var bangs: URL { support.appendingPathComponent("bangs.json") }
    static let favicons: URL = {
        let dir = support.appendingPathComponent("favicons", isDirectory: true)
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        return dir
    }()
}

// MARK: - Settings

struct Settings: Codable {
    var searchEngineName = "DuckDuckGo"
    var searchEngineURL = "https://duckduckgo.com/?q=%s"
    var stripTrackingParameters = true
    /// Try every plain http:// site over https:// first, and warn before opening one that has no secure version.
    var httpsFirst = true
    /// Block ads and trackers with EasyList and EasyPrivacy.
    var blockAds = true
    /// Also hide cookie-consent notices. Off by default: it can occasionally break a site.
    var blockCookieNotices = false
    /// Sites where blocking is turned off.
    var blockingDisabledSites: [String] = []
    /// Whether uBlock Origin Lite has the list above (BlockerLink.swift): "new" before the first exchange,
    /// "pending" when a change couldn't reach it yet, "done" once both agree.
    var blockingSitesSync = "new"
    /// Sites whose own JavaScript doesn't run. Empty by default: most sites need it.
    var scriptsBlockedSites: [String] = []
    /// A YouTube video playing in the background isn't stopped to ask "Continue watching?". On by default: nothing
    /// leaves the Mac, and a paused video stays paused.
    var youtubeKeepPlaying = true
    /// Hide Shorts on YouTube. Off by default: a matter of taste.
    var youtubeHideShorts = false
    /// Hide the suggested videos beside and at the end of a YouTube video. Off by default: a matter of taste.
    var youtubeHideSuggested = false
    /// Sites whose pages may open new tabs or windows without a fresh click (e.g. after waiting on their server).
    /// Empty by default: elsewhere such pop-ups are blocked, with a notice offering to open them.
    var popupAllowedSites: [String] = []
    /// Unpinned and pinned tabs left alone this long are unloaded to save memory, and reload when opened. 0 = never.
    var sleepTabsAfterMinutes = 120.0
    /// Suggest searches while typing. Off by default: it sends each keystroke to the search engine.
    var searchSuggestions = false
    /// Keep the built-in uBlock Origin Lite up to date from its official releases.
    var autoUpdateBlocker = true
    /// Look for new Sorrel releases every few hours (Updater.swift). Manual checks work either way.
    var checkForUpdates = true
    /// Install a downloaded update quietly the next time Sorrel quits, without the "update ready" card in the
    /// sidebar (the card's "Update automatically" box, and Settings ▸ General). Off by default.
    var installUpdatesAutomatically = false
    /// Which extensions are switched on, by id. Missing = on for the bundled one, off for the rest.
    var extensionStates: [String: Bool] = [:]
    /// Extra access the person approved when an extension asked for it, by extension id
    /// ("perm:<name>", "match:<pattern>", "url:<address>"). What a manifest requires is granted on switch-on.
    var extensionGrants: [String: [String]] = [:]
    /// What each extension's manifest required when the person switched it on (or later approved), by extension id,
    /// in the same "perm:"/"match:" form. An update that asks for more is held until the person agrees.
    var extensionApproved: [String: [String]] = [:]
    /// Unpinned tabs untouched for this many hours are archived. 0 = never.
    var archiveAfterHours = 24.0
    /// Control+Tab visits recent tabs first. On by default so a quick press returns to the last tab.
    var controlTabUsesRecency = true
    /// Pages not visited for this many days are dropped from history, as in Safari. 0 = keep them until cleared.
    var removeHistoryAfterDays = 0.0
    /// Empty WebKit's cache of images and files each time Sorrel quits. Cookies and logins are kept.
    var emptyCacheOnQuit = false
    var fallbackBrowser = "Helium"
    var externalLinksOpenInMiniWindow = true
    /// Clicking a link that leads to another site opens it as a preview over the page, from any tab.
    var peekLinksFromAllTabs = true
    /// The same, but only from pinned tabs and favorites. Used when peekLinksFromAllTabs is off.
    var peekLinksFromPinnedTabs = true
    /// Pages on these sites never open previews; their links open in the tab as usual.
    /// A bare name ("google") covers every country version; a full domain covers that domain.
    /// The search engine set above is always included.
    var peekExcludedSites = ["google", "bing", "yahoo", "yandex", "baidu", "duckduckgo.com", "search.brave.com",
                             "kagi.com", "startpage.com", "ecosia.org", "qwant.com", "perplexity.ai",
                             "mojeek.com", "search.marginalia.nu"]
    /// How close to the window's left edge the cursor must be to reveal the hidden sidebar.
    var sidebarHoverEdgeWidth = 14.0
    /// Overshooting the left edge still reveals the sidebar if the cursor stops within this distance
    /// outside the window. 0 turns this off.
    var sidebarOvershootReach = 90.0
    var settingsVersion = 2
    /// Seconds to wait after the cursor leaves the revealed sidebar before it slides away.
    var sidebarHideDelay = 0.12
    /// How far past the sidebar's right edge the cursor can go before it counts as leaving.
    var sidebarExitTolerance = 14.0
    var sidebarAnimationDuration = 0.2
    /// Reveal the sidebar on hover even when Sorrel is not the frontmost app.
    var sidebarHoverWhenInactive = true
    /// Zoom for pages whose site has no zoom of its own (Settings ▸ Websites; ⌘0 returns to it). 1 = 100%, as Safari.
    var defaultPageZoom = 1.0
    /// Pages never draw text smaller than this many points (Settings ▸ Websites). 0 = no minimum, WebKit's default.
    var minimumFontSize = 0.0

    init() {}

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        let d = Settings()
        searchEngineName = try c.decodeIfPresent(String.self, forKey: .searchEngineName) ?? d.searchEngineName
        searchEngineURL = try c.decodeIfPresent(String.self, forKey: .searchEngineURL) ?? d.searchEngineURL
        stripTrackingParameters = try c.decodeIfPresent(Bool.self, forKey: .stripTrackingParameters) ?? d.stripTrackingParameters
        httpsFirst = try c.decodeIfPresent(Bool.self, forKey: .httpsFirst) ?? d.httpsFirst
        extensionGrants = try c.decodeIfPresent([String: [String]].self, forKey: .extensionGrants) ?? d.extensionGrants
        extensionApproved = try c.decodeIfPresent([String: [String]].self, forKey: .extensionApproved) ?? d.extensionApproved
        blockAds = try c.decodeIfPresent(Bool.self, forKey: .blockAds) ?? d.blockAds
        blockCookieNotices = try c.decodeIfPresent(Bool.self, forKey: .blockCookieNotices) ?? d.blockCookieNotices
        blockingDisabledSites = try c.decodeIfPresent([String].self, forKey: .blockingDisabledSites) ?? d.blockingDisabledSites
        blockingSitesSync = try c.decodeIfPresent(String.self, forKey: .blockingSitesSync) ?? d.blockingSitesSync
        scriptsBlockedSites = try c.decodeIfPresent([String].self, forKey: .scriptsBlockedSites) ?? d.scriptsBlockedSites
        youtubeKeepPlaying = try c.decodeIfPresent(Bool.self, forKey: .youtubeKeepPlaying) ?? d.youtubeKeepPlaying
        youtubeHideShorts = try c.decodeIfPresent(Bool.self, forKey: .youtubeHideShorts) ?? d.youtubeHideShorts
        youtubeHideSuggested = try c.decodeIfPresent(Bool.self, forKey: .youtubeHideSuggested) ?? d.youtubeHideSuggested
        popupAllowedSites = try c.decodeIfPresent([String].self, forKey: .popupAllowedSites) ?? d.popupAllowedSites
        archiveAfterHours = try c.decodeIfPresent(Double.self, forKey: .archiveAfterHours) ?? d.archiveAfterHours
        controlTabUsesRecency = try c.decodeIfPresent(Bool.self, forKey: .controlTabUsesRecency) ?? d.controlTabUsesRecency
        removeHistoryAfterDays = try c.decodeIfPresent(Double.self, forKey: .removeHistoryAfterDays) ?? d.removeHistoryAfterDays
        emptyCacheOnQuit = try c.decodeIfPresent(Bool.self, forKey: .emptyCacheOnQuit) ?? d.emptyCacheOnQuit
        extensionStates = try c.decodeIfPresent([String: Bool].self, forKey: .extensionStates) ?? d.extensionStates
        sleepTabsAfterMinutes = try c.decodeIfPresent(Double.self, forKey: .sleepTabsAfterMinutes) ?? d.sleepTabsAfterMinutes
        searchSuggestions = try c.decodeIfPresent(Bool.self, forKey: .searchSuggestions) ?? d.searchSuggestions
        autoUpdateBlocker = try c.decodeIfPresent(Bool.self, forKey: .autoUpdateBlocker) ?? d.autoUpdateBlocker
        checkForUpdates = try c.decodeIfPresent(Bool.self, forKey: .checkForUpdates) ?? d.checkForUpdates
        installUpdatesAutomatically = try c.decodeIfPresent(Bool.self, forKey: .installUpdatesAutomatically) ?? d.installUpdatesAutomatically
        fallbackBrowser = try c.decodeIfPresent(String.self, forKey: .fallbackBrowser) ?? d.fallbackBrowser
        externalLinksOpenInMiniWindow = try c.decodeIfPresent(Bool.self, forKey: .externalLinksOpenInMiniWindow) ?? d.externalLinksOpenInMiniWindow
        peekLinksFromPinnedTabs = try c.decodeIfPresent(Bool.self, forKey: .peekLinksFromPinnedTabs) ?? d.peekLinksFromPinnedTabs
        peekLinksFromAllTabs = try c.decodeIfPresent(Bool.self, forKey: .peekLinksFromAllTabs) ?? d.peekLinksFromAllTabs
        peekExcludedSites = try c.decodeIfPresent([String].self, forKey: .peekExcludedSites) ?? d.peekExcludedSites
        sidebarHoverEdgeWidth = try c.decodeIfPresent(Double.self, forKey: .sidebarHoverEdgeWidth) ?? d.sidebarHoverEdgeWidth
        sidebarHideDelay = try c.decodeIfPresent(Double.self, forKey: .sidebarHideDelay) ?? d.sidebarHideDelay
        sidebarExitTolerance = try c.decodeIfPresent(Double.self, forKey: .sidebarExitTolerance) ?? d.sidebarExitTolerance
        sidebarAnimationDuration = try c.decodeIfPresent(Double.self, forKey: .sidebarAnimationDuration) ?? d.sidebarAnimationDuration
        sidebarHoverWhenInactive = try c.decodeIfPresent(Bool.self, forKey: .sidebarHoverWhenInactive) ?? d.sidebarHoverWhenInactive
        sidebarOvershootReach = try c.decodeIfPresent(Double.self, forKey: .sidebarOvershootReach) ?? d.sidebarOvershootReach
        defaultPageZoom = try c.decodeIfPresent(Double.self, forKey: .defaultPageZoom) ?? d.defaultPageZoom
        minimumFontSize = try c.decodeIfPresent(Double.self, forKey: .minimumFontSize) ?? d.minimumFontSize
        settingsVersion = try c.decodeIfPresent(Int.self, forKey: .settingsVersion) ?? 1
    }

    static var current = Settings.load()

    static func load() -> Settings {
        if let data = try? Data(contentsOf: Paths.settings),
           var s = try? JSONDecoder().decode(Settings.self, from: data) {
            if s.settingsVersion < 2 {
                // The first build's 8pt reveal strip was too thin; widen it unless it was customized.
                if s.sidebarHoverEdgeWidth == 8 { s.sidebarHoverEdgeWidth = 14 }
                s.settingsVersion = 2
                s.save()
            }
            return s
        }
        Paths.keepUnreadable(Paths.settings)
        let s = Settings()
        s.save()
        return s
    }

    func save() {
        let enc = JSONEncoder()
        enc.outputFormatting = [.prettyPrinted, .sortedKeys, .withoutEscapingSlashes]
        if let data = try? enc.encode(self) { try? data.write(to: Paths.settings, options: .atomic) }
    }
}

// MARK: - Theme

struct Theme: Codable, Equatable {
    /// One to three hex colors.
    var colors: [String]
    /// Gradient direction in degrees.
    var angle: Double
    /// 0 = barely tinted, 1 = full color.
    var intensity: Double
    /// Film grain over the colours, 0…1 (Arc's noise slider). nil = `Theme.defaultGrain` (ThemeLook.swift).
    var grain: Double? = nil
    /// Restores vivid colours and dark-mode lightness, 0…1. nil = 0 to preserve existing spaces' soft look.
    var brightness: Double? = nil

    /// Arc's palette: its single colours and two-colour gradients, softened when drawn (ThemeLook.swift), with
    /// two deep ones for dark spaces.
    static let presets: [Theme] = [
        Theme(colors: ["#8978F9", "#6CBAD9"], angle: 315, intensity: 0.8),
        Theme(colors: ["#34E895"], angle: 300, intensity: 0.8),
        Theme(colors: ["#FE6F3E"], angle: 320, intensity: 0.8),
        Theme(colors: ["#F1535A"], angle: 320, intensity: 0.8, grain: 0.65),
        Theme(colors: ["#6CBAD9"], angle: 300, intensity: 0.85),
        Theme(colors: ["#E8F978", "#8978F9"], angle: 315, intensity: 0.85),
        Theme(colors: ["#F8D558", "#658AFA"], angle: 315, intensity: 0.85),
        Theme(colors: ["#DEDA31"], angle: 300, intensity: 0.78),
        Theme(colors: ["#2B3A67", "#51407A"], angle: 315, intensity: 0.95),
        Theme(colors: ["#F2EAE4", "#E2F1F1"], angle: 315, intensity: 1),
    ]

    /// Colors as drawn: each is softened and mixed toward a neutral base by the intensity, in OKLab (ThemeLook.swift).
    func resolvedColors(systemIsDark: Bool) -> [NSColor] {
        softLabs(dark: systemIsDark).map(\.color)
    }

    /// Whether text on top of this theme should be light.
    func isDark(systemIsDark: Bool) -> Bool {
        let cs = resolvedColors(systemIsDark: systemIsDark)
        let lum = cs.map { $0.luminance }.reduce(0, +) / CGFloat(cs.count)
        return lum < 0.55
    }
}

extension NSColor {
    convenience init?(hex: String) {
        var s = hex.trimmingCharacters(in: .whitespaces)
        if s.hasPrefix("#") { s.removeFirst() }
        guard s.count == 6, let v = UInt32(s, radix: 16) else { return nil }
        self.init(srgbRed: CGFloat((v >> 16) & 0xFF) / 255,
                  green: CGFloat((v >> 8) & 0xFF) / 255,
                  blue: CGFloat(v & 0xFF) / 255, alpha: 1)
    }

    var hexString: String {
        let c = usingColorSpace(.sRGB) ?? self
        return String(format: "#%02X%02X%02X",
                      Int(round(c.redComponent * 255)),
                      Int(round(c.greenComponent * 255)),
                      Int(round(c.blueComponent * 255)))
    }

    var luminance: CGFloat {
        let c = usingColorSpace(.sRGB) ?? self
        return 0.2126 * c.redComponent + 0.7152 * c.greenComponent + 0.0722 * c.blueComponent
    }
}

extension NSWindow {
    /// The radius macOS rounds this window's corners with, so inner panels can be concentric with it.
    var outerCornerRadius: CGFloat {
        let sel = Selector(("_cornerRadius"))
        if responds(to: sel), let n = value(forKey: "_cornerRadius") as? NSNumber, n.doubleValue > 0 {
            return CGFloat(n.doubleValue)
        }
        return 16
    }
}

func systemIsDark() -> Bool {
    NSApp.effectiveAppearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua
}

/// A view that draws a space's gradient, softened Arc-style, with the space's grain over it (ThemeLook.swift).
final class ThemeBackgroundView: NSView {
    private let gradient = CAGradientLayer()
    private let grain = CALayer()
    var cornerRadius: CGFloat = 0 { didSet { gradient.cornerRadius = cornerRadius } }
    private(set) var theme = Theme.presets[0]

    override init(frame: NSRect) {
        super.init(frame: frame)
        wantsLayer = true
        gradient.masksToBounds = true
        grain.backgroundColor = Grain.pattern
        grain.actions = ["bounds": NSNull(), "position": NSNull(), "frame": NSNull()]
        gradient.addSublayer(grain)
    }
    required init?(coder: NSCoder) { fatalError() }

    override func makeBackingLayer() -> CALayer { gradient }

    override func layout() {
        super.layout()
        Motion.layer(0) { grain.frame = gradient.bounds }
    }

    private static func ends(_ th: Theme) -> (CGPoint, CGPoint) {
        let rad = th.angle * .pi / 180
        let dx = CGFloat(cos(rad)) / 2, dy = CGFloat(sin(rad)) / 2
        return (CGPoint(x: 0.5 - dx, y: 0.5 - dy), CGPoint(x: 0.5 + dx, y: 0.5 + dy))
    }

    private func setGrain(_ amount: Double) {
        grain.opacity = Grain.opacity(amount)
        grain.isHidden = amount <= 0.001
    }

    func apply(_ theme: Theme, animated: Bool = false) {
        self.theme = theme
        let cs = theme.gradientStops(dark: systemIsDark()).map(\.cgColor)
        let (start, end) = Self.ends(theme)
        Motion.layer(animated ? 0.35 : 0) {
            gradient.colors = cs
            gradient.startPoint = start
            gradient.endPoint = end
            setGrain(theme.grainAmount)
        }
    }

    /// Shows a mix of two spaces' gradients, `f` of the way from `a` to `b`, at once (a space swipe calls
    /// this every frame). Every theme draws the same number of stops, so they mix stop by stop in OKLab.
    func blend(_ a: Theme, _ b: Theme, _ f: CGFloat) {
        let colors = Theme.blendedStops(a, b, f, dark: systemIsDark()).map(\.cgColor)
        let (sa, ea) = Self.ends(a), (sb, eb) = Self.ends(b)
        func mix(_ p: CGPoint, _ q: CGPoint) -> CGPoint { CGPoint(x: p.x + (q.x - p.x) * f, y: p.y + (q.y - p.y) * f) }
        Motion.layer(0) {
            gradient.removeAllAnimations()
            grain.removeAllAnimations()
            gradient.colors = colors
            gradient.startPoint = mix(sa, sb)
            gradient.endPoint = mix(ea, eb)
            setGrain(a.grainAmount + (b.grainAmount - a.grainAmount) * Double(f))
        }
    }

    override var mouseDownCanMoveWindow: Bool { true }
}

// MARK: - Small helpers

func symbol(_ name: String, size: CGFloat = 13, weight: NSFont.Weight = .medium) -> NSImage? {
    NSImage(systemSymbolName: name, accessibilityDescription: nil)?
        .withSymbolConfiguration(.init(pointSize: size, weight: weight))
}

/// A borderless icon button that runs a closure.
final class IconButton: NSButton {
    private var handler: (() -> Void)?

    convenience init(symbol name: String, size: CGFloat = 13, tooltip: String? = nil, handler: @escaping () -> Void) {
        self.init(frame: .zero)
        image = symbol(name, size: size)
        imagePosition = .imageOnly
        isBordered = false
        bezelStyle = .regularSquare
        contentTintColor = .secondaryLabelColor
        toolTip = tooltip
        self.handler = handler
        target = self
        action = #selector(fire)
        translatesAutoresizingMaskIntoConstraints = false
        setContentHuggingPriority(.required, for: .horizontal)
    }

    @objc private func fire() { handler?() }
    override var mouseDownCanMoveWindow: Bool { false }
}

final class Debouncer {
    private var work: DispatchWorkItem?
    private let delay: TimeInterval
    init(delay: TimeInterval) { self.delay = delay }
    func schedule(_ block: @escaping () -> Void) {
        work?.cancel()
        let w = DispatchWorkItem(block: block)
        work = w
        DispatchQueue.main.asyncAfter(deadline: .now() + delay, execute: w)
    }
    func flush() {
        if let w = work, !w.isCancelled { w.perform(); w.cancel() }
        work = nil
    }
}

extension String {
    var nonEmpty: String? { isEmpty ? nil : self }
}

// MARK: - Motion

/// One vocabulary for how things move, so every slide, fade and pop feels like part of the same app.
enum Motion {
    /// Settles like a light spring: quick start, long soft landing. For things arriving or moving into place.
    static let settle = CAMediaTimingFunction(controlPoints: 0.22, 1, 0.36, 1)
    /// Leaves without lingering. For things going away.
    static let leave = CAMediaTimingFunction(controlPoints: 0.4, 0, 1, 1)
    /// Eases both ways, for state changes that neither arrive nor leave (a highlight, a colour).
    static let glide = CAMediaTimingFunction(controlPoints: 0.4, 0, 0.2, 1)

    /// System ▸ Accessibility ▸ Reduce Motion: fades stay, movement and scaling are dropped.
    static var reduced: Bool { forcedReduced ?? NSWorkspace.shared.accessibilityDisplayShouldReduceMotion }

    /// Test build only (SORREL_MOTIONDUMP, MotionDump.swift): Reduce Motion forced on or off; nil follows the system.
    static var forcedReduced: Bool?

    /// Runs `changes` with implicit view animation on, so `animator()` proxies and constraint changes glide.
    static func run(_ duration: TimeInterval, _ timing: CAMediaTimingFunction = settle,
                    _ changes: () -> Void, done: (() -> Void)? = nil,
                    file: StaticString = #fileID, line: UInt = #line) {
        MotionLog.tagged(file, line, timing: timing) {
            NSAnimationContext.runAnimationGroup({ ctx in
                ctx.duration = duration
                ctx.timingFunction = timing
                ctx.allowsImplicitAnimation = true
                changes()
            }, completionHandler: done)
        }
    }

    /// Changes layer properties inside one Core Animation transaction of the given length (0 = at once).
    static func layer(_ duration: TimeInterval, _ timing: CAMediaTimingFunction = glide,
                      file: StaticString = #fileID, line: UInt = #line, _ body: () -> Void) {
        MotionLog.tagged(file, line, timing: timing) {
            CATransaction.begin()
            CATransaction.setDisableActions(duration <= 0)
            CATransaction.setAnimationDuration(duration)
            CATransaction.setAnimationTimingFunction(timing)
            body()
            CATransaction.commit()
        }
    }
}

extension CALayer {
    /// Plays an arrival: the layer grows from `scale` around its centre and rises by `rise` points, fading in
    /// unless `fade` is off. Only the picture moves; the layer's own values are left exactly as they are.
    func popIn(scale: CGFloat = 0.96, rise: CGFloat = 0, fade: Bool = true, duration: TimeInterval = 0.22,
               file: StaticString = #fileID, line: UInt = #line) {
        MotionLog.tagged(file, line) { popInNow(scale: scale, rise: rise, fade: fade, duration: duration) }
    }

    private func popInNow(scale: CGFloat, rise: CGFloat, fade: Bool, duration: TimeInterval) {
        removeAnimation(forKey: "popIn")
        var anims: [CAAnimation] = []
        if fade {
            let a = CABasicAnimation(keyPath: "opacity")
            a.fromValue = 0
            a.toValue = opacity
            anims.append(a)
        }
        if !Motion.reduced, scale != 1 || rise != 0 {
            let c = CGPoint(x: bounds.midX, y: bounds.midY)
            var t = CATransform3DMakeTranslation(c.x, c.y - rise, 0)
            t = CATransform3DScale(t, scale, scale, 1)
            t = CATransform3DTranslate(t, -c.x, -c.y, 0)
            let a = CABasicAnimation(keyPath: "transform")
            a.fromValue = t
            a.toValue = CATransform3DIdentity
            anims.append(a)
        }
        guard !anims.isEmpty else { return }
        let group = CAAnimationGroup()
        group.animations = anims
        group.duration = duration
        group.timingFunction = Motion.settle
        add(group, forKey: "popIn")
    }

    /// Shrinks the picture slightly toward the centre while something fades away. It holds its end state,
    /// so remove the layer (or call `clearPopOut`) afterwards.
    func popOut(scale: CGFloat = 0.97, duration: TimeInterval = 0.14, file: StaticString = #fileID, line: UInt = #line) {
        guard !Motion.reduced, scale != 1 else { return }
        MotionLog.tagged(file, line) { popOutNow(scale: scale, duration: duration) }
    }

    private func popOutNow(scale: CGFloat, duration: TimeInterval) {
        let c = CGPoint(x: bounds.midX, y: bounds.midY)
        var t = CATransform3DMakeTranslation(c.x, c.y, 0)
        t = CATransform3DScale(t, scale, scale, 1)
        t = CATransform3DTranslate(t, -c.x, -c.y, 0)
        let a = CABasicAnimation(keyPath: "transform")
        a.fromValue = CATransform3DIdentity
        a.toValue = t
        a.duration = duration
        a.timingFunction = Motion.leave
        a.fillMode = .forwards
        a.isRemovedOnCompletion = false
        add(a, forKey: "popOut")
    }

    func clearPopOut() { removeAnimation(forKey: "popOut") }
}

extension NSView {
    /// Fades a view in or out instead of flipping `isHidden`. A view fading out is hidden once it has gone,
    /// and comes back at full strength next time; starting a fade-in cancels a pending hide.
    func fade(in shown: Bool, duration: TimeInterval = 0.14, file: StaticString = #fileID, line: UInt = #line) {
        MotionLog.tagged(file, line) { fadeNow(in: shown, duration: duration) }
    }

    private func fadeNow(in shown: Bool, duration: TimeInterval) {
        if shown {
            if isHidden { alphaValue = 0; isHidden = false }
            Motion.run(duration, Motion.glide) { animator().alphaValue = 1 }
        } else {
            guard !isHidden else { return }
            Motion.run(duration, Motion.leave, { animator().alphaValue = 0 }) { [weak self] in
                guard let self, self.alphaValue == 0 else { return }
                self.isHidden = true
                self.alphaValue = 1
            }
        }
    }
}

extension CALayer {
    /// A quick squash and release, for a tile or button being clicked.
    func press(scale: CGFloat = 0.93, file: StaticString = #fileID, line: UInt = #line) {
        guard !Motion.reduced else { return }
        MotionLog.tagged(file, line) { pressNow(scale: scale) }
    }

    private func pressNow(scale: CGFloat) {
        let c = CGPoint(x: bounds.midX, y: bounds.midY)
        var t = CATransform3DMakeTranslation(c.x, c.y, 0)
        t = CATransform3DScale(t, scale, scale, 1)
        t = CATransform3DTranslate(t, -c.x, -c.y, 0)
        let a = CABasicAnimation(keyPath: "transform")
        a.fromValue = CATransform3DIdentity
        a.toValue = t
        a.duration = 0.09
        a.autoreverses = true
        a.timingFunction = Motion.glide
        add(a, forKey: "press")
    }
}
