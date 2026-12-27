import Foundation
import WebKit

/// Which site a page is really on. `webView.url` names an address as soon as a load is asked for, while the old page
/// is still on screen and still running, so a page that keeps sending itself elsewhere could wear another site's name.
/// Everything that names or judges the page on screen reads `committedURL`; `webView.url` is only "what is being
/// asked for" (the sign-in prompt, and noticing that something changed).
extension WKWebView {
    /// The address of the page on screen; nil until one has arrived. From WebKit itself (`_committedURL`, which Safari
    /// uses). Should a later WebKit drop it, `Page.settledURL`: exact when nothing loads, and otherwise the last
    /// address known for certain, or about:blank.
    var committedURL: URL? {
        Self.knowsCommittedURL ? value(forKey: "_committedURL") as? URL : (self as? SorrelWebView)?.page?.settledURL
    }

    static let knowsCommittedURL = WKWebView.instancesRespond(to: NSSelectorFromString("_committedURL"))
        && !(isQuietTest && ProcessInfo.processInfo.environment["SORREL_NOCOMMITTEDURL"] != nil)
}

/// A load the person started: the only kind the address box may name before its page is there. WebKit doesn't say who
/// started a load, so Aureo notes its own (`Engine.load`), and any other the main frame asks for ends that.
struct PersonsLoad {
    /// The address to show, until the page arrives, the load ends or the page on screen goes somewhere itself.
    private(set) var url: URL?
    /// The load WebKit hasn't asked the navigation policy about yet.
    private var awaited: URL?

    mutating func starts(_ url: URL) {
        self.url = url
        awaited = url
    }

    /// WebKit asks whether the main frame may go to `target`. `hasPage`: something is on screen that could have asked.
    mutating func navigates(to target: URL, isRedirect: Bool, hasPage: Bool) {
        if let awaited, Self.same(awaited, target) {
            self.awaited = nil
        } else if hasPage, !isRedirect {
            // A redirect can't be the page's: its own load was asked about first, and ended this.
            ends()
        }
    }

    /// Aureo cancelled the load it was just asked about and starts it again at `target`. It stays whoever's it was.
    mutating func restarts(at target: URL) {
        if url != nil { awaited = target }
    }

    mutating func ends() {
        url = nil
        awaited = nil
    }

    /// WebKit adds the slash to "https://example.com".
    private static func same(_ a: URL, _ b: URL) -> Bool {
        func full(_ u: URL) -> String {
            guard var c = URLComponents(url: u, resolvingAgainstBaseURL: true) else { return u.absoluteString }
            c.scheme = c.scheme?.lowercased()
            c.host = c.host?.lowercased()
            if c.path.isEmpty { c.path = "/" }
            return c.string ?? u.absoluteString
        }
        return full(a) == full(b)
    }
}
