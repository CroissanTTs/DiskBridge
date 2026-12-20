// SPDX-License-Identifier: MIT
import AppKit

private final class Surface: NSView {
    override var isFlipped: Bool { true }
    var inset = false
    override func draw(_ dirtyRect: NSRect) {
        guard inset else { return }
        let outline = NSBezierPath(roundedRect: bounds.insetBy(dx: 0.5, dy: 0.5), xRadius: 13, yRadius: 13)
        let dark = effectiveAppearance.bestMatch(from: [.aqua, .darkAqua]) == .darkAqua
        NSColor.white.withAlphaComponent(dark ? 0.075 : 0.70).setFill()
        outline.fill()
        NSColor.labelColor.withAlphaComponent(0.075).setStroke()
        outline.stroke()
    }
}

/// A small local drawing avoids relying on the availability of a particular
/// SF Symbols badge. Access is also stated in text and in the button label.
private final class DriveFace: NSView {
    var writable = false
    var mounted = false
    override var isFlipped: Bool { true }
    override func draw(_ rect: NSRect) {
        func rgb(_ n: Int) -> NSColor {
            NSColor(srgbRed: CGFloat(n >> 16)/255, green: CGFloat((n >> 8) & 255)/255,
                    blue: CGFloat(n & 255)/255, alpha: 1)
        }
        func bar(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat, _ r: CGFloat) -> NSBezierPath {
            NSBezierPath(roundedRect: .init(x:x,y:y,width:w,height:h), xRadius:r,yRadius:r)
        }
        let dark = effectiveAppearance.bestMatch(from: [.aqua, .darkAqua]) == .darkAqua
        NSColor.black.withAlphaComponent(dark ? 0.28 : 0.10).setFill()
        bar(1.25, 19, 33.5, 11.5, 5).fill()
        let top = NSBezierPath()
        top.move(to: .init(x: 1, y: 22))
        top.line(to: .init(x: 4.7, y: 7))
        top.curve(to: .init(x: 10, y: 3), controlPoint1: .init(x:5.4, y:4.3), controlPoint2:.init(x:7, y:3))
        top.line(to: .init(x: 26, y: 3))
        top.curve(to: .init(x: 31.3, y: 7), controlPoint1: .init(x:29, y:3), controlPoint2:.init(x:30.6, y:4.3))
        top.line(to: .init(x: 35, y: 22))
        top.close()
        NSGradient(starting:rgb(0xEDF3F7), ending:rgb(0xA1B1C0))?.draw(in: top, angle: 76)
        top.lineWidth = 0.55
        rgb(0x95A6B6).setStroke()
        top.stroke()
        let front = bar(0.75, 18, 34.5, 11.25, 5.5)
        NSGradient(starting:rgb(0x5A7488), ending:rgb(0x203247))?.draw(in:front,angle:90)
        rgb(0xD6E2EC).setStroke()
        front.lineWidth=0.75
        front.stroke()
        rgb(0x162939).setFill()
        bar(5.25, 22.2, 10.5, 2.7, 1.35).fill()
        let led = writable ? 0x63F4CF : mounted ? 0xFFD280 : 0xBFCBD1
        rgb(led).setFill()
        bar(26, 22, 3, 3, 1.5).fill()
        if let mark = NSImage(systemSymbolName: mounted && !writable ? "lock.fill" : "arrow.left.arrow.right",
                              accessibilityDescription: nil) {
            let icon = mark.withSymbolConfiguration(.init(pointSize: 10, weight: .semibold)) ?? mark
            let width: CGFloat = mounted && !writable ? 7 : 11
            icon.draw(in: .init(x: 18-width/2, y: 6.8, width: width, height: 8),
                      from: .zero, operation: .sourceOver, fraction: 0.54, respectFlipped: true, hints: nil)
        }
    }
}

private final class PanelButton: NSButton {
    var callback: (() -> Void)?
    private var hover = false { didSet { needsDisplay = true } }
    private var tracking: NSTrackingArea?
    override init(frame: NSRect) {
        super.init(frame: frame)
        isBordered = false
        bezelStyle = .regularSquare
        focusRingType = .default
        setButtonType(.momentaryChange)
        title = ""
        target = self
        action = #selector(invoke)
    }
    required init?(coder: NSCoder) { nil }
    @objc private func invoke() { if isEnabled { callback?() } }
    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        if let old = tracking { removeTrackingArea(old) }
        let area = NSTrackingArea(rect: .zero, options: [.inVisibleRect, .mouseEnteredAndExited, .activeAlways],
                                  owner: self, userInfo: nil)
        addTrackingArea(area)
        tracking = area
    }
    override func mouseEntered(with event: NSEvent) { hover = true }
    override func mouseExited(with event: NSEvent) { hover = false }
    override func draw(_ dirtyRect: NSRect) {
        if isEnabled && (hover || isHighlighted) {
            NSColor.labelColor.withAlphaComponent(isHighlighted ? 0.13 : 0.065).setFill()
            NSBezierPath(roundedRect: bounds, xRadius: 9, yRadius: 9).fill()
        }
        super.draw(dirtyRect)
    }
}

/// The popover is created on demand. No browser, disk access, polling or
/// additional background event monitors are used for this view.
@MainActor final class QuickPanel: NSViewController {
    enum Event: Equatable { case menu, command(MenuAction) }
    var send: ((Event) -> Void)?
    private static let writableLabel = NSColor(name: nil) { appearance in
        if appearance.bestMatch(from: [.aqua, .darkAqua]) == .darkAqua {
            return NSColor(srgbRed: 0.38, green: 0.91, blue: 0.75, alpha: 1)
        }
        return NSColor(srgbRed: 0.015, green: 0.424, blue: 0.34, alpha: 1)
    }
    private let width: CGFloat = 334
    private var model: QuickState?
    private var scroll: NSScrollView?
    private var issueRows: [String: NSView] = [:]

    func revealFailure(_ id: String) {
        guard let row = issueRows[id] else { return }
        row.scrollToVisible(row.bounds)
    }
    private let trial: Bool
    private let icon: NSImage
    private let version: String
    init(trial: Bool, icon: NSImage, version: String) {
        self.trial = trial
        self.icon = icon
        self.version = version
        super.init(nibName: nil, bundle: nil)
    }
    required init?(coder: NSCoder) { nil }
    override func loadView() { view = Surface(frame: .zero) }

    @discardableResult
    private func text(_ s: String, in parent: NSView, _ rect: NSRect, size: CGFloat = 13,
                      weight: NSFont.Weight = .regular, color: NSColor = .labelColor) -> NSTextField {
        let label = NSTextField(labelWithString: s)
        label.frame = rect
        label.font = .systemFont(ofSize: size, weight: weight)
        label.cell?.usesSingleLineMode = true
        label.lineBreakMode = .byTruncatingTail
        label.textColor = color
        label.allowsDefaultTighteningForTruncation = true
        parent.addSubview(label)
        return label
    }
    private func button(in parent: NSView, _ rect: NSRect, _ name: String, symbol: String? = nil,
                        title: String = "", key: String = "", active: Bool = true, event: Event) {
        let b = PanelButton(frame: rect)
        b.setAccessibilityLabel(name)
        b.toolTip = name
        b.title = title
        b.font = .systemFont(ofSize: 12, weight: .medium)
        b.contentTintColor = .secondaryLabelColor
        if let symbol {
            b.image = NSImage(systemSymbolName: symbol, accessibilityDescription: nil)?
                .withSymbolConfiguration(.init(pointSize: 13, weight: .medium))
            b.imagePosition = title.isEmpty ? .imageOnly : .imageLeading
        }
        b.isEnabled = active
        b.keyEquivalent = key
        b.callback = { [weak self] in self?.send?(event) }
        parent.addSubview(b)
    }
    private func glyph(_ name: String, in parent: NSView, _ rect: NSRect, color: NSColor) {
        let glyph = NSImageView(frame: rect)
        glyph.image = NSImage(systemSymbolName: name, accessibilityDescription: nil)?
            .withSymbolConfiguration(.init(pointSize: 24, weight: .medium))
        glyph.contentTintColor = color
        glyph.imageScaling = .scaleProportionallyUpOrDown
        glyph.setAccessibilityElement(false)
        parent.addSubview(glyph)
    }
    private func line(in parent: NSView, _ x: CGFloat, _ y: CGFloat, _ width: CGFloat) {
        let divider = NSBox(frame: .init(x: x, y: y, width: width, height: 1))
        divider.boxType = .separator
        parent.addSubview(divider)
    }
    private func wrapped(_ message: String, in parent: NSView, x: CGFloat, y: CGFloat, width: CGFloat,
                         color: NSColor = .secondaryLabelColor) -> CGFloat {
        let label = NSTextField(wrappingLabelWithString: message)
        label.font = .systemFont(ofSize: 12)
        label.textColor = color
        label.preferredMaxLayoutWidth = width
        let size = label.cell?.cellSize(forBounds: .init(x: 0, y: 0, width: width, height: 200)) ?? .zero
        let h = max(17, ceil(size.height))
        label.frame = .init(x: x, y: y, width: width, height: h)
        parent.addSubview(label)
        return h
    }
    private func devices(_ state: QuickState) -> CGFloat {
        issueRows.removeAll()
        let language = state.language
        let content = Surface()
        let w = width - 28
        var y: CGFloat = 0
        if state.entries.isEmpty {
            let box = Surface(frame: .init(x: 0, y: y, width: w, height: 76))
            box.inset = true
            content.addSubview(box)
            glyph(state.failed ? "exclamationmark.triangle" : "externaldrive", in: box,
                  .init(x: 17, y: 23, width: 34, height: 30), color: .secondaryLabelColor)
            let title = state.failed ? language(.listingFailed) : state.checking ? language(.searching) : language(.empty)
            text(title, in: box, .init(x: 66, y: 17, width: 227, height: 20), size: 14, weight: .semibold)
            let hint = state.failed ? language(.checkServiceHint) : language(.connectHint)
            text(hint, in: box, .init(x: 66, y: 41, width: 227, height: 19), size: 12, color: .secondaryLabelColor)
            y += 76
        }
        for entry in state.entries {
            if y > 0 { y += 7 }
            let row = Surface(frame: .init(x: 0, y: y, width: w, height: 66))
            row.inset = true
            content.addSubview(row)
            let drive = DriveFace(frame: .init(x: 14, y: 16, width: 36, height: 32))
            drive.writable = entry.writable
            drive.mounted = entry.readable
            drive.setAccessibilityElement(false)
            row.addSubview(drive)
            let font = NSFont.systemFont(ofSize: 11.5, weight: .medium)
            let measured = ceil((entry.status as NSString).size(withAttributes: [.font: font]).width)
            let short = measured <= 94
            let end = entry.eject == nil ? w - 12 : w - 47
            let badge: CGFloat = short ? measured + 12 : 0
            let name = text(entry.name, in: row, .init(x: 62, y: 12, width: end - 62 - badge, height: 21),
                            size: 14, weight: .semibold)
            name.lineBreakMode = .byTruncatingMiddle
            text(entry.subtitle, in: row, .init(x: 62, y: 36, width: end - 62, height: 19),
                 size: 12, color: .secondaryLabelColor)
            if short {
                let mode = text(entry.status, in: row, .init(x: end - badge, y: 14, width: badge, height: 18),
                                size: 11.5, weight: .medium, color: entry.writable ? Self.writableLabel : .secondaryLabelColor)
                mode.alignment = .right
            }
            if let action = entry.open {
                button(in: row, .init(x: 4, y: 4, width: end - 3, height: 56),
                       language(.openVolume(entry.name)), event: .command(action))
            }
            if let eject = entry.eject {
                button(in: row, .init(x: w - 41, y: 17, width: 32, height: 32),
                       entry.multiple ? language(.ejectPartitions) : language(.ejectVolume(entry.name)),
                       symbol: "eject", event: .command(eject))
            }
            var h: CGFloat = 66
            for message in [short ? nil : entry.status, entry.tip].compactMap({$0}) where !message.isEmpty {
                h += wrapped(message, in: row, x: 15, y: h - 4, width: w - 30, color: .labelColor) + 10
            }
            if let report = entry.report {
                issueRows[report.id.uuidString] = row
                line(in: row, 15, h - 2, w - 30)
                glyph("exclamationmark.triangle.fill", in: row,
                      .init(x: 15, y: h + 9, width: 15, height: 15), color: .systemOrange)
                text(language(.notEjected), in: row, .init(x: 37, y: h + 8, width: w - 140, height: 18),
                     size: 12, weight: .semibold)
                let stamp = text(report.clock, in: row, .init(x: w - 99, y: h + 8, width: 84, height: 18),
                                 size: 11.5, color: .secondaryLabelColor)
                stamp.font = .monospacedDigitSystemFont(ofSize: 11.5, weight: .regular)
                stamp.alignment = .right
                let detail = report.message(in: language)
                h += wrapped(detail, in: row, x: 15, y: h + 31, width: w - 30, color: .labelColor) + 42
            }
            row.setFrameSize(.init(width: w, height: h))
            y += h
        }
        content.setFrameSize(.init(width: w, height: y))
        let height = min(y, 278)
        let area = NSScrollView(frame: .init(x: 14, y: 52, width: w, height: height))
        area.drawsBackground = false
        area.hasVerticalScroller = y > height
        area.scrollerStyle = .overlay
        area.autohidesScrollers = true
        area.documentView = content
        view.addSubview(area)
        scroll = area
        return height
    }

    func present(_ state: QuickState) {
        guard model != state else { return }
        let language = state.language
        let position = scroll?.contentView.bounds.origin ?? .zero
        model = state
        view.subviews.forEach { $0.removeFromSuperview() }
        // A compact label and the regular system hit area are separate.
        let brand = NSImageView(frame: .init(x: 12, y: 10, width: 32, height: 32))
        brand.image = icon
        brand.imageScaling = .scaleProportionallyDown
        brand.setAccessibilityElement(false)
        view.addSubview(brand)
        text("Disk Bridge", in: view, .init(x: 50, y: 15, width: width - 105, height: 22),
             size: 15, weight: .semibold)
        button(in: view, .init(x: width - 45, y: 11, width: 30, height: 30), language(.refresh),
               symbol: "arrow.clockwise", key: "r", active: state.can(.refresh), event: .command(.refresh))
        var y = 52 + devices(state)
        if let scroll, position.y > 0, let doc = scroll.documentView {
            scroll.contentView.scroll(to: .init(x: 0, y: min(position.y, max(0, doc.frame.height - scroll.frame.height))))
            scroll.reflectScrolledClipView(scroll.contentView)
        }
        if !state.message.isEmpty && !state.entries.contains(where: { $0.tip == state.message }) {
            y += 9 + wrapped(state.message, in: view, x: 19, y: y + 9, width: width - 38, color: .labelColor)
        }
        if state.can(.privacy) {
            y += 6
            button(in: view, .init(x: 14, y: y, width: width - 28, height: 32),
                   language(.accessHelp), title: language(.allowDisk),
                   event: .command(.privacy))
            y += 32
        }
        text(language(.automatic), in: view, .init(x: 19, y: y + 14, width: width - 82, height: 20),
             size: 13, weight: .medium)
        var detail = state.automatic ? language(.volumeWriteHint) : language(.nativeHint)
        #if DISKBRIDGE_DIRECT_TRIAL || DISKBRIDGE_SETUP_TESTS
        if trial { detail = language(.trialHint) }
        #endif
        text(detail, in: view, .init(x: 19, y: y + 35, width: width - 82, height: 19),
             size: 11.5, color: .secondaryLabelColor)
        let toggle = NSSwitch()
        toggle.controlSize = .small
        toggle.sizeToFit()
        toggle.setFrameOrigin(.init(x: width - 18 - toggle.frame.width, y: y + 33 - floor(toggle.frame.height/2)))
        toggle.state = state.automatic ? .on : .off
        toggle.isEnabled = state.can(.automatic)
        toggle.target = self
        toggle.action = #selector(toggleAutomaticWrite)
        toggle.setAccessibilityLabel(language(.automatic))
        view.addSubview(toggle)
        y += 66
        line(in: view, 16, y, width - 32)
        button(in: view, .init(x: 10, y: y + 7, width: 103, height: 29),
               language(.menu), symbol: "ellipsis.circle", title: language(.menu), key: "o", event: .menu)
        let stamp = text(version, in: view, .init(x: 118, y: y + 13, width: width - 203, height: 18),
                         size: 11.5, color: .secondaryLabelColor)
        stamp.alignment = .right
        button(in: view, .init(x: width - 79, y: y + 7, width: 30, height: 29),
               language(.settings), symbol: "gearshape", key: ",", active: state.can(.tools), event: .command(.tools))
        button(in: view, .init(x: width - 45, y: y + 7, width: 30, height: 29),
               language(.quit), symbol: "power", key: "q", active: state.can(.quit), event: .command(.quit))
        let size = NSSize(width: width, height: y + 43)
        view.setFrameSize(size)
        preferredContentSize = size
    }
    @objc private func toggleAutomaticWrite() { send?(.command(.automatic)) }
}
