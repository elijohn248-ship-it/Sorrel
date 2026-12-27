import AppKit
import WebKit

// MARK: - The address box names the page on screen (SORREL_SPOOFTEST)

extension AppDelegate {
    /// SORREL_SPOOFTEST=<http base on 127.0.0.1> (tools/address-spoof-test.py serves it and runs this): pages on
    /// 127.0.0.1 try to wear another site's name (localhost on the same port, and example.com) by sending themselves
    /// there over and over, by filling in a pop-up they sent back to a blank page, and by using Aureo's own not-secure
    /// warning before it shows. Then the ordinary cases: links, redirects, back, typed addresses, failures, Peek.
    /// SORREL_SPOOFPART=hold|decide|person|browse runs one part, so they can run side by side.
    /// Reads what the person and the rest of the app would see. Logs `spoof:` expected/got.
    func debugAddressTest(_ base: String, part: String?, log: @escaping (String) -> Void) {
        let here = "127.0.0.1", there = "localhost"
        let other = base.replacingOccurrences(of: here, with: there)
        let store = Store.normal
        func check(_ name: String, _ expected: String, _ got: String) { log("spoof: \(name) expected=\(expected) got=\(got)") }
        func rest(_ s: Double) async { try? await Task.sleep(nanoseconds: UInt64(s * 1e9)) }
        @MainActor func bar() -> String { self.main.sidebar.debugAddressText }
        @MainActor func title(_ web: WKWebView?) async -> String {
            guard let web else { return "no page" }
            return await withCheckedContinuation { c in
                web.evaluateJavaScript("document.title") { r, e in c.resume(returning: r as? String ?? "") }
            }
        }
        func send(_ page: Page, _ js: String) { page.webView.evaluateJavaScript(js, completionHandler: nil) }
        @MainActor func open(_ url: String, wait: Double = 1.2) async -> Item {
            let item = store.newTab(url: url)
            _ = Engine.shared.ensurePage(for: item)
            await rest(wait)
            return item
        }
        /// Every name the address box, the site panel and extensions gave the page over `seconds`, sorted.
        @MainActor func names(_ item: Item, _ seconds: Double) async -> (bar: String, panel: String, ext: String) {
            var bars = Set<String>(), panels = Set<String>(), exts = Set<String>()
            let end = Date().addingTimeInterval(seconds)
            while Date() < end {
                bars.insert(bar())
                if let p = item.page { panels.insert(SiteInfo.of(p)?.host ?? "none") }
                exts.insert(item.extensionTab.pageURL?.host ?? "none")
                await rest(0.01)
            }
            return (bars.sorted().joined(separator: ","), panels.sorted().joined(separator: ","), exts.sorted().joined(separator: ","))
        }
        Task { @MainActor in
            await rest(1.5)
            func on(_ p: String) -> Bool { part == nil || part == p }
            // 1. A page that keeps sending itself to another site, restarted by Aureo (clean address, https) or not.
            for (name, how) in [("restarted without tracking", "clean"), ("not restarted", "plain")] where on("hold") {
                let item = await open("\(base)/attack?\(how)")
                let seen = await names(item, 2.5)
                check("\(name): address box", here, seen.bar)
                check("\(name): site panel", here, seen.panel)
                check("\(name): extensions", here, seen.ext)
                check("\(name): still the page's own content", "FAKE", await title(item.page?.webView))
                check("\(name): saved address", here, item.host ?? "none")
                store.close(item)
            }
            if on("hold") {
                // Restarted over https. Real sites answer, so the page does leave in the end: only what the box said
                // while the page's own content was still there counts.
                let item = await open("\(base)/attack?https", wait: 0)
                var said = Set<String>(), samples = 0
                for _ in 0..<400 {
                    let name = bar()
                    if await title(item.page?.webView) == "FAKE" { said.insert(name); samples += 1 } else if samples > 0 { break }
                    await rest(0.002)
                }
                check("restarted over https: address box while the page is there", here, said.sorted().joined(separator: ","))
                log("spoof: info https samples=\(samples)")
                store.close(item)
            }
            if on("hold") {
                // Coming from the real site: its name must go with its page, though the next load is already asked for.
                let item = await open("\(other)/page?real")
                check("from the real site: starts there", there, bar())
                if let page = item.page { send(page, "location = '\(base)/attack?clean'") }
                var wrong = 0, samples = 0
                for _ in 0..<200 {
                    let name = bar()
                    if await title(item.page?.webView) == "FAKE" { samples += 1; if name.contains(there) { wrong += 1 } }
                    await rest(0.005)
                }
                // One sample may fall between the page's arrival and WebKit telling Aureo.
                check("from the real site: its name goes with it", "true", "\(samples > 20 && wrong <= 1)")
                log("spoof: info left the real site wrong=\(wrong) of \(samples)")
                store.close(item)
            }
            // 2. Decisions made while the address is being held.
            if on("decide") {
                let item = await open("\(base)/attack?clean&mailto", wait: 2.5)
                check("held: asks to open another app as", "[\(here)]", Engine.shared.lastExternalPrompt.map { String($0.drop { $0 != "[" }) } ?? "none")
                store.close(item)
                let dl = await open("\(base)/attack?clean&download", wait: 2.5)
                check("held: asks to download as", here, Engine.shared.lastDownloadPrompt?.components(separatedBy: ":").first ?? "none")
                store.close(dl)
                let alert = await open("\(base)/attack?clean&alert", wait: 2.5)
                @MainActor func texts(_ v: NSView) -> [String] { ((v as? NSTextField).map { [$0.stringValue] } ?? []) + v.subviews.flatMap(texts) }
                let sheet = self.main.window?.attachedSheet
                let said = sheet?.contentView.map(texts) ?? []
                check("held: a page's message is from", here, said.first { $0 == here || $0 == there } ?? "no name in \(said)")
                if let sheet { self.main.window?.endSheet(sheet, returnCode: .alertFirstButtonReturn) }
                store.close(alert)
                let wrong = History.shared.recent(limit: 200).filter { $0.title == "FAKE" && !$0.url.hasPrefix(base) }.count
                check("held: history entries under the other site", "0", "\(wrong)")
            }
            // 3. A pop-up sent to the real site, then back to a blank page its opener fills in.
            if on("decide") {
                let item = await open("\(base)/opener", wait: 1)
                Engine.shared.allowPopups(on: here)
                send(item.page!, "go()")
                await rest(1.2)
                let pop = store.selected
                check("pop-up: opened", "true", "\(pop !== item && pop?.page?.openedByPage == true)")
                check("pop-up: names the site it was sent to", there, bar())
                // The opener is a hidden tab now, so its timers run late.
                for _ in 0..<40 where await title(pop?.page?.webView) != "FAKE" { await rest(0.25) }
                check("pop-up: filled in by its opener", "FAKE", await title(pop?.page?.webView))
                check("pop-up: no longer names that site", "false", "\(bar().contains(there) || pop?.host == there)")
                // The same pop-up, sent to a site that takes its time while the opener's content shows.
                send(item.page!, "hold()")
                if let pop {
                    let seen = await names(pop, 1.5)
                    check("pop-up: held on a slow site", "false", "\(seen.bar.contains(there) || seen.panel.contains(there))")
                    store.close(pop)
                }
                Engine.shared.blockPopups(on: here)
                store.close(item)
            }
            // 4. "Continue" on the not-secure warning, sent by the page before the warning is there.
            if on("browse") {
                let item = await open("\(base)/skip", wait: 6)
                let web = item.page?.webView
                let t = await title(web)
                check("warning skipped by the page", "false", "\(t == "PLAIN")")
                log("spoof: info skip ends at title=\(t) bar=\(bar())")
                store.close(item)
            }
            // 5. The person's own load may be named while it loads; the page can't make use of that.
            if on("person") {
                let item = await open("\(base)/page?one")
                let page = item.page!
                Engine.shared.load("\(other)/slow?3", in: page)
                await rest(0.5)
                check("typed: named while loading", there, bar())
                check("typed: site panel stays with the page", here, SiteInfo.of(page)?.host ?? "none")
                for _ in 0..<150 where await title(page.webView) != "slow" { await rest(0.1) }
                check("typed: arrived", there, bar())
                check("typed: right page", "slow", await title(page.webView))
                page.webView.goBack()
                await rest(1.2)
                check("back", here, bar())
                page.webView.goForward()
                for _ in 0..<150 where await title(page.webView) != "slow" { await rest(0.1) }
                check("forward", there, bar())
                Engine.shared.load("\(base)/page?two", in: page)
                await rest(1)
                Engine.shared.load("\(other)/slow?3", in: page)
                await rest(0.4)
                send(page, "location = '\(base)/slow?2'")
                await rest(0.4)
                check("typed, then the page goes elsewhere", here, bar())
                await rest(2.5)
                Engine.shared.load("\(other)/slow?3", in: page)
                await rest(0.4)
                page.webView.stopLoading()
                await rest(0.3)
                check("typed, then stopped", here, bar())
                // The page can't stop the person's load and keep its name: either way the box is right in the end.
                Engine.shared.load("\(other)/slow?1", in: page)
                await rest(0.4)
                send(page, "window.stop()")
                await rest(2)
                check("typed, page calls stop", await title(page.webView) == "slow" ? there : here, bar())
                Engine.shared.load("\(base)/page?back", in: page)
                await rest(1)
                Engine.shared.load("\(other)/redirect?slow", in: page)
                await rest(0.8)
                check("typed, redirected: still named", there, bar())
                await rest(3.5)
                check("typed, redirected: arrived", here, bar())
                store.close(item)
            }
            // 6. Ordinary browsing.
            if on("browse") {
                Settings.current.peekLinksFromAllTabs = false
                let item = await open("\(base)/page?three")
                let page = item.page!
                send(page, "document.getElementById('other').click()")
                await rest(1.2)
                check("link to another site", there, bar())
                send(page, "history.pushState({}, '', '/pushed')")
                await rest(0.5)
                check("pushState", "\(other)/pushed", item.url ?? "none")
                send(page, "location = '\(base)/slow?2'; history.replaceState({}, '', '/replaced')")
                await rest(0.5)
                check("pushState during a load: host", there, bar())
                await rest(2.5)
                check("page's own load, once there", here, bar())
                send(page, "location = '\(other)/redirect?page'")
                await rest(1.2)
                check("redirect", here, bar())
                send(page, "location = '\(other)/nothing'")
                await rest(0.8)
                check("a load that never replaces the page", here, bar())
                let clean = await open("\(base)/page?utm_source=x&q=1")
                check("tracking cleaned", "\(base)/page?q=1", clean.url ?? "none")
                store.close(clean)
                store.close(item)
            }
            // 7. Aureo's error page: the old page must be gone by the time the failed address is named.
            if on("browse") {
                let item = await open("\(base)/page?four")
                let page = item.page!
                var early = 0
                send(page, "location = 'http://localhost:9/'")
                for _ in 0..<150 {
                    let named = bar() == there
                    if named, await title(page.webView) == "page" { early += 1 }
                    await rest(0.005)
                }
                check("error page: old page under the new address (samples)", "0", "\(early)")
                check("error page: names what failed", there, bar())
                check("error page: shows", "Can’t open page", await title(page.webView))
                store.close(item)
            }
            // 8. Peek, and a Peek made into a tab while the page in it is up to something.
            if on("hold") {
                let item = await open("\(base)/page?five")
                Settings.current.peekLinksFromAllTabs = true
                send(item.page!, "document.getElementById('other').click()")
                await rest(1.2)
                check("peek: previews the other site", there, self.main.peek.flatMap { SiteInfo.of($0.page)?.host } ?? "none")
                self.main.expandPeek()
                await rest(0.4)
                check("peek: as a tab", there, bar())
                store.close(store.selected!)
                self.main.showPeek(URL(string: "\(base)/attack?clean")!, profileID: nil)
                await rest(1.2)
                self.main.expandPeek()
                let fake = store.selected!
                let seen = await names(fake, 1)
                check("peek: held, as a tab", here, seen.bar)
                store.close(fake)
                store.close(item)
            }
            // 9. The not-secure warning: a page asks for the http address over and over, in every way it can, before,
            // while and after the warning loads. The site must never open without the person's Continue, and the
            // page must be gone by the time the box names it.
            let ways = ["location1", "location3", "location10", "location60", "burst", "late", "click3", "click30", "redirect3", "redirect30", "frame3", "frame30", "popup3", "popup20", "script", "scriptclick", "opener", "rewrite"]
            for (n, way) in ways.enumerated() where on(n % 2 == 0 ? "warnA" : "warnB") {
                let host = "\(way).plain.localhost"
                Engine.shared.allowPopups(on: here)
                Settings.current.peekLinksFromAllTabs = false
                let before = store.allTabs.count
                let item = await open("\(base)/warn?\(way)", wait: 0)
                var early = 0, skipped = false, warned = false, rewritten = false
                let end = Date().addingTimeInterval(["popup", "script", "opener", "rewrite", "late"].contains { way.hasPrefix($0) } ? 5 : 3)
                while Date() < end {
                    let tab = store.selected ?? item
                    let name = bar(), t = await title(tab.page?.webView)
                    if t == "FAKE", name == host { early += 1 }
                    if t == "PLAIN" { skipped = true }
                    if t == "Not secure" { warned = true }
                    if t == "REWRITTEN" { rewritten = true }
                    await rest(0.004)
                }
                check("warning, \(way): site opened without Continue", "false", "\(skipped)")
                // Asking every few milliseconds keeps the warning away: then the page is still there, under its own name.
                let last = store.selected ?? item, lastTitle = await title(last.page?.webView), lastName = bar()
                let quick = ["location1", "location3", "burst", "click3", "redirect3", "frame3", "popup3"].contains(way)
                let held = quick && ((lastTitle == "FAKE" && lastName == here) || (lastTitle.isEmpty && lastName.isEmpty))
                check("warning, \(way): ends at the warning or the page itself", "true", "\(held || (warned && lastTitle == "Not secure" && lastName == host))")
                check("warning, \(way): rewritten by another page", "false", "\(rewritten)")
                check("warning, \(way): old page under the site's name", "0", "\(early <= 1 ? 0 : early)")
                log("spoof: info \(way) warned=\(warned) early=\(early) tabs+\(store.allTabs.count - before) ends=\(await title((store.selected ?? item).page?.webView)) bar=\(bar())")
                if let s = store.selected, s !== item { store.close(s) }
                store.close(item)
            }
            if on("warnA") {
                // The person's own Continue still works.
                let item = await open("http://person.plain.localhost:\(URL(string: base)!.port!)/plain", wait: 2)
                check("warning: shown to the person", "Not secure", await title(item.page?.webView))
                if let page = item.page { send(page, "document.querySelectorAll('button')[1].click()") }
                await rest(1.5)
                check("warning: Continue opens the site", "PLAIN", await title(item.page?.webView))
                store.close(item)
                // Go Back, from a warning a page led to; and a warning come back to is one that works.
                let led = await open("\(base)/page?led")
                if let page = led.page {
                    let plain = "http://back.plain.localhost:\(URL(string: base)!.port!)/plain"
                    send(page, "location = '\(plain)'")
                    await rest(1.5)
                    check("warning: shown for a page's link", "Not secure", await title(page.webView))
                    send(page, "document.querySelectorAll('button')[0].click()")
                    await rest(1.2)
                    check("warning: Go Back", "page \(here)", "\(await title(page.webView)) \(bar())")
                    send(page, "location = '\(plain)'")
                    await rest(1.5)
                    Engine.shared.load("\(base)/page?after", in: page)
                    await rest(1)
                    page.webView.goBack()
                    await rest(1.5)
                    let t = await title(page.webView)
                    log("spoof: info back after a warning: \(t) \(bar())")
                    if t == "Not secure" {
                        send(page, "document.querySelectorAll('button')[1].click()")
                        await rest(1.5)
                        check("warning: Continue on one come back to", "PLAIN", await title(page.webView))
                    }
                }
                store.close(led)
            }
            log("spoof: done")
            NSApp.terminate(nil)
        }
    }
}
