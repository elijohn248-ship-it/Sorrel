import AppKit
import WebKit

/// What Aureo knows about a page's site this visit, as the site panel shows it. Built from the page each time;
/// nothing here is saved (pop-up permission lives in `Settings.popupAllowedSites`, location in nobody's memory).
struct SiteInfo: Equatable {
    /// The page's own host (what the switch allows or blocks) and how the address box shows it.
    var host: String
    var shownHost: String
    var secure: Bool
    /// Each blocked pop-up that can be opened later: what it would open, newest first.
    var blocked: [String]
    /// Blocked pop-ups in all, including blank windows the page meant to fill in itself (nothing to open).
    var blockedCount: Int
    /// The sites that asked (the page itself, or a frame on it).
    var askers: [String]
    var popupsAllowed: Bool
    var location: Page.LocationStatus
    /// Ads and trackers are blocked here, and the site's own JavaScript runs (`SiteRules`).
    var blocking: Bool
    var scripts: Bool

    /// Nil for pages without a website behind them (Aureo's own pages, blank tabs, files).
    static func of(_ page: Page) -> SiteInfo? {
        guard let url = page.webView.committedURL, let scheme = url.scheme?.lowercased(), scheme == "http" || scheme == "https",
              let host = url.host?.lowercased(), !host.isEmpty else { return nil }
        let blocked = page.blockedPopups.reversed().map { entry -> String in
            guard let u = entry.request.url else { return "a page" }
            let path = u.path == "/" ? "" : u.path
            return (Site.display(u.host) ?? u.absoluteString) + path
        }
        let askers = Array(Set((page.blockedPopups.map(\.host) + page.blockedBlankHosts).map { $0.lowercased() }
            .filter { !$0.isEmpty })).sorted()
        return SiteInfo(host: host, shownHost: Site.display(host) ?? host, secure: scheme == "https",
                        blocked: blocked, blockedCount: page.blockedPopups.count + page.blockedBlankHosts.count,
                        askers: askers, popupsAllowed: Engine.shared.popupsAllowed(on: host, in: page), location: page.locationStatus,
                        blocking: Settings.current.blockAds && !SiteRules.applies(.blockingOff, to: page),
                        scripts: !SiteRules.applies(.scriptsOff, to: page))
    }

    /// The line under "Location" in the panel. Aureo never remembers a location answer, so this only ever
    /// describes the page as it is now.
    var locationDetail: String {
        switch location {
        case .none: return "Asks every time"
        case .allowed: return "Allowed until you leave or reload"
        case .denied: return "Not allowed this time"
        }
    }

    var popupDetail: String { popupsAllowed ? "Allowed on \(shownHost)" : "Blocked unless you click" }
}

/// Where a site panel comes from: a view, the rect in it to hang below, and the point it grows out of.
struct SitePanelAnchor {
    enum Align { case leading, center }
    weak var view: NSView?
    var rect: NSRect
    /// The control that opened it (the address box's site button); clicks on it toggle the panel.
    weak var origin: NSView?
    var align: Align = .leading

    /// The top-left corner inside a page, for when there is no address box to come out of (sidebar hidden,
    /// a split pane that isn't focused, Peek).
    static func corner(of view: NSView) -> SitePanelAnchor {
        let top = view.isFlipped ? 0 : view.bounds.height
        return SitePanelAnchor(view: view, rect: NSRect(x: 10, y: top, width: 0, height: 0), origin: nil)
    }
}

/// The site panel (Zen's site permissions panel, Arc's feel): a card that drops out of the address box with
/// what Aureo did on this site (pop-ups it blocked, with Open and Always Allow) and this site's permissions
/// (pop-ups: allow/block switch; location: how this page stands, since Aureo asks every time).
///
/// It lives in the window's content view above everything, so it works the same in the main window, mini and
/// private windows. A blocked pop-up opens it by itself (it then leaves after a while unless the pointer is on it);
/// the address box's site button or a right-click on the address box opens it on demand. A click elsewhere,
/// Esc, another tab or the page going away closes it.
final class SitePanel: NSView {
    static let width: CGFloat = 304
    private static let gap: CGFloat = 6
    private static let autoCloseAfter: TimeInterval = 12

    private(set) weak var page: Page?
    private var anchor: SitePanelAnchor
    /// Opened by a blocked pop-up rather than by the person.
    private(set) var openedByItself: Bool
    private(set) var isClosing = false
    private var info: SiteInfo
    private let tint: NSColor
    private let effect = PanelEffectView()
    private let stack = NSStackView()
    private var rowKeys: [String] = []
    private var monitors: [Any] = []
    private var autoClose: Timer?
    private var hovered = false
    private var area: NSTrackingArea?

    // Controls, for tests.
    private(set) var popupSwitch: NSSwitch?
    private(set) var blockingSwitch: NSSwitch?
    private(set) var scriptsSwitch: NSSwitch?
    private(set) var allowButton: NSButton?
    private(set) var openAllButton: NSButton?
    private(set) var openButtons: [NSButton] = []
    private(set) var locationLabel: NSTextField?
    private(set) var blockingLabel: NSTextField?
    private(set) var titleText = ""

    // MARK: Showing

    /// The panel open in `window`, if any (not one already on its way out).
    static func current(in window: NSWindow?) -> SitePanel? {
        window?.contentView?.subviews.lazy.compactMap { $0 as? SitePanel }.first { !$0.isClosing }
    }

    /// The panel showing `page`, wherever it is.
    static func showing(_ page: Page) -> SitePanel? {
        guard let p = current(in: page.webView.window), p.page === page else { return nil }
        return p
    }

    /// Opens the panel for `page` in its window, from the address box when the page is the one it shows, else
    /// from the page's top-left corner. `byItself`: a blocked pop-up opened it, so it leaves after a while.
    @discardableResult
    static func present(for page: Page, byItself: Bool) -> SitePanel? {
        guard let window = page.webView.window, let host = window.contentView, let info = SiteInfo.of(page) else { return nil }
        if let open = showing(page) {
            if !byItself { open.keep() }
            open.refresh()
            return open
        }
        current(in: window)?.close(animated: false)
        var anchor = SitePanelAnchor.corner(of: page.webView)
        var tint: NSColor?
        if let m = window.windowController as? MainWindowController {
            if let a = m.sitePanelAnchor(for: page) { anchor = a }
            tint = m.sitePanelTint
        } else if let mini = window.windowController as? MiniWindowController, mini.page === page {
            anchor = mini.sitePanelAnchor
        }
        let panel = SitePanel(page: page, info: info, anchor: anchor, byItself: byItself, tint: tint ?? .controlAccentColor)
        host.addSubview(panel)
        panel.place()
        panel.animateIn()
        panel.startWatching()
        // The extension's own pop-up may have changed this site since Aureo last asked.
        if !page.isPrivate { BlockerLink.shared.exchange { [weak panel] in panel?.refresh() } }
        return panel
    }

    /// Opens it, or closes it if it is already open for `page` (the site button).
    static func toggle(for page: Page) {
        if let open = showing(page) { open.close() } else { present(for: page, byItself: false) }
    }

    /// The page changed (navigated, its blocked pop-ups or location answer changed): update a panel showing it.
    static func pageChanged(_ page: Page) {
        showing(page)?.refresh()
    }

    private init(page: Page, info: SiteInfo, anchor: SitePanelAnchor, byItself: Bool, tint: NSColor) {
        self.page = page
        self.info = info
        self.anchor = anchor
        self.openedByItself = byItself
        self.tint = tint
        super.init(frame: NSRect(x: 0, y: 0, width: Self.width, height: 100))
        wantsLayer = true
        layer?.masksToBounds = false
        layer?.shadowColor = NSColor.black.cgColor
        layer?.shadowOpacity = 0.2
        layer?.shadowRadius = 16
        layer?.shadowOffset = CGSize(width: 0, height: -6)

        effect.material = .popover
        effect.blendingMode = .withinWindow
        effect.state = .active
        effect.wantsLayer = true
        effect.layer?.cornerRadius = 12
        effect.layer?.cornerCurve = .continuous
        effect.layer?.masksToBounds = true
        effect.layer?.borderWidth = 0.5
        effect.frame = bounds
        effect.autoresizingMask = [.width, .height]
        addSubview(effect)

        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 10
        stack.edgeInsets = NSEdgeInsets(top: 14, left: 14, bottom: 10, right: 14)
        stack.translatesAutoresizingMaskIntoConstraints = false
        effect.addSubview(stack)
        NSLayoutConstraint.activate([
            stack.topAnchor.constraint(equalTo: effect.topAnchor),
            stack.leadingAnchor.constraint(equalTo: effect.leadingAnchor),
            stack.widthAnchor.constraint(equalToConstant: Self.width),
        ])
        setAccessibilityElement(true)
        setAccessibilityRole(.popover)
        build(animated: false)
        updateBorder()
    }
    required init?(coder: NSCoder) { fatalError() }

    // MARK: Content

    private func build(animated: Bool) {
        let old = Set(rowKeys)
        stack.arrangedSubviews.forEach { stack.removeArrangedSubview($0); $0.removeFromSuperview() }
        openButtons = []
        allowButton = nil
        openAllButton = nil
        rowKeys = []
        titleText = info.shownHost
        setAccessibilityLabel("Site settings for \(info.shownHost)")

        func add(_ key: String, _ view: NSView, spacingAfter: CGFloat? = nil) {
            view.translatesAutoresizingMaskIntoConstraints = false
            view.wantsLayer = true
            view.identifier = NSUserInterfaceItemIdentifier(key)
            stack.addArrangedSubview(view)
            view.widthAnchor.constraint(equalToConstant: Self.width - 28).isActive = true
            if let spacingAfter { stack.setCustomSpacing(spacingAfter, after: view) }
            rowKeys.append(key)
        }
        add("header", header(), spacingAfter: 12)
        if info.blockedCount > 0 { add("blocked-\(info.blockedCount)-\(info.blocked.joined())", blockedCard(), spacingAfter: 12) }
        add("protection", sectionLabel("Protection on this site"), spacingAfter: 6)
        let shield = panelSwitch(info.blocking, #selector(blockingSwitchChanged(_:)), "Block ads and trackers on \(info.shownHost)")
        shield.isEnabled = Settings.current.blockAds
        blockingSwitch = shield
        let blockingRow = permissionRow(symbol: info.blocking ? "shield.lefthalf.filled" : "shield.slash", title: "Block ads and trackers",
                                      detail: info.blocking ? "On" : Settings.current.blockAds ? "Off here" : "Off in Settings",
                                      active: info.blocking, accessory: shield)
        blockingLabel = blockingRow.arrangedLabel
        add("blocking", blockingRow, spacingAfter: 6)
        let scripts = panelSwitch(info.scripts, #selector(scriptsSwitchChanged(_:)), "Run JavaScript on \(info.shownHost)")
        scriptsSwitch = scripts
        add("scripts", permissionRow(symbol: "curlybraces", title: "JavaScript",
                                     detail: info.scripts ? "Runs, as most sites need" : "Off: parts of the site may not work",
                                     active: false, accessory: scripts), spacingAfter: 12)
        add("section", sectionLabel("Permissions for this site"), spacingAfter: 6)
        let sw = panelSwitch(info.popupsAllowed, #selector(popupSwitchChanged(_:)), "Allow pop-ups on \(info.shownHost)")
        popupSwitch = sw
        add("popups", permissionRow(symbol: "rectangle.on.rectangle", title: "Pop-ups and new windows",
                                    detail: info.popupDetail, active: info.popupsAllowed, accessory: sw), spacingAfter: 6)
        var stop: NSView?
        if info.location == .allowed {
            let b = PanelButton("Stop", style: .tinted, tint: tint) { [weak self] in self?.stopLocation() }
            b.toolTip = "Reloads the page, which takes its location access away"
            stop = b
        }
        let loc = permissionRow(symbol: info.location == .denied ? "location.slash" : "location", title: "Location",
                                detail: info.locationDetail, active: info.location == .allowed, accessory: stop)
        locationLabel = loc.arrangedLabel
        add("location-\(info.location)", loc, spacingAfter: 8)
        add("rule", Rule(), spacingAfter: 2)
        let blocking = PanelButton("Ad Blocking Settings…", style: .plain, tint: tint) { [weak self] in
            self?.close()
            SettingsWindowController.shared.show(tabNamed: "Blocking")
        }
        let popups = PanelButton("Pop-ups…", style: .plain, tint: tint) { [weak self] in
            self?.close()
            SettingsWindowController.shared.show(tabNamed: "Privacy")
        }
        add("footer", NSStackView(views: [blocking, Spacer(), popups]))
        layoutSubtreeIfNeeded()

        if animated {
            // Rows that are new rise in; the rest stay put while the card resizes around them.
            var delay: CFTimeInterval = 0.04
            for v in stack.arrangedSubviews where !old.contains(v.identifier?.rawValue ?? "") {
                v.layer?.riseIn(delay: delay)
                delay += 0.03
            }
        }
    }

    private func header() -> NSView {
        let icon = NSImageView()
        let fav = page?.favicon?.copy() as? NSImage
        fav?.size = NSSize(width: 18, height: 18)
        icon.image = fav ?? symbol("globe", size: 14)
        icon.contentTintColor = .secondaryLabelColor
        icon.imageScaling = .scaleProportionallyDown
        let tile = IconTile(icon, fill: NSColor.labelColor.withAlphaComponent(0.07), size: 30)

        let name = NSTextField(labelWithString: info.shownHost)
        name.font = .systemFont(ofSize: 13.5, weight: .semibold)
        name.lineBreakMode = .byTruncatingHead      // like the address box: the real domain stays visible
        name.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        let lock = NSImageView(image: symbol(info.secure ? "lock.fill" : "lock.open.fill", size: 9.5, weight: .semibold) ?? NSImage())
        lock.contentTintColor = info.secure ? .secondaryLabelColor : .systemOrange
        let state = NSTextField(labelWithString: info.secure ? "Secure connection" : "Not secure")
        state.font = .systemFont(ofSize: 11)
        state.textColor = info.secure ? .secondaryLabelColor : .systemOrange
        let sub = NSStackView(views: [lock, state])
        sub.spacing = 4
        let text = NSStackView(views: [name, sub])
        text.orientation = .vertical
        text.alignment = .leading
        text.spacing = 1
        let close = IconButton(symbol: "xmark", size: 9.5, tooltip: "Close") { [weak self] in self?.close() }
        close.setAccessibilityLabel("Close")
        let row = NSStackView(views: [tile, text, Spacer(), close])
        row.spacing = 10
        row.alignment = .centerY
        text.setContentHuggingPriority(.init(1), for: .horizontal)
        return row
    }

    private func blockedCard() -> NSView {
        let card = TintBox(tint: tint)
        let icon = NSImageView(image: symbol("rectangle.on.rectangle.slash", size: 12, weight: .semibold) ?? NSImage())
        icon.contentTintColor = tint
        let title = NSTextField(labelWithString: info.blockedCount == 1 ? "Pop-up blocked" : "\(info.blockedCount) pop-ups blocked")
        title.font = .systemFont(ofSize: 12.5, weight: .semibold)
        let titleRow = NSStackView(views: [icon, title])
        titleRow.spacing = 6
        let asker = info.askers.count == 1 ? (Site.display(info.askers[0]) ?? info.askers[0]) : nil
        let who = asker.map { $0 == info.shownHost ? "This page" : $0 } ?? "This page"
        let why = info.blocked.isEmpty
            ? "\(who) tried to open a window on its own. Allow pop-ups to let it."
            : "\(who) tried to open \(info.blockedCount == 1 ? "a window" : "windows") after your click had run out."
        let detail = NSTextField(wrappingLabelWithString: why)
        detail.font = .systemFont(ofSize: 11)
        detail.textColor = .secondaryLabelColor
        detail.preferredMaxLayoutWidth = Self.width - 28 - 24

        var views: [NSView] = [titleRow, detail]
        for (i, target) in info.blocked.prefix(3).enumerated() {
            let label = NSTextField(labelWithString: target)
            label.font = .systemFont(ofSize: 11.5)
            label.lineBreakMode = .byTruncatingMiddle
            label.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
            label.setContentHuggingPriority(.init(1), for: .horizontal)
            let glyph = NSImageView(image: symbol("macwindow", size: 10.5) ?? NSImage())
            glyph.contentTintColor = .secondaryLabelColor
            let open = PanelButton("Open", style: .tinted, tint: tint) { [weak self] in self?.open(index: i) }
            open.setAccessibilityLabel("Open \(target)")
            openButtons.append(open)
            let row = NSStackView(views: [glyph, label, open])
            row.spacing = 6
            row.alignment = .centerY
            views.append(row)
        }
        var buttons: [NSView] = [Spacer()]
        if info.blocked.count > 1 {
            let all = PanelButton("Open All", style: .tinted, tint: tint) { [weak self] in self?.openAll() }
            openAllButton = all
            buttons.append(all)
        }
        let allow = PanelButton("Always Allow", style: .filled, tint: tint) { [weak self] in self?.alwaysAllow() }
        allow.toolTip = "Let " + (info.askers.map { Site.display($0) ?? $0 }.joined(separator: ", ").nonEmpty ?? "this site")
            + " open pop-ups from now on, and open what was blocked"
        allowButton = allow
        buttons.append(allow)
        let buttonRow = NSStackView(views: buttons)
        buttonRow.spacing = 6
        views.append(buttonRow)

        let inner = NSStackView(views: views)
        inner.orientation = .vertical
        inner.alignment = .leading
        inner.spacing = 6
        inner.setCustomSpacing(8, after: detail)
        inner.edgeInsets = NSEdgeInsets(top: 10, left: 12, bottom: 10, right: 10)
        inner.translatesAutoresizingMaskIntoConstraints = false
        card.addSubview(inner)
        NSLayoutConstraint.activate([
            inner.topAnchor.constraint(equalTo: card.topAnchor),
            inner.bottomAnchor.constraint(equalTo: card.bottomAnchor),
            inner.leadingAnchor.constraint(equalTo: card.leadingAnchor),
            inner.trailingAnchor.constraint(equalTo: card.trailingAnchor),
        ])
        for v in views.dropFirst(2) {
            v.widthAnchor.constraint(equalTo: inner.widthAnchor, constant: -22).isActive = true
        }
        return card
    }

    private func sectionLabel(_ text: String) -> NSView {
        let l = NSTextField(labelWithString: text)
        l.font = .systemFont(ofSize: 11, weight: .medium)
        l.textColor = .tertiaryLabelColor
        return l
    }

    private func permissionRow(symbol name: String, title: String, detail: String, active: Bool, accessory: NSView?) -> NSView {
        let icon = NSImageView(image: symbol(name, size: 11.5, weight: .semibold) ?? NSImage())
        icon.contentTintColor = active ? .white : .secondaryLabelColor
        let tile = IconTile(icon, fill: active ? tint : NSColor.labelColor.withAlphaComponent(0.07), size: 26)
        let t = NSTextField(labelWithString: title)
        t.font = .systemFont(ofSize: 12.5)
        let d = NSTextField(labelWithString: detail)
        d.font = .systemFont(ofSize: 11)
        d.textColor = .secondaryLabelColor
        d.lineBreakMode = .byTruncatingTail
        d.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        let text = NSStackView(views: [t, d])
        text.orientation = .vertical
        text.alignment = .leading
        text.spacing = 1
        text.setContentHuggingPriority(.init(1), for: .horizontal)
        text.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        let row = NSStackView(views: [tile, text, Spacer()] + (accessory.map { [$0] } ?? []))
        row.spacing = 10
        row.alignment = .centerY
        return row
    }

    // MARK: Actions

    private func open(index: Int) {
        guard let page else { return }
        let entries = Array(page.blockedPopups.reversed())
        guard index < entries.count else { return }
        keep()
        Engine.shared.openBlockedPopup(entries[index].request, from: page)
    }

    private func openAll() {
        guard let page else { return }
        keep()
        Engine.shared.openBlockedPopups(from: page)
    }

    /// Allows every site that asked (as "Always Allow" on the old notice did) and opens what they asked for.
    private func alwaysAllow() {
        guard let page else { return }
        keep()
        for host in info.askers { Engine.shared.allowPopups(on: host, in: page) }
        page.blockedBlankHosts = []
        Engine.shared.openBlockedPopups(from: page)
        page.changed()
    }

    private func panelSwitch(_ on: Bool, _ action: Selector, _ label: String) -> NSSwitch {
        let sw = NSSwitch()
        sw.controlSize = .small
        sw.state = on ? .on : .off
        sw.target = self
        sw.action = action
        sw.setAccessibilityLabel(label)
        return sw
    }

    @objc private func blockingSwitchChanged(_ sender: NSSwitch) {
        guard let page else { return }
        keep()
        // The new rules can take a few seconds to be ready; the page reloads once they are.
        sender.isEnabled = false
        blockingLabel?.stringValue = "Updating…"
        BlockerLink.shared.setBlocking(off: sender.state == .off, on: page) { [weak self] ok in
            guard let self, let page = self.page, let now = SiteInfo.of(page) else { return }
            if now == self.info || !ok { self.build(animated: false) } else { self.refresh() }
        }
    }

    @objc private func scriptsSwitchChanged(_ sender: NSSwitch) {
        guard let page else { return }
        keep()
        SiteRules.set(.scriptsOff, sender.state == .off, for: info.host,
                      privateStore: SiteRules.privateStore(of: page.webView, isPrivate: page.isPrivate))
        page.webView.reload()
        refresh()
    }

    @objc private func popupSwitchChanged(_ sender: NSSwitch) {
        keep()
        if sender.state == .on { Engine.shared.allowPopups(on: info.host, in: page) } else { Engine.shared.blockPopups(on: info.host, in: page) }
        refresh()
        // The address box's state follows (its icon tint and tooltip).
        if let page { page.changed() }
    }

    /// WebKit keeps a location yes until the page reloads or navigates: reloading takes it away now.
    private func stopLocation() {
        keep()
        page?.webView.reload()
    }

    /// Test hooks: press the controls the way a click does.
    func debugOpen(_ index: Int) { openButtons.indices.contains(index) ? openButtons[index].performClick(nil) : () }
    func debugAlwaysAllow() { allowButton?.performClick(nil) }
    func debugToggleSwitch() { popupSwitch?.performClick(nil) }

    // MARK: Updating

    /// For tests: the rect it hangs below, in window coordinates.
    var anchorFrameInWindow: NSRect? { anchor.view.map { $0.convert(anchor.rect, to: nil) } }

    /// Whether it hangs from something inside `view` (the sidebar's address box).
    func isAnchored(in view: NSView) -> Bool { anchor.view.map { $0 === view || $0.isDescendant(of: view) } ?? false }

    /// The person did something with it: it stays until they close it.
    func keep() {
        openedByItself = false
        autoClose?.invalidate()
        autoClose = nil
    }

    func refresh() {
        guard !isClosing else { return }
        guard let page, page.webView.window === window, let now = SiteInfo.of(page), now.host == info.host else {
            close(); return
        }
        // A panel that came by itself for a blocked pop-up has nothing left to say once it is dealt with.
        if openedByItself, now.blockedCount == 0 { info = now; close(); return }
        guard now != info else { return }
        info = now
        build(animated: true)
        place(animated: true)
    }

    // MARK: Layout and motion

    private var contentHeight: CGFloat { ceil(stack.fittingSize.height) }

    /// Puts the panel below its anchor, inside the window, at its content's height.
    private func place(animated: Bool = false) {
        guard let host = superview, let view = anchor.view, view.window === host.window else { return }
        let a = view.convert(anchor.rect, to: host)
        let w = Self.width
        let h = min(contentHeight, max(120, host.bounds.height - 16))
        var x = anchor.align == .center ? a.midX - w / 2 : a.minX
        x = min(max(8, x), max(8, host.bounds.width - w - 8))
        let top = host.isFlipped ? a.maxY + Self.gap : a.minY - Self.gap
        let y = host.isFlipped ? top : top - h
        let target = NSRect(x: round(x), y: round(y), width: w, height: h)
        if animated, frame.size != .zero, abs(frame.height - h) > 0.5 {
            Motion.run(0.3, Motion.glide) { animator().frame = target }
        } else {
            frame = target
        }
        layer?.shadowPath = CGPath(roundedRect: CGRect(origin: .zero, size: target.size), cornerWidth: 12, cornerHeight: 12, transform: nil)
    }

    /// Where in the panel it grows from: below the button that opened it, at the top edge.
    private var growPoint: CGPoint {
        var x: CGFloat = 24
        if let o = anchor.origin ?? anchor.view, o.window === window {
            let c = o.convert(NSPoint(x: o.bounds.midX, y: o.bounds.midY), to: self)
            x = min(max(16, c.x), bounds.width - 16)
        } else if anchor.align == .center {
            x = bounds.midX
        }
        return CGPoint(x: x, y: isFlipped ? 0 : bounds.height)
    }

    /// Unfolds out of the address box: grows from the button's spot and drops a few points into place, then the
    /// rows rise in one after another. Reduce Motion: a plain fade.
    private func animateIn() {
        guard let layer else { return }
        let fade = CABasicAnimation(keyPath: "opacity")
        fade.fromValue = 0
        fade.toValue = 1
        var anims: [CAAnimation] = [fade]
        if !Motion.reduced {
            let p = growPoint
            var t = CATransform3DMakeTranslation(p.x, p.y + (isFlipped ? -8 : 8), 0)
            t = CATransform3DScale(t, 0.86, 0.72, 1)
            t = CATransform3DTranslate(t, -p.x, -p.y, 0)
            let grow = CABasicAnimation(keyPath: "transform")
            grow.fromValue = t
            grow.toValue = CATransform3DIdentity
            anims.append(grow)
        }
        let group = CAAnimationGroup()
        group.animations = anims
        group.duration = Motion.reduced ? 0.18 : 0.38
        group.timingFunction = Motion.settle
        layer.add(group, forKey: "sitePanelIn")
        if !Motion.reduced {
            for (i, v) in stack.arrangedSubviews.enumerated() { v.layer?.riseIn(delay: 0.05 + Double(i) * 0.028) }
        }
    }

    /// Folds back toward where it came from and fades.
    func close(animated: Bool = true) {
        guard !isClosing else { return }
        isClosing = true
        autoClose?.invalidate()
        autoClose = nil
        monitors.forEach { NSEvent.removeMonitor($0) }
        monitors = []
        guard animated, let layer, window != nil else { removeFromSuperview(); return }
        if !Motion.reduced {
            let p = growPoint
            var t = CATransform3DMakeTranslation(p.x, p.y + (isFlipped ? -4 : 4), 0)
            t = CATransform3DScale(t, 0.94, 0.9, 1)
            t = CATransform3DTranslate(t, -p.x, -p.y, 0)
            let shrink = CABasicAnimation(keyPath: "transform")
            shrink.fromValue = CATransform3DIdentity
            shrink.toValue = t
            shrink.duration = 0.16
            shrink.timingFunction = Motion.leave
            shrink.fillMode = .forwards
            shrink.isRemovedOnCompletion = false
            layer.add(shrink, forKey: "sitePanelOut")
        }
        Motion.run(0.16, Motion.leave, { animator().alphaValue = 0 }) { [weak self] in self?.removeFromSuperview() }
    }

    private func startWatching() {
        if openedByItself { scheduleAutoClose(after: Self.autoCloseAfter) }
        // A click anywhere else in the window closes it (and still does what it was for). Clicks on the button
        // that opened it are left to the button, which closes it itself.
        if let m = NSEvent.addLocalMonitorForEvents(matching: [.leftMouseDown, .rightMouseDown, .otherMouseDown], handler: { [weak self] e in
            guard let self, !self.isClosing else { return e }
            guard e.window === self.window else {
                if e.window != nil { self.close() }
                return e
            }
            let p = self.convert(e.locationInWindow, from: nil)
            if self.bounds.contains(p) { return e }
            if let o = self.anchor.origin, o.bounds.contains(o.convert(e.locationInWindow, from: nil)) { return e }
            if e.type == .rightMouseDown, let v = self.anchor.view, v.bounds.contains(v.convert(e.locationInWindow, from: nil)) { return e }
            self.close()
            return e
        }) { monitors.append(m) }
        if let m = NSEvent.addLocalMonitorForEvents(matching: .keyDown, handler: { [weak self] e in
            guard let self, !self.isClosing, e.window === self.window, e.keyCode == 53 else { return e }
            self.close()
            return nil
        }) { monitors.append(m) }
        NotificationCenter.default.addObserver(self, selector: #selector(hostResized),
                                               name: NSView.frameDidChangeNotification, object: superview)
    }

    @objc private func hostResized() { place() }

    private func scheduleAutoClose(after seconds: TimeInterval) {
        autoClose?.invalidate()
        autoClose = Timer.scheduledTimer(withTimeInterval: seconds, repeats: false) { [weak self] _ in
            guard let self, self.openedByItself else { return }
            if self.hovered { self.scheduleAutoClose(after: 3) } else { self.close() }
        }
    }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        if window == nil {
            monitors.forEach { NSEvent.removeMonitor($0) }
            monitors = []
            autoClose?.invalidate()
            NotificationCenter.default.removeObserver(self)
        }
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        updateBorder()
    }

    private func updateBorder() {
        let dark = effectiveAppearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua
        effect.layer?.borderColor = (dark ? NSColor.white.withAlphaComponent(0.12) : NSColor.black.withAlphaComponent(0.1)).cgColor
        layer?.shadowOpacity = dark ? 0.4 : 0.2
    }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        if let area { removeTrackingArea(area) }
        let a = NSTrackingArea(rect: .zero, options: [.mouseEnteredAndExited, .activeAlways, .inVisibleRect], owner: self)
        addTrackingArea(a)
        area = a
    }
    override func mouseEntered(with event: NSEvent) { hovered = true }
    override func mouseExited(with event: NSEvent) { hovered = false }

    // Clicks land on the panel, never on the page under it, and never drag the window.
    override var mouseDownCanMoveWindow: Bool { false }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }
    override func mouseDown(with event: NSEvent) {}
    override func rightMouseDown(with event: NSEvent) {}
    override func scrollWheel(with event: NSEvent) {}
}

// MARK: - Pieces

private final class PanelEffectView: NSVisualEffectView {
    override var mouseDownCanMoveWindow: Bool { false }
}

/// A rounded square behind an icon.
private final class IconTile: NSView {
    init(_ icon: NSImageView, fill: NSColor, size: CGFloat) {
        super.init(frame: .zero)
        wantsLayer = true
        layer?.cornerRadius = size * 0.28
        layer?.cornerCurve = .continuous
        layer?.backgroundColor = (fill.usingColorSpace(.sRGB) ?? fill).cgColor
        translatesAutoresizingMaskIntoConstraints = false
        icon.translatesAutoresizingMaskIntoConstraints = false
        addSubview(icon)
        NSLayoutConstraint.activate([
            widthAnchor.constraint(equalToConstant: size),
            heightAnchor.constraint(equalToConstant: size),
            icon.centerXAnchor.constraint(equalTo: centerXAnchor),
            icon.centerYAnchor.constraint(equalTo: centerYAnchor),
            icon.widthAnchor.constraint(lessThanOrEqualToConstant: size - 10),
            icon.heightAnchor.constraint(lessThanOrEqualToConstant: size - 10),
        ])
    }
    required init?(coder: NSCoder) { fatalError() }
}

/// The soft tinted box the blocked pop-ups sit in.
private final class TintBox: NSView {
    private let tint: NSColor
    init(tint: NSColor) {
        self.tint = tint
        super.init(frame: .zero)
        wantsLayer = true
        layer?.cornerRadius = 9
        layer?.cornerCurve = .continuous
        layer?.borderWidth = 0.5
    }
    required init?(coder: NSCoder) { fatalError() }
    override var wantsUpdateLayer: Bool { true }
    override func updateLayer() {
        let dark = effectiveAppearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua
        let c = tint.usingColorSpace(.sRGB) ?? tint
        layer?.backgroundColor = c.withAlphaComponent(dark ? 0.16 : 0.1).cgColor
        layer?.borderColor = c.withAlphaComponent(dark ? 0.3 : 0.22).cgColor
    }
}

/// Takes the room left in a row, so what follows it sits at the trailing edge.
private final class Spacer: NSView {
    override init(frame: NSRect) {
        super.init(frame: frame)
        setContentHuggingPriority(.init(1), for: .horizontal)
        setContentCompressionResistancePriority(.init(1), for: .horizontal)
    }
    required init?(coder: NSCoder) { fatalError() }
}

/// A thin line between the permissions and the footer.
private final class Rule: NSView {
    override init(frame: NSRect) {
        super.init(frame: frame)
        wantsLayer = true
        heightAnchor.constraint(equalToConstant: 1).isActive = true
    }
    required init?(coder: NSCoder) { fatalError() }
    override var wantsUpdateLayer: Bool { true }
    override func updateLayer() { layer?.backgroundColor = NSColor.separatorColor.cgColor }
}

/// Small rounded buttons: `filled` (the one to press), `tinted` (secondary), `plain` (a link-like footer).
private final class PanelButton: NSButton {
    enum Style { case filled, tinted, plain }
    private let style: Style
    private let tint: NSColor
    private let handler: () -> Void
    private var hovered = false
    private var area: NSTrackingArea?

    init(_ title: String, style: Style, tint: NSColor, handler: @escaping () -> Void) {
        self.style = style
        self.tint = tint
        self.handler = handler
        super.init(frame: .zero)
        self.title = title
        isBordered = false
        bezelStyle = .regularSquare
        wantsLayer = true
        layer?.cornerRadius = 7
        layer?.cornerCurve = .continuous
        target = self
        action = #selector(fire)
        translatesAutoresizingMaskIntoConstraints = false
        setContentHuggingPriority(.required, for: .horizontal)
        setContentCompressionResistancePriority(.required, for: .horizontal)
        restyle()
    }
    required init?(coder: NSCoder) { fatalError() }

    override var intrinsicContentSize: NSSize {
        let s = attributedTitle.size()
        return NSSize(width: ceil(s.width) + (style == .plain ? 8 : 20), height: style == .plain ? 22 : 24)
    }

    private func restyle() {
        let dark = effectiveAppearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua
        let c = tint.usingColorSpace(.sRGB) ?? tint
        let text: NSColor
        let fill: NSColor
        switch style {
        case .filled:
            text = .white
            fill = hovered ? c.blended(withFraction: 0.12, of: dark ? .white : .black) ?? c : c
        case .tinted:
            text = dark ? (c.blended(withFraction: 0.35, of: .white) ?? c) : c
            fill = c.withAlphaComponent(hovered ? 0.24 : 0.15)
        case .plain:
            text = hovered ? .labelColor : .secondaryLabelColor
            fill = hovered ? NSColor.labelColor.withAlphaComponent(0.06) : .clear
        }
        let para = NSMutableParagraphStyle()
        para.alignment = .center
        attributedTitle = NSAttributedString(string: title, attributes: [
            .font: NSFont.systemFont(ofSize: 11.5, weight: style == .plain ? .regular : .medium),
            .foregroundColor: text, .paragraphStyle: para])
        layer?.backgroundColor = fill.cgColor
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        restyle()
    }
    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        if let area { removeTrackingArea(area) }
        let a = NSTrackingArea(rect: .zero, options: [.mouseEnteredAndExited, .activeAlways, .inVisibleRect], owner: self)
        addTrackingArea(a)
        area = a
    }
    override func mouseEntered(with event: NSEvent) { hovered = true; Motion.layer(0.12) { restyle() } }
    override func mouseExited(with event: NSEvent) { hovered = false; Motion.layer(0.12) { restyle() } }
    override func mouseDown(with event: NSEvent) {
        layer?.press(scale: 0.95)
        super.mouseDown(with: event)
    }
    override var mouseDownCanMoveWindow: Bool { false }
    @objc private func fire() { handler() }
}

extension CALayer {
    /// A row arriving inside something that is already showing: fades in and rises a few points, after `delay`.
    /// Reduce Motion: the fade only.
    func riseIn(delay: CFTimeInterval, rise: CGFloat = 5, duration: CFTimeInterval = 0.28) {
        let fade = CABasicAnimation(keyPath: "opacity")
        fade.fromValue = 0
        fade.toValue = opacity
        var anims: [CAAnimation] = [fade]
        if !Motion.reduced {
            let move = CABasicAnimation(keyPath: "transform")
            move.fromValue = CATransform3DMakeTranslation(0, -rise, 0)
            move.toValue = CATransform3DIdentity
            anims.append(move)
        }
        let g = CAAnimationGroup()
        g.animations = anims
        g.duration = duration
        g.beginTime = CACurrentMediaTime() + delay
        g.fillMode = .backwards
        g.timingFunction = Motion.settle
        add(g, forKey: "riseIn")
    }
}

private extension NSView {
    /// The grey line under a permission row's title.
    var arrangedLabel: NSTextField? {
        subviews.compactMap { $0 as? NSStackView }.first?.arrangedSubviews.last as? NSTextField
    }
}
