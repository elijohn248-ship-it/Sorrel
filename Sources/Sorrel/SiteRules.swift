import WebKit

/// Per-site choices made in the site panel: ads and trackers let through, or JavaScript switched off.
/// In a normal window they are saved (`Settings.blockingDisabledSites`, `Settings.scriptsBlockedSites`). In a
/// private window they live only as long as that window's in-memory store: which sites were visited privately
/// must not end up in settings.json. Saved choices apply in private windows too.
enum SiteRules {
    enum Kind { case blockingOff, scriptsOff }

    private final class Overrides { var values: [Kind: [String: Bool]] = [:] }
    private static let privateChoices = NSMapTable<WKWebsiteDataStore, Overrides>.weakToStrongObjects()

    private static func saved(_ kind: Kind) -> [String] {
        kind == .blockingOff ? Settings.current.blockingDisabledSites : Settings.current.scriptsBlockedSites
    }

    static func applies(_ kind: Kind, to host: String?, privateStore: WKWebsiteDataStore? = nil) -> Bool {
        guard let host else { return false }
        if let privateStore, let choices = privateChoices.object(forKey: privateStore)?.values[kind],
           let nearest = choices.keys.filter({ covers($0, host) }).max(by: { $0.count < $1.count }) {
            return choices[nearest] ?? false
        }
        return Site.host(host, isIn: saved(kind))
    }

    static func applies(_ kind: Kind, to page: Page) -> Bool {
        applies(kind, to: page.webView.url?.host, privateStore: privateStore(of: page.webView, isPrivate: page.isPrivate))
    }

    static func privateStore(of webView: WKWebView, isPrivate: Bool) -> WKWebsiteDataStore? {
        isPrivate ? webView.configuration.websiteDataStore : nil
    }

    private static func covers(_ site: String, _ host: String) -> Bool {
        let host = host.lowercased()
        return host == site || host.hasSuffix("." + site)
    }

    /// Records the choice for this host and anything below it, no wider: "www." is dropped, but mail.example.com
    /// doesn't become example.com (nor one github.io page all of them). Taking it back also removes a wider entry.
    static func set(_ kind: Kind, _ on: Bool, for host: String, privateStore: WKWebsiteDataStore? = nil) {
        guard let site = Site.display(host), !site.isEmpty else { return }
        if let privateStore {
            let own = privateChoices.object(forKey: privateStore) ?? Overrides()
            own.values[kind, default: [:]][site] = on
            privateChoices.setObject(own, forKey: privateStore)
            return
        }
        var sites = saved(kind)
        sites.removeAll { Site.host(host, isIn: [$0]) }
        if on { sites.append(site) }
        if kind == .blockingOff { Settings.current.blockingDisabledSites = sites } else { Settings.current.scriptsBlockedSites = sites }
        Settings.current.save()
    }
}
