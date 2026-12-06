import AppKit
import ObjectiveC

/// The motion log for spec/visual/ (docs/visual-reference.md, step 2). Test build only: while recording, every
/// animation added to a layer (Motion's helpers, the direct springs, AppKit's implicit ones) is written down with
/// the `Motion` call site that started it, plus the two display-link springs (space pager, command bar list),
/// which never become Core Animation animations and report themselves through `spring(…)`.
enum MotionLog {
    static private(set) var isRecording = false
    private static var site: String?
    /// The curve of the Motion.run that is running: AppKit applies it to the view animations it starts but leaves
    /// it off the CAAnimation objects themselves.
    private static var siteTiming: CAMediaTimingFunction?
    private static var installed = false

    /// Runs `body` with `file:line` as the site of any animation it starts. The outermost tag wins, so
    /// `view.fade(in:)` reports its caller rather than the `Motion.run` inside it.
    static func tagged<T>(_ file: StaticString, _ line: UInt, timing: CAMediaTimingFunction? = nil,
                          _ body: () throws -> T) rethrows -> T {
        guard isRecording, site == nil else { return try body() }
        site = "\(("\(file)" as NSString).lastPathComponent):\(line)"
        siteTiming = timing
        defer { site = nil; siteTiming = nil }
        return try body()
    }

    // MARK: Recording

    private struct Pending { weak var layer: CALayer?; let keyPath: String; let index: Int }
    private struct PendingConstraint { weak var constraint: NSLayoutConstraint?; let index: Int }
    private static var pendingConstraints: [PendingConstraint] = []
    private static var events: [[String: Any]] = []
    private static var pending: [Pending] = []
    private static var stepMs = 0
    private static var step = 0
    private static var ids: [ObjectIdentifier: String] = [:]
    /// Views whose animations are platform furniture (caret, scrollers, spinners), not Birch's motion.
    private static let ignoredClasses = ["InsertionIndicator", "NSScroller", "NSProgressIndicator", "NSTextInsertion", "_NSTextCursor"]

    static func start() {
        install()
        events = []; pending = []; pendingConstraints = []; ids = [:]; step = 0; stepMs = 0
        isRecording = true
    }

    static func beginStep(_ index: Int, atMs ms: Int) {
        resolve()
        step = index; stepMs = ms
        ids = [:]   // views come and go between steps
    }

    /// Stops and returns the events, with every "to" that was left to the model value filled in.
    static func stop() -> [[String: Any]] {
        resolve()
        isRecording = false
        // A change to the value it already had moves nothing.
        return events.filter { e in
            guard e["to_source"] != nil, let from = e["from"], let to = e["to"] else { return true }
            return LookDump.json(from) != LookDump.json(to)
        }
    }

    /// Fills in the "to" values left to the model, as they stand when the step's animations are over.
    private static func resolveLayers() {
        for p in pending where events.indices.contains(p.index) {
            guard let layer = p.layer else { continue }
            events[p.index]["to"] = value(layer.value(forKeyPath: p.keyPath))
            events[p.index]["to_source"] = "model"
        }
        pending = []
    }

    private static func resolve() {
        resolveLayers()
        for p in pendingConstraints where events.indices.contains(p.index) {
            guard let c = p.constraint else { continue }
            events[p.index]["to"] = round(c.constant)
            events[p.index]["to_source"] = "model"
        }
        pendingConstraints = []
    }

    private static func install() {
        guard !installed, isTestBuild,
              let a = class_getInstanceMethod(CALayer.self, #selector(CALayer.add(_:forKey:))),
              let b = class_getInstanceMethod(CALayer.self, #selector(CALayer.sorrelMotionLog_add(_:forKey:))) else { return }
        method_exchangeImplementations(a, b)
        if let c = class_getInstanceMethod(NSLayoutConstraint.self, #selector(NSLayoutConstraint.animation(forKey:))),
           let d = class_getInstanceMethod(NSLayoutConstraint.self, #selector(NSLayoutConstraint.sorrelMotionLog_animation(forKey:))) {
            method_exchangeImplementations(c, d)
        }
        installed = true
    }

    /// The window an object's view belongs to, and its id there.
    private static func identify(_ layer: CALayer) -> (String, String)? {
        var l: CALayer? = layer
        var view: NSView?
        while let c = l, view == nil { view = c.delegate as? NSView; l = c.superlayer }
        guard let window = view?.window, let content = window.contentView, let v = view, v.isDescendant(of: content) else { return nil }
        var cls: AnyClass? = type(of: v)
        while let c = cls, c != NSView.self {
            let name = NSStringFromClass(c)
            if ignoredClasses.contains(where: { name.contains($0) }) { return nil }
            cls = class_getSuperclass(c)
        }
        let (rootID, prefix) = LookDump.rootID(for: window)
        if ids[ObjectIdentifier(layer)] == nil {
            for (k, id) in LookTree.ids(for: window, rootID: rootID, controllerPrefix: prefix) { ids[k] = id }
        }
        // A view's own layer is the view.
        let id = ids[ObjectIdentifier(layer)] ?? ids[ObjectIdentifier(v)].map { layer === v.layer ? $0 : $0 + ".layer" } ?? rootID + ".?"
        return (rootID, id)
    }

    fileprivate static func record(_ layer: CALayer, _ anim: CAAnimation, key: String?, presentationFrom: Any?) {
        guard isRecording, let (_, node) = identify(layer) else { return }
        let origin = site ?? caller()
        let txDuration = CATransaction.animationDuration()
        let txTiming = CATransaction.animationTimingFunction()
        func add(_ a: CAAnimation, group: (duration: Double, timing: CAMediaTimingFunction?, key: String?)?) {
            if let g = a as? CAAnimationGroup {
                let d = g.duration > 0 ? g.duration : (group?.duration ?? txDuration)
                for child in g.animations ?? [] { add(child, group: (d, g.timingFunction ?? group?.timing, key)) }
                return
            }
            var e: [String: Any] = ["t_ms": stepMs, "step": step, "site": origin, "node": node, "layer_key": key ?? NSNull()]
            var duration = a.duration
            if duration == 0 { duration = group?.duration ?? (txDuration > 0 ? txDuration : 0.25) }
            e["duration_ms"] = Int((duration * 1000).rounded())
            // AppKit's own view animations carry no curve: they run on the NSAnimationContext's (Motion.run sets it).
            let timing = a.timingFunction ?? group?.timing
                ?? (a is CASpringAnimation ? nil : txTiming ?? siteTiming ?? NSAnimationContext.current.timingFunction)
            e["curve"] = curve(timing)
            if a.beginTime > 0 {
                let delay = (a.beginTime - layer.convertTime(CACurrentMediaTime(), from: nil)) * 1000
                e["delay_ms"] = Int(max(0, delay).rounded())
            }
            if a.repeatCount > 0 { e["repeat"] = a.repeatCount == .infinity ? "forever" : "\(a.repeatCount)" }
            if a.autoreverses { e["autoreverses"] = true }
            e["spring"] = NSNull()
            if let p = a as? CAPropertyAnimation {
                let keyPath = (p.keyPath ?? "").isEmpty ? (key ?? "") : p.keyPath!
                e["key"] = keyPath
                if let s = a as? CASpringAnimation {
                    e["spring"] = ["mass": round(s.mass), "stiffness": round(s.stiffness), "damping": round(s.damping),
                                   "initialVelocity": round(s.initialVelocity), "settling_ms": Int((s.settlingDuration * 1000).rounded())]
                    if a.duration == 0 { e["duration_ms"] = Int((s.settlingDuration * 1000).rounded()) }
                }
                if let b = a as? CABasicAnimation {
                    e["from"] = b.fromValue == nil ? value(presentationFrom) : value(b.fromValue)
                    if b.fromValue == nil { e["from_source"] = "presentation" }
                    if let to = b.toValue {
                        e["to"] = value(to)
                    } else if let by = b.byValue {
                        e["by"] = value(by)
                    } else {
                        e["to"] = NSNull()
                        // The model holds the target once this change is over (before any completion resets it).
                        let index = events.count
                        pending.append(Pending(layer: layer, keyPath: keyPath, index: index))
                        DispatchQueue.main.async { resolveLayers() }
                    }
                } else if let k = a as? CAKeyframeAnimation {
                    e["keyframes"] = ["values": (k.values ?? []).map(value),
                                      "keyTimes": k.keyTimes.map { $0.map { round(CGFloat($0.doubleValue)) } } ?? NSNull(),
                                      "calculationMode": k.calculationMode.rawValue,
                                      "curves": (k.timingFunctions ?? []).map(curve)] as [String: Any]
                }
            } else if let t = a as? CATransition {
                e["transition"] = ["type": t.type.rawValue, "subtype": t.subtype?.rawValue ?? NSNull()] as [String: Any]
            }
            events.append(e)
        }
        add(anim, group: nil)
    }

    /// An `animator()` change to a layout constraint: AppKit steps the constant itself, so no layer animation shows
    /// it. Most slides (sidebar, page card) are these.
    fileprivate static func recordConstraint(_ c: NSLayoutConstraint, key: String) {
        guard isRecording, key == "constant" else { return }
        // Named after the view that moves: of a view and its container, the view.
        var picked = (c.firstItem as? NSView) ?? (c.secondItem as? NSView)
        if let first = c.firstItem as? NSView, let second = c.secondItem as? NSView, second.superview === first { picked = second }
        guard let view = picked, let layer = view.layer ?? view.superview?.layer,
              let (_, owner) = identify(view.layer != nil ? layer : layer) else { return }
        let node = ids[ObjectIdentifier(view)] ?? owner
        func attr(_ a: NSLayoutConstraint.Attribute) -> String {
            switch a {
            case .leading: "leading"; case .trailing: "trailing"; case .top: "top"; case .bottom: "bottom"
            case .left: "left"; case .right: "right"; case .width: "width"; case .height: "height"
            case .centerX: "centerX"; case .centerY: "centerY"; default: "attr-\(a.rawValue)"
            }
        }
        var other = ""
        if let second = c.secondItem as? NSView, second !== view { other = " to " + (ids[ObjectIdentifier(second)] ?? "?") + "." + attr(c.secondAttribute) }
        else if let first = c.firstItem as? NSView, first !== view { other = " from " + (ids[ObjectIdentifier(first)] ?? "?") + "." + attr(c.firstAttribute) }
        let ctx = NSAnimationContext.current
        let mine = view === (c.firstItem as? NSView)
        events.append(["t_ms": stepMs, "step": step, "site": site ?? caller(), "node": node, "layer_key": NSNull(),
                       "key": "constraint." + attr(mine ? c.firstAttribute : c.secondAttribute) + other,
                       "from": round(c.constant), "to": NSNull(), "unit": "pt",
                       "duration_ms": Int((ctx.duration * 1000).rounded()), "curve": curve(ctx.timingFunction), "spring": NSNull()])
        pendingConstraints.append(PendingConstraint(constraint: c, index: events.count - 1))
    }

    /// A display-link spring (critically damped, no bounce) that moves something without Core Animation.
    static func spring(_ view: NSView, key: String, from: CGFloat, to: CGFloat, periodMs: Double,
                       velocity: CGFloat = 0, unit: String, file: StaticString = #fileID, line: UInt = #line) {
        guard isRecording else { return }
        var node = "?"
        if let layer = view.layer, let (_, id) = identify(layer) { node = id }
        guard periodMs > 0 else {   // Reduce Motion: it jumps
            events.append(["t_ms": stepMs, "step": step, "site": "\(("\(file)" as NSString).lastPathComponent):\(line)",
                           "node": node, "layer_key": NSNull(), "key": key, "unit": unit, "from": round(from, 4),
                           "to": round(to, 4), "curve": "instant", "duration_ms": 0, "spring": NSNull()])
            return
        }
        let omega = 2 * Double.pi / (periodMs / 1000)
        events.append(["t_ms": stepMs, "step": step, "site": "\(("\(file)" as NSString).lastPathComponent):\(line)",
                       "node": node, "layer_key": NSNull(), "key": key, "unit": unit,
                       "from": round(from, 4), "to": round(to, 4), "curve": "spring",
                       "duration_ms": NSNull(),
                       "spring": ["kind": "critically-damped (display link)", "period_ms": periodMs,
                                  "mass": 1, "stiffness": round(CGFloat(omega * omega), 2), "damping": round(CGFloat(2 * omega), 3),
                                  "initialVelocity": round(velocity, 4), "settles": "within 0.001 of the target at under 0.01/s"] as [String: Any]])
    }

    /// For animations not started through `Motion`: the first Birch function on the stack.
    private static func caller() -> Any {
        for line in Thread.callStackSymbols.dropFirst(2) {
            guard let r = line.range(of: "$s6Sorrel") else { continue }
            let mangled = String(line[r.lowerBound...].prefix { !$0.isWhitespace })
            if mangled.contains("MotionLog") { continue }
            return "func " + demangle(mangled)
        }
        return "appkit"
    }

    private static func demangle(_ s: String) -> String {
        typealias Fn = @convention(c) (UnsafePointer<CChar>?, Int, UnsafeMutablePointer<CChar>?, UnsafeMutablePointer<Int>?, UInt32) -> UnsafeMutablePointer<CChar>?
        guard let sym = dlsym(UnsafeMutableRawPointer(bitPattern: -2), "swift_demangle") else { return s }
        let fn = unsafeBitCast(sym, to: Fn.self)
        guard let out = s.withCString({ fn($0, strlen($0), nil, nil, 0) }) else { return s }
        defer { free(out) }
        // "Sorrel.SidebarView.applyTheme(Sorrel.Theme) -> ()": keep the type and function name.
        let full = String(cString: out)
        let head = full.components(separatedBy: "(").first ?? full
        return head.replacingOccurrences(of: "Sorrel.", with: "")
    }

    // MARK: Values

    private static func round(_ x: CGFloat, _ places: Int = 4) -> Double { LookTree.round(x, places) }

    static func curve(_ t: CAMediaTimingFunction?) -> Any {
        guard let t else { return "default" }
        var p = [Float](repeating: 0, count: 4)
        var c1 = [Float](repeating: 0, count: 2), c2 = [Float](repeating: 0, count: 2)
        t.getControlPoint(at: 1, values: &c1); t.getControlPoint(at: 2, values: &c2)
        p = [c1[0], c1[1], c2[0], c2[1]]
        let named: [(String, CAMediaTimingFunction)] = [
            ("settle", Motion.settle), ("leave", Motion.leave), ("glide", Motion.glide),
            ("linear", CAMediaTimingFunction(name: .linear)), ("easeIn", CAMediaTimingFunction(name: .easeIn)),
            ("easeOut", CAMediaTimingFunction(name: .easeOut)), ("easeInEaseOut", CAMediaTimingFunction(name: .easeInEaseOut)),
            ("default", CAMediaTimingFunction(name: .default)),
        ]
        for (name, f) in named {
            var a = [Float](repeating: 0, count: 2), b = [Float](repeating: 0, count: 2)
            f.getControlPoint(at: 1, values: &a); f.getControlPoint(at: 2, values: &b)
            if zip([a[0], a[1], b[0], b[1]], p).allSatisfy({ abs($0 - $1) < 1e-4 }) { return name }
        }
        return p.map { round(CGFloat($0)) }
    }

    static func value(_ v: Any?) -> Any {
        guard let v else { return NSNull() }
        if let n = v as? NSNumber { return round(CGFloat(n.doubleValue)) }
        if CFGetTypeID(v as CFTypeRef) == CGColor.typeID { return LookTree.hex((v as! CGColor)) }
        if let c = v as? NSColor { return LookTree.hex(c.cgColor) }
        if let val = v as? NSValue {
            let type = String(cString: val.objCType)
            if type.contains("CGPoint") { let p = val.pointValue; return [round(p.x), round(p.y)] }
            if type.contains("CGSize") { let s = val.sizeValue; return [round(s.width), round(s.height)] }
            if type.contains("CGRect") { let r = val.rectValue; return [round(r.minX), round(r.minY), round(r.width), round(r.height)] }
            if type.contains("CATransform3D") {
                let t = val.caTransform3DValue
                if CATransform3DIsAffine(t) {
                    let a = CATransform3DGetAffineTransform(t)
                    return ["affine": [a.a, a.b, a.c, a.d, a.tx, a.ty].map { round($0) }]
                }
                return ["m": [t.m11, t.m12, t.m21, t.m22, t.m41, t.m42, t.m43, t.m34].map { round($0) }]
            }
            return "\(type)"
        }
        if let a = v as? [Any] { return a.map(value) }
        return "\(type(of: v))"
    }
}

extension NSLayoutConstraint {
    /// Swapped with animation(forKey:) while the motion log is installed (test build only): the animator asks for
    /// this just before it starts moving `constant`.
    @objc func sorrelMotionLog_animation(forKey key: NSAnimatablePropertyKey) -> Any? {
        MotionLog.recordConstraint(self, key: key)
        return sorrelMotionLog_animation(forKey: key)
    }
}

extension CALayer {
    /// Swapped with add(_:forKey:) while the motion log is installed (test build only).
    @objc func sorrelMotionLog_add(_ anim: CAAnimation, forKey key: String?) {
        guard MotionLog.isRecording else { sorrelMotionLog_add(anim, forKey: key); return }
        let from = (anim as? CABasicAnimation)?.fromValue == nil
            ? (anim as? CAPropertyAnimation).flatMap { a in (presentation() ?? self).value(forKeyPath: (a.keyPath ?? "").isEmpty ? (key ?? "") : a.keyPath!) }
            : nil
        sorrelMotionLog_add(anim, forKey: key)   // the original, after the swap
        // Core Animation fills in the transaction's duration and curve as it adds: record the copy it keeps.
        MotionLog.record(self, key.flatMap { animation(forKey: $0) } ?? anim, key: key, presentationFrom: from)
    }
}

/// SORREL_MOTIONDUMP=<scratch dir> (docs/visual-reference.md, step 2): runs each interaction scenario through the
/// real handlers on the synthetic fixture, records what moves (MotionLog) and writes `motion-<scenario>.json`, then
/// the same with Reduce Motion forced on (`motion-<scenario>.reduced.json`), and `motion.md`, a table of it all.
/// Test build with SORREL_HOME only. `t_ms` is each step's place in the script (not measured), so runs repeat.
enum MotionDump {
    struct Step { let label: String; let wait: TimeInterval; let run: () -> Void }
    struct Scenario {
        let name: String
        var prepare: () -> Void = {}
        let steps: [Step]
        var cleanup: () -> Void = {}
    }

    static func run(dir path: String, app: AppDelegate, log: @escaping (String) -> Void) {
        guard isTestBuild, isTestProfile else { log("motiondump: refused (test build with SORREL_HOME only)"); return }
        let dir = URL(fileURLWithPath: path, isDirectory: true)
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        let m = app.main!
        m.window?.setContentSize(LookDump.size)
        NSApp.appearance = NSAppearance(named: .aqua)
        let fx = VisualFixture(m)
        // SORREL_MOTIONONLY=<prefix>[,<prefix>…] runs only the scenarios whose names start with one of them.
        let only = ProcessInfo.processInfo.environment["SORREL_MOTIONONLY"]?.split(separator: ",").map(String.init)
        let scenarios = makeScenarios(m, fx).filter { s in only.map { $0.contains { s.name.hasPrefix($0) } } ?? true }
        var queue: [(TimeInterval, () -> Void)] = []
        var tables: [(String, [[String: Any]], [Step])] = []
        for reduced in [false, true] {
            queue.append((0.2, { Motion.forcedReduced = reduced }))
            for s in scenarios {
                queue.append((0.3, {
                    m.debugSetSidebar("pinned")
                    m.store.switchSpace(to: fx.space)
                    m.store.select(fx.selected)
                    s.prepare()
                }))
                var t = 0
                for (k, step) in s.steps.enumerated() {
                    let at = t
                    queue.append((k == 0 ? 0.9 : 0, {
                        if k == 0 { MotionLog.start() }
                        MotionLog.beginStep(k, atMs: at)
                        step.run()
                    }))
                    queue.append((step.wait, {}))
                    t += Int((step.wait * 1000).rounded())
                }
                queue.append((0, {
                    let events = MotionLog.stop()
                    let file = "motion-" + s.name + (reduced ? ".reduced" : "") + ".json"
                    write(s, events: events, reduced: reduced, to: dir.appendingPathComponent(file))
                    if !reduced { tables.append((s.name, events, s.steps)) }
                    log("motiondump: \(file) events=\(events.count)")
                }))
                queue.append((0, s.cleanup))
            }
        }
        func next() {
            guard !queue.isEmpty else {
                Motion.forcedReduced = nil
                writeTable(tables, to: dir.appendingPathComponent("motion.md"))
                log("motiondump: motion.md scenarios=\(tables.count)")
                log("motiondump: done version=\(LookDump.visualVersion)")
                NSApp.terminate(nil)
                return
            }
            let (delay, f) = queue.removeFirst()
            DispatchQueue.main.asyncAfter(deadline: .now() + delay) { f(); next() }
        }
        log("motiondump: \(scenarios.count) scenarios, normal and reduced motion")
        next()
    }

    /// JSON has no NaN or infinity: those become strings.
    static func finite(_ o: Any) -> Any {
        if let d = o as? [String: Any] { return d.mapValues(finite) }
        if let a = o as? [Any] { return a.map(finite) }
        if let x = o as? Double, !x.isFinite { return "\(x)" }
        if let n = o as? NSNumber, CFNumberIsFloatType(n), !n.doubleValue.isFinite { return "\(n.doubleValue)" }
        return o
    }

    private static func compact(_ o: Any) -> String {
        let d = (try? JSONSerialization.data(withJSONObject: finite(o), options: [.sortedKeys, .withoutEscapingSlashes, .fragmentsAllowed])) ?? Data()
        return shortestNumbers(String(decoding: d, as: UTF8.self))
    }

    /// JSONSerialization sometimes writes 0.98 as 0.97999999999999998; put back the shortest form.
    static func shortestNumbers(_ json: String) -> String {
        let re = try! NSRegularExpression(pattern: ##"(?<![\w."#])-?[0-9]+\.[0-9]{7,}(e-?[0-9]+)?"##)
        let ns = json as NSString
        var out = "", last = 0
        for m in re.matches(in: json, range: NSRange(location: 0, length: ns.length)) {
            out += ns.substring(with: NSRange(location: last, length: m.range.location - last))
            let text = ns.substring(with: m.range)
            out += Double(text).map { "\($0)" } ?? text
            last = m.range.location + m.range.length
        }
        return out + ns.substring(from: last)
    }

    private static func write(_ s: Scenario, events: [[String: Any]], reduced: Bool, to url: URL) {
        var t = 0
        let steps: [[String: Any]] = s.steps.enumerated().map { k, step in
            defer { t += Int((step.wait * 1000).rounded()) }
            return ["step": k, "t_ms": t, "action": step.label, "wait_ms": Int((step.wait * 1000).rounded())]
        }
        let top: [String: Any] = ["visual_version": LookDump.visualVersion, "scenario": s.name, "reduced_motion": reduced,
                                  "generated_by": "SORREL_MOTIONDUMP (Sources/Sorrel/MotionDump.swift)"]
        var head = compact(top)
        head.removeLast()
        let text = head + ",\"steps\":[\n" + steps.map { "  " + compact($0) }.joined(separator: ",\n")
            + "\n],\"events\":[\n" + events.map { "  " + compact($0) }.joined(separator: ",\n") + "\n]}\n"
        try? Data(text.utf8).write(to: url, options: .atomic)
    }

    /// One table: interaction -> what moves -> duration -> curve. Rows that differ only by which row/tile moved
    /// are folded into one ("sidebar.outline.row.* ×5").
    private static func writeTable(_ all: [(String, [[String: Any]], [Step])], to url: URL) {
        var md = """
        # Birch motion (Mac edition)

        Generated by `SORREL_MOTIONDUMP` (Sources/Sorrel/MotionDump.swift); do not edit by hand. Visual version \(LookDump.visualVersion).
        Per scenario and step: what moved (node id as in the look-*.json files, then the animated key), how long,
        and the curve. `settle` = cubic-bezier(0.22, 1, 0.36, 1), `leave` = (0.4, 0, 1, 1), `glide` = (0.4, 0, 0.2, 1).
        Display-link springs are critically damped (no bounce); their period is given. The exact values, the
        Reduce Motion runs and the source line of each animation are in the motion-*.json files beside this one.

        """
        func pattern(_ id: String) -> String {
            id.replacingOccurrences(of: #"\.(row|[0-9]+)\.[0-9]+"#, with: ".$1.*", options: .regularExpression)
                .replacingOccurrences(of: #"\[[0-9]+\]"#, with: "[*]", options: .regularExpression)
        }
        for (name, events, steps) in all {
            md += "\n## \(name)\n\n"
            guard !events.isEmpty else { md += "Nothing animates.\n"; continue }
            md += "| Step | Moves | Key | Duration | Curve | Delay | Source |\n|---|---|---|---|---|---|---|\n"
            var rows: [String] = []
            var counts: [String: Int] = [:]
            for e in events {
                let step = e["step"] as? Int ?? 0
                let label = steps.indices.contains(step) ? steps[step].label : "\(step)"
                let node = pattern(e["node"] as? String ?? "?")
                let key = (e["key"] as? String) ?? (e["layer_key"] as? String) ?? "?"
                var curve = e["curve"].map { $0 is String ? $0 as! String : compact($0) } ?? ""
                var duration = (e["duration_ms"] as? Int).map { "\($0) ms" } ?? "-"
                if let sp = e["spring"] as? [String: Any] {
                    if let p = sp["period_ms"] { curve = "spring, period \(p) ms"; duration = "until settled" }
                    else { curve = "spring \(compact(sp))" }
                }
                let delay = (e["delay_ms"] as? Int).map { "\($0) ms" } ?? ""
                let site = (e["site"] as? String) ?? ""
                let row = "| \(label) | `\(node)` | \(key) | \(duration) | \(curve) | \(delay) | \(site) |"
                if counts[row] == nil { rows.append(row) }
                counts[row, default: 0] += 1
            }
            for r in rows {
                let n = counts[r]!
                md += n > 1 ? r.replacingOccurrences(of: "` |", with: "` ×\(n) |", options: [], range: r.range(of: "` |")) + "\n" : r + "\n"
            }
        }
        try? Data(md.utf8).write(to: url, options: .atomic)
    }

    // MARK: Scenarios

    private static func makeScenarios(_ m: MainWindowController, _ fx: VisualFixture) -> [Scenario] {
        let store = m.store
        let sidebar = m.sidebar
        func key(_ code: UInt16, _ flags: NSEvent.ModifierFlags, type: NSEvent.EventType = .keyDown) {
            let tab = code == 48 ? "\t" : ""
            if let e = NSEvent.keyEvent(with: type, location: .zero, modifierFlags: flags, timestamp: 0,
                                        windowNumber: m.window!.windowNumber, context: nil, characters: tab,
                                        charactersIgnoringModifiers: tab, isARepeat: false, keyCode: code) { NSApp.sendEvent(e) }
        }
        func after(_ s: TimeInterval, _ f: @escaping () -> Void) { DispatchQueue.main.asyncAfter(deadline: .now() + s, execute: f) }
        var made: Item?
        var download: DownloadRecord?
        let delay = Settings.current.sidebarHideDelay
        return [
            Scenario(name: "space-switch.click", steps: [
                Step(label: "click the second space icon", wait: 1.2) { sidebar.debugSpaceMouse(.leftMouseDown, icon: 1); sidebar.debugSpaceMouse(.leftMouseUp, icon: 1) },
                Step(label: "click the first space icon", wait: 1.2) { sidebar.debugSpaceMouse(.leftMouseDown, icon: 0); sidebar.debugSpaceMouse(.leftMouseUp, icon: 0) },
            ]),
            Scenario(name: "space-switch.swipe", steps: [
                Step(label: "two-finger swipe left (next space)", wait: 1.4) {
                    sidebar.debugSwipe(dx: -20, phase: 1)
                    for i in 1...7 { after(0.016 * Double(i)) { sidebar.debugSwipe(dx: -20, phase: 2) } }
                    after(0.016 * 8) { sidebar.debugSwipe(dx: 0, phase: 4) }
                },
                Step(label: "two-finger swipe right (back)", wait: 1.4) {
                    sidebar.debugSwipe(dx: 20, phase: 1)
                    for i in 1...7 { after(0.016 * Double(i)) { sidebar.debugSwipe(dx: 20, phase: 2) } }
                    after(0.016 * 8) { sidebar.debugSwipe(dx: 0, phase: 4) }
                },
            ]),
            Scenario(name: "space-switch.scrub", steps: [
                Step(label: "press the first icon and drag to the third", wait: 0.6) {
                    sidebar.debugSpaceMouse(.leftMouseDown, icon: 0)
                    for (i, (icon, dx)) in [(0, 6.0), (1, 0.0), (2, 0.0)].enumerated() {
                        after(0.1 * Double(i + 1)) { sidebar.debugSpaceMouse(.leftMouseDragged, icon: icon, dx: dx) }
                    }
                },
                Step(label: "let go", wait: 1.2) { sidebar.debugSpaceMouse(.leftMouseUp, icon: 2) },
            ], cleanup: { store.switchSpace(to: fx.space) }),
            Scenario(name: "sidebar.hide-show", steps: [
                Step(label: "hide the sidebar (⌘S)", wait: 1.0) { Commands.shared.run("sidebar.toggle") },
                Step(label: "show the sidebar (⌘S)", wait: 1.0) { Commands.shared.run("sidebar.toggle") },
            ], cleanup: { m.debugSetSidebar("pinned"); store.sidebarCollapsed = false }),
            Scenario(name: "sidebar.peek", prepare: { m.debugSetSidebar("hidden") }, steps: [
                Step(label: "cursor reaches the left edge (peek in)", wait: 1.0) {
                    m.debugCursor = NSPoint(x: 1, y: 400)
                    m.root.onMouseMoved?(NSPoint(x: 1, y: 400))
                },
                Step(label: "cursor leaves the sidebar (peek out after the hide delay)", wait: delay + 1.0) {
                    m.debugCursor = NSPoint(x: 900, y: 400)
                },
            ], cleanup: { m.debugCursor = nil; m.debugSetSidebar("pinned") }),
            Scenario(name: "tab.new-select-close", steps: [
                Step(label: "new tab", wait: 0.9) { made = store.newTab(url: "birch://spec-new", title: "New tab") },
                Step(label: "select another tab", wait: 0.9) { store.select(fx.other) },
                Step(label: "close the new tab", wait: 0.9) { if let made { store.close(made) } },
            ], cleanup: { made = nil }),
            Scenario(name: "folder.expand-collapse", steps: [
                Step(label: "expand a folder", wait: 0.9) { store.setExpanded(fx.closedFolder, true) },
                Step(label: "collapse it", wait: 0.9) { store.setExpanded(fx.closedFolder, false) },
            ]),
            Scenario(name: "tab.reorder", steps: [
                Step(label: "move the last tab to second place", wait: 0.9) { store.move(fx.today[4], to: .today(fx.space), index: 1) },
                Step(label: "move it back", wait: 0.9) { store.move(fx.today[4], to: .today(fx.space), index: 5) },
            ]),
            Scenario(name: "commandbar.open-type-close", prepare: {
                let words = ["nephrology", "nephron", "nephritis", "nephrotic syndrome", "nephrolithiasis"]
                m.commandBar.debugSuggest = { q in words.filter { $0.hasPrefix(q.lowercased()) } }
            }, steps: [
                Step(label: "open (⌘T)", wait: 0.8) { m.commandBar.present(.newTab) },
                Step(label: "type \"n\"", wait: 0.6) { m.commandBar.debugSetText("n") },
                Step(label: "type \"ne\"", wait: 0.6) { m.commandBar.debugSetText("ne") },
                Step(label: "type \"neph\"", wait: 0.6) { m.commandBar.debugSetText("neph") },
                Step(label: "type \"nephri\"", wait: 0.6) { m.commandBar.debugSetText("nephri") },
                Step(label: "close (Esc)", wait: 0.8) { m.commandBar.dismiss() },
            ], cleanup: { m.commandBar.debugSuggest = nil }),
            Scenario(name: "tabswitcher.open-cycle-dismiss", prepare: {
                store.select(fx.today[4]); store.select(fx.pinned[0]); store.select(fx.other); store.select(fx.selected)
            }, steps: [
                Step(label: "Control-Tab (open)", wait: 0.8) { key(48, [.control]) },
                Step(label: "Tab again (cycle)", wait: 0.8) { key(48, [.control]) },
                Step(label: "release Control (dismiss)", wait: 0.8) { key(59, [], type: .flagsChanged) },
            ]),
            Scenario(name: "peek.open-close", steps: [
                Step(label: "open a link preview", wait: 1.0) { m.showPeek(URL(string: "birch://spec-peek")!, profileID: nil) },
                Step(label: "close it (Esc)", wait: 1.0) { m.dismissPeek() },
            ]),
            Scenario(name: "peek.open-expand", steps: [
                Step(label: "open a link preview", wait: 1.0) { m.showPeek(URL(string: "birch://spec-peek")!, profileID: nil) },
                Step(label: "expand it into a tab (⌘O)", wait: 1.0) { m.expandPeek() },
            ], cleanup: { if let t = store.selected, t !== fx.selected { store.close(t) } }),
            Scenario(name: "split.open-close", steps: [
                Step(label: "split with another tab", wait: 1.0) { _ = store.makeSplit(fx.selected, with: fx.other) },
                Step(label: "separate (⌃⇧-)", wait: 1.0) { store.unsplit(store.unit(fx.selected)) },
            ], cleanup: { store.select(fx.selected) }),
            Scenario(name: "library.open-close", steps: [
                Step(label: "open the Library", wait: 0.9) { sidebar.toggleLibrary() },
                Step(label: "close it", wait: 0.9) { sidebar.toggleLibrary() },
            ]),
            Scenario(name: "theme-editor.open-close", steps: [
                Step(label: "open Customize Space", wait: 1.0) { sidebar.showThemeEditor() },
                Step(label: "close it", wait: 1.0) { (LookTree.property(sidebar, "themePopover") as NSPopover?)?.close() },
            ]),
            Scenario(name: "toast.in-out", steps: [
                Step(label: "show a toast (it leaves by itself after 2.6 s)", wait: 3.4) { m.showToast("Copied the link") },
            ]),
            Scenario(name: "download.flight", steps: [
                Step(label: "a download starts", wait: 2.5) {
                    let r = DownloadRecord(file: URL(fileURLWithPath: "/private/tmp/birch-look/Pharmacology Notes.pdf"),
                                           started: Date(timeIntervalSince1970: 0))
                    r.total = 30_000_000; r.received = 12_000_000; r.fraction = 0.4
                    download = r
                    _ = m.downloadStarted(r, in: fx.selected.page?.webView)
                    Engine.shared.debugAddDownload(r)
                },
                Step(label: "it finishes", wait: 3.5) {
                    download?.state = .done; download?.fraction = 1; download?.received = 30_000_000
                    NotificationCenter.default.post(name: .sorrelDownloads, object: nil)
                },
            ], cleanup: { Engine.shared.clearFinishedDownloads(); download = nil }),
            Scenario(name: "findbar.show-hide", steps: [
                Step(label: "find on page (⌘F)", wait: 0.9) { if let wv = fx.selected.page?.webView { m.card.findBar.open(for: wv) } },
                Step(label: "close it (Esc)", wait: 0.9) { m.card.findBar.close() },
            ]),
        ]
    }
}
