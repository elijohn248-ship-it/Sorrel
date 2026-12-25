import AppKit

// The Library, as in Arc: it takes over the sidebar (below the window controls) when the Library button at the
// bottom left is clicked. Three sections, Downloads, History (searchable) and Archive, each a list grouped by
// Today / Yesterday / Previous 7 Days / Earlier.

extension Notification.Name {
    /// The archived-tabs list changed (Store.saveArchive).
    static let sorrelArchive = Notification.Name("sorrelArchive")
}

final class LibraryView: NSView {
    enum Section: Int { case downloads, history, archive }

    var onClose: (() -> Void)?
    private(set) var section: Section = .downloads
    private let store: Store
    private var tabs: [LibraryTab] = []
    private let scroll = NSScrollView()
    private let stack = NSStackView()
    private let empty = NSTextField(labelWithString: "")
    /// History only: narrows the list as you type.
    private let search = NSSearchField()
    private var clearButton: NSButton!
    private var folderButton: IconButton!
    /// Rows already built, so progress updates and reloads keep their thumbnails and hover state.
    private var downloadRows: [ObjectIdentifier: DownloadRow] = [:]
    /// What the list currently shows (section + ids + group titles); a reload with the same shape only refreshes.
    private var shape = ""
    private var clock: Timer?

    init(store: Store) {
        self.store = store
        super.init(frame: .zero)
        translatesAutoresizingMaskIntoConstraints = false
        build()
        let nc = NotificationCenter.default
        nc.addObserver(self, selector: #selector(changed), name: .sorrelDownloads, object: nil)
        nc.addObserver(self, selector: #selector(changed), name: .sorrelArchive, object: nil)
        nc.addObserver(self, selector: #selector(changed), name: .sorrelHistory, object: nil)
    }
    required init?(coder: NSCoder) { fatalError() }
    deinit { NotificationCenter.default.removeObserver(self) }

    private func build() {
        let title = NSTextField(labelWithString: "Library")
        title.font = .systemFont(ofSize: 13, weight: .semibold)
        let close = IconButton(symbol: "xmark", size: 11, tooltip: "Close Library") { [weak self] in self?.onClose?() }

        let tabBar = NSView()
        tabBar.wantsLayer = true
        tabBar.layer?.cornerRadius = 8
        tabs = [LibraryTab(title: "Downloads", symbol: "arrow.down.circle"), LibraryTab(title: "History", symbol: "clock"),
                LibraryTab(title: "Archive", symbol: "archivebox")]
        for (i, tab) in tabs.enumerated() {
            tab.onClick = { [weak self] in self?.show(Section(rawValue: i)!) }
            tab.translatesAutoresizingMaskIntoConstraints = false
            tabBar.addSubview(tab)
        }
        tabBar.layer?.backgroundColor = NSColor.labelColor.withAlphaComponent(0.06).cgColor
        self.tabBar = tabBar

        clearButton = NSButton(title: "Clear", target: self, action: #selector(clear))
        clearButton.isBordered = false
        folderButton = IconButton(symbol: "folder", size: 12, tooltip: "Open Downloads Folder") { Commands.shared.run("downloads.show") }
        search.placeholderString = "Search history"
        search.controlSize = .small
        search.font = .systemFont(ofSize: 11.5)
        search.sendsSearchStringImmediately = true
        search.target = self
        search.action = #selector(searchChanged)
        search.isHidden = true

        let document = FlippedContainer()
        document.translatesAutoresizingMaskIntoConstraints = false
        stack.orientation = .vertical
        stack.spacing = 0
        stack.alignment = .leading
        stack.edgeInsets = NSEdgeInsets(top: 0, left: 4, bottom: 10, right: 4)
        stack.translatesAutoresizingMaskIntoConstraints = false
        document.addSubview(stack)
        scroll.documentView = document
        scroll.drawsBackground = false
        scroll.hasVerticalScroller = true
        scroll.autohidesScrollers = true
        scroll.scrollerStyle = .overlay
        scroll.automaticallyAdjustsContentInsets = false

        empty.font = .systemFont(ofSize: 12)
        empty.textColor = .secondaryLabelColor
        empty.alignment = .center

        // Clear and the folder button sit at the right edge; a hidden one takes no room.
        let actions = NSStackView(views: [clearButton, folderButton])
        actions.spacing = 2
        // The first group's header tucks under the buttons; History's search field needs the room.
        scrollTop = scroll.topAnchor.constraint(equalTo: actions.bottomAnchor, constant: -10)
        for v in [title, close, tabBar, actions, search, scroll, empty] as [NSView] {
            v.translatesAutoresizingMaskIntoConstraints = false
            addSubview(v)
        }
        NSLayoutConstraint.activate([
            title.topAnchor.constraint(equalTo: topAnchor, constant: 4),
            title.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 14),
            close.centerYAnchor.constraint(equalTo: title.centerYAnchor),
            close.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -10),
            close.widthAnchor.constraint(equalToConstant: 22),
            close.heightAnchor.constraint(equalToConstant: 22),

            tabBar.topAnchor.constraint(equalTo: title.bottomAnchor, constant: 10),
            tabBar.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 10),
            tabBar.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -10),
            tabBar.heightAnchor.constraint(equalToConstant: 28),
            tabs[0].leadingAnchor.constraint(equalTo: tabBar.leadingAnchor, constant: 2),
            tabs[tabs.count - 1].trailingAnchor.constraint(equalTo: tabBar.trailingAnchor, constant: -2),

            actions.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -10),
            actions.topAnchor.constraint(equalTo: tabBar.bottomAnchor, constant: 6),
            actions.heightAnchor.constraint(equalToConstant: 22),
            folderButton.widthAnchor.constraint(equalToConstant: 22),
            folderButton.heightAnchor.constraint(equalToConstant: 22),

            search.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 12),
            search.trailingAnchor.constraint(equalTo: actions.leadingAnchor, constant: -6),
            search.centerYAnchor.constraint(equalTo: actions.centerYAnchor, constant: 2),

            scrollTop,
            scroll.leadingAnchor.constraint(equalTo: leadingAnchor),
            scroll.trailingAnchor.constraint(equalTo: trailingAnchor),
            scroll.bottomAnchor.constraint(equalTo: bottomAnchor),

            document.leadingAnchor.constraint(equalTo: scroll.contentView.leadingAnchor),
            document.trailingAnchor.constraint(equalTo: scroll.contentView.trailingAnchor),
            document.topAnchor.constraint(equalTo: scroll.contentView.topAnchor),
            stack.leadingAnchor.constraint(equalTo: document.leadingAnchor),
            stack.trailingAnchor.constraint(equalTo: document.trailingAnchor),
            stack.topAnchor.constraint(equalTo: document.topAnchor),
            stack.bottomAnchor.constraint(equalTo: document.bottomAnchor),

            empty.centerXAnchor.constraint(equalTo: centerXAnchor),
            empty.topAnchor.constraint(equalTo: tabBar.bottomAnchor, constant: 60),
        ])
        for (i, tab) in tabs.enumerated() {
            tab.topAnchor.constraint(equalTo: tabBar.topAnchor, constant: 2).isActive = true
            tab.bottomAnchor.constraint(equalTo: tabBar.bottomAnchor, constant: -2).isActive = true
            if i > 0 {
                tab.leadingAnchor.constraint(equalTo: tabs[i - 1].trailingAnchor, constant: 2).isActive = true
                tab.widthAnchor.constraint(equalTo: tabs[0].widthAnchor).isActive = true
            }
        }
        applyColors()
    }

    private var tabBar: NSView?
    private var scrollTop: NSLayoutConstraint!

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        applyColors()
    }

    private func applyColors() {
        effectiveAppearance.performAsCurrentDrawingAppearance {
            tabBar?.layer?.backgroundColor = NSColor.labelColor.withAlphaComponent(0.06).cgColor
        }
        setClearTitle(clearTitle)
    }

    private var clearTitle = "Clear"
    private func setClearTitle(_ text: String) {
        clearTitle = text
        clearButton.attributedTitle = NSAttributedString(string: text, attributes: [
            .font: NSFont.systemFont(ofSize: 11.5), .foregroundColor: NSColor.secondaryLabelColor])
    }

    // MARK: Showing

    /// Switches section (the list crossfades) and reloads.
    func show(_ new: Section) {
        let changed = new != section
        section = new
        for (i, tab) in tabs.enumerated() { tab.isSelected = i == new.rawValue }
        search.isHidden = new != .history
        scrollTop.constant = new == .history ? 0 : -10
        setClearTitle(new == .history ? "Clear…" : "Clear")
        reload()
        if changed { stack.layer?.popIn(scale: 1, rise: 0, duration: 0.18) }
        if changed { scroll.contentView.scroll(to: .zero) }
    }

    /// The Library came on screen: keep "2 min ago" fresh while it stays.
    func didAppear() {
        reload()
        clock?.invalidate()
        clock = Timer.scheduledTimer(withTimeInterval: 30, repeats: true) { [weak self] _ in self?.reload() }
    }

    func didDisappear() {
        clock?.invalidate()
        clock = nil
    }

    @objc private func changed() {
        guard !isHidden else { return }
        reload()
    }

    @objc private func clear() {
        switch section {
        case .downloads: Engine.shared.clearFinishedDownloads()
        case .history: ClearDataPanel.present(kinds: [.history])
        case .archive: store.clearArchive()
        }
    }

    @objc private func searchChanged() { reload() }

    /// Focuses the History search field (⌘Y, then type).
    func focusSearch() {
        guard section == .history else { return }
        window?.makeFirstResponder(search)
    }

    // MARK: Building the list

    static func group(for date: Date, now: Date = Date()) -> String {
        let cal = Calendar.current
        if cal.isDateInToday(date) { return "Today" }
        if cal.isDateInYesterday(date) { return "Yesterday" }
        if date > now.addingTimeInterval(-7 * 86400) { return "Previous 7 Days" }
        return "Earlier"
    }

    func reload() {
        switch section {
        case .downloads: reloadDownloads()
        case .history: reloadHistory()
        case .archive: reloadArchive()
        }
    }

    private func reloadHistory() {
        let query = search.stringValue.trimmingCharacters(in: .whitespaces)
        let entries = History.shared.list(matching: query, limit: query.isEmpty ? 300 : 200)
        folderButton.isHidden = true
        clearButton.isHidden = History.shared.count == 0
        clearButton.toolTip = "Clear browsing data: choose a time range and what to clear"
        empty.stringValue = query.isEmpty ? "No history yet" : "No pages match"
        empty.isHidden = !entries.isEmpty

        let groups = grouped(entries) { $0.last }
        let stamp = Int(Date().timeIntervalSince1970 / 60)
        let newShape = "h|\(stamp)|\(query)|" + groups.map { g in g.title + ":" + g.items.map { "\($0.url)@\($0.last.timeIntervalSince1970)" }.joined(separator: ",") }.joined(separator: ";")
        guard newShape != shape else { return }
        shape = newShape
        clearStack()
        for g in groups {
            add(LibraryHeader(g.title))
            for e in g.items {
                let row = ArchiveRow(url: e.url, title: e.title, prefix: e.visits > 1 ? "\(e.visits) visits" : nil, date: e.last,
                                     openTitle: "Open in New Tab", removeTitle: "Remove from History")
                row.kind = "page"
                row.onOpen = { [weak self] in
                    self?.store.newTab(url: e.url, title: e.title)
                    self?.onClose?()
                }
                row.onRemove = { History.shared.remove(url: e.url) }
                if let site = Site.forgetKey(URL(string: e.url)?.host) {
                    row.extraMenuItems = [ActionMenuItem("Forget \(site)…") { LibraryView.confirmForget(site: site) }]
                }
                add(row)
            }
        }
    }

    /// Firefox's "Forget About This Site", asked first.
    static func confirmForget(site: String) {
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "Forget \(site)?"
        alert.informativeText = "Birch removes its history, archived tabs, cookies, site data, cached files and zoom level, in every space. You will be signed out of it. Open tabs stay open."
        if site.contains(":") {
            // WebKit doesn't list local storage it keeps for IPv6 addresses (SORREL_FORGETTEST), so it can't be removed alone.
            alert.informativeText += " Local storage for an address like this stays until you clear all site data in Clear Browsing Data."
        }
        alert.addButton(withTitle: "Forget")
        alert.addButton(withTitle: "Cancel")
        let forget = {
            Cleanup.forget(site: site) { AppDelegate.shared.main.showToast("Birch forgot \(site)") }
        }
        if let w = AppDelegate.shared.main.window, w.isVisible {
            alert.beginSheetModal(for: w) { if $0 == .alertFirstButtonReturn { forget() } }
        } else if alert.runModal() == .alertFirstButtonReturn {
            forget()
        }
    }

    private func reloadDownloads() {
        let list = Engine.shared.downloads
        folderButton.isHidden = false
        clearButton.isHidden = !list.contains { $0.state != .running }
        clearButton.toolTip = "Clear finished downloads from this list (the files stay)"
        empty.stringValue = "No downloads yet"
        empty.isHidden = !list.isEmpty

        let groups = grouped(list) { $0.finished ?? $0.started }
        let newShape = "d|" + groups.map { g in g.title + ":" + g.items.map { "\(ObjectIdentifier($0).hashValue)" }.joined(separator: ",") }.joined(separator: ";")
        if newShape == shape {
            for r in list { downloadRows[ObjectIdentifier(r)]?.refresh() }
            return
        }
        shape = newShape
        clearStack()
        var keep: [ObjectIdentifier: DownloadRow] = [:]
        for g in groups {
            add(LibraryHeader(g.title))
            for r in g.items {
                let row = downloadRows[ObjectIdentifier(r)] ?? DownloadRow(record: r)
                keep[ObjectIdentifier(r)] = row
                add(row)
                row.refresh()
            }
        }
        downloadRows = keep
    }

    private func reloadArchive() {
        let entries = Array(store.archive.prefix(300))
        folderButton.isHidden = true
        clearButton.isHidden = entries.isEmpty
        clearButton.toolTip = "Forget every archived tab"
        empty.stringValue = "No archived tabs"
        empty.isHidden = !entries.isEmpty

        let indexed = entries.enumerated().map { (index: $0.offset, entry: $0.element) }
        let groups = grouped(indexed) { $0.entry.date }
        let stamp = Int(Date().timeIntervalSince1970 / 60)   // refreshes the "… ago" text once a minute at most
        let newShape = "a|\(stamp)|" + groups.map { g in g.title + ":" + g.items.map { "\($0.entry.url)@\($0.entry.date.timeIntervalSince1970)" }.joined(separator: ",") }.joined(separator: ";")
        guard newShape != shape else { return }
        shape = newShape
        clearStack()
        for g in groups {
            add(LibraryHeader(g.title))
            for item in g.items {
                let index = item.index
                let row = ArchiveRow(entry: item.entry, space: store.space(id: item.entry.spaceID))
                row.onOpen = { [weak self] in
                    self?.store.restoreArchived(at: index)
                    self?.onClose?()
                }
                row.onRemove = { [weak self] in self?.store.removeArchived(at: index) }
                add(row)
            }
        }
    }

    private func grouped<T>(_ items: [T], date: (T) -> Date) -> [(title: String, items: [T])] {
        var out: [(title: String, items: [T])] = []
        let now = Date()
        for item in items {
            let title = Self.group(for: date(item), now: now)
            if out.last?.title == title { out[out.count - 1].items.append(item) } else { out.append((title, [item])) }
        }
        return out
    }

    private func clearStack() {
        stack.arrangedSubviews.forEach { stack.removeArrangedSubview($0); $0.removeFromSuperview() }
    }

    private func add(_ v: NSView) {
        stack.addArrangedSubview(v)
        v.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -8).isActive = true
    }

    /// Test hook: types into the History search field.
    func debugSearch(_ text: String) {
        search.stringValue = text
        reload()
    }

    /// Test hook: presses × on the first page in History.
    func debugRemoveFirstPage() {
        (stack.arrangedSubviews.first { ($0 as? ArchiveRow)?.kind == "page" } as? ArchiveRow)?.onRemove?()
    }

    /// Test hook: clicks the first archived tab in the list.
    func debugOpenFirstArchived() {
        (stack.arrangedSubviews.first { $0 is ArchiveRow } as? ArchiveRow)?.onOpen?()
    }

    /// Test hook: the list as text.
    var debugLines: [String] {
        stack.arrangedSubviews.map { v in
            if let h = v as? LibraryHeader { return "## " + h.stringValue }
            if let r = v as? DownloadRow { return "dl " + r.debugDescription_ }
            if let r = v as? ArchiveRow { return r.kind + " " + r.debugText }
            return "?"
        }
    }
}

// MARK: - Pieces

/// One of the section buttons (Downloads / History / Archive) in the Library's capsule switch.
private final class LibraryTab: NSView {
    var onClick: (() -> Void)?
    private let label = NSTextField(labelWithString: "")
    private let icon = NSImageView()
    private let fill = CALayer()
    var isSelected = false {
        didSet {
            guard isSelected != oldValue else { return }
            Motion.layer(0.18) { fill.opacity = isSelected ? 1 : 0 }
            label.textColor = isSelected ? .labelColor : .secondaryLabelColor
            icon.contentTintColor = label.textColor
        }
    }

    init(title: String, symbol name: String) {
        super.init(frame: .zero)
        wantsLayer = true
        fill.cornerRadius = 6
        fill.opacity = 0
        fill.shadowOpacity = 0.12
        fill.shadowRadius = 1.5
        fill.shadowOffset = CGSize(width: 0, height: -0.5)
        layer?.addSublayer(fill)
        label.stringValue = title
        label.font = .systemFont(ofSize: 11.5, weight: .medium)
        label.textColor = .secondaryLabelColor
        icon.image = symbol(name, size: 11)
        icon.contentTintColor = .secondaryLabelColor
        let row = NSStackView(views: [icon, label])
        row.spacing = 4
        row.translatesAutoresizingMaskIntoConstraints = false
        addSubview(row)
        NSLayoutConstraint.activate([
            row.centerXAnchor.constraint(equalTo: centerXAnchor),
            row.centerYAnchor.constraint(equalTo: centerYAnchor),
        ])
        applyColors()
    }
    required init?(coder: NSCoder) { fatalError() }

    override func layout() {
        super.layout()
        Motion.layer(0) { fill.frame = bounds }
        // In a narrow sidebar the words matter more than the icons.
        icon.isHidden = bounds.width < label.intrinsicContentSize.width + 26
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        applyColors()
    }

    private func applyColors() {
        effectiveAppearance.performAsCurrentDrawingAppearance {
            let dark = effectiveAppearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua
            fill.backgroundColor = (dark ? NSColor.white.withAlphaComponent(0.16) : NSColor.white.withAlphaComponent(0.85)).cgColor
        }
    }

    override func mouseDown(with event: NSEvent) { layer?.press() }
    override func mouseUp(with event: NSEvent) {
        if bounds.contains(convert(event.locationInWindow, from: nil)) { onClick?() }
    }
    override var mouseDownCanMoveWindow: Bool { false }
}

/// "Today", "Yesterday"… above a group of rows, sitting low in its band so it reads with the rows below.
private final class LibraryHeader: NSView {
    let stringValue: String

    init(_ title: String) {
        stringValue = title
        super.init(frame: .zero)
        translatesAutoresizingMaskIntoConstraints = false
        let label = NSTextField(labelWithString: title)
        label.font = .systemFont(ofSize: 11, weight: .semibold)
        label.textColor = .secondaryLabelColor
        label.translatesAutoresizingMaskIntoConstraints = false
        addSubview(label)
        NSLayoutConstraint.activate([
            heightAnchor.constraint(equalToConstant: 28),
            label.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 10),
            label.bottomAnchor.constraint(equalTo: bottomAnchor, constant: -4),
        ])
    }
    required init?(coder: NSCoder) { fatalError() }
}

/// A page in the Library: an archived tab or a history entry. Favicon, title, site and when; click opens it,
/// × forgets it.
final class ArchiveRow: NSView {
    var onOpen: (() -> Void)?
    var onRemove: (() -> Void)?
    /// More right-click items (History: Forget This Site).
    var extraMenuItems: [NSMenuItem] = []
    /// "tab" (Archive) or "page" (History), for test output.
    var kind = "tab"
    private let openTitle: String
    private let removeTitle: String
    private let icon = NSImageView()
    private let title = NSTextField(labelWithString: "")
    private let detail = NSTextField(labelWithString: "")
    private var remove: IconButton!
    private let highlight = CALayer()
    private static let ago: RelativeDateTimeFormatter = {
        let f = RelativeDateTimeFormatter()
        f.unitsStyle = .short
        return f
    }()

    convenience init(entry: ArchivedTab, space: Space?) {
        self.init(url: entry.url, title: entry.title, prefix: space.map { $0.icon }, date: entry.date,
                  openTitle: "Reopen Tab", removeTitle: "Remove from Archive")
    }

    init(url: String, title pageTitle: String, prefix: String?, date: Date, openTitle: String, removeTitle: String) {
        self.openTitle = openTitle
        self.removeTitle = removeTitle
        super.init(frame: .zero)
        translatesAutoresizingMaskIntoConstraints = false
        wantsLayer = true
        highlight.cornerRadius = 8
        highlight.opacity = 0
        layer?.addSublayer(highlight)

        let host = URL(string: url)?.host
        icon.image = FaviconStore.shared.image(forHost: host) ?? symbol("globe", size: 13)
        icon.contentTintColor = .secondaryLabelColor
        icon.imageScaling = .scaleProportionallyUpOrDown
        title.stringValue = pageTitle.isEmpty ? url : pageTitle
        title.font = .systemFont(ofSize: 12.5)
        title.lineBreakMode = .byTruncatingTail
        title.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        let when = Date().timeIntervalSince(date) < 60 ? "Just now" : Self.ago.localizedString(for: date, relativeTo: Date())
        detail.stringValue = [prefix, Site.display(host), when]
            .compactMap { $0 }.joined(separator: " · ")
        detail.font = .systemFont(ofSize: 11)
        detail.textColor = .secondaryLabelColor
        detail.lineBreakMode = .byTruncatingTail
        detail.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        toolTip = url
        remove = IconButton(symbol: "xmark", size: 10, tooltip: removeTitle) { [weak self] in self?.onRemove?() }
        remove.isHidden = true

        for v in [icon, title, detail, remove!] as [NSView] {
            v.translatesAutoresizingMaskIntoConstraints = false
            addSubview(v)
        }
        NSLayoutConstraint.activate([
            heightAnchor.constraint(equalToConstant: 42),
            icon.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 12),
            icon.centerYAnchor.constraint(equalTo: centerYAnchor),
            icon.widthAnchor.constraint(equalToConstant: 16),
            icon.heightAnchor.constraint(equalToConstant: 16),
            title.leadingAnchor.constraint(equalTo: icon.trailingAnchor, constant: 12),
            title.trailingAnchor.constraint(lessThanOrEqualTo: remove.leadingAnchor, constant: -6),
            title.topAnchor.constraint(equalTo: topAnchor, constant: 5),
            detail.leadingAnchor.constraint(equalTo: title.leadingAnchor),
            detail.trailingAnchor.constraint(lessThanOrEqualTo: remove.leadingAnchor, constant: -6),
            detail.topAnchor.constraint(equalTo: title.bottomAnchor, constant: 1),
            remove.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -8),
            remove.centerYAnchor.constraint(equalTo: centerYAnchor),
            remove.widthAnchor.constraint(equalToConstant: 20),
            remove.heightAnchor.constraint(equalToConstant: 20),
        ])
        applyColors()
    }
    required init?(coder: NSCoder) { fatalError() }

    override func layout() {
        super.layout()
        Motion.layer(0) { highlight.frame = bounds }
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        applyColors()
    }

    private func applyColors() {
        effectiveAppearance.performAsCurrentDrawingAppearance {
            highlight.backgroundColor = NSColor.labelColor.withAlphaComponent(0.08).cgColor
        }
    }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        trackingAreas.forEach(removeTrackingArea)
        addTrackingArea(NSTrackingArea(rect: .zero, options: [.mouseEnteredAndExited, .activeAlways, .inVisibleRect],
                                       owner: self, userInfo: nil))
    }

    override func mouseEntered(with event: NSEvent) { setHover(true) }
    override func mouseExited(with event: NSEvent) { setHover(false) }

    private func setHover(_ on: Bool) {
        Motion.layer(on ? 0.12 : 0.2) { highlight.opacity = on ? 1 : 0 }
        remove.fade(in: on)
    }

    override func mouseUp(with event: NSEvent) {
        guard bounds.contains(convert(event.locationInWindow, from: nil)) else { return }
        onOpen?()
    }

    override func menu(for event: NSEvent) -> NSMenu? {
        let m = NSMenu()
        m.addItem(ActionMenuItem(openTitle) { [weak self] in self?.onOpen?() })
        m.addItem(ActionMenuItem("Copy Link") { [weak self] in
            guard let link = self?.toolTip else { return }
            NSPasteboard.general.clearContents()
            NSPasteboard.general.setString(link, forType: .string)
        })
        m.addItem(.separator())
        m.addItem(ActionMenuItem(removeTitle) { [weak self] in self?.onRemove?() })
        for item in extraMenuItems { m.addItem(item) }
        return m
    }

    override var mouseDownCanMoveWindow: Bool { false }

    var debugText: String { "\(title.stringValue) | \(detail.stringValue)" }
}
