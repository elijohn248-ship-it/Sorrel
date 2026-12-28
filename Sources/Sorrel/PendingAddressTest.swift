import AppKit
import WebKit

// MARK: - SORREL_ADDRTEST

extension AppDelegate {
    /// What every place that names a tab's site says at one moment, beside where the page on screen really is.
    struct AddressSample {
        var shown: String, saved: String, panel: String, ext: String, engine: String, real: String
        /// The surfaces a person or an extension trusts.
        var claims: [String] { [shown, saved, panel, ext] }
    }

    @MainActor func addressSample(_ item: Item) async -> AddressSample {
        let page = item.page
        let web = page?.webView
        let s = AddressSample(shown: main.sidebar.debugAddressText, saved: item.url ?? "-",
                              panel: page.flatMap { SiteInfo.of($0) }?.host ?? "-",
                              ext: item.extensionTab.pageURL?.absoluteString ?? "-",
                              engine: web?.url?.absoluteString ?? "-", real: "")
        let real = try? await web?.evaluateJavaScript("location.host + ' ' + (document.querySelector('h1') || {}).textContent") as? String
        return AddressSample(shown: s.shown, saved: s.saved, panel: s.panel, ext: s.ext, engine: s.engine, real: real ?? "-")
    }

    /// SORREL_ADDRTEST=spoof|decisions|upgrade|windows|person|normal, SORREL_ADDRPORT=<port of tools/address-test.py's fixture>.
    /// The page is on localhost, the site it pretends to be on 127.0.0.1. A check fails only when a surface named the
    /// other site and the page asked right after was still the fake one, so a load that arrives can't fail it.
    func debugPendingAddressTest(_ part: String, port: String, log: @escaping (String) -> Void) {
        func check(_ name: String, _ want: String, _ got: String, _ note: String = "") {
            log("addr: \(name) expected=\(want.replacingOccurrences(of: " ", with: "_")) got=\(got.replacingOccurrences(of: " ", with: "_"))\(note.isEmpty ? "" : "  " + note)")
        }
        func check(_ name: String, _ ok: Bool, _ note: String = "") { check(name, "true", "\(ok)", note) }
        let here = "http://localhost:\(port)", there = "http://127.0.0.1:\(port)"
        @MainActor func pause(_ s: Double) async { try? await Task.sleep(for: .seconds(s)) }
        @MainActor func run(_ item: Item, _ js: String) { item.page?.webView.evaluateJavaScript(js + "; 1") }
        @MainActor func open(_ url: String) async -> Item {
            let item = main.store.newTab(url: url)
            await pause(1.2)
            for _ in 0..<80 where item.page?.webView.committedURL == nil || item.page?.webView.isLoading == true { await pause(0.1) }   // a busy Mac
            return item
        }
        /// Samples while the page tries to pass for `target`; true checks mean nobody named it.
        @MainActor func watch(_ name: String, _ item: Item, _ target: String, seconds: Double = 2, pends: Bool = true) async {
            var pending = 0, lies = [0, 0, 0, 0], example = ""
            let end = Date().addingTimeInterval(seconds)
            while Date() < end {
                let s = await addressSample(item)
                if s.real.contains("FAKE") {
                    if s.engine.contains(target) { pending += 1 }
                    for (i, c) in s.claims.enumerated() where c.contains(target) { lies[i] += 1; example = "\(s)" }
                }
                await pause(0.01)
            }
            if pends { check("\(name): WebKit had the other address pending", pending > 0, "samples=\(pending)") }
            for (i, surface) in ["address box", "saved tab", "site panel", "extensions"].enumerated() {
                check("\(name): \(surface) never names it", "0", "\(lies[i])", lies[i] > 0 ? example : "")
            }
        }
        Task { @MainActor in
            await pause(1.5)
            switch part {
            case "spoof":
                for (name, js) in [
                    ("tracking clean-up loop", "setInterval(() => { location = '\(there)/hang?utm_source=' + Math.random() }, 60)"),
                    ("plain loop", "setInterval(() => { location = '\(there)/hang?a=' + Math.random() }, 60)"),
                    ("one slow load", "location = '\(there)/hang'"),
                    ("answer that never commits", "setInterval(() => { location = '\(there)/nothing?utm_source=' + Math.random() }, 60)"),
                ] {
                    let item = await open(here + "/fake")
                    run(item, js)
                    await watch(name, item, "127.0.0.1")
                    main.store.close(item)
                }
            case "upgrade":
                let item = await open(here + "/fake")
                run(item, "setInterval(() => { location = 'http://example.com/?a=' + Math.random() }, 5)")
                await watch("https upgrade loop", item, "example.com", seconds: 3)
            case "decisions":
                // While the other site is pending, what the page asks for still counts as its own.
                let item = await open(here + "/fake")
                Settings.current.blockingDisabledSites = ["127.0.0.1"]
                let web = item.page!.webView
                run(item, "setInterval(() => { location = '\(there)/hang?utm_source=' + Math.random() }, 60)")
                // The first load still counts as clicked (WebKit treats a script Aureo runs as a click, for a second),
                // so the exception goes on and has to come off again.
                await pause(2)
                var off = 0
                for _ in 0..<60 { if Blocker.shared.debugIsOff(in: web) { off += 1 }; await pause(0.02) }
                check("pending site's blocking exception isn't used", "0", "\(off)")
                run(item, "const a = document.createElement('a'); a.href = URL.createObjectURL(new Blob(['x'], {type: 'application/octet-stream'}));"
                    + " a.download = 'x.bin'; document.body.appendChild(a); setTimeout(() => a.click(), 1500)")
                await pause(3)
                check("download question names the page's site", "localhost: x.bin", Engine.shared.lastDownloadPrompt ?? "none")
                main.store.close(item)
                let slow = await open(here + "/fake")
                run(slow, "location = '\(there)/hang'; setTimeout(() => { location = 'mailto:a@example.com' }, 1500)")
                await pause(3)
                for _ in 0..<80 where Engine.shared.lastExternalPrompt == nil { await pause(0.1) }   // a busy Mac
                check("other-app question site", "[localhost]", Engine.shared.lastExternalPrompt.map { String($0.suffix(11)) } ?? "none")
                Engine.shared.load(there + "/hang", in: slow.page!)
                await pause(0.5)
                check("the person's own load has the exception at once", Blocker.shared.debugIsOff(in: slow.page!.webView))
                slow.page!.webView.stopLoading()
                await pause(0.5)
                check("stopped: blocking is back for the page still here", !Blocker.shared.debugIsOff(in: slow.page!.webView))
                run(slow, "location = '\(there)/real'")
                await pause(1)
                check("arrived: the exception applies", Blocker.shared.debugIsOff(in: slow.page!.webView), slow.url ?? "-")
            case "windows":
                Settings.current.popupAllowedSites = ["localhost"]
                let opener = await open(here + "/fake")
                run(opener, "window.w = window.open('about:blank'); w.document.write('<h1>FAKE</h1>'); setTimeout(() => { w.location = '\(there)/hang' }, 900)")
                await pause(0.6)
                check("pop-up opened", main.store.selected !== opener)
                if let popup = main.store.selected, popup !== opener {
                    await watch("written pop-up with a load pending", popup, "127.0.0.1", seconds: 2.5)
                }
                main.store.select(opener)
                run(opener, "window.v = window.open('\(there)/real')")
                await pause(1.5)
                if let popup = main.store.selected, popup !== opener {
                    check("pop-up names the site it loaded", "127.0.0.1", main.sidebar.debugAddressText)
                    run(opener, "v.location = 'about:blank'; setTimeout(() => { v.document.write('<h1>FAKE</h1>') }, 700)")
                    await pause(1.2)
                    let s = await addressSample(popup)
                    check("the opener wrote into it", s.real.contains("FAKE"), s.real)
                    await watch("emptied pop-up", popup, "127.0.0.1", seconds: 1, pends: false)
                }
            case "person":
                let item = await open(here + "/fake")
                let page = item.page!
                /// `saved`: the tab keeps the address of a load the person started, so quitting meanwhile doesn't lose it.
                @MainActor func expect(_ name: String, box: String) async {
                    let s = await addressSample(item)
                    check("\(name): the fake page is still here", s.real.contains("FAKE"), s.real)
                    check("\(name): address box", box, s.shown)
                    check("\(name): nothing else names it", !((box == "localhost" ? [s.saved] : []) + [s.panel, s.ext]).contains { $0.contains("127.0.0.1") }, "\(s)")
                }
                for (name, path) in [("typed", "/hang"), ("typed with tracking", "/hang?utm_source=x"), ("typed, redirected", "/hop")] {
                    Engine.shared.load(there + path, in: page)
                    await pause(0.8)
                    await expect(name, box: "127.0.0.1")
                    page.webView.stopLoading()
                    await pause(0.4)
                    await expect(name + ", then stopped", box: "localhost")
                }
                Engine.shared.load(there + "/hang", in: page)
                await pause(0.5)
                run(item, "location = '\(here)/hang'")
                await pause(0.5)
                await expect("typed, then the page goes elsewhere", box: "localhost")
                Engine.shared.load(there + "/nothing", in: page)
                await pause(0.8)
                await expect("typed, nothing came", box: "localhost")
                item.extensionTab.load(URL(string: there + "/hang")!)
                await pause(0.5)
                await expect("an extension's load", box: "localhost")
                main.store.newTab(url: there + "/hang")
                await pause(0.8)
                check("new tab still loading: address box", "127.0.0.1", main.sidebar.debugAddressText)
            case "normal":
                let item = await open(here + "/fake")
                let page = item.page!
                @MainActor func expect(_ name: String, _ url: String) async {
                    await pause(0.9)
                    let s = await addressSample(item)
                    let host = URL(string: url)!.host!
                    check("\(name): saved tab", url, s.saved)
                    check("\(name): box, panel", "\(host) \(host)", "\(s.shown) \(s.panel)")
                    check("\(name): extensions", url, s.ext)
                }
                await expect("opened", here + "/fake")
                run(item, "location = '\(there)/real?utm_source=x&a=1'")
                await expect("script, cleaned", there + "/real?a=1")
                run(item, "history.pushState({}, '', '/pushed')")
                await expect("pushState", there + "/pushed")
                run(item, "location.hash = 'part'")
                await expect("jump in the page", there + "/pushed#part")
                page.webView.reload()
                await expect("reload", there + "/pushed#part")
                page.webView.go(to: page.webView.backForwardList.backList.first!)
                await expect("back", here + "/fake")
                page.webView.goForward()
                await expect("forward", there + "/real?a=1")
                Engine.shared.load(here + "/go", in: page)
                await expect("typed, redirected", here + "/real?via=go")
                Engine.shared.load("http://127.0.0.1:9/", in: page)
                await expect("typed, no answer", "http://127.0.0.1:9/")
                let text = try? await page.webView.evaluateJavaScript("document.title") as? String
                check("error page shows", "Can’t open page", text ?? "nil")
                run(item, "location = '\(here)/fake'")
                await expect("away from the error page", here + "/fake")
                run(item, "location = 'http://127.0.0.1:9/x'")
                await expect("script, no answer", "http://127.0.0.1:9/x")
                let seen = History.shared.recent(limit: 50).map(\.url)
                check("history has the pages that loaded", seen.contains(there + "/real?a=1") && seen.contains(here + "/real?via=go"), "\(seen)")
                Engine.shared.load("aureo://welcome", in: page)
                await pause(1)
                check("bundled page", "Aureo aureo://welcome", "\(main.sidebar.debugAddressText) \(item.url ?? "-")")
            default: check("known part", false)
            }
            log("addr: done")
            NSApp.terminate(nil)
        }
    }
}
