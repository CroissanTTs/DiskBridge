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
// heading visible through its upper strip, and fill only the plain panel below.
let size = NSSize(width: 128, height: 128)
let icon = NSImage(size: size, flipped: false) { bounds in
    NSColor(srgbRed: 0xE5 / 255.0, green: 0xF3 / 255.0, blue: 0xF4 / 255.0, alpha: 1).setFill()
    NSBezierPath(rect: NSRect(x: 0, y: 0, width: bounds.width, height: 90)).fill()
    let pill = NSBezierPath(roundedRect: NSRect(x: 0, y: 23, width: 128, height: 44),
                            xRadius: 22, yRadius: 22)
    let top = NSColor(srgbRed: 0.02, green: 0.54, blue: 0.53, alpha: 1)
    let bottom = NSColor(srgbRed: 0.01, green: 0.40, blue: 0.43, alpha: 1)
    NSGradient(starting: top, ending: bottom)!.draw(in: pill, angle: -90)
    let title = "打开隐私与安全性"
    let style: [NSAttributedString.Key: Any] = [
        .font: NSFont.systemFont(ofSize: 12, weight: .semibold), .foregroundColor: NSColor.white
    ]
    let text = title.size(withAttributes: style)
    title.draw(at: NSPoint(x: 54 - text.width / 2, y: 45 - text.height / 2), withAttributes: style)
    let arrow = NSBezierPath()
    arrow.move(to: NSPoint(x: 106, y: 41))
    arrow.line(to: NSPoint(x: 114, y: 49))
    arrow.move(to: NSPoint(x: 106, y: 49))
    arrow.line(to: NSPoint(x: 114, y: 49))
    arrow.line(to: NSPoint(x: 114, y: 41))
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
