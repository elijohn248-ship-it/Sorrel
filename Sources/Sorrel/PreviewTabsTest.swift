import AppKit

extension AppDelegate {
    /// SORREL_PREVIEWTEST=peek|mini|private (run by tools/preview-tabs-test.py, which serves the pages, supplies the
    /// extension and judges what it reports): opens, closes and expands previews and mini windows, and presses the
    /// extension's button in between. Logs `preview:` steps, and `preview: app …=` for what only the app can see.
    func debugPreviewTest(_ part: String, base: String, log: @escaping (String) -> Void) {
        func page(_ name: String) -> URL { URL(string: "\(base)/page-\(name)")! }
        func step(_ name: String) { log("preview: \(name)") }
        func check(_ what: String, _ ok: Bool) { log("preview: app \(what)=\(ok)") }
        func click(_ name: String) {
            step(name)
            if let echo = Extensions.shared.entries.first(where: { $0.id == "added-preview-echo" }) { Extensions.shared.performAction(echo) }
        }
        var after = 0.0
        func then(_ seconds: Double, _ run: @escaping () -> Void) {
            DispatchQueue.main.asyncAfter(deadline: .now() + after, execute: run)
            after += seconds
        }
        let main = self.main!, store = main.store
        var under: Item!, front: ExtensionTab?
        then(2) { under = store.newTab(url: page("under").absoluteString) }
        switch part {
        case "peek":
            then(2) { main.showPeek(page("peek1"), profileID: nil) }
            then(1.5) { click("click in preview") }
            then(1) {
                front = main.peek?.page.extensionTab
                step("closed preview")
                main.dismissPeek()
                check("a closed preview keeps no tab", front != nil && main.frontExtensionTab === under.extensionTab)
            }
            then(1.5) { click("click after closing") }
            then(2) { main.showPeek(page("peek2"), profileID: nil) }
            then(1) {
                front = main.peek?.page.extensionTab
                step("expanded preview")
                main.expandPeek()
                check("the tab takes over the preview's", front != nil && store.selected?.extensionTab === front && front?.item === store.selected)
            }
            then(1.5) { click("click after expanding") }
            then(2) { main.showPeek(page("peek3"), profileID: nil) }
            then(1) { step("selected another tab"); store.select(under) }
            then(0) { check("the selected tab is in front", main.peek == nil && main.frontExtensionTab === under.extensionTab) }
        case "mini":
            var mini: MiniWindowController!
            then(2) { mini = MiniWindowController.present(url: page("mini1")) }
            then(1) { step("closed mini"); mini.close() }
            then(2) { mini = MiniWindowController.present(url: page("mini2")) }
            then(1) {
                front = mini.page.extensionTab
                step("expanded mini")
                mini.expand()
                check("the tab takes over the mini window's", front != nil && store.selected?.extensionTab === front)
                check("no mini window left", MiniWindowController.all.isEmpty)
            }
            then(1.5) { click("click after expanding") }
        default:
            var hidden: MainWindowController!
            then(2) { hidden = self.newPrivateWindow(url: page("private")) }
            then(2) { hidden.showPeek(page("privatepeek"), profileID: nil) }
            then(1) {
                check("a private preview has no tab for extensions", hidden.peek != nil && hidden.peek?.page.extensionTab == nil)
                hidden.dismissPeek()
            }
        }
        then(0) { step("done") }
    }
}
