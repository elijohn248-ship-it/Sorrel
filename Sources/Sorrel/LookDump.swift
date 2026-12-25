import AppKit
import WebKit

/// Synthetic sidebar content for the visual reference: made-up titles on `birch://spec-*` tabs (which load
/// nothing), three spaces, shared favorites, pinned folders and today's tabs. Never touches the network.
final class VisualFixture {
    let spaces: [Space]
    let favorites: [Item]
    let openFolder: Item, closedFolder: Item
    let pinned: [Item]
    let today: [Item]
    var selected: Item { today[0] }
    var other: Item { today[2] }
    var space: Space { spaces[0] }

    init(_ m: MainWindowController) {
        let store = m.store
        let before = store.spaces
        for f in store.favorites { store.closeAndUnpin(f) }
        func tab(_ label: String, _ title: String, in space: Space) -> Item {
            store.newTab(url: "birch://spec-\(label)", title: title, in: space, select: false)
        }
        let a = store.addSpace(name: "Studying", icon: "📚", theme: Theme.presets[0])
        let b = store.addSpace(name: "Personal", icon: "🌿", theme: Theme.presets[1])
        let c = store.addSpace(name: "Work", icon: "🔥", theme: Theme.presets[2])
        spaces = [a, b, c]
        for s in before { store.removeSpace(s) }
        store.switchSpace(to: a)
        _ = tab("personal", "Personal notes", in: b)
        _ = tab("work", "Shift schedule", in: c)

        favorites = [("mail", "Mail"), ("calendar", "Calendar"), ("notes", "Notes"), ("music", "Music")].map { l, t in
            let item = tab(l, t, in: a)
            store.toggleFavorite(item)
            return item
        }
        openFolder = store.addFolder(named: "Pharmacology", in: a)
        closedFolder = store.addFolder(named: "Archive", in: a)
        for (l, t) in [("pharm-1", "Antibiotics overview"), ("pharm-2", "Autonomic drugs")] {
            store.move(tab(l, t, in: a), to: .pinned(a, openFolder))
        }
        store.move(tab("old-1", "Last year’s exams", in: a), to: .pinned(a, closedFolder))
        store.setExpanded(closedFolder, false)
        pinned = [("anki", "Anki deck"), ("slides", "Lecture slides")].map { l, t in
            let item = tab(l, t, in: a)
            store.togglePin(item)
            return item
        }
        // newTab puts each new tab at the top, so add them bottom-first.
        let titles = [("pathology", "Pathology atlas"), ("asleep", "Sleeping tab, never opened"),
                      ("cardio", "Cardiology notes"),
                      ("long", "A very long tab title that goes on and on to show how the sidebar truncates names"),
                      ("renal", "Renal physiology review")]
        var made: [Item] = []
        for (l, t) in titles { made.insert(tab(l, t, in: a), at: 0) }
        today = made
        store.select(today[2]); store.select(today[0])   // two opened tabs; the "Sleeping" one never is
    }
}

/// SORREL_LOOKDUMP=<scratch dir> (docs/visual-reference.md, steps 1 and 3): for each named state, set it up
/// through the real code paths, wait for animations to settle, and write `look-<state>.<appearance>.json`, the
/// window's views and layers (LookTree). With SORREL_LOOKSHOTS=<dir> it also waits after each state for an outside
/// script (tools/look-screenshots.sh) to capture the composited window. SORREL_LOOKONLY=<prefix>,… limits the
/// states. Test build with SORREL_HOME only.
enum LookDump {
    static let visualVersion = "1.0.0"
    static let size = NSSize(width: 1320, height: 860)

    /// The id of a window's content view, and the prefix for its controller's properties.
    static func rootID(for window: NSWindow) -> (String, String) {
        if let main = window.windowController as? MainWindowController { return main.store.isPrivate ? ("private", "private") : ("window", "") }
        if window.windowController is MiniWindowController { return ("mini", "mini") }
        if window.windowController is SettingsWindowController { return ("settings", "settings") }
        if NSStringFromClass(type(of: window)).contains("Popover") { return ("popover", "popover") }
        return ("window-" + String(describing: type(of: window)), "other")
    }

    struct State {
        let name: String
        var wait: TimeInterval = 0.9
        let setup: () -> Void
        let teardown: () -> Void
        /// The windows to dump (the main window plus any popovers by default).
        var windows: (() -> [NSWindow])? = nil
    }

    static func run(dir path: String, app: AppDelegate, log: @escaping (String) -> Void) {
        guard isTestBuild, isTestProfile else { log("lookdump: refused (test build with SORREL_HOME only)"); return }
        let dir = URL(fileURLWithPath: path, isDirectory: true)
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        let shots = ProcessInfo.processInfo.environment["SORREL_LOOKSHOTS"].map { URL(fileURLWithPath: $0, isDirectory: true) }
        let m = app.main!
        m.window?.setContentSize(size)
        let fx = VisualFixture(m)
        // SORREL_LOOKONLY=<prefix>[,<prefix>…] dumps only the states whose names start with one of them.
        let only = ProcessInfo.processInfo.environment["SORREL_LOOKONLY"]?.split(separator: ",").map(String.init)
        let states = makeStates(m, fx).filter { s in only.map { $0.contains { s.name.hasPrefix($0) } } ?? true }
        var queue: [(TimeInterval, () -> Void)] = []
        var written = 0
        // The private window comes after everything else: a window that opens and closes makes the main sidebar
        // draw again, which must not touch the other states.
        let others = states.filter { $0.name != "window/private" }, last = states.filter { $0.name == "window/private" }
        for (appearance, states) in [("light", others), ("dark", others), ("light", last), ("dark", last)] {
            queue.append((0.2, {
                NSApp.appearance = NSAppearance(named: appearance == "dark" ? .darkAqua : .aqua)
                m.applyTheme(animated: false)
            }))
            for s in states {
                queue.append((1.0, s.setup))   // the state before has finished leaving
                queue.append((s.wait, {
                    let windows = s.windows?() ?? ([m.window].compactMap { $0 } + popovers())
                    let file = "look-" + s.name.replacingOccurrences(of: "/", with: ".") + "." + appearance + ".json"
                    let count = write(state: s.name + "/" + appearance, appearance: appearance, windows: windows,
                                      main: windows.first ?? m.window!, to: dir.appendingPathComponent(file))
                    written += 1
                    log("lookdump: \(file) nodes=\(count)")
                }))
                if let shots {
                    queue.append((-1, {   // -1: wait for the outside script instead of a fixed time
                        let windows = s.windows?() ?? ([m.window].compactMap { $0 } + popovers())
                        let base = "look-" + s.name.replacingOccurrences(of: "/", with: ".") + "." + appearance
                        requestShot(base: base, windows: windows, dir: shots, log: log)
                    }))
                }
                queue.append((0, s.teardown))
            }
        }
        func next() {
            guard !queue.isEmpty else {
                NSApp.appearance = nil
                log("lookdump: done version=\(visualVersion) files=\(written)")
                NSApp.terminate(nil)
                return
            }
            let (delay, step) = queue.removeFirst()
            if delay < 0 {   // a screenshot: wait (up to 20 s) for the outside script to say it has the picture
                step()
                waitForShot(dir: shots!, deadline: Date().addingTimeInterval(20), log: log, then: next)
                return
            }
            DispatchQueue.main.asyncAfter(deadline: .now() + delay) { step(); next() }
        }
        log("lookdump: \(states.count) states x 2 appearances")
        next()
    }

    /// A value as canonical JSON text (for comparing).
    static func json(_ v: Any) -> String {
        let d = (try? JSONSerialization.data(withJSONObject: MotionDump.finite(v), options: [.sortedKeys, .fragmentsAllowed])) ?? Data()
        return String(decoding: d, as: UTF8.self)
    }

    static func popovers() -> [NSWindow] {
        NSApp.windows.filter { $0.isVisible && NSStringFromClass(type(of: $0)).contains("Popover") }
            .sorted { $0.frame.minX == $1.frame.minX ? $0.frame.minY < $1.frame.minY : $0.frame.minX < $1.frame.minX }
    }

    // MARK: Output

    /// Writes one state; nodes go one per line so diffs stay readable. Returns the node count.
    @discardableResult
    static func write(state: String, appearance: String, windows: [NSWindow], main: NSWindow, to url: URL) -> Int {
        func compact(_ o: Any) -> String {
            let d = (try? JSONSerialization.data(withJSONObject: MotionDump.finite(o), options: [.sortedKeys, .withoutEscapingSlashes, .fragmentsAllowed])) ?? Data()
            return MotionDump.shortestNumbers(String(decoding: d, as: UTF8.self))
        }
        let mainFrame = main.contentRect(forFrameRect: main.frame)
        var total = 0
        var parts: [String] = []
        for w in windows {
            w.contentView?.layoutSubtreeIfNeeded()   // no layout left pending from the state before
            let (root, prefix) = rootID(for: w)
            let nodes = LookTree.nodes(window: w, rootID: root, controllerPrefix: prefix)
            total += nodes.count
            let content = w.contentRect(forFrameRect: w.frame)
            let origin = [LookTree.round(content.minX - mainFrame.minX), LookTree.round(mainFrame.maxY - content.maxY)]
            let header: [String: Any] = ["root": root, "origin": origin,
                                         "size": [LookTree.round(content.width), LookTree.round(content.height)],
                                         "scale": LookTree.round(w.backingScaleFactor), "corner_radius": LookTree.round(w.outerCornerRadius)]
            var head = compact(header)
            head.removeLast()   // reopen the object to append the node list
            parts.append("    " + head + ",\"nodes\":[\n" + nodes.map { "      " + compact($0) }.joined(separator: ",\n") + "\n    ]}")
        }
        let top: [String: Any] = ["visual_version": visualVersion, "state": state, "appearance": appearance,
                                  "reduced_motion": Motion.reduced,
                                  "generated_by": "SORREL_LOOKDUMP (Sources/Sorrel/LookDump.swift, LookTree.swift)"]
        var head = compact(top)
        head.removeLast()
        let text = head + ",\"windows\":[\n" + parts.joined(separator: ",\n") + "\n]}\n"
        try? Data(text.utf8).write(to: url, options: .atomic)
        return total
    }

    // MARK: Screenshots (step 3)

    /// Tells tools/look-screenshots.sh which windows to capture: "<file base> <window id> [<window id> …]".
    private static func requestShot(base: String, windows: [NSWindow], dir: URL, log: (String) -> Void) {
        try? FileManager.default.removeItem(at: dir.appendingPathComponent("taken"))
        // A child window (a popover) is already in its parent's picture.
        let top = windows.filter { w in !windows.contains { $0 === w.parent } }
        let line = ([base] + top.map { "\($0.windowNumber)" }).joined(separator: " ") + "\n"
        try? Data(line.utf8).write(to: dir.appendingPathComponent("ready.tmp"), options: .atomic)
        try? FileManager.default.moveItem(at: dir.appendingPathComponent("ready.tmp"), to: dir.appendingPathComponent("ready"))
        log("lookdump: shot requested \(base)")
    }

    private static func waitForShot(dir: URL, deadline: Date, log: @escaping (String) -> Void, then: @escaping () -> Void) {
        let taken = dir.appendingPathComponent("taken")
        if FileManager.default.fileExists(atPath: taken.path) {
            try? FileManager.default.removeItem(at: taken)
            then(); return
        }
        if Date() > deadline {
            try? FileManager.default.removeItem(at: dir.appendingPathComponent("ready"))
            log("lookdump: shot timed out"); then(); return
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.1) { waitForShot(dir: dir, deadline: deadline, log: log, then: then) }
    }

    // MARK: States

    private static func makeStates(_ m: MainWindowController, _ fx: VisualFixture) -> [State] {
        let store = m.store
        let sidebar = m.sidebar
        let window = m.window!
        // The order of today's tabs once everything is made (set just before returning); states that move tabs
        // (a split coming apart puts its tabs back side by side) must not leak into the next state.
        var todayOrder: [Item] = []
        func baseline() {
            for (i, item) in todayOrder.enumerated() where fx.space.today.firstIndex(where: { $0 === item }) != i {
                store.move(item, to: .today(fx.space), index: i)
            }
            sidebar.debugSetExpanded(fx.openFolder, true)   // the outline keeps its own open/closed record
            sidebar.debugSetExpanded(fx.closedFolder, false)
            store.switchSpace(to: fx.space)
            store.setTheme(Theme.presets[0], for: fx.space)
            m.applyTheme(animated: false)
            m.debugSetSidebar("pinned")
            store.select(fx.selected)
        }
        func theme(_ t: Theme) -> () -> Void { { store.setTheme(t, for: fx.space); m.applyTheme(animated: false) } }
        var states: [State] = []
        func add(_ name: String, wait: TimeInterval = 0.9, windows: (() -> [NSWindow])? = nil,
                 setup: @escaping () -> Void, teardown: @escaping () -> Void = {}) {
            states.append(State(name: name, wait: wait, setup: { baseline(); setup() }, teardown: teardown, windows: windows))
        }

        // Window
        add("window/sidebar-pinned") {}
        add("window/sidebar-hidden", setup: { m.debugSetSidebar("hidden") }, teardown: { m.debugSetSidebar("pinned") })
        add("window/sidebar-peeking", setup: {
            m.debugCursor = NSPoint(x: 120, y: 400)   // inside the sidebar, so it stays out
            m.debugSetSidebar("peek")
        }, teardown: { m.debugSetSidebar("pinned"); m.debugCursor = nil })
        add("window/sidebar-width-min", setup: { m.resizeSidebar(to: 190) }, teardown: { m.resizeSidebar(to: 250) })
        add("window/sidebar-width-max", setup: { m.resizeSidebar(to: 420) }, teardown: { m.resizeSidebar(to: 250) })
        add("window/minimum-size", setup: { window.setContentSize(window.minSize) }, teardown: { window.setContentSize(size) })
        let enter = Notification(name: NSWindow.willEnterFullScreenNotification, object: window)
        let exit = Notification(name: NSWindow.didExitFullScreenNotification, object: window)
        add("window/fullscreen-pinned", setup: { m.windowWillEnterFullScreen(enter) }, teardown: { m.windowDidExitFullScreen(exit) })
        add("window/fullscreen-hidden", setup: { m.debugSetSidebar("hidden"); m.windowWillEnterFullScreen(enter) },
            teardown: { m.windowDidExitFullScreen(exit); m.debugSetSidebar("pinned") })

        // Theme
        for (i, p) in Theme.presets.enumerated() { add("theme/preset-\(i)", setup: theme(p)) }
        let custom = [["#4F7CFF"], ["#FF8A5B", "#5B8CFF"], ["#7BE0AD", "#F6C85F", "#C86BFA"]]
        for (i, colors) in custom.enumerated() {
            add("theme/custom-\(i + 1)-colour", setup: theme(Theme(colors: colors, angle: 315, intensity: 0.8)))
        }
        for b in [0.0, 0.5, 1.0] {
            var t = Theme.presets[2]; t.brightness = b
            add("theme/brightness-\(b == 0.5 ? "0.5" : String(Int(b)))", setup: theme(t))
        }
        for (label, g) in [("0", 0.0), ("default", Theme.defaultGrain), ("1", 1.0)] {
            var t = Theme.presets[0]; t.grain = g
            add("theme/grain-\(label)", setup: theme(t))
        }

        // Sidebar rows (the baseline already shows selected, opened, sleeping, folders, favorites, pinned, long titles)
        var hovered: SidebarRowView?
        func enterExit(_ type: NSEvent.EventType) -> NSEvent {
            NSEvent.enterExitEvent(with: type, location: .zero, modifierFlags: [], timestamp: 0, windowNumber: window.windowNumber,
                                   context: nil, eventNumber: 0, trackingNumber: 0, userData: nil)!
        }
        add("sidebar/hover-row", setup: {
            guard let outline: NSOutlineView = LookTree.property(sidebar, "outline") else { return }
            let row = outline.row(forItem: fx.other)
            hovered = row >= 0 ? outline.rowView(atRow: row, makeIfNecessary: false) as? SidebarRowView : nil
            hovered?.mouseEntered(with: enterExit(.mouseEntered))
        }, teardown: { hovered?.mouseExited(with: enterExit(.mouseExited)); hovered = nil })
        var extra: [Space] = []
        add("sidebar/many-spaces", setup: {
            for (i, e) in ["🌊", "🎧", "🧪", "🩺", "📷", "🎨", "🍃", "🚲"].enumerated() {
                extra.append(store.addSpace(name: "Extra \(i + 1)", icon: e))
            }
            store.switchSpace(to: fx.space)
        }, teardown: { for s in extra { store.removeSpace(s) }; extra = [] })

        // Overlays
        add("overlay/commandbar-empty", setup: { m.commandBar.present(.newTab) }, teardown: { m.commandBar.dismiss() })
        add("overlay/commandbar-suggestions", wait: 1.6, setup: {   // the list height spring settles
            let words = ["nephrology", "nephron", "nephritis", "nephrotic syndrome", "nephrolithiasis"]
            m.commandBar.debugSuggest = { q in words.filter { $0.hasPrefix(q.lowercased()) } }
            m.commandBar.present(.newTab)
            m.commandBar.debugSetText("neph")
        }, teardown: { m.commandBar.dismiss(); m.commandBar.debugSuggest = nil })
        add("overlay/address-editor", setup: { m.editAddress() }, teardown: { m.commandBar.dismiss() })
        add("overlay/tab-switcher", setup: {
            m.tabSwitcher.show([fx.selected, fx.other] + fx.pinned + [fx.today[4]], selected: fx.other)
        }, teardown: { m.tabSwitcher.show([], selected: nil) })
        add("overlay/peek", wait: 1.2, setup: {
            m.showPeek(URL(string: "birch://spec-peek")!, profileID: nil)
        }, teardown: { m.dismissPeek(refocus: false, animated: false) })
        add("overlay/find-bar", setup: {
            if let wv = fx.selected.page?.webView { m.card.findBar.open(for: wv) }
        }, teardown: { m.card.findBar.close(refocus: false) })
        add("overlay/library", setup: { sidebar.openLibrary(.downloads) }, teardown: { sidebar.closeLibrary() })
        add("overlay/theme-editor", wait: 2.0, setup: { sidebar.showThemeEditor() }, teardown: {
            (LookTree.property(sidebar, "themePopover") as NSPopover?)?.close()
        })
        add("overlay/toast", setup: { m.showToast("Copied the link") }, teardown: {
            (LookTree.property(m, "toastTimer") as Timer?)?.invalidate()
            (LookTree.property(m, "toastBox") as NSView?)?.alphaValue = 0
        })
        var download: DownloadRecord?
        func startDownload() {
            let r = DownloadRecord(file: URL(fileURLWithPath: "/private/tmp/birch-look/Pharmacology Notes.pdf"),
                                   started: Date().addingTimeInterval(-60))   // ~1.5 min left, the same whatever the clock
            r.total = 30_000_000; r.received = 12_000_000; r.fraction = 0.4
            Engine.shared.debugAddDownload(r)
            download = r
        }
        func endDownload() {
            download?.state = .done
            Engine.shared.clearFinishedDownloads()
            download = nil
        }
        add("overlay/downloads-strip", wait: 1.2, setup: startDownload, teardown: endDownload)
        add("overlay/downloads-capsule", wait: 1.2, setup: { m.debugSetSidebar("hidden"); startDownload() },
            teardown: { endDownload(); m.debugSetSidebar("pinned") })

        // Site panel and blocked pop-ups, on a tab showing an https address. The page is local HTML under that
        // address (nothing is fetched) and private, so no favicon or history lookup goes out for the made-up host.
        let sitePage = Engine.shared.makePage(profileID: nil, isPrivate: true)
        sitePage.webView.loadHTMLString("<!doctype html><title>Reading list</title><p>Reading list</p>",
                                        baseURL: URL(string: "https://reading.example/list")!)
        let siteTab = store.newTab(url: "https://reading.example/list", title: "Reading list", in: fx.space,
                                   after: fx.today.last, select: false, page: sitePage)
        func blocked(_ on: Bool) {
            sitePage.blockedPopups = on ? [(URLRequest(url: URL(string: "https://quiz.example/start")!), "reading.example"),
                                          (URLRequest(url: URL(string: "https://quiz.example/results")!), "reading.example")] : []
            sitePage.changed()
        }
        func closePanel() {
            SitePanel.current(in: window)?.close(animated: false)
            sitePage.blockedPopups = []; sitePage.locationStatus = .none
            sitePage.changed()
        }
        add("site/address-box", setup: { store.select(siteTab) }, teardown: closePanel)
        add("site/panel", setup: { store.select(siteTab); SitePanel.present(for: sitePage, byItself: false) }, teardown: closePanel)
        add("site/popup-blocked-icon", setup: { store.select(siteTab); blocked(true) }, teardown: closePanel)
        add("site/popup-blocked-notice", setup: {
            store.select(siteTab); blocked(true)
            SitePanel.present(for: sitePage, byItself: true)   // as a blocked pop-up opens it
        }, teardown: closePanel)
        add("site/location-allowed", setup: {
            store.select(siteTab); sitePage.locationStatus = .allowed; sitePage.changed()
            SitePanel.present(for: sitePage, byItself: false)
        }, teardown: closePanel)

        // Settings: every page, then a search
        let settings = SettingsWindowController.shared
        let settingsWindows: () -> [NSWindow] = { settings.window.map { [$0] } ?? [] }
        let pages = ["General", "Privacy", "Blocking", "Websites", "Tabs", "Sidebar", "Memory & Storage", "Extensions", "Shortcuts", "Updates"]
        for page in pages {
            let slug = page.lowercased().replacingOccurrences(of: " & ", with: "-").replacingOccurrences(of: " ", with: "-")
            add("settings/\(slug)", wait: 1.2, windows: settingsWindows, setup: { settings.show(tabNamed: page) },
                teardown: { settings.window?.orderOut(nil) })
        }
        add("settings/search", wait: 1.2, windows: settingsWindows, setup: {
            settings.show(tabNamed: "General")
            settings.debugSearch("zoom")
        }, teardown: { settings.debugSearch(""); settings.window?.orderOut(nil) })

        // Split
        for (i, label) in ["left", "right"].enumerated() {
            add("split/\(label)-focused", setup: {
                _ = store.makeSplit(fx.selected, with: fx.other)
                store.select(i == 0 ? fx.selected : fx.other)
            }, teardown: { store.unsplit(store.unit(fx.selected)); store.select(fx.selected) })
        }
        todayOrder = fx.space.today

        var privateWindow: MainWindowController?
        add("window/private", windows: { privateWindow?.window.map { [$0] } ?? [] }, setup: {
            privateWindow = AppDelegate.shared.newPrivateWindow(url: URL(string: "birch://spec-private"), present: false)
            privateWindow?.window?.setContentSize(size)
            privateWindow?.window?.orderBack(nil)
        }, teardown: { privateWindow?.close(); privateWindow = nil })
        return states
    }
}
