// SPDX-License-Identifier: MIT
// Finder must see one logical canvas even when it chooses the Retina representation.
import AppKit
import UniformTypeIdentifiers

let data = try Data(contentsOf: URL(fileURLWithPath: CommandLine.arguments[1]))
let variant = CommandLine.arguments.last
let prominentLaunch = variant == "link"
let threeSteps = prominentLaunch || variant == "inline"
let current = threeSteps || variant == "classic" || variant == "compact" || variant == "two"
let canvas = current ? NSSize(width: 912, height: prominentLaunch ? 456 : 404)
                     : NSSize(width: variant == "visual" ? 744 : 888, height: 600)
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
    let ring = current ? color(729, prominentLaunch ? 271 : 245) : color(59, 227)
    precondition(ring.redComponent > 0.8 && ring.blueComponent < 0.4,
                 "Missing action highlight")
    if threeSteps {
        // The outside badges move slightly with system font metrics.
        var badges = [(80..<175, 26), (485..<610, 26)]
        if !prominentLaunch { badges.append((28..<126, 231)) }
        for (xs, top) in badges {
            var teal = 0
            for y in top..<(top + 25) {
                for x in xs {
                    let c = color(x, y)
                    if c.redComponent < 0.1 && c.greenComponent > 0.4 && c.blueComponent > 0.4 { teal += 1 }
                }
            }
            precondition(teal > 270, "Missing installation step at \(xs), \(top)")
        }
    }
    if prominentLaunch {
        // The enlarged number and first-launch heading must be visible even
        // with the path and status bars enabled (364 pt of usable height).
        let panel = color(32, 48)
        precondition(panel == color(484, 48) && panel == color(32, 310) && panel == color(233, 358),
                     "All three steps must share the same panel color")
        precondition(color(233, 236).redComponent > panel.redComponent + 0.03,
                     "Missing gap above the first-launch panel")
        let badge = (36..<80).filter {
            let c = color($0, 280)
            return c.redComponent < 0.1 && c.greenComponent > 0.4 && c.blueComponent > 0.4
        }
        precondition((badge.first ?? 80) <= 37 && (badge.last ?? 0) >= 78, "First-launch badge is too small")
        let headingRows = (252..<283).filter { y in
            (94..<425).contains { x in color(x, y).redComponent < 0.25 }
        }
        precondition(headingRows.count >= 20, "First-launch heading is missing or too small")
    }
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
    if threeSteps || variant == "classic" {
        // The painted margins must match the background, including after
        // the custom Finder icon has been encoded and converted to UDZO.
        let background = representations[0] as! NSBitmapImageRep
        let panel = background.colorAt(x: 679, y: 80)!.usingColorSpace(.sRGB)!
        let clearHeight = threeSteps ? 56 : 38
        var foreground = NSRect.null
        var whiteText = [0, 0]
        for y in 0..<side {
            for x in 0..<side {
                let pixel = rep.colorAt(x: x, y: y)!.usingColorSpace(.sRGB)!
                if y < clearHeight {
                    precondition(pixel.alphaComponent < 0.01, "The shortcut obscures its heading or trust reminder")
                    continue
                }
                precondition(pixel.alphaComponent >= 0.99, "Transparent gap around the shortcut")
                if (25..<94).contains(x) && (68..<98).contains(y) && pixel.redComponent > 0.8 {
                    whiteText[y < 83 ? 0 : 1] += 1
                }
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
        if threeSteps {
            precondition(whiteText.allSatisfy { $0 > 65 }, "Missing a line on the settings shortcut")
            print("PASS three step badges and two-line shortcut label")
        }
        print("PASS unobstructed heading, matching panel color and 128 × 44 pt button")
    } else if variant == "compact" {
        let painted = (0..<side).reduce(0) { count, y in
            count + (0..<side).filter { rep.colorAt(x: $0, y: y)!.alphaComponent >= 0.5 }.count
        }
        precondition(Double(painted) / Double(side * side) > 0.94 && rep.colorAt(x: 0, y: 0)!.alphaComponent < 0.15)
    }
    print("PASS native settings link and custom button")
}
