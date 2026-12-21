// SPDX-License-Identifier: MIT
// Finder owns the two draggable icons and their names. Draw only the layout
// below them. The raster size is twice the Finder window's size in points.
import AppKit

let args = CommandLine.arguments
#if SETUP_LAYOUT_PREVIEW
precondition(args.count == 5)
#else
precondition(args.count == 4)
#endif
let dim = NSSize(width: 640, height: 458)
let raster = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: 1280, pixelsHigh: 916,
    bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
    colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
raster.size = dim
let ctx = NSGraphicsContext(bitmapImageRep: raster)!
NSGraphicsContext.saveGraphicsState()
NSGraphicsContext.current = ctx

func color(_ hex: UInt32) -> NSColor {
    NSColor(srgbRed: CGFloat(hex >> 16) / 255, green: CGFloat((hex >> 8) & 255) / 255,
            blue: CGFloat(hex & 255) / 255, alpha: 1)
}

func box(_ x: CGFloat, _ y: CGFloat, _ width: CGFloat, _ height: CGFloat, _ r: CGFloat, _ fill: NSColor) {
    fill.setFill()
    NSBezierPath(roundedRect: NSRect(x: x, y: dim.height - y - height, width: width, height: height),
                 xRadius: r, yRadius: r).fill()
}

func type(_ text: String, _ x: CGFloat, _ y: CGFloat, _ font: CGFloat, _ weight: NSFont.Weight,
          _ ink: NSColor, center: Bool = false) {
    let attrs: [NSAttributedString.Key: Any] = [.font: NSFont.systemFont(ofSize: font, weight: weight),
                                                .foregroundColor: ink]
    let size = text.size(withAttributes: attrs)
    let pt = NSPoint(x: center ? x - size.width / 2 : x, y: dim.height - y - size.height)
    text.draw(at: pt, withAttributes: attrs)
}
let ink = color(0x15344B), accent = color(0x137677)
NSGradient(starting: color(0xF0FAFA), ending: color(0xFBFCFE))!.draw(
    in: NSRect(origin: .zero, size: dim), angle: -90)
type("Disk Bridge", 36, 27, 26, .semibold, ink)
box(453, 30, 151, 28, 14, color(0xE1F1F2))
type("macOS  ·  \(args[2]) (\(args[3]))", 528, 36, 12, .medium, accent, center: true)
box(36, 82, 568, 1, 0, color(0xD8EBEE))
for x in [CGFloat(167), 473] {
    box(x - 75, 114, 150, 150, 37, color(0xE3F1F4))
    box(x - 74, 115, 148, 148, 36, color(0xFBFDFE))
}
let arrow = NSBezierPath()
let baseline = dim.height - 189
arrow.move(to: NSPoint(x: 286, y: baseline))
arrow.line(to: NSPoint(x: 354, y: baseline))
arrow.move(to: NSPoint(x: 339, y: baseline + 15))
arrow.line(to: NSPoint(x: 354, y: baseline))
arrow.line(to: NSPoint(x: 339, y: baseline - 15))
arrow.lineWidth = 4
arrow.lineCapStyle = .round
arrow.lineJoinStyle = .round
accent.setStroke()
arrow.stroke()
box(36, 308, 568, 1, 0, color(0xD8EBEE))
type("拖到「应用程序」后打开，接入 NTFS 硬盘时再设置", 320, 325, 15, .medium, ink, center: true)
type("Drag to Applications and open. Set up when you connect an NTFS drive.", 320, 351, 13, .regular, color(0x476273), center: true)
box(36, 381, 568, 57, 12, color(0xEAF3F5))
type("若提示无法验证，先点「完成」。仅在信任来源时，到「隐私与安全性」查看。", 320, 391, 12, .medium, ink, center: true)
type("If blocked, click Done. Only if you trust the source, check Privacy & Security.", 320, 411, 12, .regular, color(0x39596B), center: true)
#if SETUP_LAYOUT_PREVIEW
// Preview only. Finder provides these icons and localized labels on the DMG.
let icons = [NSImage(contentsOfFile: args[4])!, NSWorkspace.shared.icon(forFile: "/Applications")]
for (i, x) in [CGFloat(167), 473].enumerated() {
    icons[i].draw(in: NSRect(x: x - 54, y: baseline - 54, width: 108, height: 108))
    type(["Disk Bridge", "应用程序"][i], x, 263, 13, .medium, ink, center: true)
}
#endif
NSGraphicsContext.restoreGraphicsState()
#if SETUP_LAYOUT_PREVIEW
try raster.representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: args[1]))
#else
try raster.tiffRepresentation!.write(to: URL(fileURLWithPath: args[1]))
#endif
