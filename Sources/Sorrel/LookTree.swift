import AppKit
import WebKit

/// The window's views and layers as plain data, for spec/visual/ (LookDump, MotionDump; docs/visual-reference.md).
/// Test build only. Ids are role names: a view or layer kept in a stored property is named after that property,
/// prefixed with the id of the object that owns it ("sidebar.pill", "window.background"), found by reflection, so
/// production code needs no tags. Anything else is "<parent>.<Class>[n]" (n counts siblings of that class);
/// table rows are "<table>.row.<n>". Frames are in points, window coordinates, top-left origin.
enum LookTree {
    // MARK: Naming

    /// The controller's own properties become top-level ids (the join key with other editions).
    private static let topLevel: [String: String] = [
        "root": "window", "background": "window.background", "card": "card", "sidebar": "sidebar",
        "commandBar": "commandbar", "tabSwitcher": "tabswitcher", "toastBox": "toast", "toast": "toast.text",
        "downloadsCapsule": "downloads.capsule", "peek": "peek", "importer": "importer",
    ]

    /// Overlays added straight to the window's content view without a property: their role ids.
    private static let topLevelClasses: [String: String] = ["SitePanel": "sitepanel", "ImportOverlay": "importer"]

    /// Properties that point at whichever view is in some passing state; a view is never named after them.
    private static let transient: Set<String> = ["pressed", "hovered", "hovering", "dragged", "dragging", "current",
                                                 "active", "focused", "highlighted", "editing", "selectedView", "target"]

    /// Stored properties of `object` (and its Swift superclasses) holding views or layers: identity -> label.
    static func ownedNames(_ object: AnyObject) -> [ObjectIdentifier: String] {
        var out: [ObjectIdentifier: String] = [:]
        func add(_ value: Any, _ label: String) {
            var v: Any = value
            // Unwrap optionals and implicitly unwrapped optionals.
            while Mirror(reflecting: v).displayStyle == .optional {
                guard let inner = Mirror(reflecting: v).children.first?.value else { return }
                v = inner
            }
            if let view = v as? NSView {
                if out[ObjectIdentifier(view)] == nil { out[ObjectIdentifier(view)] = label }
            } else if let layer = v as? CALayer {
                if out[ObjectIdentifier(layer)] == nil { out[ObjectIdentifier(layer)] = label }
            } else if let vc = v as? NSViewController, vc.isViewLoaded {
                if out[ObjectIdentifier(vc.view)] == nil { out[ObjectIdentifier(vc.view)] = label }
            } else if let list = v as? [NSView] {
                for (i, x) in list.enumerated() where out[ObjectIdentifier(x)] == nil { out[ObjectIdentifier(x)] = "\(label).\(i)" }
            } else if let list = v as? [CALayer] {
                for (i, x) in list.enumerated() where out[ObjectIdentifier(x)] == nil { out[ObjectIdentifier(x)] = "\(label).\(i)" }
            }
        }
        var mirror: Mirror? = Mirror(reflecting: object)
        while let m = mirror {
            for child in m.children {
                guard var label = child.label else { continue }
                if label.hasPrefix("$__lazy_storage_$_") { label.removeFirst("$__lazy_storage_$_".count) }
                while label.hasPrefix("_") { label.removeFirst() }
                guard !label.isEmpty, !transient.contains(label) else { continue }
                add(child.value, label)
            }
            mirror = m.superclassMirror
        }
        return out
    }

    /// A stored property's value by name, private ones included (test hooks only).
    static func property<T>(_ object: Any, _ name: String) -> T? {
        var mirror: Mirror? = Mirror(reflecting: object)
        while let m = mirror {
            for c in m.children where c.label == name || c.label == "$__lazy_storage_$_" + name {
                var v: Any = c.value
                while Mirror(reflecting: v).displayStyle == .optional {
                    guard let inner = Mirror(reflecting: v).children.first?.value else { return nil }
                    v = inner
                }
                return v as? T
            }
            mirror = m.superclassMirror
        }
        return nil
    }

    private static func className(_ o: AnyObject) -> String {
        String(describing: type(of: o)).components(separatedBy: ".").last ?? "Object"
    }

    /// Ids for every view and layer in `window`, keyed by identity (the motion log looks layers up here).
    static func ids(for window: NSWindow, rootID: String, controllerPrefix: String = "") -> [ObjectIdentifier: String] {
        var ids: [ObjectIdentifier: String] = [:]
        walk(window: window, rootID: rootID, controllerPrefix: controllerPrefix) { obj, id, _, _ in ids[ObjectIdentifier(obj)] = id }
        return ids
    }

    /// Visits every view (in drawing order: back to front) and every layer that isn't a view's own, with its id,
    /// its parent's id and whether the subtree is hidden.
    /// `controllerPrefix` "" gives the main window's top-level ids; other windows prefix their controller's labels.
    static func walk(window: NSWindow, rootID: String, controllerPrefix: String = "",
                     visit: (AnyObject, String, String?, _ hidden: Bool) -> Void) {
        guard let content = window.contentView else { return }
        var owners: [(id: String, names: [ObjectIdentifier: String])] = []
        if let wc = window.windowController { owners.append((controllerPrefix, ownedNames(wc))) }
        var used = Set<String>()
        func unique(_ id: String) -> String {
            var id = id, n = 2
            let base = id
            while used.contains(id) { id = "\(base)#\(n)"; n += 1 }
            used.insert(id)
            return id
        }
        func name(_ obj: AnyObject, parentID: String, fallback: String) -> String {
            for owner in owners.reversed() {
                if let label = owner.names[ObjectIdentifier(obj)] {
                    if owner.id.isEmpty { return topLevel[label] ?? label }
                    return owner.id + "." + label
                }
            }
            return parentID + "." + fallback
        }
        func layers(_ layer: CALayer, id: String, viewLayers: Set<ObjectIdentifier>, hidden: Bool) {
            var counts: [String: Int] = [:]
            for sub in layer.sublayers ?? [] where !viewLayers.contains(ObjectIdentifier(sub)) {
                let cls = className(sub)
                let n = counts[cls, default: 0]; counts[cls] = n + 1
                let sid = unique(name(sub, parentID: id, fallback: "layer." + (sub.name ?? "\(cls)[\(n)]")))
                visit(sub, sid, id, hidden || sub.isHidden)
                layers(sub, id: sid, viewLayers: viewLayers, hidden: hidden || sub.isHidden)
            }
        }
        func view(_ v: NSView, id: String, parentID: String?, hidden: Bool) {
            visit(v, id, parentID, hidden)
            owners.append((id, ownedNames(v)))
            // A view controller's view: its controller's properties name what is inside.
            let controller = (v.nextResponder as? NSViewController).flatMap { $0.view === v ? $0 : nil }
            if let controller { owners.append((id, ownedNames(controller))) }
            defer { owners.removeLast(); if controller != nil { owners.removeLast() } }
            // A control draws through AppKit's own private views and layers; its node already says what it shows.
            // Only our own views inside it (or ones a property names) are listed.
            let sealed = v is NSControl || v is NSImageView || v is NSProgressIndicator || v is WKWebView
            func isOurs(_ o: AnyObject) -> Bool {
                String(reflecting: type(of: o)).hasPrefix("Sorrel.") || owners.contains { $0.names[ObjectIdentifier(o)] != nil }
            }
            let subLayers = Set(v.subviews.compactMap { $0.layer.map(ObjectIdentifier.init) })
            if let layer = v.layer, !sealed { layers(layer, id: id, viewLayers: subLayers, hidden: hidden) }
            var counts: [String: Int] = [:]
            for sub in v.subviews where !sealed || isOurs(sub) {
                var cls = className(sub)
                if let b = sub as? NSButton, case let img as [String: Any] = image(b.image), let sym = img["symbol"] as? String {
                    cls += "(\(sym))"   // an unnamed icon button is known by its symbol
                }
                let n = counts[cls, default: 0]; counts[cls] = n + 1
                var fallback = "\(cls)[\(n)]"
                var absolute: String?
                if parentID == nil || v === window.contentView, let role = topLevelClasses[cls] {
                    absolute = n == 0 ? role : "\(role)[\(n)]"
                }
                if let table = v as? NSTableView, sub is NSTableRowView {
                    let row = table.row(for: sub)
                    fallback = row >= 0 ? "row.\(row)" : "row.\(cls)[\(n)]"
                } else if let vc = sub.nextResponder as? NSViewController, vc.view === sub {
                    fallback = className(vc)
                } else if sub is NSTableCellView, v is NSTableRowView {
                    fallback = "cell" + (n > 0 ? "[\(n)]" : "")
                }
                let sid = unique(absolute ?? name(sub, parentID: id, fallback: fallback))
                view(sub, id: sid, parentID: id, hidden: hidden || sub.isHidden || sub.alphaValue <= 0.001)
            }
        }
        // The window's own frame view (title bar, window buttons) is AppKit's; only its content view is ours.
        view(content, id: unique(rootID), parentID: nil, hidden: content.isHidden)
    }

    // MARK: Values

    static func round(_ x: CGFloat, _ places: Int = 2) -> Double {
        let p = pow(10.0, Double(places))
        let r = (Double(x) * p).rounded() / p
        return r == 0 ? 0 : r   // never "-0"
    }

    static func hex(_ cg: CGColor?) -> Any {
        guard let cg else { return NSNull() }
        if cg.colorSpace?.model == .pattern { return "pattern" }
        guard let srgb = CGColorSpace(name: CGColorSpace.sRGB),
              let c = cg.converted(to: srgb, intent: .defaultIntent, options: nil),
              let comps = c.components, comps.count >= 3 else { return "unknown" }
        func byte(_ v: CGFloat) -> Int { Int((max(0, min(1, v)) * 255).rounded()) }
        let a = comps.count >= 4 ? comps[3] : 1
        return String(format: "#%02X%02X%02X%02X", byte(comps[0]), byte(comps[1]), byte(comps[2]), byte(a))
    }

    /// A dynamic colour resolved in `appearance` (labelColor, controlAccentColor, …), as sRGB #RRGGBBAA.
    static func hex(_ color: NSColor?, in appearance: NSAppearance) -> Any {
        guard let color else { return NSNull() }
        var out: Any = NSNull()
        appearance.performAsCurrentDrawingAppearance {
            if color.type == .pattern { out = "pattern"; return }
            out = hex((color.usingColorSpace(.sRGB) ?? color).cgColor)
        }
        return out
    }

    /// Window coordinates, top-left origin.
    static func frame(of view: NSView, in window: NSWindow) -> [Double] {
        let r = view.convert(view.bounds, to: nil)
        let h = window.contentView?.bounds.height ?? 0
        return [round(r.minX), round(h - r.maxY), round(r.width), round(r.height)]
    }

    static func frame(of layer: CALayer, in window: NSWindow) -> [Double]? {
        guard let content = window.contentView, let rootLayer = content.layer else { return nil }
        var top = layer
        while let s = top.superlayer { top = s }
        guard top === rootLayer || isInside(layer, rootLayer) else { return nil }
        let r = layer.convert(layer.bounds, to: rootLayer)
        let flipped = rootLayer.contentsAreFlipped() || content.isFlipped
        let h = content.bounds.height
        return [round(r.minX), round(flipped ? r.minY : h - r.maxY), round(r.width), round(r.height)]
    }

    private static func isInside(_ layer: CALayer, _ root: CALayer) -> Bool {
        var l: CALayer? = layer
        while let c = l { if c === root { return true }; l = c.superlayer }
        return false
    }

    /// What a font looks like, without platform font names: system fonts are "system" / "system-mono" /
    /// "system-rounded"; weights are CSS numbers.
    static func font(_ f: NSFont?) -> Any {
        guard let f else { return NSNull() }
        let traits = f.fontDescriptor.object(forKey: .traits) as? [NSFontDescriptor.TraitKey: Any] ?? [:]
        let w = (traits[.weight] as? NSNumber)?.doubleValue ?? 0
        let table: [(Double, Int)] = [(-0.8, 100), (-0.6, 200), (-0.4, 300), (0, 400), (0.23, 500), (0.3, 600),
                                      (0.4, 700), (0.56, 800), (0.62, 900)]
        let weight = table.min { abs($0.0 - w) < abs($1.0 - w) }!.1
        var family = f.familyName ?? f.fontName
        if family.hasPrefix(".") {
            let design = "\(traits[NSFontDescriptor.TraitKey(rawValue: "NSCTFontUIFontDesignTrait")] ?? "")"
            family = design.contains("Mono") ? "system-mono" : design.contains("Rounded") ? "system-rounded" : "system"
        }
        if f.fontDescriptor.symbolicTraits.contains(.monoSpace), family == "system" { family = "system-mono" }
        return ["family": family, "size": round(f.pointSize), "weight": weight,
                "italic": f.fontDescriptor.symbolicTraits.contains(.italic),
                "lineHeight": round(NSLayoutManager().defaultLineHeight(for: f))] as [String: Any]
    }

    /// An image by what it shows: an SF Symbol's name when it is one, its point size, and a template flag.
    static func image(_ img: NSImage?) -> Any {
        guard let img else { return NSNull() }
        var out: [String: Any] = ["size": [round(img.size.width), round(img.size.height)], "template": img.isTemplate]
        let d = String(describing: img)
        if let r = d.range(of: "symbol = ") {
            out["symbol"] = String(d[r.upperBound...].prefix { !$0.isWhitespace && $0 != ">" })
        } else if let n = img.name() {
            out["name"] = n
        }
        return out
    }

    private static func alignment(_ a: NSTextAlignment) -> String {
        switch a {
        case .left: "left"; case .right: "right"; case .center: "center"; case .justified: "justified"
        default: "natural"
        }
    }

    private static func truncation(_ m: NSLineBreakMode) -> String {
        switch m {
        case .byTruncatingTail: "tail"; case .byTruncatingMiddle: "middle"; case .byTruncatingHead: "head"
        case .byClipping: "clip"; case .byCharWrapping: "char-wrap"
        default: "word-wrap"
        }
    }

    private static func material(_ m: NSVisualEffectView.Material) -> String {
        switch m {
        case .titlebar: "titlebar"; case .selection: "selection"; case .menu: "menu"; case .popover: "popover"
        case .sidebar: "sidebar"; case .headerView: "headerView"; case .sheet: "sheet"
        case .windowBackground: "windowBackground"; case .hudWindow: "hudWindow"; case .fullScreenUI: "fullScreenUI"
        case .toolTip: "toolTip"; case .contentBackground: "contentBackground"
        case .underWindowBackground: "underWindowBackground"; case .underPageBackground: "underPageBackground"
        default: "raw-\(m.rawValue)"
        }
    }

    private static func transform(_ t: CATransform3D) -> Any {
        if CATransform3DIsIdentity(t) { return NSNull() }
        if CATransform3DIsAffine(t) {
            let a = CATransform3DGetAffineTransform(t)
            return ["affine": [a.a, a.b, a.c, a.d, a.tx, a.ty].map { round($0, 4) }]
        }
        return ["m": [t.m11, t.m12, t.m13, t.m14, t.m21, t.m22, t.m23, t.m24,
                      t.m31, t.m32, t.m33, t.m34, t.m41, t.m42, t.m43, t.m44].map { round($0, 4) }]
    }

    /// A layer's look: only what differs from a plain, empty layer.
    static func layerLook(_ l: CALayer) -> [String: Any] {
        var o: [String: Any] = [:]
        if let bg = l.backgroundColor, bg.alpha > 0 || bg.colorSpace?.model == .pattern { o["background"] = hex(bg) }
        if l.cornerRadius > 0 {
            o["cornerRadius"] = round(l.cornerRadius)
            o["cornerCurve"] = l.cornerCurve == .continuous ? "continuous" : "circular"
            let all: CACornerMask = [.layerMinXMinYCorner, .layerMaxXMinYCorner, .layerMinXMaxYCorner, .layerMaxXMaxYCorner]
            if l.maskedCorners != all {
                // Core Animation's y runs up in AppKit layers: MinY corners are the bottom ones.
                var names: [String] = []
                if l.maskedCorners.contains(.layerMinXMaxYCorner) { names.append("top-left") }
                if l.maskedCorners.contains(.layerMaxXMaxYCorner) { names.append("top-right") }
                if l.maskedCorners.contains(.layerMinXMinYCorner) { names.append("bottom-left") }
                if l.maskedCorners.contains(.layerMaxXMinYCorner) { names.append("bottom-right") }
                o["maskedCorners"] = names
            }
        }
        if l.borderWidth > 0, let c = l.borderColor, c.alpha > 0 {
            o["border"] = ["width": round(l.borderWidth), "color": hex(c)]
        }
        if l.shadowOpacity > 0 {
            var s: [String: Any] = ["color": hex(l.shadowColor), "opacity": round(CGFloat(l.shadowOpacity), 3),
                                    "radius": round(l.shadowRadius), "offset": [round(l.shadowOffset.width), round(l.shadowOffset.height)]]
            if let p = l.shadowPath { let b = p.boundingBox; s["path"] = [round(b.minX), round(b.minY), round(b.width), round(b.height)] }
            o["shadow"] = s
        }
        if l.masksToBounds { o["clips"] = true }
        if l.opacity < 1 { o["opacity"] = round(CGFloat(l.opacity), 3) }
        if l.zPosition != 0 { o["zPosition"] = round(l.zPosition) }
        let t = transform(l.transform); if !(t is NSNull) { o["transform"] = t }
        if l.contents != nil { o["contents"] = ["gravity": l.contentsGravity.rawValue] }
        if l.compositingFilter != nil { o["compositingFilter"] = "\(l.compositingFilter!)" }
        if let mask = l.mask { o["mask"] = ["frame": [round(mask.frame.minX), round(mask.frame.minY), round(mask.frame.width), round(mask.frame.height)]] }
        if let g = l as? CAGradientLayer {
            o["gradient"] = ["type": g.type.rawValue, "colors": (g.colors ?? []).map { hex(($0 as! CGColor)) },
                             "locations": g.locations.map { $0.map { round(CGFloat($0.doubleValue), 4) } } ?? NSNull(),
                             "start": [round(g.startPoint.x, 4), round(g.startPoint.y, 4)],
                             "end": [round(g.endPoint.x, 4), round(g.endPoint.y, 4)]] as [String: Any]
        }
        if let s = l as? CAShapeLayer, let p = s.path {
            let b = p.boundingBoxOfPath
            o["shape"] = ["bounds": [round(b.minX), round(b.minY), round(b.width), round(b.height)],
                          "fill": hex(s.fillColor), "stroke": hex(s.strokeColor), "lineWidth": round(s.lineWidth),
                          "lineCap": s.lineCap.rawValue, "strokeEnd": round(s.strokeEnd, 3)] as [String: Any]
        }
        return o
    }

    /// Views that show something by themselves (as opposed to pure layout containers).
    private static func isContent(_ v: NSView) -> Bool {
        v is NSControl || v is NSImageView || v is NSVisualEffectView || v is NSTextView || v is WKWebView
            || v is NSProgressIndicator || v is NSBox || v is NSClipView || v is ThemeBackgroundView || drawsItself(v)
    }

    /// Our own views that override draw(_:): their pixels are only in the screenshots.
    static func drawsItself(_ v: NSView) -> Bool {
        let cls: AnyClass = type(of: v)
        guard String(reflecting: cls).hasPrefix("Sorrel.") else { return false }
        let sel = #selector(NSView.draw(_:))
        return class_getMethodImplementation(cls, sel) != class_getMethodImplementation(NSView.self, sel)
    }

    /// One node, or nil for a container with nothing to show that nobody named.
    static func node(_ obj: AnyObject, id: String, parent: String?, hidden: Bool, named: Bool,
                     window: NSWindow, z: Int) -> [String: Any]? {
        var n: [String: Any] = ["id": id, "class": className(obj), "z": z]
        if let parent { n["parent"] = parent }
        if let layer = obj as? CALayer {
            guard let f = frame(of: layer, in: window) else { return nil }
            let look = layerLook(layer)
            if look.isEmpty && !named { return nil }
            n["frame"] = f; n["layer"] = look; n["kind"] = "layer"
            if hidden { n["hidden"] = true }
            return n
        }
        guard let v = obj as? NSView else { return nil }
        let appearance = v.effectiveAppearance
        var look = v.layer.map(layerLook) ?? [:]
        let visible = !look.isEmpty || isContent(v) || v.clipsToBounds
        if !visible && !named && !hidden { return nil }
        if !visible && !named && hidden { return nil }
        n["frame"] = frame(of: v, in: window)
        n["kind"] = "view"
        if v.alphaValue < 1 { n["alpha"] = round(v.alphaValue, 3) }
        if hidden { n["hidden"] = true }
        if v.clipsToBounds && look["clips"] == nil { look["clips"] = true }
        if !look.isEmpty { n["layer"] = look }
        if drawsItself(v) { n["drawsItself"] = true }
        if let e = v as? NSVisualEffectView {
            n["material"] = ["material": material(e.material),
                             "blending": e.blendingMode == .behindWindow ? "behindWindow" : "withinWindow",
                             "state": e.state == .active ? "active" : e.state == .inactive ? "inactive" : "followsWindowActiveState",
                             "emphasized": e.isEmphasized] as [String: Any]
        }
        if let t = v as? NSTextField {
            var text: [String: Any] = ["string": t.stringValue, "font": font(t.font),
                                       "color": hex(t.textColor, in: appearance), "alignment": alignment(t.alignment),
                                       "truncation": truncation(t.cell?.lineBreakMode ?? t.lineBreakMode),
                                       "maxLines": t.maximumNumberOfLines, "editable": t.isEditable]
            if !t.placeholderString.isNilOrEmpty { text["placeholder"] = t.placeholderString! }
            if t.drawsBackground { text["background"] = hex(t.backgroundColor, in: appearance) }
            if t.isBezeled { text["bezel"] = t.bezelStyle == .roundedBezel ? "rounded" : "square" }
            n["text"] = text
        } else if let b = v as? NSButton {
            var btn: [String: Any] = ["title": b.title, "font": font(b.font), "image": image(b.image),
                                      "bordered": b.isBordered, "bezel": b.bezelStyle.rawValue, "state": b.state.rawValue,
                                      "enabled": b.isEnabled]
            if let tint = b.contentTintColor { btn["tint"] = hex(tint, in: appearance) }
            if b.bezelColor != nil { btn["bezelColor"] = hex(b.bezelColor, in: appearance) }
            n["button"] = btn
        } else if let iv = v as? NSImageView {
            var im: [String: Any] = ["image": image(iv.image), "scaling": iv.imageScaling.rawValue]
            if let tint = iv.contentTintColor { im["tint"] = hex(tint, in: appearance) }
            n["imageView"] = im
        } else if let p = v as? NSProgressIndicator {
            n["progress"] = ["style": p.style == .spinning ? "spinning" : "bar", "indeterminate": p.isIndeterminate,
                             "value": round(p.doubleValue, 3), "displayedWhenStopped": p.isDisplayedWhenStopped] as [String: Any]
        } else if let s = v as? NSSlider {
            n["slider"] = ["value": round(s.doubleValue, 4), "min": s.minValue, "max": s.maxValue] as [String: Any]
        } else if let s = v as? NSSwitch {
            n["switch"] = ["on": s.state == .on]
        } else if let p = v as? NSPopUpButton {
            n["popup"] = ["title": p.titleOfSelectedItem ?? ""]
        } else if let tv = v as? NSTextView {
            n["textView"] = ["string": tv.string, "font": font(tv.font), "color": hex(tv.textColor, in: appearance),
                             "drawsBackground": tv.drawsBackground] as [String: Any]
        } else if v is WKWebView {
            n["web"] = true
        } else if let c = v as? NSClipView {
            if c.drawsBackground { n["background"] = hex(c.backgroundColor, in: appearance) }
        } else if let s = v as? NSScrollView {
            n["scroll"] = ["drawsBackground": s.drawsBackground, "vertical": s.hasVerticalScroller,
                           "horizontal": s.hasHorizontalScroller,
                           "insets": [round(s.contentInsets.top), round(s.contentInsets.left),
                                      round(s.contentInsets.bottom), round(s.contentInsets.right)]] as [String: Any]
        } else if let bg = v as? ThemeBackgroundView {
            n["theme"] = ["colors": bg.theme.colors, "angle": bg.theme.angle, "intensity": bg.theme.intensity,
                          "grain": bg.theme.grainAmount, "brightness": bg.theme.brightnessAmount] as [String: Any]
        }
        return n
    }

    /// Every node of `window` in drawing order. A hidden (or fully transparent) view is listed with
    /// "hidden": true and its contents are left out.
    static func nodes(window: NSWindow, rootID: String, controllerPrefix: String = "") -> [[String: Any]] {
        var out: [[String: Any]] = []
        var emitted = Set<String>()
        var hiddenRaw = Set<String>()
        var nearest: [String: String] = [:]   // raw id -> nearest emitted ancestor (or itself)
        var named = Set<ObjectIdentifier>()
        if let wc = window.windowController { named.formUnion(ownedNames(wc).keys) }
        walk(window: window, rootID: rootID, controllerPrefix: controllerPrefix) { obj, _, _, _ in
            if let v = obj as? NSView { named.formUnion(ownedNames(v).keys) }
        }
        walk(window: window, rootID: rootID, controllerPrefix: controllerPrefix) { obj, id, parent, hidden in
            let parentEmitted = parent.flatMap { nearest[$0] }
            if let p = parent, hiddenRaw.contains(p) {
                hiddenRaw.insert(id); nearest[id] = parentEmitted; return
            }
            if hidden { hiddenRaw.insert(id) }
            let isNamed = named.contains(ObjectIdentifier(obj)) || parent == nil || id.contains(".row.")
            if let n = node(obj, id: id, parent: parentEmitted, hidden: hidden, named: isNamed, window: window, z: out.count) {
                out.append(n)
                emitted.insert(id)
                nearest[id] = id
            } else {
                nearest[id] = parentEmitted
            }
        }
        return out
    }
}

private extension Optional where Wrapped == String {
    var isNilOrEmpty: Bool { self?.isEmpty ?? true }
}
