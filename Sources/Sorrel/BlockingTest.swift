import AppKit
import WebKit

// MARK: - Blocking probe (SORREL_ADPROBE)

extension AppDelegate {
    /// SORREL_ADPROBE=<url>[,<url>…] opens each page SORREL_PROBEAT seconds in (default 2), in a normal tab, or with
    /// SORREL_PROBEPRIVATE=1 in a private window, and every 4 s logs what an ad blocker should have changed: whether
    /// YouTube's player was handed ads, whether one is showing, how far the video is, and how long the page took to
    /// answer (a page stuck in a loop never does). Logs `probe:` lines; facts about the player only, no page text.
    func debugAdProbe(_ list: String, env: [String: String], log: @escaping (String) -> Void) {
        let urls = list.split(separator: ",").map(String.init)
        let at = Double(env["SORREL_PROBEAT"] ?? "") ?? 2
        let js = """
        (() => { const r = window.ytInitialPlayerResponse || {}, v = document.querySelector('video');
          const p = document.querySelector('#movie_player'); let live = null;
          try { live = p && p.getPlayerResponse && p.getPlayerResponse(); } catch (_) {}
          return JSON.stringify({ hidden: document.hidden, ads: !!(r.adPlacements || r.adSlots || r.playerAds),
            liveAds: live ? !!(live.adPlacements || live.adSlots || live.playerAds) : null,
            showing: !!document.querySelector('.ad-showing'),
            t: v ? Math.round(v.currentTime * 10) / 10 : null,
            dur: v ? Math.round(v.duration) : null, paused: v ? v.paused : null }); })()
        """
        DispatchQueue.main.asyncAfter(deadline: .now() + at) {
            for (n, url) in urls.enumerated() {
                let page: Page?
                if env["SORREL_PROBEPRIVATE"] != nil {
                    page = self.newPrivateWindow(url: URL(string: url), present: false).store.selected?.page
                } else {
                    let item = Store.normal.newTab(url: url)
                    page = Engine.shared.ensurePage(for: item)
                }
                guard let web = page?.webView else { log("probe: \(n) no page"); continue }
                DispatchQueue.main.asyncAfter(deadline: .now() + 6) {
                    let scripts = web.configuration.userContentController.userScripts
                    log("probe: \(n) scripts=\(scripts.count) " + scripts.map { "\($0.source.utf8.count)/\($0.injectionTime.rawValue)/\($0.isForMainFrameOnly)" }.joined(separator: " "))
                }
                for tick in 1...12 {
                    DispatchQueue.main.asyncAfter(deadline: .now() + Double(tick) * 4) {
                        let asked = Date()
                        web.evaluateJavaScript(js) { r, e in
                            let ms = Int(Date().timeIntervalSince(asked) * 1000)
                            log("probe: \(n) +\(tick * 4)s \(ms)ms \(r as? String ?? e?.localizedDescription ?? "nil")")
                        }
                    }
                }
            }
        }
    }
}

extension AppDelegate {
    /// SORREL_BLOCKERASK='<json>;<json>…' (at SORREL_ASKAT seconds, default 12): sends messages to the bundled
    /// uBlock Origin Lite one after another and logs the answers as `ask:` lines.
    func debugBlockerAsk(_ list: String, at: Double, log: @escaping (String) -> Void) {
        let messages = list.components(separatedBy: ";").compactMap {
            (try? JSONSerialization.jsonObject(with: Data($0.utf8))) as? [String: Any]
        }
        func next(_ i: Int) {
            guard i < messages.count else { return }
            BlockerLink.shared.send(messages[i]) { result in
                var text = "\(result)"
                if case .success(let v?) = result, let d = try? JSONSerialization.data(withJSONObject: v, options: [.fragmentsAllowed, .sortedKeys]) {
                    text = String(decoding: d, as: UTF8.self)
                }
                log("ask: \(messages[i]["what"] ?? "?") -> \(text.prefix(3000))")
                next(i + 1)
            }
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + at) { next(0) }
    }
}

// MARK: - One set of controls for both blockers (SORREL_SHIELDTEST)

extension AppDelegate {
    /// SORREL_SHIELDTEST=<http base url serving js.html> (SORREL_EXTPAGES=1, SORREL_DELAY=75, a settings.json that lists
    /// example.org under blockingDisabledSites and has blockCookieNotices on): waits for uBlock Origin Lite to take
    /// over, then checks that Aureo's settings reached it, that every control changes it and reads back, that the site
    /// switch really lets a tracker request through and blocks it again, and that a private window's choice is kept
    /// out of the settings. Logs `shield:` expected/got.
    /// SORREL_SHIELDPART=sync|site|race|private runs one part, so the parts can run side by side.
    func debugBlockingTest(_ base: String, log: @escaping (String) -> Void) {
        let part = ProcessInfo.processInfo.environment["SORREL_SHIELDPART"]
        func check(_ name: String, _ ok: Bool, _ note: String = "") {
            log("shield: +\(Int(Date().timeIntervalSince(began)))s \(name) expected=true got=\(ok)" + (ok || note.isEmpty ? "" : " [\(note)]"))
        }
        let link = BlockerLink.shared, began = Date()
        @MainActor func ask(_ m: [String: Any]) async -> Any? {
            await withCheckedContinuation { c in link.send(m) { c.resume(returning: (try? $0.get()) ?? nil) } }
        }
        @MainActor func exchange() async { await withCheckedContinuation { c in link.exchange { c.resume() } } }
        func rest(_ s: Double) async { try? await Task.sleep(nanoseconds: UInt64(s * 1e9)) }
        @MainActor func js(_ page: Page, _ body: String) async -> String {
            await withCheckedContinuation { c in
                page.webView.callAsyncJavaScript(body, arguments: [:], in: nil, in: .page) { c.resume(returning: "\((try? $0.get()) ?? "error")") }
            }
        }
        /// Whether a request to a well-known ad server gets out (any answer counts), from inside a page.
        @MainActor func adRequest(_ page: Page) async -> String {
            await js(page, "try { await fetch('https://static.criteo.net/js/ld/ld.js?' + Math.random(), { mode: 'no-cors' }); return 'sent'; } catch (e) { return 'blocked'; }")
        }
        @MainActor func setBlocking(off: Bool, _ page: Page) async -> Bool {
            let ok = await withCheckedContinuation { c in link.setBlocking(off: off, on: page) { c.resume(returning: $0) } }
            await rest(3)
            return ok
        }
        func file() -> String { (try? String(contentsOf: Paths.settings, encoding: .utf8)) ?? "" }

        Task { @MainActor in
            let page = Engine.shared.ensurePage(for: Store.normal.newTab(url: "https://example.com/"))
            if part == "watch" {
                // When do requests stop getting out, and do they ever again?
                let hosts = ["ad.doubleclick.net/ddm/x", "securepubads.g.doubleclick.net/x", "www.google-analytics.com/collect", "connect.facebook.net/en_US/fbevents.js", "static.criteo.net/js/ld/ld.js"]
                for _ in 0..<14 {
                    var line = ""
                    for h in hosts { line += await js(page, "try { await fetch('https://\(h)?' + Math.random(), { mode: 'no-cors' }); return ' sent'; } catch (e) { return ' blocked'; }") }
                    log("shield: +\(Int(Date().timeIntervalSince(began)))s charge=\(Extensions.shared.blockerInCharge) sync=\(Settings.current.blockingSitesSync)\(line)")
                    await rest(4)
                }
                return
            }
            while !Extensions.shared.blockerInCharge { await rest(0.5) }
            await exchange()
            check("first exchange done", Settings.current.blockingSitesSync == "done", Settings.current.blockingSitesSync)
            let modes = await ask(["what": "getFilteringModeDetails"]) as? [String: [String]]
            check("exceptions reached the extension", modes?["none"] == ["example.org"], "\(modes?["none"] ?? [])")
            check("cookie list switched on", link.lists.contains(BlockerLink.cookieList))
            check("default lists kept", link.lists.isSuperset(of: ["ublock-filters", "easylist", "easyprivacy"]))
            check("standard strength", link.level == 2, "\(link.level ?? -1)")

            if part == nil || part == "sync" {
            link.setLevel(BlockerLink.aggressive); await exchange()
            check("aggressive", link.level == 3, "\(link.level ?? -1)")
            check("exceptions kept through a strength change", Settings.current.blockingDisabledSites == ["example.org"])
            link.setLevel(0); await exchange()
            check("off", link.level == 0, "\(link.level ?? -1)")
            link.setLevel(BlockerLink.standard); await exchange()
            check("back on", link.level == 2, "\(link.level ?? -1)")
            check("exceptions survive off and on", Settings.current.blockingDisabledSites == ["example.org"], "\(Settings.current.blockingDisabledSites)")
            link.setLists(BlockerLink.widgetLists, on: true); await exchange()
            check("extra lists on", link.lists.isSuperset(of: BlockerLink.widgetLists))
            link.setLists(BlockerLink.widgetLists, on: false); await exchange()
            check("extra lists off", link.lists.isDisjoint(with: BlockerLink.widgetLists) && link.lists.contains("easylist"))

            }
            if part == nil || part == "site" {
            let before = await adRequest(page)
            check("ad request blocked", before == "blocked", before)
            let offOK = await setBlocking(off: true, page)
            var during = await adRequest(page)
            for _ in 0..<4 where during != "sent" { log("shield: +\(Int(Date().timeIntervalSince(began)))s still \(during)"); await rest(3); during = await adRequest(page) }
            if during != "sent" { page.webView.reload(); await rest(3); during = await adRequest(page) + " after another reload" }
            check("site switch off lets it through", offOK && during == "sent", during)
            check("saved for the site", Settings.current.blockingDisabledSites.contains("example.com") && SiteRules.applies(.blockingOff, to: page))
            let onOK = await setBlocking(off: false, page)
            let after = await adRequest(page)
            check("site switch on blocks it again", onOK && after == "blocked", after)
            check("other exceptions untouched", Settings.current.blockingDisabledSites == ["example.org"], "\(Settings.current.blockingDisabledSites)")

            // Changed in the extension's own pop-up: Aureo follows.
            _ = await ask(["what": "setFilteringMode", "hostname": "example.net", "level": 0])
            await exchange()
            check("follows the extension", Set(Settings.current.blockingDisabledSites) == ["example.org", "example.net"], "\(Settings.current.blockingDisabledSites)")

            }
            if part == nil || part == "race" {
            // A change made while an exchange is still waiting for its answer must win over that answer.
            func soon(_ what: @escaping (@escaping () -> Void) -> Void) async -> Bool {
                await withCheckedContinuation { c in
                    var over = false
                    func end(_ ok: Bool) { if !over { over = true; c.resume(returning: ok) } }
                    what { end(true) }
                    DispatchQueue.main.asyncAfter(deadline: .now() + 20) { end(false) }
                }
            }
            link.exchange()
            Settings.current.blockingDisabledSites = ["example.org", "race.example"]
            link.sitesEdited(); await exchange()
            check("a site added during an exchange stays", Settings.current.blockingDisabledSites.contains("race.example"), "\(Settings.current.blockingDisabledSites)")
            Settings.current.blockingDisabledSites = ["example.org"]
            link.sitesEdited(); await exchange()
            link.exchange()
            Settings.current.blockAds = false
            link.setLevel(0); await exchange()
            check("switched off during an exchange stays off", !Settings.current.blockAds && link.level == 0, "\(Settings.current.blockAds) \(link.level ?? -1)")
            // On again, but the extension never heard: the next exchange tells it.
            Settings.current.blockAds = true
            Settings.current.blockingSitesSync = "pending"
            await exchange()
            check("on reaches the extension later", link.level == 2, "\(link.level ?? -1)")
            link.setLevel(BlockerLink.standard); await exchange()
            // Switched off in the extension's pop-up, then another site from Aureo's menu.
            _ = await ask(["what": "setFilteringMode", "hostname": "example.net", "level": 0])
            _ = await setBlocking(off: true, page)
            check("the pop-up's site survives Aureo's switch", Set(Settings.current.blockingDisabledSites) == ["example.org", "example.net", "example.com"], "\(Settings.current.blockingDisabledSites)")
            // The extension's page goes away while it loads: later changes must still get through.
            for _ in 0..<3 {
                link.reset()
                link.exchange()
                for _ in 0..<60 { await rest(0.01); link.reset() }
            }
            let through = await soon { link.exchange(then: $0) }
            check("changes still get through after a cut-off load", through)
            }
            guard part == nil || part == "private" else { log("shield: finished"); return }
            // Private: its own answer, in memory only.
            let a = self.newPrivateWindow(url: URL(string: "https://example.com/"), present: false)
            let b = self.newPrivateWindow(url: URL(string: "https://example.com/"), present: false)
            await rest(3)
            if let pa = a.store.selected?.page, let pb = b.store.selected?.page {
                @MainActor func scripts(_ p: Page) -> Int { p.webView.configuration.userContentController.userScripts.count }
                check("private carries the YouTube script", scripts(pa) == 1)
                let p0 = await adRequest(pa)
                check("private blocks", p0 == "blocked", p0)
                _ = await setBlocking(off: true, pa)
                let p1 = await adRequest(pa)
                check("private switch off lets it through", p1 == "sent" && scripts(pa) == 0, p1)
                check("other private window unaffected", !SiteRules.applies(.blockingOff, to: pb) && scripts(pb) == 1)
                check("private choice not saved", !file().contains("\"example.com\"") && !SiteRules.applies(.blockingOff, to: page))
                _ = await setBlocking(off: false, pa)
                let p2 = await adRequest(pa)
                check("private back on", p2 == "blocked" && scripts(pa) == 1, p2)
            } else { check("private pages", false) }

            // JavaScript per site.
            let local = Engine.shared.ensurePage(for: Store.normal.newTab(url: base + "/js.html"))
            await rest(2)
            check("scripts run", local.webView.title == "ran", local.webView.title ?? "nil")
            SiteRules.set(.scriptsOff, true, for: "127.0.0.1")
            local.webView.reload(); await rest(2)
            check("scripts off", local.webView.title == "still", local.webView.title ?? "nil")
            check("only that address", !SiteRules.applies(.scriptsOff, to: "10.0.0.1") && SiteRules.applies(.scriptsOff, to: "127.0.0.1"))
            SiteRules.set(.scriptsOff, false, for: "127.0.0.1")
            local.webView.reload(); await rest(2)
            check("scripts back", local.webView.title == "ran" && Settings.current.scriptsBlockedSites.isEmpty, local.webView.title ?? "nil")
            log("shield: finished")
        }
    }

    /// SORREL_YOUTUBETEST=background|tidy: live YouTube, no sign-in. `background` (SORREL_DELAY=100): a playing video keeps
    /// its place moving after its tab is left, and a "Continue watching?" box raised with nobody there is answered
    /// while one raised over a paused video is not. `tidy` (SORREL_DELAY=30): Shorts and suggestions are gone.
    func debugYouTubeTest(_ part: String, log: @escaping (String) -> Void) {
        func check(_ name: String, _ ok: Bool, _ note: String = "") {
            log("yt: \(name) expected=true got=\(ok)" + (note.isEmpty ? "" : " [\(note)]"))
        }
        func rest(_ s: Double) async { try? await Task.sleep(nanoseconds: UInt64(s * 1e9)) }
        @MainActor func js(_ page: Page, _ body: String) async -> String {
            await withCheckedContinuation { c in
                page.webView.callAsyncJavaScript(body, arguments: [:], in: nil, in: .page) { r in
                    switch r { case .success(let v): c.resume(returning: "\(v)"); case .failure(let e): c.resume(returning: "error \(e.localizedDescription)") }
                }
            }
        }
        let time = "const v = document.querySelector('video'); return v ? v.currentTime : -1;"
        Task { @MainActor in
            if part == "tidy" {
                let count = """
                const seen = s => [...document.querySelectorAll(s)].filter(e => e.getClientRects().length > 0).length;
                return JSON.stringify({ shorts: seen('a[href^="/shorts/"]'), related: seen('ytd-watch-next-secondary-results-renderer'), videos: seen('a[href^="/watch"]'),
                  left: [...document.querySelectorAll('a[href^="/shorts/"]')].filter(e => e.getClientRects().length > 0).slice(0, 3).map(e => { let p = e, o = []; while (p && p !== document.body && o.length < 9) { o.push(p.localName + (p.id ? '#' + p.id : '')); p = p.parentElement; } return o.join('<'); }) });
                """
                for on in [false, true] {
                    Settings.current.youtubeHideShorts = on
                    Settings.current.youtubeHideSuggested = on
                    Blocker.shared.settingsChanged()
                    await rest(1.5)
                    let search = Engine.shared.ensurePage(for: Store.normal.newTab(url: "https://www.youtube.com/results?search_query=cats"))
                    let watch = Engine.shared.ensurePage(for: Store.normal.newTab(url: "https://www.youtube.com/watch?v=dQw4w9WgXcQ"))
                    await rest(10)
                    log("yt: hiding=\(on) search \(await js(search, count)) watch \(await js(watch, count))")
                }
                return
            }
            let item = Store.normal.newTab(url: "https://www.youtube.com/watch?v=dQw4w9WgXcQ")
            let page = Engine.shared.ensurePage(for: item)
            await rest(20)
            _ = await js(page, "const v = document.querySelector('video'); await v.play(); return 1;")
            Store.normal.newTab(url: "aureo://welcome")
            await rest(2)
            let t1 = await js(page, time)
            check("tab left", Store.normal.selected !== item && page.webView.superview == nil)
            _ = await js(page, "window._lact = 5; return 1;")
            for _ in 0..<8 {
                await rest(3)
                log("yt: away " + (await js(page, "const v = document.querySelector('video'); return [v.currentTime.toFixed(1), v.paused, v.readyState, v.seeking, v.playbackRate, v.duration.toFixed(0), document.visibilityState, v.ended].join(' ');")))
            }
            let t2 = await js(page, time)
            check("still playing", t1 != t2 && (Double(t2) ?? -1) > 0, "\(t1) -> \(t2)")
            check("counts as being there", await js(page, "return Date.now() - window._lact < 30000;") == "1")
            check("never asleep while playing", !Store.normal.canSleep(item))
            await rest(38)
            let raise = """
            document.querySelector('video').pause();
            const d = document.createElement('yt-confirm-dialog-renderer');
            const b = document.createElement('div'); b.id = 'confirm-button';
            const c = document.createElement('button'); let hit = false; d.addEventListener('click', e => { hit = !!e.target.closest('button'); }, true); document.body.append(d); await new Promise(r => setTimeout(r, 300));
            const own = d.querySelector('#confirm-button'); if (own) own.append(c); else { b.append(c); d.append(b); }
            d.dispatchEvent(new CustomEvent('yt-popup-opened', { bubbles: true, composed: true, detail: d }));
            await new Promise(r => setTimeout(r, 1500)); d.remove();
            window.birchNote = d.isConnected + ' buttons=' + d.querySelectorAll('button').length + ' ' + d.outerHTML.slice(0, 500);
            return hit + ' ' + document.querySelector('video').paused;
            """
            let r = await js(page, raise)
            check("question answered with nobody there", r == "true false", r)
            if r != "true false" { log("yt: dialog " + (await js(page, "return window.birchNote;"))) }
            _ = await js(page, "document.dispatchEvent(new KeyboardEvent('keydown', { key: 'Shift' })); return 1;")
            let r2 = await js(page, raise)
            check("left alone when someone is there", r2 == "false true", r2)
            log("yt: finished")
        }
    }
}
