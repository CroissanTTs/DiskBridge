// SPDX-License-Identifier: MIT
import AppKit

@MainActor enum StatusIcon {
    // Keep the system's square button. Only the ink inside it is compact.
    static func image() -> NSImage {
        let image = NSImage(size: NSSize(width: 16, height: 16), flipped: true) { _ in
            NSColor.black.setStroke()
            NSColor.black.setFill()
            let span = NSBezierPath()
            span.lineWidth = 1.38
            span.lineCapStyle = .round
            span.move(to: NSPoint(x: 2.25, y: 8.25))
            span.curve(to: NSPoint(x: 5.25, y: 3.5), controlPoint1: NSPoint(x: 2.25, y: 5.25),
                       controlPoint2: NSPoint(x: 3.4, y: 3.5))
            span.curve(to: NSPoint(x: 10.25, y: 8.25), controlPoint1: NSPoint(x: 7.25, y: 3.5),
                       controlPoint2: NSPoint(x: 8.75, y: 5.4))
            span.stroke()
            var mirror = AffineTransform.identity
            mirror.translate(x: 16, y: 0)
            mirror.scale(x: -1, y: 1)
            span.transform(using: mirror)
            span.stroke()
            let disk = NSBezierPath(roundedRect: NSRect(x: 1.5, y: 10, width: 13, height: 3),
                                    xRadius: 1.25, yRadius: 1.25)
            disk.windingRule = .evenOdd
            disk.appendOval(in: NSRect(x: 11.3, y: 10.8, width: 1.4, height: 1.4))
            disk.fill()
            return true
        }
        image.isTemplate = true
        return image
    }
}
