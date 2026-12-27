import AppKit
import WebKit

/// Aureo talking to its bundled uBlock Origin Lite, so one set of controls covers both blockers.
///
/// uBlock Origin Lite keeps its own settings and takes changes as messages from its own pages. This loads the
/// smallest page the extension has, off screen, and sends the messages from there: exactly what its dashboard does.
/// Nothing in the extension is changed and no website can reach this: the page belongs to the extension, the
/// script is fixed and every value is passed as an argument.
final class BlockerLink {
    static let shared = BlockerLink()

    enum Failure: Error { case notRunning, noAnswer }

    // MARK: What the extension is set to (as of the last exchange)

    /// Its strength on sites without a choice of their own: 0 off, 1 basic, 2 standard, 3 aggressive. Nil until asked.
    private(set) var level: Int?
    /// The strength it last blocked with, so switching blocking off and on again doesn't lose "Aggressive".
    private(set) var strength = BlockerLink.standard
    /// The filter lists it has switched on, by its own ids.
    private(set) var lists: Set<String> = []

    /// Its extra lists Aureo offers in Settings ▸ Ad Blocking. They come with the extension; nothing is downloaded.
    static let cookieList = "annoyances-cookies"
    static let overlayList = "annoyances-overlays"
    static let widgetLists = ["annoyances-social", "annoyances-widgets"]
    static let promptList = "annoyances-notifications"

    static let standard = 2, aggressive = 3

    var isAvailable: Bool { Extensions.shared.hasActiveBlocker }

    /// Changes of Aureo's still on their way. Until they arrive the extension's answers are out of date, and must
    /// not replace what the person just chose.
    private var changesWaiting = 0
    var isChanging: Bool { changesWaiting > 0 }

    /// Changes go one after another: each reads the extension's settings before writing them back.
    private var last: Task<Void, Never>?
    private func inTurn(_ work: @escaping @MainActor () async -> Void) {
        let before = last
        last = Task { @MainActor in
            await before?.value
            await work()
        }
    }

    @MainActor private func ask(_ message: [String: Any]) async throws -> Any? {
        try await withCheckedThrowingContinuation { done in send(message) { done.resume(with: $0) } }
    }

    private typealias Modes = [String: [String]]
    private static let everywhere = "all-urls"

    /// Reads its settings into `level` and `lists`, and returns its per-site choices.
    @discardableResult
    @MainActor private func read() async throws -> Modes {
        guard let modes = try await ask(["what": "getFilteringModeDetails"]) as? Modes,
              let enabled = try await ask(["what": "getEnabledRulesets"]) as? [String] else { throw Failure.noAnswer }
        level = Self.modeNames.firstIndex { modes[$0]?.contains(Self.everywhere) == true }
        if let level, level >= Self.standard { strength = level }
        lists = Set(enabled)
        return modes
    }

    private static let modeNames = ["none", "basic", "optimal", "complete"]

    /// Makes `sites` the extension's switched-off sites, and optionally sets the strength everywhere else. Uses the
    /// messages its own pop-up and dashboard send: they answer once the new rules are in force. Changing the strength
    /// makes the extension forget its switched-off sites, so they go over again afterwards. Names without a dot
    /// ("google") mean something only to Aureo.
    @MainActor private func write(sites: [String], level newLevel: Int? = nil, over modes: Modes) async throws {
        var modes = modes
        if let newLevel, newLevel != level {
            _ = try await ask(["what": "setDefaultFilteringMode", "level": newLevel])
            modes = try await read()
        }
        // While it is off everywhere it keeps no separate list of sites; Aureo's list goes over when it is back on.
        guard let level, level != 0 else { return }
        let want = Set(sites.map { $0.lowercased() }.filter(Self.isHostname)), have = Set(modes["none"] ?? [])
        for site in have.subtracting(want).sorted() { _ = try await ask(["what": "setFilteringMode", "hostname": site, "level": level]) }
        for site in want.subtracting(have).sorted() { _ = try await ask(["what": "setFilteringMode", "hostname": site, "level": 0]) }
    }

    /// Anything else (a pasted address, say) would end up in the extension's rules, and one bad rule stops them all.
    private static func isHostname(_ s: String) -> Bool {
        s.contains(".") && !s.hasPrefix(".") && !s.hasSuffix(".")
            && s.allSatisfy { $0.isASCII && ($0.isLetter || $0.isNumber || $0 == "." || $0 == "-" || $0 == "_") }
    }

    /// Takes over the sites switched off in the extension's own pop-up. While it is off everywhere it has no such list.
    private func adoptSites(_ modes: Modes) {
        guard Settings.current.blockingSitesSync == "done", level != 0 else { return }
        let named = Settings.current.blockingDisabledSites.filter { !$0.contains(".") }
        Settings.current.blockingDisabledSites = named + (modes["none"] ?? []).sorted()
    }

    @MainActor private func write(list ids: [String], on: Bool) async throws {
        let want = on ? lists.union(ids) : lists.subtracting(ids)
        guard want != lists else { return }
        _ = try await ask(["what": "applyRulesets", "enabledRulesets": want.sorted()])
    }

    private func told() {
        NotificationCenter.default.post(name: .sorrelBlockerStatus, object: nil)
    }

    /// Brings Aureo's settings and the extension's in line, once it is running and whenever its settings are shown.
    /// The first time, what Aureo was already told goes to the extension. After that the extension's own pop-up
    /// and dashboard may have changed things, so its answer wins, unless a change of Aureo's is still waiting.
    func exchange(then done: (() -> Void)? = nil) {
        guard isAvailable, !(isTestProfile && ProcessInfo.processInfo.environment["SORREL_NOSYNC"] != nil) else { done?(); return }
        inTurn { [self] in
            let blockedBefore = Settings.current.blockAds, cookiesBefore = Settings.current.blockCookieNotices
            defer { told(); done?() }
            do {
                let modes = try await read()
                let state = Settings.current.blockingSitesSync
                if state == "done" {
                    // A change made meanwhile is next in line, and goes over as it stands.
                    if isChanging { return }
                    adoptSites(modes)
                    Settings.current.blockCookieNotices = lists.contains(Self.cookieList)
                } else {
                    // "new": keep what was switched off in the extension too. "pending": Aureo's list as it stands.
                    let own = state == "new" ? (modes["none"] ?? []).filter { $0 != Self.everywhere } : []
                    let sites = Settings.current.blockingDisabledSites
                    Settings.current.blockingDisabledSites = sites + own.filter { !sites.contains($0) }
                    var newLevel: Int?
                    if state == "pending" { newLevel = !Settings.current.blockAds ? 0 : level == 0 ? strength : nil }
                    try await write(sites: Settings.current.blockingDisabledSites, level: newLevel, over: modes)
                    if state == "pending" || Settings.current.blockCookieNotices {
                        try await write(list: [Self.cookieList], on: Settings.current.blockCookieNotices)
                    }
                    try await read()
                    Settings.current.blockingSitesSync = "done"
                }
                // Blocking that is running is never shown as off.
                if !isChanging, let level, level > 0 { Settings.current.blockAds = true }
                Settings.current.save()
                // Aureo's own lists (private windows) follow what was changed in the extension.
                if Settings.current.blockAds != blockedBefore || Settings.current.blockCookieNotices != cookiesBefore {
                    Blocker.shared.settingsChanged()
                }
            } catch {}
        }
    }

    /// Runs a change to the extension. If it can't be reached, Aureo's settings go over at the next exchange.
    private func change(_ work: @escaping @MainActor (Modes) async throws -> Void, done: ((Bool) -> Void)? = nil) {
        guard isAvailable else { markPending(); done?(true); return }
        changesWaiting += 1
        inTurn { [self] in
            var worked = false
            do {
                try await work(try await read())
                try await read()
                worked = true
            } catch { markPending() }
            changesWaiting -= 1
            told()
            done?(worked)
        }
    }
    private func markPending() {
        guard Settings.current.blockingSitesSync == "done" else { return }
        Settings.current.blockingSitesSync = "pending"
        Settings.current.save()
    }

    /// The Block ads and trackers switch and the strength beside it.
    func setLevel(_ level: Int) {
        change { [self] modes in try await write(sites: Settings.current.blockingDisabledSites, level: level, over: modes) }
    }

    func setLists(_ ids: [String], on: Bool) {
        change { [self] _ in try await write(list: ids, on: on) }
    }

    /// Settings ▸ Ad Blocking ▸ Exceptions was edited.
    func sitesEdited() {
        change { [self] modes in try await write(sites: Settings.current.blockingDisabledSites, over: modes) }
    }

    /// Lets ads and trackers through on a page's site, or blocks them again, and reloads the page. Private windows
    /// have no extension, and forget the choice when they close.
    func setBlocking(off: Bool, on page: Page, done: ((Bool) -> Void)? = nil) {
        let web = page.webView
        guard let host = web.committedURL?.host else { done?(false); return }
        let reload = { [weak web] (ok: Bool) in
            if ok, let web {
                Blocker.shared.willNavigate(toHost: web.committedURL?.host, webView: web)
                web.reload()
            }
            done?(ok)
        }
        if page.isPrivate {
            SiteRules.set(.blockingOff, off, for: host, privateStore: web.configuration.websiteDataStore)
            reload(true)
            return
        }
        var before = Settings.current.blockingDisabledSites
        SiteRules.set(.blockingOff, off, for: host)
        change({ [self] modes in
            // Only this site changes: what was switched off in the extension's pop-up since Aureo last asked stays off.
            if changesWaiting == 1 {
                adoptSites(modes)
                before = Settings.current.blockingDisabledSites
                SiteRules.set(.blockingOff, off, for: host)
            }
            try await write(sites: Settings.current.blockingDisabledSites, over: modes)
        }) { ok in
            if !ok {
                Settings.current.blockingDisabledSites = before
                Settings.current.save()
            }
            reload(ok)
        }
    }

    // MARK: The page the messages go from

    private var page: WKWebView?
    private var loader: Loader?
    private var closing: DispatchWorkItem?
    /// Questions without an answer yet. WebKit doesn't answer for a page that is gone, so `reset` does.
    private var unanswered: [UUID: () -> Void] = [:]

    /// Sends one message and hands back the answer (JSON types), or why there was none.
    func send(_ message: [String: Any], completion: @escaping (Result<Any?, Error>) -> Void) {
        dispatchPrecondition(condition: .onQueue(.main))
        closing?.cancel()   // the page stays until this is answered
        let id = UUID()
        func answer(_ result: Result<Any?, Error>) {
            guard unanswered.removeValue(forKey: id) != nil else { return }
            closeLater()
            completion(result)
        }
        unanswered[id] = { answer(.failure(Failure.notRunning)) }
        // Counted from here, so that nothing can hold up the changes in line behind this one for good.
        // (The long limit: while WebKit rebuilds the extension's rules, an answer has been seen to take over 20 s.)
        DispatchQueue.main.asyncAfter(deadline: .now() + 90) { answer(.failure(Failure.noAnswer)) }
        open { web in
            guard let web else { answer(.failure(Failure.notRunning)); return }
            // As text both ways: the answer may hold nulls and numbers WebKit's own conversion would reshape.
            web.callAsyncJavaScript("return JSON.stringify(await browser.runtime.sendMessage(message) ?? null);",
                                    arguments: ["message": message], in: nil, in: .page) { result in
                switch result {
                case .success(let text):
                    let value = (text as? String).flatMap { $0.data(using: .utf8) }
                        .flatMap { try? JSONSerialization.jsonObject(with: $0, options: .fragmentsAllowed) }
                    answer(.success(value is NSNull ? nil : value))
                case .failure(let error): answer(.failure(error))
                }
            }
        }
    }

    /// The extension was switched off or replaced: its page goes with it.
    func reset() {
        closing?.cancel()
        page?.stopLoading()
        page = nil
        let cutOff = loader
        loader = nil
        cutOff?.finish(false)   // whoever waits for the page hears it isn't coming
        unanswered.values.forEach { $0() }
        if !isAvailable { level = nil; lists = [] }
    }

    /// The page is only worth its memory while someone is changing settings.
    private func closeLater() {
        closing?.cancel()
        let work = DispatchWorkItem { [weak self] in self?.reset() }
        closing = work
        DispatchQueue.main.asyncAfter(deadline: .now() + 30, execute: work)
    }

    private func open(_ done: @escaping (WKWebView?) -> Void) {
        guard let context = Extensions.shared.blocker?.context else { done(nil); return }
        let url = context.baseURL.appendingPathComponent("web_accessible_resources/noop.html")
        Extensions.shared.wakeBackground(beforeLoading: url) { [weak self] in
            guard let self, let config = Extensions.shared.configuration(forExtensionURL: url) else { done(nil); return }
            if let page = self.page {
                if let loader = self.loader, !loader.finished { loader.waiting.append { done($0 ? page : nil) } } else { done(page) }
                return
            }
            let web = WKWebView(frame: NSRect(x: 0, y: 0, width: 100, height: 100), configuration: config)
            let loader = Loader()
            loader.waiting.append { [weak self] ok in
                if !ok { self?.reset() }
                done(ok ? web : nil)
            }
            web.navigationDelegate = loader
            self.page = web
            self.loader = loader
            web.load(URLRequest(url: url))
        }
    }

    private final class Loader: NSObject, WKNavigationDelegate {
        var finished = false
        var waiting: [(Bool) -> Void] = []
        func finish(_ ok: Bool) {
            guard !finished else { return }
            finished = true
            let all = waiting
            waiting = []
            all.forEach { $0(ok) }
        }
        func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) { finish(true) }
        func webView(_ webView: WKWebView, didFail navigation: WKNavigation!, withError error: Error) { finish(false) }
        func webView(_ webView: WKWebView, didFailProvisionalNavigation navigation: WKNavigation!, withError error: Error) { finish(false) }
        func webViewWebContentProcessDidTerminate(_ webView: WKWebView) {
            finish(false)
            if BlockerLink.shared.page === webView { BlockerLink.shared.reset() }
        }
    }
}
