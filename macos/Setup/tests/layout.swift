// SPDX-License-Identifier: MIT
// Finder must see one logical canvas even when it chooses the Retina representation.
import AppKit
import UniformTypeIdentifiers

let data = try Data(contentsOf: URL(fileURLWithPath: CommandLine.arguments[1]))
let variant = CommandLine.arguments.last
let current = variant == "link" || variant == "compact" || variant == "two"
let canvas = current ? NSSize(width: 912, height: 404) : NSSize(width: variant == "visual" ? 744 : 888, height: 600)
let representations = NSBitmapImageRep.imageReps(with: data)
precondition(NSImage(data: data)?.size == canvas && representations.count == 2)
for (index, rep) in representations.enumerated() {
    let scale = index + 1
    precondition(rep.size == canvas && rep.pixelsWide == Int(canvas.width) * scale &&
                 rep.pixelsHigh == Int(canvas.height) * scale, "Finder background scale mismatch")
    if variant == "visual" { continue }
    // Check the orange outline around the action shown in the illustration.
    let bitmap = rep as! NSBitmapImageRep
    func color(_ x: Int, _ y: Int) -> NSColor {
        bitmap.colorAt(x: x * scale, y: y * scale)!.usingColorSpace(.sRGB)!
    }
    let ring = current ? color(729, 245) : color(59, 227)
    precondition(ring.redComponent > 0.8 && ring.blueComponent < 0.4,
                 "Missing action highlight")
}
print("PASS one Finder canvas, \(Int(canvas.width)) × \(Int(canvas.height)) pt, 1× and 2×")

if current {
    let link = URL(fileURLWithPath: CommandLine.arguments[2]).standardizedFileURL
    let info = try link.resourceValues(forKeys: [.contentTypeKey, .localizedNameKey])
    precondition(info.contentType?.identifier == "com.apple.generic-internet-location")
    precondition(info.localizedName == "Privacy & Security")
    // Inspect the actual Finder icon on the mounted image. Checking the
    // source artwork alone misses lost resource forks after conversion.
    let side = variant == "compact" ? 88 : 128
    let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: side, pixelsHigh: side,
        bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
        colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    NSGraphicsContext.saveGraphicsState()
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: rep)!
    NSWorkspace.shared.icon(forFile: link.path).draw(in: NSRect(x: 0, y: 0, width: side, height: side))
    NSGraphicsContext.restoreGraphicsState()
    let edge = rep.colorAt(x: 4, y: variant == "compact" ? 44 : 83)!.usingColorSpace(.sRGB)!
    precondition(edge.alphaComponent > 0.9 && edge.greenComponent - edge.redComponent > 0.22,
                 "Missing Finder button icon")
    if variant == "link" {
        // The painted margins must match the background, including after
        // the custom Finder icon has been encoded and converted to UDZO.
        let background = representations[0] as! NSBitmapImageRep
        let panel = background.colorAt(x: 679, y: 80)!.usingColorSpace(.sRGB)!
        var foreground = NSRect.null
        for y in 0..<side {
            for x in 0..<side {
                let pixel = rep.colorAt(x: x, y: y)!.usingColorSpace(.sRGB)!
                if y < 38 {
                    precondition(pixel.alphaComponent < 0.01, "The shortcut obscures the step 2 heading")
                    continue
                }
                precondition(pixel.alphaComponent >= 0.99, "Transparent gap around the shortcut")
                let delta = max(abs(pixel.redComponent - panel.redComponent),
                                abs(pixel.greenComponent - panel.greenComponent),
                                abs(pixel.blueComponent - panel.blueComponent))
                if delta > 0.04 {
                    foreground = foreground.union(NSRect(x: x, y: y, width: 1, height: 1))
                }
            }
        }
        precondition(foreground.width == 128 && (60...61).contains(Int(foreground.minY))
                     && (105...106).contains(Int(foreground.maxY)), "Unexpected settings button shape")
        print("PASS unobstructed heading, matching panel color and 128 × 44 pt button")
    } else if variant == "compact" {
        let painted = (0..<side).reduce(0) { count, y in
            count + (0..<side).filter { rep.colorAt(x: $0, y: y)!.alphaComponent >= 0.5 }.count
        }
        precondition(Double(painted) / Double(side * side) > 0.94 && rep.colorAt(x: 0, y: 0)!.alphaComponent < 0.15)
    }
    print("PASS native settings link and custom button")
}
