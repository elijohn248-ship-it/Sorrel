// Renders the app icon's .iconset folder from its two SVG masters.
// Usage: swift tools/make-icon.swift <out.iconset>      (run from the repo root)
//        then: iconutil -c icns <out.iconset> -o Resources/AppIcon.icns
//
// The mark (2026-12-24, Aureo): four doorways one behind another on a plum wall, golden light falling
// through them all and out across the floor. Every doorway is the outer one scaled towards one vanishing
// point; the outer one's height : width is the golden ratio. Edit the SVGs, not the .icns:
//   Resources/logo.svg        64 px and up
//   Resources/logo-small.svg  below 64 px: three doorways, larger, so they stay apart
// (Until 2026-12-24 the mark was a green birch leaf, drawn in code here; see git history.)
import AppKit

guard CommandLine.arguments.count == 2 else {
    print("usage: swift tools/make-icon.swift <out.iconset>")
    exit(1)
}

func master(_ path: String) -> NSImage {
    guard let image = NSImage(contentsOfFile: path) else {
        print("make-icon: cannot read \(path) (run from the repo root)")
        exit(1)
    }
    return image
}
let large = master("Resources/logo.svg"), small = master("Resources/logo-small.svg")

func render(_ px: Int) -> Data {
    let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: px, pixelsHigh: px, bitsPerSample: 8,
                               samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
                               colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    NSGraphicsContext.saveGraphicsState()
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: rep)
    (px < 64 ? small : large).draw(in: NSRect(x: 0, y: 0, width: px, height: px))
    NSGraphicsContext.restoreGraphicsState()
    return rep.representation(using: .png, properties: [:])!
}

let out = URL(fileURLWithPath: CommandLine.arguments[1])
try FileManager.default.createDirectory(at: out, withIntermediateDirectories: true)
for base in [16, 32, 128, 256, 512] {
    // No 1x 16 or 32 px image: macOS 27 puts a grey frame round those, and draws the bigger ones clean.
    if base > 32 { try render(base).write(to: out.appendingPathComponent("icon_\(base)x\(base).png")) }
    try render(base * 2).write(to: out.appendingPathComponent("icon_\(base)x\(base)@2x.png"))
}
