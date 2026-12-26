import AppKit
import WebKit

// MARK: - Look

/// Colours and sizes of the Settings window. Every colour is dynamic, so light and dark both follow the system.
private enum Look {
    static let sidebarWidth: CGFloat = 224
    static let contentMaxWidth: CGFloat = 600
    static let margin: CGFloat = 32
    static let inset: CGFloat = 14
    static let radius: CGFloat = 10

    static func pair(_ light: NSColor, _ dark: NSColor) -> NSColor {
        NSColor(name: nil) { $0.bestMatch(from: [.aqua, .darkAqua]) == .darkAqua ? dark : light }
    }
    static let background = pair(NSColor(srgbRed: 0.957, green: 0.953, blue: 0.949, alpha: 1),
                                 NSColor(srgbRed: 0.122, green: 0.122, blue: 0.129, alpha: 1))
    static let card = pair(.white, NSColor(white: 1, alpha: 0.055))
    static let cardBorder = pair(NSColor(white: 0, alpha: 0.07), NSColor(white: 1, alpha: 0.075))
    static let hairline = pair(NSColor(white: 0, alpha: 0.075), NSColor(white: 1, alpha: 0.075))
    static let hover = pair(NSColor(white: 0, alpha: 0.045), NSColor(white: 1, alpha: 0.055))
    static let selection = pair(NSColor(white: 0, alpha: 0.085), NSColor(white: 1, alpha: 0.11))
    static let keycap = pair(NSColor(white: 0, alpha: 0.06), NSColor(white: 1, alpha: 0.1))
    static let fieldBorder = pair(NSColor(white: 0, alpha: 0.2), NSColor(white: 1, alpha: 0.2))
    static let fieldFill = pair(.white, NSColor(white: 1, alpha: 0.07))
    static let track = pair(NSColor(white: 0, alpha: 0.08), NSColor(white: 1, alpha: 0.1))

    /// A rounded colour tile with a white symbol, like the ones in System Settings' sidebar.
    static func tile(_ symbol: String, _ color: NSColor, size: CGFloat) -> NSImage {
        NSImage(size: NSSize(width: size, height: size), flipped: false) { rect in
            let shape = NSBezierPath(roundedRect: rect, xRadius: size * 0.25, yRadius: size * 0.25)
            let top = color.blended(withFraction: 0.22, of: .white) ?? color
            NSGradient(starting: color, ending: top)?.draw(in: shape, angle: 90)
            let config = NSImage.SymbolConfiguration(pointSize: size * 0.5, weight: .semibold)
            if let glyph = NSImage(systemSymbolName: symbol, accessibilityDescription: nil)?.withSymbolConfiguration(config) {
                // Painted white over its own shape, so the cut-outs of filled symbols stay cut out.
                let s = glyph.size
                let white = NSImage(size: s, flipped: false) { r in
                    glyph.draw(in: r)
                    NSColor.white.set()
                    r.fill(using: .sourceAtop)
                    return true
                }
                white.draw(in: NSRect(x: rect.midX - s.width / 2, y: rect.midY - s.height / 2, width: s.width, height: s.height))
            }
            return true
        }
    }
}

// MARK: - Building blocks

private class FlippedView: NSView {
    override var isFlipped: Bool { true }
}

/// Runs a closure from a control's target/action.
private final class Trampoline: NSObject {
    let run: () -> Void
    init(_ run: @escaping () -> Void) { self.run = run }
    @objc func fire() { run() }
}

private extension NSView {
    /// Wrapping text laid out by constraints only reports the right height once it knows its width.
    /// Returns true if any label or token field directly inside this view was given a new width.
    func fitWrappingText() -> Bool {
        var changed = false
        for case let t as NSTextField in subviews where t.cell?.wraps == true && !t.isEditable {
            let w = t.frame.width
            if w > 1, abs(t.preferredMaxLayoutWidth - w) > 0.5 {
                t.preferredMaxLayoutWidth = w
                changed = true
            }
        }
        return changed
    }
}

/// A layer-backed view filled and outlined with dynamic colours; subclasses recolour their own layers in `recolor`.
private class Surface: FlippedView {
    var fill: NSColor? { didSet { needsDisplay = true } }
    var stroke: NSColor? { didSet { needsDisplay = true } }
    override var wantsUpdateLayer: Bool { true }

    init(radius: CGFloat = 0) {
        super.init(frame: .zero)
        wantsLayer = true
        layer?.cornerRadius = radius
        layer?.cornerCurve = .continuous
    }
    required init?(coder: NSCoder) { fatalError() }

    override func updateLayer() {
        effectiveAppearance.performAsCurrentDrawingAppearance {
            layer?.backgroundColor = fill?.cgColor
            layer?.borderColor = stroke?.cgColor
            layer?.borderWidth = stroke == nil ? 0 : 1 / (window?.backingScaleFactor ?? 2)
            recolor()
        }
    }
    func recolor() {}
}

/// Views one under another. Labels, fields and panels span the column (labels wrap to it); buttons keep their size.
private final class Column: FlippedView {
    struct Item {
        let view: NSView
        var gap: CGFloat = 0
        var inset: CGFloat = 0
    }

    init(_ items: [Item]) {
        super.init(frame: .zero)
        var above: NSView?
        for item in items {
            let v = item.view
            v.translatesAutoresizingMaskIntoConstraints = false
            addSubview(v)
            v.leadingAnchor.constraint(equalTo: leadingAnchor, constant: item.inset).isActive = true
            if Self.spans(v) {
                v.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -item.inset).isActive = true
            } else {
                v.trailingAnchor.constraint(lessThanOrEqualTo: trailingAnchor).isActive = true
            }
            v.topAnchor.constraint(equalTo: above?.bottomAnchor ?? topAnchor, constant: above == nil ? 0 : item.gap).isActive = true
            above = v
        }
        above?.bottomAnchor.constraint(equalTo: bottomAnchor).isActive = true
    }
    required init?(coder: NSCoder) { fatalError() }

    private static func spans(_ v: NSView) -> Bool {
        if v is NSTextField { return true }
        if v is NSControl || v is NSStackView { return false }
        return true
    }

    override func layout() {
        super.layout()
        if fitWrappingText() { super.layout() }
    }
}

/// One setting: title and explanation on the left, its control on the right (or underneath, for wide fields).
/// A hairline separates it from the row above; a soft accent wash marks it as a search match.
private final class RowView: Surface {
    enum Layout {
        case inline     // control on the right, centred
        case top        // control on the right, level with the title (rows with extra lines)
        case stacked    // control underneath, full width
    }

    let title: String
    let titleLabel: NSTextField
    private(set) var detailLabel: NSTextField?
    let control: NSView?
    let searchText: String
    private let line = CALayer()
    private let wash = CALayer()

    var showsLine = true {
        didSet { Motion.layer(0) { line.isHidden = !showsLine } }
    }
    private(set) var isMatched = false

    init(title: String, badge: String? = nil, detail: String?, control: NSView?, layout: Layout = .inline,
         extras: [NSView] = [], icon: NSImage? = nil, iconSize: CGFloat = 32, keywords: String = "") {
        self.title = title
        self.control = control
        titleLabel = NSTextField(labelWithString: title)
        searchText = [title, detail ?? "", keywords].joined(separator: " ")
        super.init()

        titleLabel.font = .systemFont(ofSize: 13)
        titleLabel.textColor = .labelColor
        titleLabel.lineBreakMode = .byTruncatingTail
        titleLabel.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        titleLabel.setContentHuggingPriority(.init(200), for: .horizontal)
        if let badge {
            let s = NSMutableAttributedString(string: title, attributes: [.font: NSFont.systemFont(ofSize: 13, weight: .medium),
                                                                          .foregroundColor: NSColor.labelColor])
            s.append(NSAttributedString(string: "  " + badge, attributes: [.font: NSFont.systemFont(ofSize: 11),
                                                                           .foregroundColor: NSColor.secondaryLabelColor]))
            titleLabel.attributedStringValue = s
        }
        var items = [Column.Item(view: titleLabel)]
        if let detail {
            let d = NSTextField(wrappingLabelWithString: detail)
            d.font = .systemFont(ofSize: 11.5)
            d.textColor = .secondaryLabelColor
            d.isSelectable = false
            d.preferredMaxLayoutWidth = 340
            d.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
            d.setContentHuggingPriority(.init(200), for: .horizontal)
            items.append(Column.Item(view: d, gap: 2))
            detailLabel = d
        }
        for e in extras { items.append(Column.Item(view: e, gap: 8)) }
        let text = Column(items)

        layer?.addSublayer(wash)
        layer?.addSublayer(line)
        wash.opacity = 0
        text.translatesAutoresizingMaskIntoConstraints = false
        addSubview(text)

        var lead = leadingAnchor
        var leadInset = Look.inset
        var cs: [NSLayoutConstraint] = [heightAnchor.constraint(greaterThanOrEqualToConstant: 44)]
        let hug = heightAnchor.constraint(equalToConstant: 0)
        hug.priority = .fittingSizeCompression
        cs.append(hug)
        if let icon {
            let iv = NSImageView(image: icon)
            iv.imageScaling = .scaleProportionallyUpOrDown
            iv.translatesAutoresizingMaskIntoConstraints = false
            addSubview(iv)
            cs += [iv.widthAnchor.constraint(equalToConstant: iconSize), iv.heightAnchor.constraint(equalToConstant: iconSize),
                   iv.leadingAnchor.constraint(equalTo: leadingAnchor, constant: Look.inset),
                   layout == .inline ? iv.centerYAnchor.constraint(equalTo: centerYAnchor)
                                     : iv.topAnchor.constraint(equalTo: text.topAnchor)]
            lead = iv.trailingAnchor
            leadInset = 11
        }
        cs.append(text.leadingAnchor.constraint(equalTo: lead, constant: leadInset))

        if let control {
            control.translatesAutoresizingMaskIntoConstraints = false
            control.setContentHuggingPriority(.init(760), for: .horizontal)
            control.setContentCompressionResistancePriority(.init(760), for: .horizontal)
            (control as? NSStackView)?.setHuggingPriority(.init(760), for: .horizontal)
            addSubview(control)
            switch layout {
            case .inline, .top:
                cs += [control.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -Look.inset),
                       text.trailingAnchor.constraint(equalTo: control.leadingAnchor, constant: -18),
                       control.topAnchor.constraint(greaterThanOrEqualTo: topAnchor, constant: 7),
                       control.bottomAnchor.constraint(lessThanOrEqualTo: bottomAnchor, constant: -7)]
                if layout == .inline {
                    cs += [control.centerYAnchor.constraint(equalTo: centerYAnchor),
                           text.centerYAnchor.constraint(equalTo: centerYAnchor),
                           text.topAnchor.constraint(greaterThanOrEqualTo: topAnchor, constant: 11),
                           text.bottomAnchor.constraint(lessThanOrEqualTo: bottomAnchor, constant: -11)]
                } else {
                    cs += [control.centerYAnchor.constraint(equalTo: titleLabel.centerYAnchor),
                           text.topAnchor.constraint(equalTo: topAnchor, constant: 12),
                           text.bottomAnchor.constraint(equalTo: bottomAnchor, constant: -12)]
                }
            case .stacked:
                cs += [text.topAnchor.constraint(equalTo: topAnchor, constant: 11),
                       text.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -Look.inset),
                       control.topAnchor.constraint(equalTo: text.bottomAnchor, constant: 9),
                       control.leadingAnchor.constraint(equalTo: text.leadingAnchor),
                       control.bottomAnchor.constraint(equalTo: bottomAnchor, constant: -12)]
                // Fields span the row; buttons keep their width (a firm hug here would shrink the window).
                cs.append(control is NSTextField
                    ? control.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -Look.inset)
                    : control.trailingAnchor.constraint(lessThanOrEqualTo: trailingAnchor, constant: -Look.inset))
            }
            control.setAccessibilityLabel(title)
        } else {
            cs += [text.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -Look.inset),
                   text.centerYAnchor.constraint(equalTo: centerYAnchor),
                   text.topAnchor.constraint(greaterThanOrEqualTo: topAnchor, constant: 11),
                   text.bottomAnchor.constraint(lessThanOrEqualTo: bottomAnchor, constant: -11)]
        }
        NSLayoutConstraint.activate(cs)
    }
    required init?(coder: NSCoder) { fatalError() }

    override func layout() {
        super.layout()
        if fitWrappingText() { super.layout() }   // a list of sites under the title wraps to the row
        let px = 1 / (window?.backingScaleFactor ?? 2)
        Motion.layer(0) {
            line.frame = CGRect(x: Look.inset, y: 0, width: max(0, bounds.width - Look.inset), height: px)
            wash.frame = bounds
        }
    }

    override func recolor() {
        line.backgroundColor = Look.hairline.cgColor
        wash.backgroundColor = NSColor.controlAccentColor.withAlphaComponent(0.11).cgColor
    }

    func setMatched(_ on: Bool, animated: Bool) {
        guard on != isMatched else { return }
        isMatched = on
        Motion.layer(animated ? 0.22 : 0, Motion.glide) { wash.opacity = on ? 1 : 0 }
    }
}

/// A rounded panel holding rows, with hairlines between the visible ones.
private final class Card: Surface {
    let stack = NSStackView()

    init(_ rows: [NSView]) {
        super.init(radius: Look.radius)
        fill = Look.card
        stroke = Look.cardBorder
        layer?.masksToBounds = true
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 0
        stack.detachesHiddenViews = true
        stack.translatesAutoresizingMaskIntoConstraints = false
        addSubview(stack)
        NSLayoutConstraint.activate([
            stack.topAnchor.constraint(equalTo: topAnchor),
            stack.bottomAnchor.constraint(equalTo: bottomAnchor),
            stack.leadingAnchor.constraint(equalTo: leadingAnchor),
            stack.trailingAnchor.constraint(equalTo: trailingAnchor),
        ])
        set(rows)
    }
    required init?(coder: NSCoder) { fatalError() }

    func set(_ rows: [NSView]) {
        stack.arrangedSubviews.forEach { stack.removeArrangedSubview($0); $0.removeFromSuperview() }
        for r in rows {
            stack.addArrangedSubview(r)
            r.widthAnchor.constraint(equalTo: stack.widthAnchor).isActive = true
        }
        refreshLines()
    }

    func refreshLines() {
        var first = true
        for case let r as RowView in stack.arrangedSubviews where !r.isHidden {
            r.showsLine = !first
            first = false
        }
    }
}

/// A thin rounded meter (the Mac's memory in use). The filled part glides to a new value.
private final class UsageBar: Surface {
    private let bar = CAGradientLayer()
    private(set) var fraction: CGFloat = 0

    init() {
        super.init(radius: 3)
        fill = Look.track
        layer?.masksToBounds = true
        bar.startPoint = CGPoint(x: 0, y: 0.5)
        bar.endPoint = CGPoint(x: 1, y: 0.5)
        bar.cornerRadius = 3
        layer?.addSublayer(bar)
        heightAnchor.constraint(equalToConstant: 6).isActive = true
    }
    required init?(coder: NSCoder) { fatalError() }

    func set(_ value: CGFloat, animated: Bool) {
        fraction = max(0, min(1, value))
        needsDisplay = true
        Motion.layer(animated && !Motion.reduced ? 0.6 : 0, Motion.settle) { place() }
    }

    private func place() {
        bar.frame = CGRect(x: 0, y: 0, width: bounds.width * fraction, height: bounds.height)
    }

    override func layout() {
        super.layout()
        Motion.layer(0) { place() }
    }

    override func recolor() {
        let base: NSColor = fraction > 0.85 ? .systemOrange : .controlAccentColor
        bar.colors = [(base.blended(withFraction: 0.3, of: .white) ?? base).cgColor, base.cgColor]
    }
}

/// A list of sites as tokens that wraps onto as many lines as it needs.
/// AppKit's own rounded field holds a single line, so this one draws its box itself.
private final class SitesField: NSTokenField {
    /// Keeps the sites clear of the box's edge.
    private final class Cell: NSTokenFieldCell {
        static let inset = NSSize(width: 5, height: 4)
        override func drawingRect(forBounds rect: NSRect) -> NSRect {
            super.drawingRect(forBounds: rect.insetBy(dx: Self.inset.width, dy: Self.inset.height))
        }
        override func cellSize(forBounds rect: NSRect) -> NSSize {
            var inner = rect
            inner.size.width -= Self.inset.width * 2
            let s = super.cellSize(forBounds: inner)
            return NSSize(width: s.width + Self.inset.width * 2, height: s.height + Self.inset.height * 2)
        }
    }
    override class var cellClass: AnyClass? {
        get { Cell.self }
        set {}
    }

    private static let radius: CGFloat = 6
    private var measuredWidth: CGFloat = 0

    override init(frame: NSRect) {
        super.init(frame: frame)
        isEditable = true
        isSelectable = true
        isBezeled = false
        isBordered = false
        drawsBackground = false
        wantsLayer = true
        layer?.cornerRadius = Self.radius
        layer?.borderWidth = 0.5
        recolor()
    }
    required init?(coder: NSCoder) { fatalError() }

    /// The box, not its text, lines up with the row's title.
    override var alignmentRectInsets: NSEdgeInsets { NSEdgeInsetsZero }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        recolor()
    }
    private func recolor() {
        effectiveAppearance.performAsCurrentDrawingAppearance {
            layer?.borderColor = Look.fieldBorder.cgColor
            layer?.backgroundColor = Look.fieldFill.cgColor
        }
    }

    override func drawFocusRingMask() {
        NSBezierPath(roundedRect: bounds, xRadius: Self.radius, yRadius: Self.radius).fill()
    }

    override var intrinsicContentSize: NSSize {
        guard let cell, bounds.width > 1 else { return NSSize(width: NSView.noIntrinsicMetric, height: 24) }
        let h = cell.cellSize(forBounds: NSRect(x: 0, y: 0, width: bounds.width, height: 10_000)).height
        return NSSize(width: NSView.noIntrinsicMetric, height: max(24, ceil(h)))
    }

    override func layout() {
        super.layout()
        if abs(bounds.width - measuredWidth) > 0.5 {
            measuredWidth = bounds.width
            invalidateIntrinsicContentSize()
        }
    }

    override func textDidChange(_ notification: Notification) {
        super.textDidChange(notification)
        invalidateIntrinsicContentSize()
    }
}

/// A shortcut drawn as a key cap.
private final class KeyCap: Surface {
    let label = NSTextField(labelWithString: "")

    init(_ text: String) {
        super.init(radius: 5)
        fill = Look.keycap
        label.stringValue = text
        label.font = .systemFont(ofSize: 12, weight: .medium)
        label.textColor = .labelColor
        label.translatesAutoresizingMaskIntoConstraints = false
        addSubview(label)
        NSLayoutConstraint.activate([
            label.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 7),
            label.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -7),
            label.topAnchor.constraint(equalTo: topAnchor, constant: 2),
            label.bottomAnchor.constraint(equalTo: bottomAnchor, constant: -2),
        ])
    }
    required init?(coder: NSCoder) { fatalError() }
}

/// The key column of the Shortcuts table: one cap per binding, right-aligned.
private final class KeysCell: NSTableCellView {
    private let stack = NSStackView()
    private let none = NSTextField(labelWithString: "—")

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        stack.spacing = 5
        stack.translatesAutoresizingMaskIntoConstraints = false
        none.textColor = .tertiaryLabelColor
        addSubview(stack)
        NSLayoutConstraint.activate([
            stack.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -6),
            stack.centerYAnchor.constraint(equalTo: centerYAnchor),
            stack.leadingAnchor.constraint(greaterThanOrEqualTo: leadingAnchor),
        ])
    }
    required init?(coder: NSCoder) { fatalError() }

    func show(_ keys: String, recording: Bool) {
        stack.arrangedSubviews.forEach { stack.removeArrangedSubview($0); $0.removeFromSuperview() }
        if recording {
            let cap = KeyCap("Press keys…")
            cap.label.textColor = .controlAccentColor
            stack.addArrangedSubview(cap)
            if !Motion.reduced {
                let pulse = CABasicAnimation(keyPath: "opacity")
                pulse.fromValue = 1
                pulse.toValue = 0.45
                pulse.duration = 0.7
                pulse.autoreverses = true
                pulse.repeatCount = .infinity
                pulse.timingFunction = Motion.glide
                cap.layer?.add(pulse, forKey: "pulse")
            }
            return
        }
        let bindings = keys.components(separatedBy: "   ").filter { !$0.isEmpty }
        if bindings.isEmpty { stack.addArrangedSubview(none) }
        for b in bindings { stack.addArrangedSubview(KeyCap(b)) }
    }
}

/// The highlight behind the selected sidebar entry; it glides from one entry to the next.
private final class PillHost: Surface {
    let pill = CALayer()
    override init(radius: CGFloat = 0) {
        super.init(radius: radius)
        pill.cornerRadius = 7
        pill.cornerCurve = .continuous
        pill.opacity = 0
        layer?.addSublayer(pill)
    }
    required init?(coder: NSCoder) { fatalError() }
    override func recolor() { pill.backgroundColor = Look.selection.cgColor }
}

/// One entry in the sidebar: colour tile and name, with a hover wash.
private final class SidebarItem: Surface {
    let index: Int
    let label: NSTextField
    var onPick: (() -> Void)?
    private let wash = CALayer()

    var isSelected = false {
        didSet {
            label.font = .systemFont(ofSize: 13, weight: isSelected ? .medium : .regular)
            if isSelected { setHover(false) }
        }
    }

    init(index: Int, title: String, image: NSImage) {
        self.index = index
        label = NSTextField(labelWithString: title)
        super.init()
        label.font = .systemFont(ofSize: 13)
        label.lineBreakMode = .byTruncatingTail
        let icon = NSImageView(image: image)
        wash.cornerRadius = 7
        wash.cornerCurve = .continuous
        wash.opacity = 0
        layer?.addSublayer(wash)
        for v in [icon, label] as [NSView] {
            v.translatesAutoresizingMaskIntoConstraints = false
            addSubview(v)
        }
        NSLayoutConstraint.activate([
            heightAnchor.constraint(equalToConstant: 30),
            icon.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 8),
            icon.centerYAnchor.constraint(equalTo: centerYAnchor),
            icon.widthAnchor.constraint(equalToConstant: 20),
            icon.heightAnchor.constraint(equalToConstant: 20),
            label.leadingAnchor.constraint(equalTo: icon.trailingAnchor, constant: 9),
            label.trailingAnchor.constraint(lessThanOrEqualTo: trailingAnchor, constant: -8),
            label.centerYAnchor.constraint(equalTo: centerYAnchor),
        ])
        setAccessibilityElement(true)
        setAccessibilityRole(.button)
        setAccessibilityLabel(title)
    }
    required init?(coder: NSCoder) { fatalError() }

    override func layout() {
        super.layout()
        Motion.layer(0) { wash.frame = bounds }
    }
    override func recolor() { wash.backgroundColor = Look.hover.cgColor }

    override func updateTrackingAreas() {
        trackingAreas.forEach(removeTrackingArea)
        addTrackingArea(NSTrackingArea(rect: .zero, options: [.mouseEnteredAndExited, .activeInActiveApp, .inVisibleRect],
                                       owner: self))
        super.updateTrackingAreas()
    }
    override func mouseEntered(with event: NSEvent) { if !isSelected { setHover(true) } }
    override func mouseExited(with event: NSEvent) { setHover(false) }
    override func mouseDown(with event: NSEvent) {
        layer?.press(scale: 0.98)
        onPick?()
    }
    override func accessibilityPerformPress() -> Bool { onPick?(); return true }
    override var mouseDownCanMoveWindow: Bool { false }

    private func setHover(_ on: Bool) {
        Motion.layer(on ? 0.1 : 0.18, Motion.glide) { wash.opacity = on ? 1 : 0 }
    }
}

/// The sidebar's list: arrow keys move through it when it has the keyboard.
private final class SidebarList: FlippedView {
    var onStep: ((Int) -> Void)?
    override var acceptsFirstResponder: Bool { true }
    override func keyDown(with event: NSEvent) {
        switch event.keyCode {
        case 125: onStep?(1)    // down
        case 126: onStep?(-1)   // up
        default: super.keyDown(with: event)
        }
    }
}

/// One page of Settings.
private final class Pane {
    let id: String
    let title: String
    let subtitle: String
    let symbol: String
    let tint: NSColor
    let keywords: String
    var view = NSView()
    var sections: [NSView] = []
    var rows: [RowView] = []
    var fills = false
    var words: () -> [String] = { [] }
    var onShow: () -> Void = {}

    init(id: String, title: String, subtitle: String, symbol: String, tint: NSColor, keywords: String) {
        self.id = id
        self.title = title
        self.subtitle = subtitle
        self.symbol = symbol
        self.tint = tint
        self.keywords = keywords
    }
}

// MARK: - Window

final class SettingsWindowController: NSWindowController, NSTableViewDataSource, NSTableViewDelegate,
                                      NSTokenFieldDelegate, NSSearchFieldDelegate, NSWindowDelegate {
    static let shared = SettingsWindowController()

    private var trampolines: [Trampoline] = []
    private var fieldCommits: [ObjectIdentifier: (String) -> Void] = [:]

    // Structure
    private var panes: [Pane] = []
    private var current = -1
    private var collecting: [RowView]?
    private var items: [SidebarItem] = []
    private let itemStack = NSStackView()
    private let list = SidebarList()
    private let pillHost = PillHost()
    private let finder = NSSearchField()
    private let noResults = NSTextField(labelWithString: "No Results")
    private let headerIcon = NSImageView()
    private let headerTitle = NSTextField(labelWithString: "")
    private let headerSubtitle = NSTextField(labelWithString: "")
    private let header = FlippedView()
    private let headerLine = Surface()
    private let scroll = NSScrollView()
    private let pageBody = FlippedView()
    private let fillHost = FlippedView()
    private let guide = NSLayoutGuide()
    private var query = ""

    // General
    private var defaultBrowserStatus = NSTextField(labelWithString: "")
    private let defaultSeal = NSImageView()
    private var makeDefaultButton: NSButton?

    // Privacy
    private var blockerStatus = NSTextField(labelWithString: "")
    private var blockerSwitch: RowView?
    private var blockerStrength: RowView?
    private var blockerCookies: RowView?
    private var blockerLists: [(row: RowView, ids: [String])] = []
    private weak var blockerSites: NSTokenField?

    // Websites
    private var zoomRow: RowView?
    private var zoomResetButton: NSButton?

    // Updates
    private var updateStatus = NSTextField(labelWithString: "")
    private var updateButton: NSButton?
    private var autoInstallSwitch: NSSwitch?

    // Memory & Storage
    private var memoryStatus = NSTextField(labelWithString: "")
    private let memoryBar = UsageBar()
    private let historyUsage = NSTextField(labelWithString: "")
    private let cacheUsage = NSTextField(labelWithString: "")
    private let siteUsage = NSTextField(labelWithString: "")

    // Extensions
    private let extensionCard = Card([])

    // Shortcuts
    private let table = NSTableView()
    private let search = NSSearchField()
    private let shortcutHint = NSTextField(labelWithString: "")
    private var commands: [Command] = []
    private var recordingFor: String?
    private var recordMonitor: Any?
    private var recordButton: NSButton!

    private static let searchEngines: [(String, String)] = [
        ("DuckDuckGo", "https://duckduckgo.com/?q=%s"),
        ("Google", "https://www.google.com/search?q=%s"),
        ("Kagi", "https://kagi.com/search?q=%s"),
        ("Brave Search", "https://search.brave.com/search?q=%s"),
        ("Startpage", "https://www.startpage.com/do/search?q=%s"),
        ("Bing", "https://www.bing.com/search?q=%s"),
        ("Ecosia", "https://www.ecosia.org/search?q=%s"),
    ]

    private init() {
        let w = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 820, height: 600),
                         styleMask: [.titled, .closable, .miniaturizable, .resizable, .fullSizeContentView],
                         backing: .buffered, defer: false)
        w.title = "Aureo Settings"
        w.titleVisibility = .hidden
        w.titlebarAppearsTransparent = true
        w.backgroundColor = Look.background
        w.minSize = NSSize(width: 720, height: 480)
        w.tabbingMode = .disallowed
        w.isReleasedWhenClosed = false
        super.init(window: w)
        w.delegate = self
        w.center()
        build()
        NotificationCenter.default.addObserver(self, selector: #selector(refreshStatus),
                                               name: .sorrelBlockerStatus, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(reloadExtensions),
                                               name: .sorrelExtensions, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(refreshUpdateStatus),
                                               name: .sorrelUpdateState, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(reloadExtensions),
                                               name: WKWebExtensionContext.errorsDidUpdateNotification, object: nil)
    }
    required init?(coder: NSCoder) { fatalError() }

    /// Opens Settings on a page by its id ("General", "Privacy", "Blocking", "Websites", "Tabs", "Sidebar", "Memory & Storage",
    /// "Extensions", "Shortcuts", "Updates").
    func show(tabNamed name: String) {
        show(tab: panes.firstIndex { $0.id == name })
    }

    func show(tab: Int? = nil) {
        if let tab, panes.indices.contains(tab) { select(tab, animated: false) }
        Extensions.shared.discover()
        refreshStatus()
        BlockerLink.shared.exchange()   // answers through refreshStatus
        reloadShortcuts()
        let wasVisible = window?.isVisible == true
        showWindow(nil)
        window?.makeKeyAndOrderFront(nil)
        if !wasVisible {
            window?.makeFirstResponder(list)
            movePill(animated: false)
            if current >= 0 { panes[current].onShow(); animateIn(panes[current]) }
        }
        bringAppForward()
    }

    func windowWillClose(_ notification: Notification) { stopRecording(message: "") }

    // MARK: Window structure

    private func build() {
        guard let content = window?.contentView else { return }

        // Sidebar: translucent, with search above the list of pages and the version at the foot.
        let side = NSVisualEffectView()
        side.material = .sidebar
        side.blendingMode = .behindWindow
        side.state = .followsWindowActiveState
        let divider = Surface()
        divider.fill = Look.hairline

        finder.placeholderString = "Search Settings"
        finder.sendsSearchStringImmediately = true
        finder.delegate = self
        finder.setAccessibilityLabel("Search Settings")

        itemStack.orientation = .vertical
        itemStack.alignment = .leading
        itemStack.spacing = 2
        itemStack.detachesHiddenViews = true
        list.onStep = { [weak self] step in self?.step(step) }
        for v in [pillHost, itemStack] as [NSView] {
            v.translatesAutoresizingMaskIntoConstraints = false
            list.addSubview(v)
        }
        noResults.font = .systemFont(ofSize: 12)
        noResults.textColor = .tertiaryLabelColor
        noResults.alignment = .center
        noResults.isHidden = true

        let info = Updater.shared.current
        let version = NSTextField(labelWithString: "Aureo \(info?.version ?? "")")
        version.font = .systemFont(ofSize: 11)
        version.textColor = .tertiaryLabelColor

        // Content: the page's header, then its cards in a scroll view (or a page that fills the space itself).
        headerTitle.font = .systemFont(ofSize: 20, weight: .semibold)
        headerTitle.textColor = .labelColor
        headerSubtitle.font = .systemFont(ofSize: 12)
        headerSubtitle.textColor = .secondaryLabelColor
        headerSubtitle.lineBreakMode = .byTruncatingTail
        header.wantsLayer = true
        headerLine.fill = Look.hairline
        headerLine.alphaValue = 0

        scroll.drawsBackground = false
        scroll.hasVerticalScroller = true
        scroll.autohidesScrollers = true
        scroll.scrollerStyle = .overlay
        scroll.automaticallyAdjustsContentInsets = false
        scroll.documentView = pageBody
        scroll.contentView.postsBoundsChangedNotifications = true
        NotificationCenter.default.addObserver(self, selector: #selector(scrolled), name: NSView.boundsDidChangeNotification,
                                               object: scroll.contentView)
        fillHost.isHidden = true

        for v in [side, divider, scroll, fillHost, header, headerLine] as [NSView] {
            v.translatesAutoresizingMaskIntoConstraints = false
            content.addSubview(v)
        }
        for v in [finder, list, noResults, version] as [NSView] {
            v.translatesAutoresizingMaskIntoConstraints = false
            side.addSubview(v)
        }
        for v in [headerIcon, headerTitle, headerSubtitle] as [NSView] {
            v.translatesAutoresizingMaskIntoConstraints = false
            header.addSubview(v)
        }
        pageBody.translatesAutoresizingMaskIntoConstraints = false
        content.addLayoutGuide(guide)

        let px = 1 / (NSScreen.main?.backingScaleFactor ?? 2)
        let area = side.trailingAnchor
        let guideWidth = guide.widthAnchor.constraint(equalTo: scroll.widthAnchor, constant: -2 * Look.margin)
        guideWidth.priority = .init(999)
        NSLayoutConstraint.activate([
            side.topAnchor.constraint(equalTo: content.topAnchor),
            side.bottomAnchor.constraint(equalTo: content.bottomAnchor),
            side.leadingAnchor.constraint(equalTo: content.leadingAnchor),
            side.widthAnchor.constraint(equalToConstant: Look.sidebarWidth),
            divider.topAnchor.constraint(equalTo: content.topAnchor),
            divider.bottomAnchor.constraint(equalTo: content.bottomAnchor),
            divider.trailingAnchor.constraint(equalTo: side.trailingAnchor),
            divider.widthAnchor.constraint(equalToConstant: px),

            finder.topAnchor.constraint(equalTo: side.topAnchor, constant: 42),
            finder.leadingAnchor.constraint(equalTo: side.leadingAnchor, constant: 12),
            finder.trailingAnchor.constraint(equalTo: side.trailingAnchor, constant: -12),
            list.topAnchor.constraint(equalTo: finder.bottomAnchor, constant: 12),
            list.leadingAnchor.constraint(equalTo: side.leadingAnchor, constant: 10),
            list.trailingAnchor.constraint(equalTo: side.trailingAnchor, constant: -10),
            list.bottomAnchor.constraint(lessThanOrEqualTo: version.topAnchor, constant: -8),
            itemStack.topAnchor.constraint(equalTo: list.topAnchor),
            itemStack.leadingAnchor.constraint(equalTo: list.leadingAnchor),
            itemStack.trailingAnchor.constraint(equalTo: list.trailingAnchor),
            itemStack.bottomAnchor.constraint(equalTo: list.bottomAnchor),
            pillHost.topAnchor.constraint(equalTo: list.topAnchor),
            pillHost.bottomAnchor.constraint(equalTo: list.bottomAnchor),
            pillHost.leadingAnchor.constraint(equalTo: list.leadingAnchor),
            pillHost.trailingAnchor.constraint(equalTo: list.trailingAnchor),
            noResults.topAnchor.constraint(equalTo: finder.bottomAnchor, constant: 22),
            noResults.centerXAnchor.constraint(equalTo: side.centerXAnchor),
            version.leadingAnchor.constraint(equalTo: side.leadingAnchor, constant: 20),
            version.bottomAnchor.constraint(equalTo: side.bottomAnchor, constant: -14),

            guide.leadingAnchor.constraint(greaterThanOrEqualTo: area, constant: Look.margin),
            guide.centerXAnchor.constraint(equalTo: scroll.centerXAnchor),
            guide.widthAnchor.constraint(lessThanOrEqualToConstant: Look.contentMaxWidth),
            guideWidth,

            header.topAnchor.constraint(equalTo: content.topAnchor),
            header.leadingAnchor.constraint(equalTo: area),
            header.trailingAnchor.constraint(equalTo: content.trailingAnchor),
            header.heightAnchor.constraint(equalToConstant: 92),
            headerIcon.leadingAnchor.constraint(equalTo: guide.leadingAnchor),
            headerIcon.topAnchor.constraint(equalTo: header.topAnchor, constant: 36),
            headerIcon.widthAnchor.constraint(equalToConstant: 38),
            headerIcon.heightAnchor.constraint(equalToConstant: 38),
            headerTitle.leadingAnchor.constraint(equalTo: headerIcon.trailingAnchor, constant: 12),
            headerTitle.trailingAnchor.constraint(lessThanOrEqualTo: guide.trailingAnchor),
            headerTitle.topAnchor.constraint(equalTo: headerIcon.topAnchor, constant: -3),
            headerSubtitle.leadingAnchor.constraint(equalTo: headerTitle.leadingAnchor),
            headerSubtitle.trailingAnchor.constraint(lessThanOrEqualTo: guide.trailingAnchor),
            headerSubtitle.topAnchor.constraint(equalTo: headerTitle.bottomAnchor, constant: 1),
            headerLine.leadingAnchor.constraint(equalTo: area),
            headerLine.trailingAnchor.constraint(equalTo: content.trailingAnchor),
            headerLine.bottomAnchor.constraint(equalTo: header.bottomAnchor),
            headerLine.heightAnchor.constraint(equalToConstant: px),

            scroll.topAnchor.constraint(equalTo: header.bottomAnchor),
            scroll.bottomAnchor.constraint(equalTo: content.bottomAnchor),
            scroll.leadingAnchor.constraint(equalTo: area),
            scroll.trailingAnchor.constraint(equalTo: content.trailingAnchor),
            fillHost.topAnchor.constraint(equalTo: header.bottomAnchor),
            fillHost.bottomAnchor.constraint(equalTo: content.bottomAnchor),
            fillHost.leadingAnchor.constraint(equalTo: area),
            fillHost.trailingAnchor.constraint(equalTo: content.trailingAnchor),
            pageBody.topAnchor.constraint(equalTo: scroll.contentView.topAnchor),
            pageBody.leadingAnchor.constraint(equalTo: scroll.contentView.leadingAnchor),
            pageBody.widthAnchor.constraint(equalTo: scroll.contentView.widthAnchor),
        ])

        panes = [generalPane(), privacyPane(), blockingPane(), websitesPane(), tabsPane(), sidebarPane(), storagePane(),
                 extensionsPane(), shortcutsPane(), updatesPane()]
        for (i, pane) in panes.enumerated() {
            let item = SidebarItem(index: i, title: pane.title, image: Look.tile(pane.symbol, pane.tint, size: 20))
            item.onPick = { [weak self] in
                guard let self else { return }
                self.select(i, animated: true)
                self.window?.makeFirstResponder(self.list)
            }
            itemStack.addArrangedSubview(item)
            item.widthAnchor.constraint(equalTo: itemStack.widthAnchor).isActive = true
            items.append(item)
        }
        window?.initialFirstResponder = list
        select(0, animated: false)
        refreshStatus()
    }

    // MARK: Pages

    /// Shows a page: the selection glides to it, the header cross-fades and its sections rise in one after another.
    private func select(_ index: Int, animated: Bool) {
        guard panes.indices.contains(index) else { return }
        let changed = index != current
        if changed, current >= 0, panes[current].id == "Shortcuts" { stopRecording(message: nil) }
        current = index
        let pane = panes[index]
        for item in items { item.isSelected = item.index == index }
        guard changed else { movePill(animated: animated); return }

        if animated {
            let fade = CATransition()
            fade.type = .fade
            fade.duration = 0.18
            fade.timingFunction = Motion.glide
            header.layer?.add(fade, forKey: "fade")
        }
        headerIcon.image = Look.tile(pane.symbol, pane.tint, size: 38)
        headerTitle.stringValue = pane.title
        headerSubtitle.stringValue = pane.subtitle

        // Swap the content.
        for v in pageBody.subviews + fillHost.subviews { v.removeFromSuperview() }
        let v = pane.view
        v.translatesAutoresizingMaskIntoConstraints = false
        if pane.fills {
            fillHost.addSubview(v)
            NSLayoutConstraint.activate([
                v.topAnchor.constraint(equalTo: fillHost.topAnchor, constant: 4),
                v.bottomAnchor.constraint(equalTo: fillHost.bottomAnchor, constant: -20),
                v.leadingAnchor.constraint(equalTo: guide.leadingAnchor),
                v.trailingAnchor.constraint(equalTo: guide.trailingAnchor),
            ])
        } else {
            pageBody.addSubview(v)
            NSLayoutConstraint.activate([
                v.topAnchor.constraint(equalTo: pageBody.topAnchor, constant: 4),
                v.bottomAnchor.constraint(equalTo: pageBody.bottomAnchor, constant: -36),
                v.leadingAnchor.constraint(equalTo: guide.leadingAnchor),
                v.trailingAnchor.constraint(equalTo: guide.trailingAnchor),
            ])
            scroll.contentView.scroll(to: .zero)
            scroll.reflectScrolledClipView(scroll.contentView)
        }
        scroll.isHidden = pane.fills
        fillHost.isHidden = !pane.fills
        headerLine.alphaValue = 0
        movePill(animated: animated)
        pane.onShow()
        applyQuery(to: pane, animated: false)
        if animated { animateIn(pane) }
        window?.setAccessibilityTitle("Aureo Settings – \(pane.title)")
    }

    private func animateIn(_ pane: Pane) {
        guard window?.isVisible == true else { return }
        let parts = pane.fills ? pane.view.subviews : pane.sections
        for (i, part) in parts.enumerated() {
            part.wantsLayer = true
            part.layer?.riseIn(delay: Double(i) * 0.04, rise: 6, duration: 0.34)
        }
        headerTitle.layer?.riseIn(delay: 0, rise: 3, duration: 0.3)
    }

    private func movePill(animated: Bool) {
        window?.contentView?.layoutSubtreeIfNeeded()
        guard let item = items.first(where: { $0.index == current }), !item.isHidden else {
            Motion.layer(animated ? 0.14 : 0, Motion.leave) { pillHost.pill.opacity = 0 }
            return
        }
        let frame = pillHost.convert(item.bounds, from: item)
        let appearing = pillHost.pill.opacity == 0
        Motion.layer(animated && !appearing ? (Motion.reduced ? 0.12 : 0.3) : 0, Motion.settle) {
            pillHost.pill.frame = frame
        }
        Motion.layer(animated ? 0.16 : 0, Motion.glide) { pillHost.pill.opacity = 1 }
    }

    /// Arrow keys in the sidebar: the next visible page.
    private func step(_ by: Int) {
        let visible = items.filter { !$0.isHidden }.map(\.index)
        guard !visible.isEmpty else { return }
        let at = visible.firstIndex(of: current) ?? -1
        let next = max(0, min(visible.count - 1, at + by))
        select(visible[next], animated: true)
    }

    @objc private func scrolled() {
        let show = scroll.contentView.bounds.origin.y > 2
        guard (headerLine.alphaValue > 0.5) != show else { return }
        Motion.run(0.18, Motion.glide) { headerLine.animator().alphaValue = show ? 1 : 0 }
    }

    // MARK: Search

    private static func fold(_ s: String) -> String {
        s.folding(options: [.caseInsensitive, .diacriticInsensitive], locale: nil)
    }

    private func matches(_ text: String, _ words: [String]) -> Bool {
        let t = Self.fold(text)
        return words.allSatisfy { t.contains($0) }
    }

    private var queryWords: [String] {
        Self.fold(query).split(whereSeparator: \.isWhitespace).map(String.init)
    }

    /// Whether a page has anything matching the search: its name, one of its rows, or what it lists.
    private func paneMatches(_ pane: Pane) -> Bool {
        let words = queryWords
        if words.isEmpty { return true }
        if matches([pane.title, pane.subtitle, pane.keywords].joined(separator: " "), words) { return true }
        if pane.rows.contains(where: { matches($0.searchText, words) }) { return true }
        return pane.words().contains { matches($0, words) }
    }

    private func searchChanged() {
        query = finder.stringValue.trimmingCharacters(in: .whitespaces)
        let matched = Set(panes.indices.filter { paneMatches(panes[$0]) })
        Motion.run(Motion.reduced ? 0 : 0.22, Motion.glide) {
            for item in items { item.animator().isHidden = !matched.contains(item.index) }
            list.layoutSubtreeIfNeeded()
        }
        noResults.fade(in: matched.isEmpty)
        if !matched.isEmpty, !matched.contains(current), let first = matched.min() {
            select(first, animated: true)
        } else if current >= 0 {
            applyQuery(to: panes[current], animated: true)
            movePill(animated: true)
        }
    }

    /// Marks the rows of a page that match the search and scrolls the first one into view.
    private func applyQuery(to pane: Pane, animated: Bool) {
        let words = queryWords
        var first: RowView?
        for row in pane.rows {
            let on = !words.isEmpty && !row.isHidden && matches(row.searchText, words)
            row.setMatched(on, animated: animated)
            if on, first == nil { first = row }
        }
        if pane.id == "Shortcuts", search.stringValue != query {
            search.stringValue = query
            reloadShortcuts()
        }
        guard let first, !pane.fills else { return }
        pageBody.layoutSubtreeIfNeeded()
        let r = pageBody.convert(first.bounds, from: first).insetBy(dx: 0, dy: -24)
        let visible = scroll.contentView.bounds
        guard r.minY < visible.minY || r.maxY > visible.maxY else { return }
        let y = max(0, min(r.minY, pageBody.bounds.height - visible.height))
        Motion.run(animated ? 0.3 : 0, Motion.settle) {
            scroll.contentView.animator().setBoundsOrigin(NSPoint(x: 0, y: y))
        }
        scroll.reflectScrolledClipView(scroll.contentView)
    }

    // MARK: Small builders

    private func mutate(blocking: Bool = false, _ change: (inout Settings) -> Void) {
        change(&Settings.current)
        Settings.current.save()
        AppDelegate.shared.settingsChanged(blocking: blocking)
    }

    private func hold(_ run: @escaping () -> Void) -> Trampoline {
        let t = Trampoline(run)
        trampolines.append(t)
        return t
    }

    private func makePane(_ id: String, _ title: String, _ subtitle: String, symbol: String, tint: NSColor,
                          keywords: String = "", _ build: () -> [NSView]) -> Pane {
        let pane = Pane(id: id, title: title, subtitle: subtitle, symbol: symbol, tint: tint, keywords: keywords)
        collecting = []
        pane.sections = build()
        pane.rows = collecting ?? []
        collecting = nil
        pane.sections.forEach { $0.wantsLayer = true }
        pane.view = Column(pane.sections.enumerated().map { Column.Item(view: $0.element, gap: $0.offset == 0 ? 0 : 26) })
        return pane
    }

    @discardableResult
    private func row(_ title: String, _ detail: String? = nil, _ control: NSView? = nil, layout: RowView.Layout = .inline,
                     extras: [NSView] = [], icon: NSImage? = nil, iconSize: CGFloat = 32, badge: String? = nil,
                     keywords: String = "") -> RowView {
        let r = RowView(title: title, badge: badge, detail: detail, control: control, layout: layout, extras: extras,
                        icon: icon, iconSize: iconSize, keywords: keywords)
        collecting?.append(r)
        return r
    }

    private func toggle(_ title: String, _ detail: String? = nil, _ value: Bool, layout: RowView.Layout = .inline,
                        extras: [NSView] = [], keywords: String = "", _ set: @escaping (Bool) -> Void) -> RowView {
        let s = NSSwitch()
        s.controlSize = .small
        s.state = value ? .on : .off
        let t = hold { [weak s] in set(s?.state == .on) }
        s.target = t
        s.action = #selector(Trampoline.fire)
        return row(title, detail, s, layout: layout, extras: extras, keywords: keywords)
    }

    private func choice(_ title: String, _ detail: String? = nil, _ titles: [String], selected: Int, keywords: String = "",
                        _ set: @escaping (Int) -> Void) -> RowView {
        let p = NSPopUpButton()
        p.addItems(withTitles: titles)
        p.selectItem(at: max(0, min(selected, titles.count - 1)))
        let t = hold { [weak p] in set(p?.indexOfSelectedItem ?? 0) }
        p.target = t
        p.action = #selector(Trampoline.fire)
        return row(title, detail, p, keywords: keywords + " " + titles.joined(separator: " "))
    }

    private func button(_ title: String, small: Bool = false, _ run: @escaping () -> Void) -> NSButton {
        let t = hold(run)
        let b = NSButton(title: title, target: t, action: #selector(Trampoline.fire))
        if small {
            b.controlSize = .small
            b.font = .systemFont(ofSize: NSFont.smallSystemFontSize)
        }
        return b
    }

    private func action(_ title: String, _ detail: String? = nil, button label: String, keywords: String = "",
                        _ run: @escaping () -> Void) -> RowView {
        row(title, detail, button(label, run), keywords: keywords)
    }

    /// Controls side by side, keeping their own widths (so the group hugs the row's trailing edge).
    private func buttons(_ views: [NSView]) -> NSStackView {
        for v in views { v.setContentHuggingPriority(.init(770), for: .horizontal) }
        let s = NSStackView(views: views)
        s.spacing = 8
        s.setHuggingPriority(.init(770), for: .horizontal)
        return s
    }

    /// A text field that saves when editing ends.
    private func field(_ value: String, placeholder: String = "", width: CGFloat? = nil,
                       _ commit: @escaping (String) -> Void) -> NSTextField {
        let f = NSTextField(string: value)
        f.placeholderString = placeholder
        f.delegate = self
        f.bezelStyle = .roundedBezel
        f.lineBreakMode = .byTruncatingTail
        if let width { f.widthAnchor.constraint(equalToConstant: width).isActive = true }
        fieldCommits[ObjectIdentifier(f)] = commit
        return f
    }

    /// A list of sites as tokens; a comma, space or Return finishes one. Saves when editing ends.
    private func sites(_ value: [String], placeholder: String, _ commit: @escaping ([String]) -> Void) -> NSTokenField {
        let f = SitesField()
        f.objectValue = value
        f.placeholderString = placeholder
        f.tokenizingCharacterSet = CharacterSet(charactersIn: ", \n")
        f.font = .systemFont(ofSize: 12)
        f.delegate = self
        f.cell?.wraps = true
        f.cell?.isScrollable = false
        fieldCommits[ObjectIdentifier(f)] = { [weak f] _ in
            let words = (f?.objectValue as? [Any])?.map { "\($0)" } ?? []
            let names = Self.siteNames(words.joined(separator: ","))
            if names != words { f?.objectValue = names }
            commit(names)
        }
        return f
    }

    private func slider(_ value: Double, _ min: Double, _ max: Double, unit: String, digits: Int = 0,
                        _ set: @escaping (Double) -> Void) -> NSView {
        let s = NSSlider(value: value, minValue: min, maxValue: max, target: nil, action: nil)
        s.controlSize = .small
        s.widthAnchor.constraint(equalToConstant: 168).isActive = true
        let label = NSTextField(labelWithString: "")
        label.font = .monospacedDigitSystemFont(ofSize: 12, weight: .regular)
        label.textColor = .secondaryLabelColor
        label.alignment = .right
        label.widthAnchor.constraint(equalToConstant: 50).isActive = true
        let show = { (v: Double) in label.stringValue = String(format: "%.\(digits)f", v) + unit }
        show(value)
        let t = hold { [weak s] in
            let v = s?.doubleValue ?? value
            show(v)
            set(v)
        }
        s.target = t
        s.action = #selector(Trampoline.fire)
        let row = NSStackView(views: [s, label])
        row.spacing = 10
        return row
    }

    private func note(_ text: String) -> NSTextField {
        let l = NSTextField(wrappingLabelWithString: text)
        l.font = .systemFont(ofSize: 11)
        l.textColor = .secondaryLabelColor
        l.isSelectable = false
        l.preferredMaxLayoutWidth = 520
        return l
    }

    /// A titled group: heading, the card, and an optional note under it.
    private func section(_ title: String?, _ rows: [NSView], footer: String? = nil) -> NSView {
        section(title, card: Card(rows), footer: footer)
    }

    private func section(_ title: String?, card: Card, footer: String? = nil) -> NSView {
        var parts: [Column.Item] = []
        if let title {
            let h = NSTextField(labelWithString: title)
            h.font = .systemFont(ofSize: 13, weight: .semibold)
            h.textColor = .labelColor
            parts.append(Column.Item(view: h, inset: 4))
        }
        parts.append(Column.Item(view: card, gap: 8))
        if let footer { parts.append(Column.Item(view: note(footer), gap: 7, inset: 4)) }
        return Column(parts)
    }

    /// Shows or hides a row that depends on another choice; the card grows or shrinks smoothly around it.
    private func reveal(_ row: RowView?, _ shown: Bool, animated: Bool = true) {
        guard let row, row.isHidden == shown else { return }
        let card = row.superview?.superview as? Card
        if shown { row.alphaValue = 0 }
        Motion.run(animated && !Motion.reduced ? 0.26 : 0, Motion.settle, {
            row.animator().isHidden = !shown
            row.animator().alphaValue = shown ? 1 : 0
            card?.refreshLines()
            window?.contentView?.layoutSubtreeIfNeeded()
        }, done: { if !shown { row.alphaValue = 1 } })
    }

    // MARK: General

    private func generalPane() -> Pane {
        makePane("General", "General", "Your default browser, search engine and where links open",
                 symbol: "gearshape.fill", tint: .systemGray, keywords: "default browser") {
            let s = Settings.current
            let engines = Self.searchEngines
            let currentEngine = engines.firstIndex { $0.1 == s.searchEngineURL } ?? engines.count

            defaultSeal.image = NSImage(systemSymbolName: "checkmark.seal.fill", accessibilityDescription: "Default browser")?
                .withSymbolConfiguration(.init(pointSize: 18, weight: .regular))
            defaultSeal.contentTintColor = .systemGreen
            defaultSeal.isHidden = true
            let make = button("Make Default") { [weak self] in self?.makeDefaultBrowser() }
            makeDefaultButton = make
            let defaultRow = row("Default browser", "", buttons([defaultSeal, make]), icon: NSApp.applicationIconImage,
                                 iconSize: 40, keywords: "handler links open")
            defaultBrowserStatus = defaultRow.detailLabel ?? defaultBrowserStatus

            let custom = field(currentEngine == engines.count ? s.searchEngineURL : "",
                               placeholder: "https://example.com/search?q=%s") { [weak self] text in
                guard text.contains("%s"), URL(string: text.replacingOccurrences(of: "%s", with: "x")) != nil else { return }
                self?.mutate { $0.searchEngineURL = text; $0.searchEngineName = URL(string: text)?.host ?? "the web" }
            }
            let customRow = row("Custom search address", "Use %s where the search words go. Bangs like !w work with any engine.",
                                custom, layout: .stacked)
            customRow.isHidden = currentEngine != engines.count
            let engineRow = choice("Search engine", "Used for anything you type that isn’t an address.",
                                   engines.map { $0.0 } + ["Custom…"], selected: currentEngine) { [weak self, weak customRow, weak custom] i in
                self?.reveal(customRow, i == engines.count)
                if i < engines.count {
                    self?.mutate { $0.searchEngineName = engines[i].0; $0.searchEngineURL = engines[i].1 }
                } else {
                    custom?.window?.makeFirstResponder(custom)
                }
            }

            return [
                section(nil, [
                    defaultRow,
                    action("Import from another browser",
                           "Arc spaces, pinned tabs and favorites; bookmarks and history from Chrome, Helium, Safari, Firefox, Zen and others.",
                           button: "Import…", keywords: "arc chrome safari firefox bookmarks") {
                        Commands.shared.run("import.browser")
                    },
                ]),
                section("Search", [
                    engineRow,
                    customRow,
                    toggle("Search suggestions",
                           "Suggests searches as you type. Off by default, because it sends what you type to your search engine before you press Return.",
                           s.searchSuggestions) { [weak self] on in self?.mutate { $0.searchSuggestions = on } },
                ]),
                section("Links", [
                    toggle("Open links from other apps in a mini window",
                           "A small window you can turn into a tab with one click, so the link doesn’t land in your sidebar.",
                           s.externalLinksOpenInMiniWindow) { [weak self] on in
                        self?.mutate { $0.externalLinksOpenInMiniWindow = on }
                    },
                    row("Backup browser", "Where “Open Page in …” sends the current page, for the rare site that needs Chromium.",
                        field(s.fallbackBrowser, placeholder: "Helium", width: 150) { [weak self] text in
                            self?.mutate { $0.fallbackBrowser = text.trimmingCharacters(in: .whitespaces) }
                        }),
                ]),
            ]
        }
    }

    // MARK: Privacy

    private func privacyPane() -> Pane {
        makePane("Privacy", "Privacy & Security", "Secure connections, tracking codes and what sites keep",
                 symbol: "hand.raised.fill", tint: .systemBlue, keywords: "security tracking") {
            let s = Settings.current
            return [
                section("Protection", [
                    toggle("Remove tracking codes from links",
                           "Strips utm_…, fbclid, gclid and similar tags from the addresses you open.",
                           s.stripTrackingParameters, keywords: "url cleaner parameters") { [weak self] on in
                        self?.mutate { $0.stripTrackingParameters = on }
                    },
                    toggle("HTTPS-first",
                           "Opens plain http:// sites with encryption when they support it, and warns you before showing one that doesn’t.",
                           s.httpsFirst, keywords: "secure connection encryption ssl tls") { [weak self] on in
                        self?.mutate { $0.httpsFirst = on }
                    },
                ], footer: "Aureo never sends analytics, crash reports or usage data."),
                section("Exceptions", [
                    row("Pop-ups allowed on",
                        "Pages on these sites may open new tabs a moment after your click (for example after loading). Elsewhere Aureo blocks those and offers to open them.",
                        sites(s.popupAllowedSites, placeholder: "example.com") { [weak self] list in
                            self?.mutate { $0.popupAllowedSites = list }
                        }, layout: .stacked, keywords: "popup windows"),
                ]),
                section("Browsing Data", [
                    action("Clear browsing data", "History, cookies and cache, by time range.", button: "Clear…",
                           keywords: "delete history cookies cache") { Commands.shared.run("data.clearRecent") },
                    action("Website data", "See what each site has stored on this Mac, and remove it.", button: "Manage…",
                           keywords: "cookies storage") { Commands.shared.run("data.manage") },
                ]),
            ]
        }
    }

    // MARK: Ad blocking

    /// One page for both blockers: Aureo's own lists (Blocker.swift) and uBlock Origin Lite (BlockerLink.swift).
    private func blockingPane() -> Pane {
        makePane("Blocking", "Ad Blocking", "Ads, trackers and other clutter, on every site and on YouTube",
                 symbol: "shield.lefthalf.filled", tint: .systemGreen, keywords: "shields adblock ublock") {
            let s = Settings.current
            let block = toggle("Block ads and trackers", Blocker.shared.statusText, s.blockAds, layout: .top,
                               extras: [button("Update Lists Now", small: true) { Blocker.shared.update() }],
                               keywords: "adblock content blocker ublock easylist easyprivacy video") { [weak self] on in
                self?.mutate(blocking: true) { $0.blockAds = on }
                BlockerLink.shared.setLevel(on ? BlockerLink.shared.strength : 0)
            }
            blockerStatus = block.detailLabel ?? blockerStatus
            let strength = choice("Strength", "Aggressive also hides the empty boxes ads leave behind. It can break a site; switch blocking off there if so.",
                                  ["Standard", "Aggressive"], selected: 0, keywords: "filtering mode complete") { i in
                BlockerLink.shared.setLevel(i == 0 ? BlockerLink.standard : BlockerLink.aggressive)
            }
            let cookies = toggle("Hide cookie notices", "It can occasionally break a site; add that site under Exceptions if so.",
                                 s.blockCookieNotices, keywords: "consent banner gdpr") { [weak self] on in
                self?.mutate(blocking: true) { $0.blockCookieNotices = on }
                BlockerLink.shared.setLists([BlockerLink.cookieList], on: on)
            }
            func extra(_ title: String, _ detail: String, _ ids: [String], keywords: String) -> RowView {
                let r = toggle(title, detail, false, keywords: keywords) { on in BlockerLink.shared.setLists(ids, on: on) }
                blockerLists.append((r, ids))
                return r
            }
            blockerLists = []
            let overlays = extra("Hide newsletter and sign-up pop-overs", "The boxes that cover a page to ask for your email.",
                                 [BlockerLink.overlayList], keywords: "overlay annoyances email")
            let widgets = extra("Hide chat bubbles and share buttons", "Floating chat windows, and buttons for social networks.",
                                BlockerLink.widgetLists, keywords: "social widgets facebook annoyances")
            let prompts = extra("Hide “turn on notifications” prompts", "The boxes some sites draw over the page to ask.",
                                [BlockerLink.promptList], keywords: "push annoyances")
            blockerSwitch = block
            blockerStrength = strength
            blockerCookies = cookies
            let exceptions = sites(s.blockingDisabledSites, placeholder: "example.com") { [weak self] list in
                self?.mutate(blocking: true) { $0.blockingDisabledSites = list }
                BlockerLink.shared.sitesEdited()
            }
            blockerSites = exceptions
            return [
                section("Everywhere", [block, strength, cookies, overlays, widgets, prompts]),
                section("YouTube", [
                    toggle("Keep playing in the background",
                           "Videos in other tabs don’t stop to ask “Continue watching?”. One you paused stays paused.",
                           s.youtubeKeepPlaying, keywords: "youtube music audio pause") { [weak self] on in
                        self?.mutate { $0.youtubeKeepPlaying = on }
                    },
                    toggle("Hide Shorts", "On the home page, in search, subscriptions and the menu.",
                           s.youtubeHideShorts, keywords: "youtube reels") { [weak self] on in
                        self?.mutate(blocking: true) { $0.youtubeHideShorts = on }
                    },
                    toggle("Hide suggested videos", "Beside a video, and the tiles over its last seconds.",
                           s.youtubeHideSuggested, keywords: "youtube recommendations related end screen") { [weak self] on in
                        self?.mutate(blocking: true) { $0.youtubeHideSuggested = on }
                    },
                ], footer: "Ads in videos are blocked by “Block ads and trackers”, in private windows too. Reload open YouTube tabs after a change."),
                section("Exceptions", [
                    row("Blocking is off on", "Pages on these sites aren’t filtered. The site button in the address box adds one too.",
                        exceptions, layout: .stacked, keywords: "allow whitelist"),
                    row("JavaScript is off on", "These sites can’t run their own scripts. Many stop working without them.",
                        sites(s.scriptsBlockedSites, placeholder: "example.com") { [weak self] list in
                            self?.mutate { $0.scriptsBlockedSites = list }
                        }, layout: .stacked, keywords: "noscript scripts block"),
                ]),
                section("More", [
                    action("All filter lists and custom rules", "Regional lists, your own rules and per-site strength, in uBlock Origin Lite.",
                           button: "Open…", keywords: "ublock dashboard language element picker") {
                        if let ubol = Extensions.shared.blocker, ubol.isLoaded { Extensions.shared.openOptions(ubol) }
                        else { SettingsWindowController.shared.show(tabNamed: "Extensions") }
                    },
                ]),
            ]
        }
    }

    /// Puts the blockers' real state in the controls: uBlock Origin Lite's own pop-up and dashboard can change it too.
    private func refreshBlocking() {
        let link = BlockerLink.shared, on = Settings.current.blockAds
        func control<T: NSControl>(_ row: RowView?, _ type: T.Type) -> T? { row?.control as? T }
        control(blockerSwitch, NSSwitch.self)?.state = on ? .on : .off
        control(blockerCookies, NSSwitch.self)?.state = Settings.current.blockCookieNotices ? .on : .off
        control(blockerCookies, NSSwitch.self)?.isEnabled = on
        let ready = on && link.isAvailable && link.level != nil
        control(blockerStrength, NSPopUpButton.self)?.isEnabled = ready
        // A choice still on its way stays as the person left it.
        if !link.isChanging { control(blockerStrength, NSPopUpButton.self)?.selectItem(at: link.strength == BlockerLink.aggressive ? 1 : 0) }
        for (row, ids) in blockerLists {
            control(row, NSSwitch.self)?.isEnabled = ready
            if !link.isChanging { control(row, NSSwitch.self)?.state = link.lists.isSuperset(of: ids) ? .on : .off }
        }
        // Not while it is being typed in.
        if let blockerSites, blockerSites.currentEditor() == nil { blockerSites.objectValue = Settings.current.blockingDisabledSites }
    }

    // MARK: Websites

    private static let zoomLevels: [Double] = [0.75, 0.85, 0.9, 1.0, 1.1, 1.15, 1.25, 1.5, 1.75, 2.0]
    private static let fontSizes: [Double] = [0, 9, 10, 11, 12, 14, 16, 18, 20, 24]

    private func websitesPane() -> Pane {
        let pane = makePane("Websites", "Websites", "How pages look, and how links to other sites open",
                            symbol: "globe", tint: .systemTeal, keywords: "page display") {
            let s = Settings.current
            let zoomIndex = Self.zoomLevels.indices.min {
                abs(Self.zoomLevels[$0] - s.defaultPageZoom) < abs(Self.zoomLevels[$1] - s.defaultPageZoom)
            } ?? 3
            let fontIndex = Self.fontSizes.firstIndex(of: s.minimumFontSize) ?? 0
            let reset = button("Reset All") { [weak self] in
                ZoomStore.shared.resetAll()
                Engine.shared.applyDisplaySettings()
                self?.refreshZoomCount()
            }
            zoomResetButton = reset
            let resetRow = row("Sites with their own zoom", "", reset, keywords: "zoom reset")
            zoomRow = resetRow

            let previewMode = s.peekLinksFromAllTabs ? 0 : (s.peekLinksFromPinnedTabs ? 1 : 2)
            let excluded = row("No previews from",
                               "Links on these sites open normally. A bare name like “google” covers every country version. Your search engine is always included.",
                               sites(s.peekExcludedSites, placeholder: "google") { [weak self] list in
                                   self?.mutate { $0.peekExcludedSites = list }
                               }, layout: .stacked, keywords: "peek exclude")
            excluded.isHidden = previewMode == 2
            return [
                section("Page Display", [
                    choice("Default page zoom", "Sites you zoom with ⌘+ or ⌘− keep their own level; ⌘0 returns to this one.",
                           Self.zoomLevels.map { "\(Int(($0 * 100).rounded()))%" }, selected: zoomIndex,
                           keywords: "scale size bigger smaller") { [weak self] i in
                        self?.mutate { $0.defaultPageZoom = Self.zoomLevels[i] }
                        Engine.shared.applyDisplaySettings()
                    },
                    choice("Minimum font size", "Text on pages is never drawn smaller than this.",
                           Self.fontSizes.map { $0 == 0 ? "None" : "\(Int($0)) pt" }, selected: fontIndex,
                           keywords: "text accessibility small readable") { [weak self] i in
                        self?.mutate { $0.minimumFontSize = Self.fontSizes[i] }
                        Engine.shared.applyDisplaySettings()
                    },
                    resetRow,
                ]),
                section("Link Previews", [
                    choice("Preview links to other sites",
                           "A link that leaves the current site opens as a preview over the page. Shift-click always previews.",
                           ["From every tab", "From pinned tabs and favorites", "Never"], selected: previewMode,
                           keywords: "peek") { [weak self, weak excluded] i in
                        self?.mutate { $0.peekLinksFromAllTabs = i == 0; $0.peekLinksFromPinnedTabs = i <= 1 }
                        self?.reveal(excluded, i != 2)
                    },
                    excluded,
                ]),
            ]
        }
        pane.onShow = { [weak self] in self?.refreshZoomCount() }
        return pane
    }

    private func refreshZoomCount() {
        let n = ZoomStore.shared.siteCount
        zoomRow?.detailLabel?.stringValue = n == 0 ? "Every site uses the default zoom."
            : "\(n) site\(n == 1 ? " keeps its" : "s keep their") own zoom level."
        zoomResetButton?.isEnabled = n > 0
    }

    // MARK: Tabs

    private func tabsPane() -> Pane {
        makePane("Tabs", "Tabs", "Switching between tabs, and putting idle ones away",
                 symbol: "square.on.square", tint: .systemOrange, keywords: "control tab") {
            let s = Settings.current
            let hours: [Double] = [0, 12, 24, 168, 720]
            let minutes: [Double] = [0, 30, 60, 120, 360]
            return [
                section("Switching", [
                    toggle("Switch tabs in most recently used order",
                           "Control-Tab returns to your last tab. Hold Control and press Tab to go further back; add Shift to go the other way. Turn off to follow sidebar order.",
                           s.controlTabUsesRecency, keywords: "control-tab ctrl recent") { [weak self] on in
                        self?.mutate { $0.controlTabUsesRecency = on }
                    },
                ]),
                section("Tidying Up", [
                    choice("Archive unpinned tabs",
                           "Unpinned tabs you haven’t touched are put away; find them under Tabs ▸ Archived Tabs. Pinned tabs and favorites are never archived.",
                           ["Never", "After 12 hours", "After 24 hours", "After 7 days", "After 30 days"],
                           selected: hours.firstIndex(of: s.archiveAfterHours) ?? 2, keywords: "close old") { [weak self] i in
                        self?.mutate { $0.archiveAfterHours = hours[i] }
                    },
                    choice("Sleep unused tabs",
                           "A sleeping tab stays in the sidebar, uses no memory and wakes where you left it. Tabs playing sound or in a call are left alone. When your Mac runs low on memory, idle tabs sleep sooner unless you choose Never.",
                           ["Never", "After 30 minutes", "After 1 hour", "After 2 hours", "After 6 hours"],
                           selected: minutes.firstIndex(of: s.sleepTabsAfterMinutes) ?? 3, keywords: "unload memory suspend") { [weak self] i in
                        self?.mutate { $0.sleepTabsAfterMinutes = minutes[i] }
                    },
                ]),
            ]
        }
    }

    // MARK: Sidebar

    private func sidebarPane() -> Pane {
        makePane("Sidebar", "Sidebar", "How the hidden sidebar slides in from the edge",
                 symbol: "sidebar.left", tint: .systemPurple, keywords: "hover reveal hide") {
            let s = Settings.current
            return [
                section("Hover to Reveal", [
                    row("Reveal strip", "How close to the window’s left edge the pointer must come.",
                        slider(s.sidebarHoverEdgeWidth, 2, 40, unit: " pt") { [weak self] v in
                            self?.mutate { $0.sidebarHoverEdgeWidth = v.rounded() }
                        }, keywords: "edge width"),
                    row("Overshoot reach", "Flicking past the edge still reveals the sidebar within this distance outside the window. 0 turns it off.",
                        slider(s.sidebarOvershootReach, 0, 200, unit: " pt") { [weak self] v in
                            self?.mutate { $0.sidebarOvershootReach = v.rounded() }
                        }),
                    row("Hide delay", "How long the sidebar waits after the pointer leaves.",
                        slider(s.sidebarHideDelay, 0, 1, unit: " s", digits: 2) { [weak self] v in
                            self?.mutate { $0.sidebarHideDelay = (v * 100).rounded() / 100 }
                        }),
                    row("Slide speed", "How long the slide in and out takes.",
                        slider(s.sidebarAnimationDuration, 0.05, 0.5, unit: " s", digits: 2) { [weak self] v in
                            self?.mutate { $0.sidebarAnimationDuration = (v * 100).rounded() / 100 }
                        }, keywords: "animation duration"),
                    toggle("Reveal while Aureo is in the background",
                           "Hovering the edge shows the sidebar even when another app is in front.",
                           s.sidebarHoverWhenInactive, keywords: "inactive") { [weak self] on in
                        self?.mutate { $0.sidebarHoverWhenInactive = on }
                    },
                ], footer: "These apply while the sidebar is hidden."),
            ]
        }
    }

    // MARK: Memory & Storage

    private func storagePane() -> Pane {
        let pane = makePane("Memory & Storage", "Memory & Storage", "What Aureo is using, and keeping it tidy",
                            symbol: "memorychip.fill", tint: NSColor(srgbRed: 0.86, green: 0.6, blue: 0.1, alpha: 1),
                            keywords: "ram disk space") {
            let s = Settings.current
            for l in [historyUsage, cacheUsage, siteUsage] {
                l.font = .monospacedDigitSystemFont(ofSize: 12, weight: .regular)
                l.textColor = .secondaryLabelColor
            }
            let free = button("Free Up Memory") { [weak self] in
                self?.memoryStatus.stringValue = "Putting tabs to sleep…"
                Cleanup.freeMemory { slept, freed in
                    AppDelegate.shared.main.showToast(Cleanup.freedMessage(slept: slept, freed: freed))
                    self?.refreshStorage()
                }
            }
            let memRow = row("Memory", "", free, layout: .top, extras: [memoryBar], keywords: "free sleep tabs")
            memoryStatus = memRow.detailLabel ?? memoryStatus
            memoryStatus.font = .monospacedDigitSystemFont(ofSize: 11.5, weight: .regular)

            let days: [Double] = [0, 1, 7, 14, 30, 365]
            return [
                section("Memory", [memRow],
                        footer: "Free Up Memory puts every tab you can’t see to sleep and empties WebKit’s memory caches. Tabs playing sound or in a call are left alone; each wakes where you left it."),
                section("Storage", [
                    row("History", nil, buttons([historyUsage, button("Show", small: true) {
                        SettingsWindowController.shared.window?.close()
                        Commands.shared.run("history.show")
                    }])),
                    row("Cache", nil, buttons([cacheUsage, button("Empty", small: true) { [weak self] in
                        self?.cacheUsage.stringValue = "Emptying…"
                        Commands.shared.run("cache.empty")
                        DispatchQueue.main.asyncAfter(deadline: .now() + 1.5) { self?.refreshStorage() }
                    }])),
                    row("Cookies and site data", nil, buttons([siteUsage, button("Manage…", small: true) {
                        Commands.shared.run("data.manage")
                    }])),
                    action("Clear browsing data", "History, cookies and cache, by time range.", button: "Clear…") {
                        Commands.shared.run("data.clearRecent")
                    },
                ]),
                section("Automatic Clean-up", [
                    choice("Remove history", "Pages you haven’t visited for this long are dropped from history.",
                           ["Never", "After one day", "After one week", "After two weeks", "After one month", "After one year"],
                           selected: days.firstIndex(of: s.removeHistoryAfterDays) ?? 0) { [weak self] i in
                        self?.mutate { $0.removeHistoryAfterDays = days[i] }
                        Cleanup.applyAutomaticRules()
                        self?.refreshStorage()
                    },
                    toggle("Empty the cache when Aureo quits",
                           "Frees disk space each time; pages load a little slower the first time after. Cookies and logins are kept.",
                           s.emptyCacheOnQuit) { [weak self] on in self?.mutate { $0.emptyCacheOnQuit = on } },
                ]),
            ]
        }
        pane.onShow = { [weak self] in self?.refreshStorage() }
        return pane
    }

    /// Fills in the live numbers on Memory & Storage.
    func refreshStorage() {
        let (awake, asleep) = Store.normal.tabCounts
        var mem = "\(awake) tab\(awake == 1 ? "" : "s") awake · \(asleep) asleep"
        if let m = Cleanup.memoryInUse() {
            mem += "\nThis Mac: \(Cleanup.memory(m.used)) of \(Cleanup.memory(m.total)) in use"
            memoryBar.set(m.total > 0 ? CGFloat(Double(m.used) / Double(m.total)) : 0, animated: window?.isVisible == true)
        }
        memoryStatus.stringValue = mem
        Cleanup.measure { [weak self] u in
            guard let self else { return }
            self.historyUsage.stringValue = "\(u.historyPages.formatted()) page\(u.historyPages == 1 ? "" : "s") · \(Cleanup.bytes(u.historyBytes))"
            self.cacheUsage.stringValue = Cleanup.bytes(u.cacheBytes + u.iconBytes)
            self.siteUsage.stringValue = "\(u.sites) site\(u.sites == 1 ? "" : "s") · \(Cleanup.bytes(u.siteDataBytes))"
        }
    }

    /// Test hook: the Memory & Storage numbers as text.
    var debugStorage: String {
        [memoryStatus, historyUsage, cacheUsage, siteUsage].map(\.stringValue).joined(separator: " | ")
    }

    // MARK: Extensions

    private func extensionsPane() -> Pane {
        let pane = makePane("Extensions", "Extensions", "Add-ons that run on the pages you visit",
                            symbol: "puzzlepiece.extension.fill", tint: .systemPink, keywords: "addons plugins ublock") {
            [
                section(nil, [
                    row("Add an extension", "Paste a Chrome Web Store link, or choose an unpacked folder or a .zip.",
                        buttons([button("Chrome Web Store…") { [weak self] in self?.addFromChromeStore() },
                                 button("Choose…") { [weak self] in self?.addExtension() }]),
                        layout: .stacked, keywords: "install chrome web store"),
                ]),
                section("Installed", card: extensionCard,
                        footer: "Safari extensions already on this Mac are listed switched off until you turn them on. Many Chrome extensions work; ones that lean on Chrome-only features may not. Extensions never run in private windows."),
                section("Maintenance", [
                    action("Updates", "Web Store extensions and uBlock Origin Lite update themselves; an update is used the next time Aureo opens.",
                           button: "Check Now") { Commands.shared.run("extensions.update") },
                    action("Extensions folder", "Where added extensions are kept.", button: "Show in Finder") {
                        NSWorkspace.shared.open(Extensions.shared.folder)
                    },
                ]),
            ]
        }
        pane.words = { Extensions.shared.entries.map(\.name) }
        reloadExtensions()
        return pane
    }

    @objc private func reloadExtensions() {
        let ext = Extensions.shared
        var rows: [NSView] = []
        let puzzle = Look.tile("puzzlepiece.extension.fill", .systemGray, size: 28)
        for entry in ext.entries {
            var detail = entry.sourceText
            if entry.isLoading { detail += " · starting…" } else if entry.isLoaded { detail += " · on" }
            if !entry.summary.isEmpty, entry.isLoaded { detail += "\n" + entry.summary }
            if ext.hasPendingUpdate(entry) { detail += "\nAn update is ready and will be used the next time Aureo opens." }
            // Its keyboard shortcuts, so they can be discovered (and clashes with Aureo's own noticed).
            let shortcuts = ext.commands(for: entry).compactMap { c in Extensions.shortcutText(for: c).map { "\(c.title) \($0)" } }
            if !shortcuts.isEmpty { detail += "\nShortcuts: " + shortcuts.joined(separator: " · ") }

            var extras: [NSView] = []
            if let error = entry.error {
                let problem = note(error)
                problem.textColor = .systemRed
                extras.append(problem)
            }
            // Anything the extension itself has tripped over, so a misbehaving one can be diagnosed.
            let problems = (entry.context?.errors ?? []).map { $0.localizedDescription }
            if !problems.isEmpty {
                let shown = note("Problems it reported:\n" + problems.suffix(3).joined(separator: "\n"))
                shown.textColor = .systemOrange
                shown.maximumNumberOfLines = 6
                extras.append(shown)
            }
            var actions: [NSView] = []
            if !problems.isEmpty {
                actions.append(button("Copy Problems", small: true) {
                    NSPasteboard.general.clearContents()
                    NSPasteboard.general.setString("\(entry.name) \(entry.version)\n" + problems.joined(separator: "\n"), forType: .string)
                })
            }
            if entry.context?.optionsPageURL != nil {
                actions.append(button("Settings", small: true) { Extensions.shared.openOptions(entry) })
            }
            if case .folder = entry.source {
                actions.append(button("Remove", small: true) { Extensions.shared.remove(entry) })
            }
            if !actions.isEmpty { extras.append(buttons(actions)) }

            let s = NSSwitch()
            s.controlSize = .small
            s.state = ext.isEnabled(entry) ? .on : .off
            let t = hold { [weak self, weak s] in self?.toggleExtension(entry, s?.state == .on) }
            s.target = t
            s.action = #selector(Trampoline.fire)
            rows.append(RowView(title: entry.name, badge: entry.version.isEmpty ? nil : entry.version, detail: detail,
                                control: s, layout: .top, extras: extras, icon: entry.icon ?? puzzle, iconSize: 28))
        }
        if ext.entries.isEmpty {
            rows.append(RowView(title: "No extensions found", detail: nil, control: nil))
        }
        extensionCard.set(rows)
    }

    private func toggleExtension(_ entry: ExtensionEntry, _ on: Bool) {
        guard on, !entry.isBundled, let window else {
            Extensions.shared.setEnabled(entry, on)
            return
        }
        let alert = NSAlert()
        alert.messageText = "Turn on \(entry.name)?"
        alert.informativeText = "It will be able to read and change the pages you visit, as its maker designed it to. Only turn on extensions you trust."
        alert.addButton(withTitle: "Turn On")
        alert.addButton(withTitle: "Cancel")
        alert.beginSheetModal(for: window) { [weak self] response in
            if response == .alertFirstButtonReturn {
                Extensions.shared.setEnabled(entry, true)
            } else {
                self?.reloadExtensions()
            }
        }
    }

    private func addFromChromeStore() {
        guard let window else { return }
        let alert = NSAlert()
        alert.messageText = "Add an extension from the Chrome Web Store"
        alert.informativeText = "Paste the address of the extension’s Web Store page."
        let field = NSTextField(frame: NSRect(x: 0, y: 0, width: 380, height: 24))
        field.placeholderString = "https://chromewebstore.google.com/detail/…"
        alert.accessoryView = field
        alert.addButton(withTitle: "Add")
        alert.addButton(withTitle: "Cancel")
        alert.window.initialFirstResponder = field
        alert.beginSheetModal(for: window) { [weak self] response in
            guard response == .alertFirstButtonReturn else { return }
            Extensions.shared.addFromChromeStore(field.stringValue) { result in
                switch result {
                case .success(let entry):
                    self?.toggleExtension(entry, true)
                case .failure(let error):
                    let problem = NSAlert()
                    problem.messageText = "Couldn’t add that extension"
                    problem.informativeText = error.localizedDescription
                    problem.beginSheetModal(for: window)
                }
            }
        }
    }

    private func addExtension() {
        guard let window else { return }
        let panel = NSOpenPanel()
        panel.canChooseDirectories = true
        panel.canChooseFiles = true
        panel.allowsMultipleSelection = false
        panel.message = "Choose an unpacked extension folder (the one containing manifest.json) or a .zip of one."
        panel.beginSheetModal(for: window) { [weak self] response in
            guard response == .OK, let url = panel.url else { return }
            do {
                if let entry = try Extensions.shared.add(from: url) { self?.toggleExtension(entry, true) }
            } catch {
                let alert = NSAlert()
                alert.messageText = "Couldn’t add that extension"
                alert.informativeText = error.localizedDescription
                alert.beginSheetModal(for: window)
            }
        }
    }

    private static func splitList(_ text: String) -> [String] {
        text.split(whereSeparator: { $0 == "," || $0 == " " || $0 == "\n" })
            .map { $0.trimmingCharacters(in: .whitespaces).lowercased() }.filter { !$0.isEmpty }
    }

    /// Sites as typed or pasted, as host names: "https://www.example.com/page" is example.com. Names without a dot
    /// ("google") stay; what can't be a site is dropped.
    private static func siteNames(_ text: String) -> [String] {
        var names: [String] = []
        for word in splitList(text) {
            let address = word.contains("://") ? word : "https://" + word
            guard let host = Site.display(URL(string: address)?.host), !host.isEmpty, !host.contains("*"),
                  !names.contains(host) else { continue }
            names.append(host)
        }
        return names
    }

    // MARK: Updates

    private func updatesPane() -> Pane {
        makePane("Updates", "Updates", "Which Aureo you have, and how it stays current",
                 symbol: "arrow.down.circle.fill", tint: NSColor(srgbRed: 0.16, green: 0.5, blue: 0.36, alpha: 1),
                 keywords: "version software update release") {
            let s = Settings.current
            let info = Updater.shared.current
            let check = button("Check Now") { Updater.shared.checkOrRelaunch() }
            updateButton = check
            let hero = row("Aureo \(info?.version ?? "?")", Updater.shared.statusText, check, icon: NSApp.applicationIconImage,
                           iconSize: 44, badge: "build \(info?.build ?? 0)")
            updateStatus = hero.detailLabel ?? updateStatus
            let autoRow = toggle("Install updates automatically",
                                 "A downloaded update installs quietly the next time you quit Aureo, instead of showing a card at the bottom of the sidebar.",
                                 s.installUpdatesAutomatically) { on in Updater.shared.setInstallAutomatically(on) }
            autoInstallSwitch = autoRow.control as? NSSwitch
            refreshUpdateStatus()
            return [
                section(nil, [hero]),
                section("Automatic Updates", [
                    toggle("Check for updates automatically", "Looks every few hours. Checking by hand works either way.",
                           s.checkForUpdates) { [weak self] on in self?.mutate { $0.checkForUpdates = on } },
                    autoRow,
                ], footer: "Updates come from Aureo’s GitHub releases and are signed; one that fails the check is never installed."),
            ]
        }
    }

    // MARK: Status

    @objc private func refreshUpdateStatus() {
        updateStatus.stringValue = Updater.shared.statusText
        updateButton?.title = Updater.shared.readyManifest != nil ? "Relaunch to Update" : "Check Now"
        updateButton?.isEnabled = !Updater.shared.isBusy
        // The sidebar card has the same switch.
        autoInstallSwitch?.state = Settings.current.installUpdatesAutomatically ? .on : .off
    }

    @objc private func refreshStatus() {
        blockerStatus.stringValue = Blocker.shared.statusText
        refreshBlocking()
        let handler = NSWorkspace.shared.urlForApplication(toOpen: URL(string: "https://example.com")!)
        let isDefault = handler.flatMap { Bundle(url: $0)?.bundleIdentifier } == Bundle.main.bundleIdentifier
        let name = handler?.deletingPathExtension().lastPathComponent ?? "another app"
        defaultBrowserStatus.stringValue = isDefault ? "Aureo is your default browser." : "Links currently open in \(name)."
        defaultSeal.isHidden = !isDefault
        makeDefaultButton?.isHidden = isDefault
    }

    private func makeDefaultBrowser() {
        let app = Bundle.main.bundleURL
        // macOS asks the person to confirm the change itself.
        NSWorkspace.shared.setDefaultApplication(at: app, toOpenURLsWithScheme: "http") { [weak self] _ in
            NSWorkspace.shared.setDefaultApplication(at: app, toOpenURLsWithScheme: "https") { _ in
                DispatchQueue.main.async { self?.refreshStatus() }
            }
        }
    }

    // MARK: Text fields

    func controlTextDidEndEditing(_ obj: Notification) {
        guard let f = obj.object as? NSTextField, let commit = fieldCommits[ObjectIdentifier(f)] else { return }
        commit(f.stringValue)
        if f is NSTokenField {
            f.invalidateIntrinsicContentSize()
            Motion.run(0.22, Motion.glide) { window?.contentView?.layoutSubtreeIfNeeded() }
        }
    }

    func controlTextDidChange(_ obj: Notification) {
        if (obj.object as? NSSearchField) === search { reloadShortcuts() }
        if (obj.object as? NSSearchField) === finder { searchChanged() }
    }

    // MARK: Shortcuts

    private func shortcutsPane() -> Pane {
        let pane = makePane("Shortcuts", "Keyboard Shortcuts", "Every command, and the keys that run it",
                            symbol: "command", tint: .systemIndigo, keywords: "keybindings keys hotkeys") {
            let container = FlippedView()
            search.placeholderString = "Filter commands"
            search.delegate = self
            search.sendsSearchStringImmediately = true

            let nameColumn = NSTableColumn(identifier: NSUserInterfaceItemIdentifier("name"))
            nameColumn.title = "Command"
            nameColumn.resizingMask = .autoresizingMask
            let keyColumn = NSTableColumn(identifier: NSUserInterfaceItemIdentifier("key"))
            keyColumn.title = "Shortcut"
            keyColumn.width = 190
            keyColumn.resizingMask = []
            table.addTableColumn(nameColumn)
            table.addTableColumn(keyColumn)
            table.columnAutoresizingStyle = .firstColumnOnlyAutoresizingStyle
            table.headerView = nil
            table.style = .inset
            table.backgroundColor = .clear
            table.dataSource = self
            table.delegate = self
            table.rowHeight = 30
            table.target = self
            table.doubleAction = #selector(recordSelected)
            table.setAccessibilityLabel("Keyboard shortcuts")
            let tableScroll = NSScrollView()
            tableScroll.documentView = table
            tableScroll.hasVerticalScroller = true
            tableScroll.autohidesScrollers = true
            tableScroll.drawsBackground = false
            let card = Card([])
            card.stack.isHidden = true
            tableScroll.translatesAutoresizingMaskIntoConstraints = false
            card.addSubview(tableScroll)
            NSLayoutConstraint.activate([
                tableScroll.topAnchor.constraint(equalTo: card.topAnchor),
                tableScroll.bottomAnchor.constraint(equalTo: card.bottomAnchor),
                tableScroll.leadingAnchor.constraint(equalTo: card.leadingAnchor),
                tableScroll.trailingAnchor.constraint(equalTo: card.trailingAnchor),
            ])

            recordButton = button("Record Shortcut") { [weak self] in self?.recordSelected() }
            let clear = button("Remove") { [weak self] in self?.clearSelected() }
            let reset = button("Reset All…") { [weak self] in self?.resetAll() }
            let bar = NSStackView(views: [recordButton, clear, NSView(), reset])
            bar.spacing = 8
            shortcutHint.font = .systemFont(ofSize: 11)
            shortcutHint.textColor = .secondaryLabelColor
            shortcutHint.lineBreakMode = .byTruncatingTail
            setIdleHint()

            for v in [search, card, bar, shortcutHint] as [NSView] {
                v.translatesAutoresizingMaskIntoConstraints = false
                v.wantsLayer = true
                container.addSubview(v)
            }
            NSLayoutConstraint.activate([
                search.topAnchor.constraint(equalTo: container.topAnchor),
                search.leadingAnchor.constraint(equalTo: container.leadingAnchor),
                search.trailingAnchor.constraint(equalTo: container.trailingAnchor),
                card.topAnchor.constraint(equalTo: search.bottomAnchor, constant: 12),
                card.leadingAnchor.constraint(equalTo: container.leadingAnchor),
                card.trailingAnchor.constraint(equalTo: container.trailingAnchor),
                bar.topAnchor.constraint(equalTo: card.bottomAnchor, constant: 12),
                bar.leadingAnchor.constraint(equalTo: container.leadingAnchor),
                bar.trailingAnchor.constraint(equalTo: container.trailingAnchor),
                shortcutHint.topAnchor.constraint(equalTo: bar.bottomAnchor, constant: 8),
                shortcutHint.leadingAnchor.constraint(equalTo: container.leadingAnchor, constant: 2),
                shortcutHint.trailingAnchor.constraint(equalTo: container.trailingAnchor),
                shortcutHint.bottomAnchor.constraint(equalTo: container.bottomAnchor),
            ])
            return [container]
        }
        pane.fills = true
        pane.view = pane.sections[0]
        pane.onShow = { [weak self] in self?.reloadShortcuts() }
        pane.words = { Commands.shared.all.map(\.title) }
        return pane
    }

    private func setIdleHint() {
        shortcutHint.stringValue = "Double-click a command to record new keys. Two-step shortcuts (⌘K ⌘T) go in keybindings.json."
    }

    private func reloadShortcuts() {
        let q = search.stringValue.lowercased()
        commands = Commands.shared.all.filter { c in
            q.isEmpty || c.title.lowercased().contains(q) || Keybindings.shared.displayAll(for: c.id).lowercased().contains(q)
        }
        table.reloadData()
    }

    func numberOfRows(in tableView: NSTableView) -> Int { commands.count }

    func tableView(_ tableView: NSTableView, viewFor tableColumn: NSTableColumn?, row: Int) -> NSView? {
        let id = tableColumn?.identifier ?? NSUserInterfaceItemIdentifier("name")
        let command = commands[row]
        if id.rawValue == "key" {
            let cell = (tableView.makeView(withIdentifier: id, owner: self) as? KeysCell) ?? {
                let c = KeysCell(frame: .zero)
                c.identifier = id
                return c
            }()
            cell.show(Keybindings.shared.displayAll(for: command.id), recording: recordingFor == command.id)
            return cell
        }
        let cell = (tableView.makeView(withIdentifier: id, owner: self) as? NSTableCellView) ?? {
            let c = NSTableCellView()
            c.identifier = id
            let t = NSTextField(labelWithString: "")
            t.lineBreakMode = .byTruncatingTail
            t.translatesAutoresizingMaskIntoConstraints = false
            c.addSubview(t)
            c.textField = t
            NSLayoutConstraint.activate([
                t.leadingAnchor.constraint(equalTo: c.leadingAnchor, constant: 4),
                t.trailingAnchor.constraint(equalTo: c.trailingAnchor, constant: -4),
                t.centerYAnchor.constraint(equalTo: c.centerYAnchor),
            ])
            return c
        }()
        cell.textField?.stringValue = command.title
        cell.textField?.textColor = .labelColor
        return cell
    }

    @objc private func recordSelected() {
        if recordingFor != nil { stopRecording(message: nil); setIdleHint(); return }
        let row = table.selectedRow >= 0 ? table.selectedRow : table.clickedRow
        guard row >= 0, row < commands.count else {
            shortcutHint.stringValue = "Select a command first."
            return
        }
        stopRecording(message: nil)
        let command = commands[row]
        recordingFor = command.id
        recordButton.title = "Cancel"
        shortcutHint.stringValue = "Press the new shortcut for “\(command.title)”. Esc cancels."
        table.reloadData()
        table.selectRowIndexes([row], byExtendingSelection: false)
        recordMonitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] event in
            guard let self, event.window === self.window else { return event }
            self.captured(event)
            return nil
        }
    }

    private func captured(_ event: NSEvent) {
        guard let id = recordingFor, let stroke = Keybindings.stroke(for: event) else { return }
        if stroke == "escape" { stopRecording(message: nil); setIdleHint(); return }
        let hasModifier = !event.modifierFlags.intersection([.command, .control, .option]).isEmpty
        guard hasModifier else {
            NSSound.beep()
            shortcutHint.stringValue = "Shortcuts need ⌘, ⌃ or ⌥ so they don’t get in the way of typing. Try again, or Esc to cancel."
            return
        }
        let previous = Keybindings.shared.command(onStroke: stroke)
        Keybindings.shared.setShortcut(stroke, for: id)
        AppDelegate.shared.buildMenu()
        var message = "Set \(Keybindings.pretty(stroke)) for “\(Commands.shared.title(id) ?? id)”."
        if let previous, previous != id, let title = Commands.shared.title(previous) {
            message += " It was taken from “\(title)”."
        }
        stopRecording(message: message)
    }

    private func stopRecording(message: String?) {
        if let m = recordMonitor { NSEvent.removeMonitor(m) }
        recordMonitor = nil
        let was = recordingFor
        recordingFor = nil
        recordButton?.title = "Record Shortcut"
        if let message, !message.isEmpty { shortcutHint.stringValue = message }
        if was != nil { reloadShortcuts() }
    }

    private func clearSelected() {
        if recordingFor != nil { stopRecording(message: nil); setIdleHint(); return }
        let row = table.selectedRow
        guard row >= 0, row < commands.count else { return }
        let command = commands[row]
        Keybindings.shared.setShortcut(nil, for: command.id)
        AppDelegate.shared.buildMenu()
        shortcutHint.stringValue = "Removed the shortcut for “\(command.title)”."
        reloadShortcuts()
    }

    private func resetAll() {
        guard let window else { return }
        let alert = NSAlert()
        alert.messageText = "Reset every shortcut to its default?"
        alert.informativeText = "This removes all of your custom shortcuts, including any in keybindings.json."
        alert.addButton(withTitle: "Reset")
        alert.addButton(withTitle: "Cancel")
        alert.beginSheetModal(for: window) { [weak self] response in
            guard response == .alertFirstButtonReturn else { return }
            Keybindings.shared.resetAll()
            AppDelegate.shared.buildMenu()
            self?.shortcutHint.stringValue = "All shortcuts are back to their defaults."
            self?.reloadShortcuts()
        }
    }

    // MARK: Test hooks

    /// Selects a page without showing the window (tests).
    func debugSelect(_ id: String) {
        if let i = panes.firstIndex(where: { $0.id == id }) { select(i, animated: false) }
        window?.contentView?.layoutSubtreeIfNeeded()
    }

    /// Types into the search field as a person would (SORREL_LOOKDUMP); "" clears the search.
    func debugSearch(_ text: String) {
        finder.stringValue = text
        searchChanged()
        window?.contentView?.layoutSubtreeIfNeeded()
    }

    /// The control of the row with this title on the current page (tests).
    func debugControl(titled title: String) -> NSControl? {
        guard current >= 0 else { return nil }
        return panes[current].rows.first { $0.title == title }?.control as? NSControl
    }

    /// SORREL_SETTINGSTEST: drives the real controls without showing the window, logs `settings:` checks and,
    /// with a folder, writes a picture of every page in light and dark.
    func debugTest(shots dir: URL?, log: @escaping (String) -> Void) {
        guard let w = window, let content = w.contentView else { return }
        var failed = 0
        func check(_ name: String, _ ok: Bool) {
            if !ok { failed += 1 }
            log("settings: \(name) expected=true got=\(ok)")
        }
        func layout() {
            content.layoutSubtreeIfNeeded()
            content.layoutSubtreeIfNeeded()
        }
        func pick(_ title: String, _ index: Int) {
            guard let p = debugControl(titled: title) as? NSPopUpButton else { return }
            p.selectItem(at: index)
            _ = p.sendAction(p.action, to: p.target)
        }
        func row(_ title: String) -> RowView? { panes[current].rows.first { $0.title == title } }

        check("ten-pages", panes.count == 10)
        check("named-pages-exist", ["General", "Privacy", "Blocking", "Memory & Storage", "Extensions", "Tabs", "Sidebar", "Shortcuts",
                                    "Websites", "Updates"].allSatisfy { id in panes.contains { $0.id == id } })
        // Every page lays out: rows span their card and no wrapped text is cut short.
        for pane in panes {
            debugSelect(pane.id)
            layout()
            let rows = pane.rows.filter { !$0.isHidden }
            let fits = rows.allSatisfy { r in
                r.frame.width > 300 && r.frame.height >= 43.5
                    && (r.detailLabel.map { $0.frame.height + 0.5 >= $0.intrinsicContentSize.height } ?? true)
            }
            let name = pane.id.replacingOccurrences(of: " & ", with: "-").replacingOccurrences(of: " ", with: "-")
            check("page-lays-out-\(name)", pane.fills ? pane.view.frame.height > 200 : (!rows.isEmpty && fits))
        }

        // Search: the sidebar narrows to pages with a match and the matching rows are marked.
        finder.stringValue = "zoom"
        searchChanged()
        layout()
        let shown = items.filter { !$0.isHidden }.map { panes[$0.index].id }
        check("search-narrows-sidebar", shown.contains("Websites") && !shown.contains("Tabs") && !shown.contains("Updates"))
        check("search-selects-first-match", panes[current].id == "Websites")
        check("search-marks-row", row("Default page zoom")?.isMatched == true && row("Minimum font size")?.isMatched == false)
        finder.stringValue = "qqqxyz"
        searchChanged()
        check("search-no-results", items.allSatisfy(\.isHidden) && !noResults.isHidden)
        finder.stringValue = ""
        searchChanged()
        layout()
        check("search-cleared", items.allSatisfy { !$0.isHidden } && panes.allSatisfy { $0.rows.allSatisfy { !$0.isMatched } })

        // A switch saves at once.
        debugSelect("Privacy")
        let https = debugControl(titled: "HTTPS-first")
        let before = Settings.current.httpsFirst
        https?.performClick(nil)
        check("switch-saves", https != nil && Settings.current.httpsFirst == !before && Settings.load().httpsFirst == !before)
        https?.performClick(nil)
        check("switch-restores", Settings.current.httpsFirst == before && Settings.load().httpsFirst == before)

        // The custom search address only shows for a custom engine.
        debugSelect("General")
        let customRow = row("Custom search address")
        check("custom-row-hidden", customRow?.isHidden == true)
        pick("Search engine", Self.searchEngines.count)
        check("custom-row-revealed", customRow?.isHidden == false)
        pick("Search engine", 2)
        check("engine-saved", Settings.current.searchEngineName == "Kagi" && Settings.load().searchEngineName == "Kagi")
        check("custom-row-hidden-again", customRow?.isHidden == true)
        pick("Search engine", 0)

        // Websites: default zoom and minimum font size.
        debugSelect("Websites")
        pick("Default page zoom", Self.zoomLevels.firstIndex(of: 1.25) ?? 0)
        check("zoom-saved", Settings.current.defaultPageZoom == 1.25 && Settings.load().defaultPageZoom == 1.25)
        check("zoom-default-applies", ZoomStore.shared.level(forHost: "zoom-test.example") == 1.25)
        ZoomStore.shared.set(1.0, forHost: "zoom-own.example")
        check("zoom-site-keeps-own", ZoomStore.shared.level(forHost: "zoom-own.example") == 1.0 && ZoomStore.shared.siteCount == 1)
        ZoomStore.shared.resetAll()
        check("zoom-reset", ZoomStore.shared.siteCount == 0 && ZoomStore.shared.level(forHost: "zoom-own.example") == 1.25)
        pick("Default page zoom", Self.zoomLevels.firstIndex(of: 1.0) ?? 0)
        check("zoom-back", Settings.current.defaultPageZoom == 1.0)
        pick("Minimum font size", Self.fontSizes.firstIndex(of: 14) ?? 0)
        let cfg = Engine.shared.makeConfiguration(profileID: nil, isPrivate: true)
        check("font-saved", Settings.current.minimumFontSize == 14 && Settings.load().minimumFontSize == 14
              && cfg.preferences.minimumFontSize == 14)
        pick("Minimum font size", 0)
        let previews = row("No previews from")
        pick("Preview links to other sites", 2)
        check("previews-never-hides-list", previews?.isHidden == true && !Settings.current.peekLinksFromAllTabs
              && !Settings.current.peekLinksFromPinnedTabs)
        pick("Preview links to other sites", 0)
        check("previews-back", previews?.isHidden == false && Settings.current.peekLinksFromAllTabs)

        // A long list of sites is shown whole.
        if let list = previews?.control as? NSTokenField {
            let kept = list.objectValue
            list.objectValue = ["example.org"]; list.invalidateIntrinsicContentSize(); layout()
            let one = list.frame.height
            list.objectValue = (0..<24).map { "site-number-\($0).example.com" }; list.invalidateIntrinsicContentSize(); layout()
            check("long-site-list-wraps", list.frame.height > one * 3 && list.isEditable && list.cell?.wraps == true)
            list.objectValue = kept; list.invalidateIntrinsicContentSize(); layout()
        } else { check("long-site-list-wraps", false) }
        // Typing an address into a list saves its site and shows it.
        debugSelect("Blocking")
        layout()
        let scripts = row("JavaScript is off on")?.control as? NSTokenField
        w.makeFirstResponder(scripts)
        scripts?.currentEditor()?.insertText("https://www.typed.example/page")
        w.makeFirstResponder(nil)
        check("typed-site-saves", Settings.current.scriptsBlockedSites == ["typed.example"]
              && (scripts?.objectValue as? [String]) == ["typed.example"])
        mutate { $0.scriptsBlockedSites = [] }
        scripts?.objectValue = [String]()
        check("pasted-addresses-become-sites", Self.siteNames("https://www.Example.com/a?b=1, google mail.example.org:8080 *.bad www.example.com")
              == ["example.com", "google", "mail.example.org"])

        // Shortcuts lists every command; searching for a command finds that page and filters its list.
        debugSelect("Shortcuts")
        check("shortcuts-listed", table.numberOfRows == Commands.shared.all.count && table.numberOfRows > 20)
        finder.stringValue = "zoom in"
        searchChanged()
        check("search-finds-command", items.contains { !$0.isHidden && panes[$0.index].id == "Shortcuts" }
              && search.stringValue == "zoom in" && table.numberOfRows >= 1 && table.numberOfRows < 5)
        finder.stringValue = ""
        searchChanged()
        search.stringValue = ""
        reloadShortcuts()

        debugSelect("General")
        log("settings: summary failed=\(failed)")
        // Pictures a moment later, once the storage numbers (measured off the main thread) have arrived.
        guard let dir else { return }
        refreshStorage()
        DispatchQueue.main.asyncAfter(deadline: .now() + 2) { [self] in
            for look in [NSAppearance.Name.aqua, .darkAqua] {
                w.appearance = NSAppearance(named: look)
                for (i, pane) in panes.enumerated() {
                    debugSelect(pane.id)
                    layout()
                    let name = pane.id.replacingOccurrences(of: " & ", with: "-").replacingOccurrences(of: " ", with: "-")
                    capture(content, to: dir.appendingPathComponent("settings-\(i)-\(name)-\(look == .aqua ? "light" : "dark").png"))
                    // A page longer than the window: its lower end too.
                    let more = pageBody.frame.height - scroll.contentView.bounds.height
                    guard !pane.fills, more > 1 else { continue }
                    scroll.contentView.setBoundsOrigin(NSPoint(x: 0, y: more))
                    layout()
                    capture(content, to: dir.appendingPathComponent("settings-\(i)-\(name)-end-\(look == .aqua ? "light" : "dark").png"))
                }
            }
            w.appearance = NSAppearance(named: .aqua)
            finder.stringValue = "cookie"
            searchChanged()
            layout()
            capture(content, to: dir.appendingPathComponent("settings-search-light.png"))
            finder.stringValue = ""
            searchChanged()
            w.appearance = nil
            debugSelect("General")
            log("settings: pictures written")
        }
    }

    private func capture(_ view: NSView, to url: URL) {
        guard let rep = view.bitmapImageRepForCachingDisplay(in: view.bounds) else { return }
        view.wantsLayer = true
        view.effectiveAppearance.performAsCurrentDrawingAppearance { view.layer?.backgroundColor = Look.background.cgColor }
        view.cacheDisplay(in: view.bounds, to: rep)
        view.layer?.backgroundColor = nil
        // The window background and the translucent sidebar aren't drawn by cacheDisplay; paint stand-ins behind.
        let image = NSImage(size: view.bounds.size)
        image.lockFocus()
        view.effectiveAppearance.performAsCurrentDrawingAppearance {
            Look.background.setFill()
            NSRect(origin: .zero, size: view.bounds.size).fill()
            NSColor.underPageBackgroundColor.withAlphaComponent(0.5).setFill()
            NSRect(x: 0, y: 0, width: Look.sidebarWidth, height: view.bounds.height).fill()
        }
        rep.draw(in: NSRect(origin: .zero, size: view.bounds.size))
        image.unlockFocus()
        if let tiff = image.tiffRepresentation, let flat = NSBitmapImageRep(data: tiff) {
            try? flat.representation(using: .png, properties: [:])?.write(to: url)
        }
    }
}
