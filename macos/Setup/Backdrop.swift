// SPDX-License-Identifier: MIT
// Render examples from local, offscreen AppKit controls. No screen capture,
// Finder automation, user window content or installation action is involved.
import AppKit

let args = CommandLine.arguments
#if SETUP_LAYOUT_PREVIEW
precondition(args.count == 6)
#else
precondition(args.count == 4)
#endif
let host = NSApplication.shared
host.setActivationPolicy(.prohibited)
host.appearance = NSAppearance(named: .aqua)
#if SETUP_LAYOUT_PREVIEW
let appIcon = NSImage(contentsOfFile: args[4])!
#endif
// Window height includes up to 124 pt of Finder controls.
#if SETUP_LAYOUT_PREVIEW
let dim = NSSize(width: 912, height: 400)
#else
let dim = NSSize(width: 912, height: 456)
#endif

func color(_ hex: UInt32) -> NSColor {
    NSColor(srgbRed: CGFloat(hex >> 16) / 255, green: CGFloat((hex >> 8) & 255) / 255,
            blue: CGFloat(hex & 255) / 255, alpha: 1)
}
let ink = color(0x15344B), accent = color(0x067A7B), muted = color(0x506879)
let pointer = color(0xEB622E)

func area(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat) -> NSRect {
    NSRect(x: x, y: dim.height - y - h, width: w, height: h)
}
func box(_ rect: NSRect, _ r: CGFloat, _ fill: NSColor) {
    fill.setFill()
    NSBezierPath(roundedRect: rect, xRadius: r, yRadius: r).fill()
}
func type(_ text: String, _ x: CGFloat, _ y: CGFloat, _ font: CGFloat, _ weight: NSFont.Weight,
          _ ink: NSColor, center: Bool = false) {
    let attrs: [NSAttributedString.Key: Any] = [.font: NSFont.systemFont(ofSize: font, weight: weight),
                                                .foregroundColor: ink]
    let size = text.size(withAttributes: attrs)
    let pt = NSPoint(x: center ? x - size.width / 2 : x, y: dim.height - y - size.height)
    let maxX: CGFloat = x < 450 ? 438 : dim.width - 20
    precondition(pt.x >= 20 && pt.x + size.width <= maxX && y >= 0 && y + size.height <= 364,
                 "Clipped text: \(text)")
    text.draw(at: pt, withAttributes: attrs)
}

struct Example {
    let image: NSImage
    let crop, target: NSRect
    init(_ view: NSView, button: NSButton, height: CGFloat) {
        view.layoutSubtreeIfNeeded()
        let bitmap = view.bitmapImageRepForCachingDisplay(in: view.bounds)!
        view.cacheDisplay(in: view.bounds, to: bitmap)
        image = NSImage(cgImage: bitmap.cgImage!, size: view.bounds.size)
        crop = NSRect(x: 0, y: 0, width: view.bounds.width, height: min(height, view.bounds.height))
        target = view.convert(button.bounds, from: button)
        precondition(crop.contains(target) && !target.isEmpty)
    }
    func draw(at x: CGFloat, top: CGFloat, scale: CGFloat) {
        let frame = area(x, top, crop.width * scale, crop.height * scale)
        NSGraphicsContext.saveGraphicsState()
        let shadow = NSShadow()
        shadow.shadowColor = ink.withAlphaComponent(0.13)
        shadow.shadowBlurRadius = 10
        shadow.shadowOffset = NSSize(width: 0, height: -3)
        shadow.set()
        box(frame, 18, .white)
        NSGraphicsContext.restoreGraphicsState()
        NSGraphicsContext.saveGraphicsState()
        NSBezierPath(roundedRect: frame, xRadius: 18, yRadius: 18).addClip()
        box(frame, 18, color(0xF6F6F7))
        image.draw(in: frame, from: crop, operation: .sourceOver, fraction: 1)
        NSGraphicsContext.restoreGraphicsState()
        func place(_ r: NSRect) -> NSRect {
            NSRect(x: frame.minX + r.minX * scale, y: frame.minY + r.minY * scale,
                   width: r.width * scale, height: r.height * scale)
        }
        let rect = place(target).insetBy(dx: -4, dy: -4)
        let outline = NSBezierPath(roundedRect: rect, xRadius: rect.height/2, yRadius: rect.height/2)
        pointer.setStroke()
        outline.lineWidth = 2.7
        outline.stroke()
        // A pointer belongs to the example image. It is never a Finder item.
        NSCursor.arrow.image.draw(in: NSRect(x: rect.maxX-19, y: rect.minY-18, width: 29, height: 29))
    }
}

func privacySettings() -> Example {
    let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 344, height: 104),
                          styleMask: .borderless, backing: .buffered, defer: false)
    let content = window.contentView!
    func label(_ text: String, _ x: CGFloat, _ y: CGFloat, _ font: CGFloat,
               _ weight: NSFont.Weight = .regular, _ shade: NSColor = .labelColor) {
        let field = NSTextField(labelWithString: text)
        field.font = .systemFont(ofSize: font, weight: weight)
        field.textColor = shade
        field.sizeToFit()
        field.setFrameOrigin(NSPoint(x: x, y: y))
        precondition(content.bounds.contains(field.frame))
        content.addSubview(field)
    }
    for (i, c) in [0xFF5F57, 0xFFBD2E, 0x28CA42].enumerated() {
        let dot = NSBox(frame: NSRect(x: 16 + 16 * i, y: 81, width: 10, height: 10))
        dot.boxType = .custom
        dot.fillColor = color(UInt32(c))
        dot.cornerRadius = 5
        dot.borderWidth = 0
        content.addSubview(dot)
    }
    label("系统设置", 78, 77, 13, .medium, .secondaryLabelColor)
    label("›", 140, 74, 18, .medium, .secondaryLabelColor)
    label("隐私与安全性", 158, 77, 13, .semibold)
    label("示意图", 282, 78, 12, .medium, .secondaryLabelColor)
    let divider = NSBox(frame: NSRect(x: 0, y: 69, width: 344, height: 1))
    divider.boxType = .separator
    content.addSubview(divider)
    let row = NSBox(frame: NSRect(x: 13, y: 8, width: 318, height: 54))
    row.boxType = .custom
    row.fillColor = .white
    row.cornerRadius = 11
    row.borderWidth = 0
    content.addSubview(row)
    label("已阻止“Disk Bridge.app”", 22, 35, 13, .medium)
    label("以保护Mac。", 22, 17, 13, .medium)
    let button = NSButton(title: "仍要打开", target: nil, action: nil)
    button.bezelStyle = .rounded
    button.frame = NSRect(x: 226, y: 21, width: 91, height: 28)
    content.addSubview(button)
    return Example(content, button: button, height: content.bounds.height)
}

let settings = privacySettings()
func render(scale: Int) -> NSBitmapImageRep {
    let raster = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: Int(dim.width) * scale, pixelsHigh: Int(dim.height) * scale,
        bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
        colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    raster.size = dim
    let ctx = NSGraphicsContext(bitmapImageRep: raster)!
    NSGraphicsContext.saveGraphicsState()
    NSGraphicsContext.current = ctx
    NSGradient(starting: color(0xF2FAFB), ending: color(0xFBFCFE))!.draw(
        in: NSRect(origin: .zero, size: dim), angle: -90)
    // Installation and first launch come before the conditional settings step.
    // Finder owns both drag targets and the shortcut above the illustration.
    let panel = color(0xE5F3F4)
    box(area(16, 12, 434, 218), 22, panel)
    box(area(16, 242, 434, 120), 22, panel)
    box(area(462, 12, 434, 350), 22, panel)
    func step(_ n: Int, _ center: CGFloat, _ top: CGFloat, _ title: String, _ en: String) {
        let width = title.size(withAttributes: [.font: NSFont.systemFont(ofSize: 17, weight: .semibold)]).width
        let enWidth = en.size(withAttributes: [.font: NSFont.systemFont(ofSize: 13, weight: .medium)]).width
        let x = center - (34 + width + 10 + enWidth) / 2
        precondition(x >= center - 203, "Step heading exceeds its panel")
        box(area(x, top, 25, 25), 12.5, accent)
        type(String(n), x + 12.5, top + 3, 14, .bold, .white, center: true)
        type(title, x + 34, top, 17, .semibold, ink)
        type(en, x + 44 + width, top + 4, 13, .medium, muted)
    }
    step(1, 233, 26, "拖拽安装", "Drag to Applications")
    step(3, 679, 26, "仅在被拦截时继续", "Only if blocked")
    type("确认来源可信后再双击  ·  Double-click only if trusted", 679, 55, 12, .medium, muted, center: true)

    let centers = [CGFloat(126), 340]
    let iconY = CGFloat(135)
    for x in centers {
        box(area(x - 69, iconY - 69, 138, 138), 31, color(0xFAFDFE))
    }
    let arrow = NSBezierPath()
    let baseline = dim.height - iconY
    arrow.move(to: NSPoint(x: 209, y: baseline))
    arrow.line(to: NSPoint(x: 257, y: baseline))
    arrow.move(to: NSPoint(x: 244, y: baseline + 13))
    arrow.line(to: NSPoint(x: 257, y: baseline))
    arrow.line(to: NSPoint(x: 244, y: baseline - 13))
    arrow.lineWidth = 4
    arrow.lineCapStyle = .round
    arrow.lineJoinStyle = .round
    accent.setStroke()
    arrow.stroke()
    // Separate the required first launch from the optional macOS settings shortcut.
    box(area(36, 258, 44, 44), 22, accent)
    type("2", 58, 262, 26, .bold, .white, center: true)
    type("从「应用程序」打开 Disk Bridge", 94, 252, 23, .bold, ink)
    type("Open Disk Bridge from Applications", 94, 283, 15, .semibold, muted)
    box(area(94, 309, 332, 1), 0, ink.withAlphaComponent(0.15))
    type("若提示「无法验证」，先点「完成」，再执行步骤三。", 94, 316, 14, .medium, ink)
    type("If blocked, click Done, then go to step 3.", 94, 336, 13, .medium, muted)
    settings.draw(at: 507, top: 202, scale: 1)
    type("本项目源码见 · Source code at   github.com/CroissanTTs/DiskBridge",
         679, 336, 12, .medium, muted, center: true)
    #if SETUP_LAYOUT_PREVIEW
    let shortcut = NSPoint(x: 679, y: 80)
    let path = URL(fileURLWithPath: args[5]).standardizedFileURL.path
    NSWorkspace.shared.icon(forFile: path).draw(in: area(shortcut.x - 64, shortcut.y - 64, 128, 128))
    type(FileManager.default.displayName(atPath: path), shortcut.x, shortcut.y + 70, 13, .medium, ink, center: true)
    let icons = [appIcon, NSWorkspace.shared.icon(forFile: "/Applications")]
    for (i, x) in centers.enumerated() {
        icons[i].draw(in: area(x - 64, iconY - 64, 128, 128))
        type(["Disk Bridge", "应用程序"][i], x, iconY + 70, 13, .medium, ink, center: true)
    }
    #endif
    NSGraphicsContext.restoreGraphicsState()
    return raster
}
#if SETUP_LAYOUT_PREVIEW
let data = render(scale: 2).representation(using: .png, properties: [:])!
// Export the right-hand example separately for documentation.
let detail = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: 808, pixelsHigh: 400,
    bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
    colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
detail.size = NSSize(width: 404, height: 200)
NSGraphicsContext.saveGraphicsState()
NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: detail)!
let offset = dim.height - detail.size.height
NSGraphicsContext.current!.cgContext.translateBy(x: 0, y: -offset)
box(area(0, 0, 404, 200), 0, color(0xE3F0F2))
type("核对名称后，点「仍要打开」", 30, 16, 15, .semibold, ink)
settings.draw(at: 30, top: 50, scale: 1)
NSGraphicsContext.restoreGraphicsState()
let detailURL = URL(fileURLWithPath: args[1]).deletingLastPathComponent().appendingPathComponent("privacy.png")
try detail.representation(using: .png, properties: [:])!.write(to: detailURL)
#else
let data = NSBitmapImageRep.representationOfImageReps(in: [render(scale: 1), render(scale: 2)],
                                                      using: .tiff, properties: [:])!
#endif
try data.write(to: URL(fileURLWithPath: args[1]))
