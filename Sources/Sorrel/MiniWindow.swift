import AppKit
import WebKit

/// A small window for a link opened from another app (or with the shortcut).
/// "Open in <Space>" in the top right, or the expand shortcut, turns it into a full tab.
final class MiniWindowController: NSWindowController, NSWindowDelegate, NSTextFieldDelegate {
    private(set) static var all: [MiniWindowController] = []

    let page: Page
    lazy var extensionWindow = ExtensionWindow(mini: self)
    private var targetSpace: Space
    private let background = ThemeBackgroundView()
    private let card = NSView()
    private let address = NSTextField()
    private let expandButton = NSButton(title: "", target: nil, action: nil)
    private var spaceChooser: IconButton!
    /// Opens the site panel; shows while the page has blocked pop-ups or may use the location.
    private var siteButton: IconButton!
    private var expanded = false
    /// Find on page (⌘F), along the bottom of the page as in the main window.
    let findBar = FindBar()

    @discardableResult
    static func present(url: URL?, page existing: Page? = nil) -> MiniWindowController {
        let space = Store.normal.currentSpace
        let page = existing ?? Engine.shared.makePage(profileID: space.profileID)
        let c = MiniWindowController(page: page, space: space)
        all.append(c)
        if !page.isPrivate {
            Extensions.shared.controller.didOpenWindow(c.extensionWindow)
            Extensions.shared.previewOpened(page)
        }
        if let url { Engine.shared.load(url.absoluteString, in: page) }
        c.showWindow(nil)
        bringAppForward()
        if url == nil && existing == nil { c.focusAddress() } else { c.window?.makeFirstResponder(page.webView) }
        return c
    }

    private init(page: Page, space: Space) {
        self.page = page
        self.targetSpace = space
        let w = SorrelWindow(contentRect: NSRect(x: 0, y: 0, width: 900, height: 640),
                            styleMask: [.titled, .closable, .miniaturizable, .resizable, .fullSizeContentView],
                            backing: .buffered, defer: false)
        super.init(window: w)
        w.titlebarAppearsTransparent = true
        w.titleVisibility = .hidden
        let toolbar = NSToolbar(identifier: "mini")
        w.toolbar = toolbar
        w.toolbarStyle = .unifiedCompact
        w.isMovableByWindowBackground = true
        w.minSize = NSSize(width: 420, height: 320)
        w.tabbingMode = .disallowed
        w.isReleasedWhenClosed = false
        w.delegate = self
        w.center()
        // Stagger so several mini windows do not stack exactly.
        let offset = CGFloat(Self.all.count % 6) * 24
        w.setFrameOrigin(NSPoint(x: w.frame.origin.x + offset, y: w.frame.origin.y - offset))
        build()
        page.onChange = { [weak self] _ in self?.refresh() }
        refresh()
    }
    required init?(coder: NSCoder) { fatalError() }

    private func build() {
        guard let window else { return }
        let root = NSView()
        window.contentView = root

        card.wantsLayer = true
        card.layer?.cornerRadius = max(6, window.outerCornerRadius - 8)
        card.layer?.masksToBounds = true
        card.layer?.backgroundColor = NSColor.textBackgroundColor.cgColor

        address.isBordered = false
        address.drawsBackground = false
        address.focusRingType = .none
        address.font = .systemFont(ofSize: 13)
        address.alignment = .center
        address.placeholderString = "Search or enter address"
        address.delegate = self
        address.usesSingleLineMode = true
        address.cell?.isScrollable = true
        address.cell?.lineBreakMode = .byTruncatingHead      // like the address box: the real domain stays visible
        address.cell?.sendsActionOnEndEditing = false
        address.target = self
        address.action = #selector(addressEntered)

        expandButton.bezelStyle = .accessoryBarAction
        expandButton.controlSize = .regular
        expandButton.font = .systemFont(ofSize: 12, weight: .medium)
        expandButton.target = self
        expandButton.action = #selector(expandAction)

        spaceChooser = IconButton(symbol: "chevron.down", size: 10, tooltip: "Choose which space to open in") { [weak self] in
            self?.showSpaceMenu()
        }

        siteButton = IconButton(symbol: "rectangle.on.rectangle.slash", size: 12) { [weak self] in
            guard let self else { return }
            SitePanel.toggle(for: self.page)
        }
        siteButton.contentTintColor = .controlAccentColor
        siteButton.isHidden = true
        siteButton.setAccessibilityLabel("Site settings")

        for v in [background, card, address, expandButton, spaceChooser!, siteButton!] as [NSView] {
            v.translatesAutoresizingMaskIntoConstraints = false
            root.addSubview(v)
        }
        let wv = page.webView
        wv.frame = card.bounds
        wv.autoresizingMask = [.width, .height]
        card.addSubview(wv)
        findBar.install(in: card)

        NSLayoutConstraint.activate([
            background.topAnchor.constraint(equalTo: root.topAnchor),
            background.bottomAnchor.constraint(equalTo: root.bottomAnchor),
            background.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            background.trailingAnchor.constraint(equalTo: root.trailingAnchor),

            card.topAnchor.constraint(equalTo: root.topAnchor, constant: 40),
            card.leadingAnchor.constraint(equalTo: root.leadingAnchor, constant: 8),
            card.trailingAnchor.constraint(equalTo: root.trailingAnchor, constant: -8),
            card.bottomAnchor.constraint(equalTo: root.bottomAnchor, constant: -8),

            spaceChooser.trailingAnchor.constraint(equalTo: root.trailingAnchor, constant: -10),
            spaceChooser.centerYAnchor.constraint(equalTo: root.topAnchor, constant: 20),
            spaceChooser.widthAnchor.constraint(equalToConstant: 20),
            spaceChooser.heightAnchor.constraint(equalToConstant: 22),
            expandButton.trailingAnchor.constraint(equalTo: spaceChooser.leadingAnchor, constant: -2),
            expandButton.centerYAnchor.constraint(equalTo: spaceChooser.centerYAnchor),

            address.centerYAnchor.constraint(equalTo: spaceChooser.centerYAnchor),
            address.leadingAnchor.constraint(equalTo: root.leadingAnchor, constant: 84),
            address.trailingAnchor.constraint(equalTo: siteButton.leadingAnchor, constant: -6),
            siteButton.trailingAnchor.constraint(equalTo: expandButton.leadingAnchor, constant: -6),
            siteButton.centerYAnchor.constraint(equalTo: spaceChooser.centerYAnchor),
            siteButton.widthAnchor.constraint(equalToConstant: 24),
            siteButton.heightAnchor.constraint(equalToConstant: 22),
        ])
    }

    private func refresh() {
        guard let window else { return }
        let theme = targetSpace.theme
        background.apply(theme)
        let dark = theme.isDark(systemIsDark: systemIsDark())
        window.contentView?.appearance = NSAppearance(named: dark ? .darkAqua : .aqua)
        page.webView.appearance = NSApp.effectiveAppearance   // pages follow the system, not the theme
        findBar.appearance = NSApp.effectiveAppearance        // the bar sits on the page, so it does too
        findBar.tint = theme.progressColors(dark: findBar.isDarkAppearance).first

        let key = Keybindings.shared.display(for: "mini.expand") ?? ""
        expandButton.title = "Open in \(targetSpace.icon) \(targetSpace.name)" + (key.isEmpty ? "" : "   \(key)")
        expandButton.toolTip = "Turn this into a full tab in \(targetSpace.name)"
        spaceChooser.isHidden = Store.normal.spaces.count < 2

        window.title = page.webView.title?.nonEmpty ?? "Aureo"
        if address.currentEditor() == nil {
            address.stringValue = Site.display(page.displayURL.flatMap { URL(string: $0)?.host }) ?? ""
        }
        let state = SiteButtonState.of(page)
        switch state {
        case .blocked(let count, _):
            siteButton.image = symbol("rectangle.on.rectangle.slash", size: 12)
            siteButton.toolTip = count == 1 ? "Pop-up blocked" : "\(count) pop-ups blocked"
        case .location:
            siteButton.image = symbol("location.fill", size: 11)
            siteButton.toolTip = "This page may use your location until you leave or reload"
        default: break
        }
        if state.isAlert == siteButton.isHidden {
            siteButton.fade(in: state.isAlert)
            if state.isAlert, !Motion.reduced { siteButton.layer?.popIn(scale: 0.6, rise: 0, duration: 0.3) }
        }
    }

    /// The site panel hangs centred below the address, growing out of the site button.
    var sitePanelAnchor: SitePanelAnchor {
        window?.contentView?.layoutSubtreeIfNeeded()
        return SitePanelAnchor(view: address, rect: address.bounds, origin: siteButton.isHidden ? nil : siteButton, align: .center)
    }

    private func showSpaceMenu() {
        let m = NSMenu()
        for sp in Store.normal.spaces {
            m.addItem(ActionMenuItem("\(sp.icon)  \(sp.name)", checked: sp === targetSpace) { [weak self] in
                self?.targetSpace = sp
                self?.refresh()
            })
        }
        m.popUp(positioning: nil, at: NSPoint(x: 0, y: spaceChooser.bounds.height + 4), in: spaceChooser)
    }

    func focusAddress() {
        address.stringValue = page.displayURL ?? ""
        window?.makeFirstResponder(address)
        address.currentEditor()?.selectAll(nil)
    }

    @objc private func addressEntered() {
        let text = address.stringValue.trimmingCharacters(in: .whitespaces)
        guard !text.isEmpty else { return }
        Engine.shared.load(Resolver.destination(for: text).absoluteString, in: page)
        window?.makeFirstResponder(page.webView)
    }

    func control(_ control: NSControl, textView: NSTextView, doCommandBy selector: Selector) -> Bool {
        if selector == #selector(NSResponder.cancelOperation(_:)) {
            window?.makeFirstResponder(page.webView)
            refresh()
            return true
        }
        return false
    }

    @objc private func expandAction() { expand() }

    /// Moves the live page into the main window as a full tab, keeping its state.
    func expand() {
        guard !expanded else { return }
        if page.webView.url == nil { return }
        expanded = true
        findBar.close(refocus: false)
        page.onChange = nil
        page.webView.appearance = nil
        AppDelegate.shared.showNormalWindow()
        let space = Store.normal.space(id: targetSpace.id) ?? Store.normal.currentSpace
        let tab = Store.normal.newTab(url: page.displayURL ?? "", title: page.webView.title ?? "", in: space, page: page)
        if !page.isPrivate { Extensions.shared.controller.didMoveTab(tab.extensionTab, from: 0, in: extensionWindow) }
        close()
    }

    /// Same as the main window: in fullscreen the empty toolbar shows only at the top edge.
    func window(_ window: NSWindow, willUseFullScreenPresentationOptions proposedOptions: NSApplication.PresentationOptions = []) -> NSApplication.PresentationOptions {
        proposedOptions.union([.fullScreen, .autoHideMenuBar, .autoHideToolbar])
    }

    func windowDidBecomeKey(_ notification: Notification) {
        Extensions.shared.controller.didFocusWindow(page.isPrivate ? nil : extensionWindow)
    }

    func windowWillClose(_ notification: Notification) {
        findBar.close(refocus: false)
        if !expanded {
            Extensions.shared.previewClosed(page)
            page.teardown()
        }
        if !page.isPrivate { Extensions.shared.controller.didCloseWindow(extensionWindow) }
        Self.all.removeAll { $0 === self }
    }
}
