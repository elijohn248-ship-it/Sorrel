import AppKit
import WebKit

/// What Aureo does on YouTube beyond the filter lists.
///
/// Ads: they arrive inside the player's own data, so address rules can't stop them. uBlock Origin Lite strips them
/// with a script, but extensions don't run in private windows; there Aureo runs the same unmodified script itself.
/// Playing on: a video that plays in a background tab isn't stopped to ask "Continue watching?".
/// Tidying: Shorts and suggested videos can be hidden, with ordinary WebKit hiding rules.
enum YouTube {
    static func isYouTube(_ host: String?) -> Bool { Site.host(host, isIn: ["youtube.com", "youtube-nocookie.com"]) }

    // MARK: Ads where uBlock Origin Lite can't run

    private static var cached: (folder: URL, script: WKUserScript)?

    /// uBlock Origin Lite's page script, limited to YouTube pages and players embedded elsewhere.
    static func adScript() -> WKUserScript? {
        guard let folder = Extensions.shared.blockerFolder else { return nil }
        if let cached, cached.folder == folder { return cached.script }
        let dir = folder.appendingPathComponent("rulesets/scripting/scriptlet/main", isDirectory: true)
        let parts = ["scriptlet-begin", "ublock-filters", "scriptlet-end"].compactMap {
            try? String(contentsOf: dir.appendingPathComponent($0 + ".js"), encoding: .utf8)
        }
        guard parts.count == 3 else { return nil }
        // The address test keeps it off other sites even if WebKit's own address patterns are unavailable.
        let source = "if (/(^|\\.)youtube(-nocookie)?\\.com$/.test(location.hostname)) {\n" + parts.joined(separator: "\n;\n") + "\n}"
        let script = patterned(source, ["*://*.youtube.com/*", "*://*.youtube-nocookie.com/*"])
            ?? WKUserScript(source: source, injectionTime: .atDocumentStart, forMainFrameOnly: false, in: .page)
        cached = (folder, script)
        return script
    }

    /// A page script WebKit only hands to matching addresses (the initializer extensions' scripts use), so other
    /// pages never even parse it. Nil if this WebKit doesn't have it.
    private static func patterned(_ source: String, _ patterns: [String]) -> WKUserScript? {
        let selector = NSSelectorFromString("_initWithSource:injectionTime:forMainFrameOnly:includeMatchPatternStrings:excludeMatchPatternStrings:associatedURL:contentWorld:")
        guard let method = class_getInstanceMethod(WKUserScript.self, selector),
              let blank = (WKUserScript.self as AnyObject).perform(NSSelectorFromString("alloc"))?.takeUnretainedValue() else { return nil }
        typealias Make = @convention(c) (AnyObject, Selector, NSString, Int, Bool, NSArray, NSArray, NSURL, WKContentWorld) -> Unmanaged<AnyObject>?
        let make = unsafeBitCast(method_getImplementation(method), to: Make.self)
        return make(blank, selector, source as NSString, WKUserScriptInjectionTime.atDocumentStart.rawValue, false,
                    patterns as NSArray, [] as NSArray, NSURL(string: "birch-youtube:")!, .page)?.takeRetainedValue() as? WKUserScript
    }

    // MARK: Playing on in the background

    /// Fixed source, nothing pasted in and nothing sent back to Aureo. YouTube notes when it last saw the person
    /// (`_lact`) and pauses after a long quiet spell; a playing video now counts as being there. If the question
    /// comes up anyway, with nobody at the page for a minute, it is answered. A video the person paused stays paused.
    /// YouTube asks "Delete this?" with the same box, so every way of being there counts: VoiceOver and Voice Control
    /// press buttons with a click alone (a page script's own clicks aren't trusted and don't count).
    private static let keepPlayingSource = """
    let touched = Date.now(), played = 0;
    const video = () => document.querySelector('#movie_player video, ytmusic-player video');
    for (const kind of ['pointerdown', 'pointermove', 'keydown', 'wheel']) {
        document.addEventListener(kind, () => { touched = Date.now(); }, { capture: true, passive: true });
    }
    document.addEventListener('click', event => { if (event.isTrusted) touched = Date.now(); }, { capture: true, passive: true });
    setInterval(() => {
        const v = video();
        if (!v || v.paused || v.ended) return;
        played = Date.now();
        if (typeof window._lact === 'number') window._lact = Date.now();
    }, 20000);
    document.addEventListener('yt-popup-opened', event => {
        const box = event.detail instanceof Element ? event.detail : event.target;
        const asks = 'yt-confirm-dialog-renderer, ytmusic-you-there-renderer';
        const dialog = box instanceof Element ? (box.matches(asks) ? box : box.querySelector(asks)) : null;
        const now = Date.now();
        if (!dialog || now - touched < 60000 || now - played > 60000) return;
        (dialog.querySelector('#confirm-button button') ?? dialog.querySelector('button'))?.click();
        const v = video();
        if (v && v.paused) v.play().catch(() => {});
    }, true);
    return true;
    """

    /// Called as each page starts showing.
    static func pageCommitted(_ webView: WKWebView) {
        guard Settings.current.youtubeKeepPlaying, isYouTube(webView.committedURL?.host) else { return }
        webView.callAsyncJavaScript(keepPlayingSource, arguments: [:], in: nil, in: .page)
    }

    // MARK: Tidying the page

    private static let shorts = [
        "ytd-reel-shelf-renderer", "ytd-rich-shelf-renderer[is-shorts]", "grid-shelf-view-model:has(a[href^=\"/shorts/\"])",
        "ytd-guide-entry-renderer:has(a[href^=\"/shorts/\"])", "ytd-mini-guide-entry-renderer:has(a[href^=\"/shorts/\"])",
        "ytd-video-renderer:has(a[href^=\"/shorts/\"])", "ytd-rich-item-renderer:has(a[href^=\"/shorts/\"])",
        "ytd-compact-video-renderer:has(a[href^=\"/shorts/\"])",
    ]
    private static let suggested = [
        "ytd-watch-next-secondary-results-renderer", ".ytp-endscreen-content", ".ytp-ce-element", ".ytp-fullscreen-grid",
    ]

    /// Names the compiled list, so a changed choice is a different list. Nil when there is nothing to hide.
    static var hidingListID: String? {
        let s = Settings.current
        guard s.youtubeHideShorts || s.youtubeHideSuggested else { return nil }
        return "sorrel-youtube2" + (s.youtubeHideShorts ? "-shorts" : "") + (s.youtubeHideSuggested ? "-suggested" : "")
    }

    static var hidingRules: [[String: Any]] {
        let s = Settings.current
        return ((s.youtubeHideShorts ? shorts : []) + (s.youtubeHideSuggested ? suggested : [])).map {
            ["trigger": ["url-filter": ".*", "if-domain": ["*youtube.com"]],
             "action": ["type": "css-display-none", "selector": $0]]
        }
    }
}
