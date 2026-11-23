import AppKit
import WebKit

/// "Pop-up blocked" over a page (Safari's Block and Notify): a page asked for a new tab or window too long after
/// the click for WebKit to count it as clicked (`Engine.clickOpenedWindow`), e.g. UWorld's account switcher, which
/// waits on its server first. It sits on the web view itself, so it works the same in panes, Peek and mini windows,
/// goes with the page when the tab changes, and leaves by itself.
final class PopupNotice: NSVisualEffectView {
    private var timer: Timer?
    private var openAction: () -> Void = {}
    private var allowAction: () -> Void = {}
    /// What the notice says, for tests.
    private(set) var message = ""

    /// The notice now on `webView`, if any.
    static func current(on webView: WKWebView) -> PopupNotice? {
        webView.subviews.lazy.compactMap { $0 as? PopupNotice }.first
    }

    /// Shows (or replaces) the notice on `webView`. `canOpen` is false when the page asked for a blank window it
    /// meant to fill in itself: there is nothing to open, so only "Always Allow" is offered.
    static func show(on webView: WKWebView, site: String, canOpen: Bool,
                     open: @escaping () -> Void, allow: @escaping () -> Void) {
        current(on: webView)?.removeFromSuperview()
        let n = PopupNotice(site: site, canOpen: canOpen)
        n.openAction = open
        n.allowAction = allow
        webView.addSubview(n)
        NSLayoutConstraint.activate([
            n.centerXAnchor.constraint(equalTo: webView.centerXAnchor),
            n.topAnchor.constraint(equalTo: webView.topAnchor, constant: 10),
            n.widthAnchor.constraint(lessThanOrEqualTo: webView.widthAnchor, constant: -20),
        ])
        webView.layoutSubtreeIfNeeded()
        n.layer?.popIn(scale: 0.94, rise: 8, duration: 0.3)
        n.timer = Timer.scheduledTimer(withTimeInterval: 15, repeats: false) { [weak n] _ in n?.dismiss() }
    }

    private init(site: String, canOpen: Bool) {
        super.init(frame: .zero)
        translatesAutoresizingMaskIntoConstraints = false
        material = .popover
        blendingMode = .withinWindow
        state = .active
        wantsLayer = true
        layer?.cornerRadius = 10
        layer?.masksToBounds = true

        message = "Birch blocked a pop-up from \(site)"
        let label = NSTextField(labelWithString: message)
        label.font = .systemFont(ofSize: 12, weight: .medium)
        label.lineBreakMode = .byTruncatingMiddle
        label.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)

        var views: [NSView] = [label]
        if canOpen {
            let open = button("Open", #selector(openTapped))
            open.bezelColor = .controlAccentColor
            views.append(open)
        }
        views.append(button("Always Allow", #selector(allowTapped)))
        let close = NSButton(image: NSImage(systemSymbolName: "xmark", accessibilityDescription: "Dismiss")!,
                             target: self, action: #selector(closeTapped))
        close.isBordered = false
        close.contentTintColor = .secondaryLabelColor
        views.append(close)

        let row = NSStackView(views: views)
        row.spacing = 8
        row.edgeInsets = NSEdgeInsets(top: 6, left: 12, bottom: 6, right: 8)
        row.translatesAutoresizingMaskIntoConstraints = false
        addSubview(row)
        NSLayoutConstraint.activate([
            row.leadingAnchor.constraint(equalTo: leadingAnchor),
            row.trailingAnchor.constraint(equalTo: trailingAnchor),
            row.topAnchor.constraint(equalTo: topAnchor),
            row.bottomAnchor.constraint(equalTo: bottomAnchor),
        ])
        setAccessibilityRole(.group)
        setAccessibilityLabel(message)
    }

    required init?(coder: NSCoder) { fatalError() }

    private func button(_ title: String, _ action: Selector) -> NSButton {
        let b = NSButton(title: title, target: self, action: action)
        b.controlSize = .small
        b.font = .systemFont(ofSize: NSFont.smallSystemFontSize)
        return b
    }

    // Clicks land on the notice, never on the page under it.
    override var mouseDownCanMoveWindow: Bool { false }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    @objc func openTapped() { dismiss(); openAction() }
    @objc func allowTapped() { dismiss(); allowAction() }
    @objc private func closeTapped() { dismiss() }

    func dismiss() {
        timer?.invalidate()
        timer = nil
        guard superview != nil else { return }
        layer?.popOut()
        Motion.run(0.16, Motion.leave, { animator().alphaValue = 0 }) { [weak self] in self?.removeFromSuperview() }
    }
}
