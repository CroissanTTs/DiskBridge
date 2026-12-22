// SPDX-License-Identifier: MIT
// Build tool only. The disk image contains a local settings URL, no launcher.
import AppKit
import UniformTypeIdentifiers

let host = NSApplication.shared
host.setActivationPolicy(.prohibited)
let link = URL(fileURLWithPath: CommandLine.arguments[1]).standardizedFileURL
let file = try link.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey])
precondition(file.isRegularFile == true && file.isSymbolicLink != true && link.pathExtension.isEmpty)
// HFS+ carries the native Internet Location type separately from the name.
// This preserves the button label even with "Show all filename extensions".
let kind = NSHFSTypeCodeFromFileType("'ilge'")
try FileManager.default.setAttributes([.hfsTypeCode: NSNumber(value: kind)], ofItemAtPath: link.path)

// The 128 pt Finder icon starts at y=16 in the reference layout. Keep the
// heading and trust reminder visible through its upper strip.
let size = NSSize(width: 128, height: 128)
let icon = NSImage(size: size, flipped: false) { bounds in
    NSColor(srgbRed: 0xE5 / 255.0, green: 0xF3 / 255.0, blue: 0xF4 / 255.0, alpha: 1).setFill()
    NSBezierPath(rect: NSRect(x: 0, y: 0, width: bounds.width, height: 72)).fill()
    let pill = NSBezierPath(roundedRect: NSRect(x: 0, y: 23, width: 128, height: 44),
                            xRadius: 22, yRadius: 22)
    let top = NSColor(srgbRed: 0.02, green: 0.54, blue: 0.53, alpha: 1)
    let bottom = NSColor(srgbRed: 0.01, green: 0.40, blue: 0.43, alpha: 1)
    NSGradient(starting: top, ending: bottom)!.draw(in: pill, angle: -90)
    // Keep the two lines legible at Finder's 128 pt icon size.
    func line(_ text: String, size: CGFloat, centerX: CGFloat, centerY: CGFloat) {
        let style: [NSAttributedString.Key: Any] = [
            .font: NSFont.systemFont(ofSize: size, weight: .semibold), .foregroundColor: NSColor.white
        ]
        let extent = text.size(withAttributes: style)
        let origin = NSPoint(x: centerX - extent.width / 2, y: centerY - extent.height / 2)
        precondition(pill.bounds.contains(NSRect(origin: origin, size: extent)))
        text.draw(at: origin, withAttributes: style)
    }
    line("双击此快捷键", size: 11, centerX: 56, centerY: 53)
    line("打开隐私与安全性", size: 12, centerX: 64, centerY: 37)
    let arrow = NSBezierPath()
    arrow.move(to: NSPoint(x: 97, y: 49))
    arrow.line(to: NSPoint(x: 105, y: 57))
    arrow.move(to: NSPoint(x: 97, y: 57))
    arrow.line(to: NSPoint(x: 105, y: 57))
    arrow.line(to: NSPoint(x: 105, y: 49))
    arrow.lineJoinStyle = .round
    arrow.lineCapStyle = .round
    arrow.lineWidth = 2
    NSColor.white.setStroke()
    arrow.stroke()
    return true
}
let saved = NSWorkspace.shared.setIcon(icon, forFile: link.path, options: [])
precondition(saved, "Could not apply the settings button to the Finder shortcut")
let actual = try link.resourceValues(forKeys: [.contentTypeKey]).contentType
precondition(actual?.identifier == "com.apple.generic-internet-location")
