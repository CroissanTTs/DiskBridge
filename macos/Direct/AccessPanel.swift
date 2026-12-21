// SPDX-License-Identifier: MIT
import AppKit

private final class AccessBackground: NSView {
    override func draw(_ dirtyRect: NSRect) {
        NSColor.windowBackgroundColor.setFill()
        dirtyRect.fill()
    }
}

/// A single modeless window. System Settings stays in front until the user
/// returns, and no application launches from a timer or a focus change.
@MainActor final class AccessPanel: NSObject, NSWindowDelegate {
    enum Action { case settings, locate, verify, finish, later }
    var onAction: ((Action) -> Void)?
    let window: NSWindow
    private let title = NSTextField(labelWithString: "")
    private let explanation = NSTextField(wrappingLabelWithString: "")
    private let status = NSTextField(wrappingLabelWithString: "")
    private let hint = NSTextField(wrappingLabelWithString: "")
    private let symbol = NSImageView()
    private let primary = NSButton()
    private let secondary = NSButton()
    private let locate = NSButton()
    private let later = NSButton()
    private let stack = NSStackView()
    private var phase: AccessSetup.Phase = .intro

    let languages = LanguagePicker()
    private let scope: Phrase
    private let helperHint = NSTextField(labelWithString: "")
    private var language: AppLanguage

    init(icon: NSImage?, scope: Phrase, language: AppLanguage) {
        self.scope = scope
        self.language = language
        let width: CGFloat = 484
        let inner = width - 56
        window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: width, height: 428),
                          styleMask: [.titled, .closable, .fullSizeContentView],
                          backing: .buffered, defer: false)
        super.init()
        window.isReleasedWhenClosed = false
        window.title = "Disk Bridge"
        window.titleVisibility = .hidden
        window.titlebarAppearsTransparent = true
        window.isMovableByWindowBackground = true
        window.delegate = self
        window.collectionBehavior = [.moveToActiveSpace]
        let content = AccessBackground(frame: NSRect(x: 0, y: 0, width: width, height: 428))
        window.contentView = content
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 12
        stack.translatesAutoresizingMaskIntoConstraints = false
        content.addSubview(stack)
        NSLayoutConstraint.activate([
            stack.topAnchor.constraint(equalTo: content.topAnchor, constant: 38),
            stack.leadingAnchor.constraint(equalTo: content.leadingAnchor, constant: 28),
            stack.widthAnchor.constraint(equalToConstant: inner),
        ])
        func add(_ v: NSView, gap: CGFloat = 12) {
            stack.addArrangedSubview(v)
            v.widthAnchor.constraint(equalToConstant: inner).isActive = true
            stack.setCustomSpacing(gap, after: v)
        }
        func label(_ v: NSTextField, _ size: CGFloat, _ color: NSColor) {
            v.font = .systemFont(ofSize: size)
            v.textColor = color
            v.maximumNumberOfLines = 0
            v.preferredMaxLayoutWidth = inner
            v.setContentCompressionResistancePriority(.required, for: .vertical)
        }
        let mark = NSImageView()
        mark.image = icon
        mark.imageScaling = .scaleProportionallyDown
        mark.widthAnchor.constraint(equalToConstant: 46).isActive = true
        mark.heightAnchor.constraint(equalToConstant: 46).isActive = true
        let product = NSTextField(labelWithString: "Disk Bridge")
        product.font = .systemFont(ofSize: 12, weight: .medium)
        product.textColor = .secondaryLabelColor
        title.font = .systemFont(ofSize: 21, weight: .semibold)
        let names = NSStackView(views: [product, title])
        names.orientation = .vertical
        names.alignment = .leading
        names.spacing = 3
        languages.controlSize = .small
        languages.widthAnchor.constraint(equalToConstant: 134).isActive = true
        let header = NSStackView(views: [mark, names, NSView(), languages])
        header.spacing = 12
        add(header, gap: 16)
        label(explanation, 13, .labelColor)
        add(explanation)
        let helper = NSTextField(labelWithString: "DiskBridge Access")
        helper.font = .systemFont(ofSize: 14, weight: .semibold)
        helperHint.font = .systemFont(ofSize: 12)
        helperHint.textColor = .secondaryLabelColor
        let helperText = NSStackView(views: [helper, helperHint])
        helperText.orientation = .vertical
        helperText.alignment = .leading
        helperText.spacing = 2
        symbol.widthAnchor.constraint(equalToConstant: 27).isActive = true
        let card = NSStackView(views: [symbol, helperText, NSView(), locate])
        card.wantsLayer = true
        card.layer?.cornerRadius = 12
        card.layer?.backgroundColor = NSColor.systemTeal.withAlphaComponent(0.075).cgColor
        card.edgeInsets = NSEdgeInsets(top: 13, left: 12, bottom: 13, right: 12)
        card.spacing = 10
        locate.controlSize = .small
        locate.bezelStyle = .rounded
        locate.target = self
        locate.action = #selector(showHelper)
        add(card, gap: 14)
        label(hint, 13, .labelColor)
        add(hint)
        label(status, 12, .secondaryLabelColor)
        add(status, gap: 16)
        add(NSBox.separator(), gap: 12)
        for b in [later, secondary, primary] {
            b.bezelStyle = .rounded
            b.target = self
            b.action = #selector(press(_:))
            b.setContentCompressionResistancePriority(.required, for: .horizontal)
        }
        later.keyEquivalent = "\u{1b}"
        primary.keyEquivalent = "\r"
        primary.bezelColor = .controlAccentColor
        let buttons = NSStackView(views: [later, NSView(), secondary, primary])
        buttons.spacing = 8
        add(buttons, gap: 0)
        setLanguage(language)
        window.center()
    }
    func setLanguage(_ choice: AppLanguage) {
        language = choice
        languages.display(choice)
        let space = language.resolved == .english ? " " : ""
        explanation.stringValue = language(.accessExplanation) + space + language(scope)
        helperHint.stringValue = language(.onlyService)
        locate.title = language(.locate)
        hint.stringValue = language(.accessSteps)
        later.title = language(.later)
        update(phase)
    }

    func update(_ step: AccessSetup.Phase) {
        phase = step
        let verified = step == .verified || step == .complete
        let pending = step == .searching || step == .checking
        title.stringValue = verified ? language(.verified) : language(.accessTitle)
        let item = verified ? "checkmark.shield.fill" : "externaldrive.badge.checkmark"
        symbol.image = NSImage(systemSymbolName: item, accessibilityDescription: nil)?
            .withSymbolConfiguration(.init(pointSize: 20, weight: .medium))
        symbol.contentTintColor = .systemTeal
        status.textColor = .secondaryLabelColor
        switch step {
        case .intro:
            status.stringValue = language(.accessIntro)
        case .settings:
            status.stringValue = language(.accessSettings)
        case .searching:
            status.stringValue = language(.searching)
        case .waiting:
            title.stringValue = language(.connectDrive)
            status.stringValue = language(.accessWaiting)
            status.textColor = .labelColor
        case .checking:
            status.stringValue = language(.accessChecking)
        case .denied:
            status.stringValue = language(.accessDenied)
            status.textColor = .systemOrange
        case .changed:
            status.stringValue = language(.accessChanged)
        case .unavailable:
            status.stringValue = language(.accessUnavailable)
        case .verified, .complete:
            status.stringValue = language(.accessReady)
        }
        let action: Phrase = switch step {
        case .intro: .openSettings
        case .searching: .detecting
        case .waiting: .detectAgain
        case .checking: .checkingAccess
        case .verified, .complete: .finish
        default: .verify
        }
        primary.title = language(action)
        primary.isEnabled = !pending
        secondary.title = language(step == .intro ? .alreadyEnabled : .reopenSettings)
        secondary.isHidden = verified
        secondary.isEnabled = step != .checking
        primary.sizeToFit()
        secondary.sizeToFit()
        window.contentView?.layoutSubtreeIfNeeded()
        let height = ceil(stack.fittingSize.height) + 59
        let old = window.frame
        let frame = NSRect(x: old.minX, y: old.maxY - height, width: old.width, height: height)
        window.setFrame(frame, display: true)
    }
    func show() {
        NSApp.activate()
        window.makeKeyAndOrderFront(nil)
    }
    func hide() { window.orderOut(nil) }
    func windowShouldClose(_ sender: NSWindow) -> Bool {
        onAction?(.later)
        return false
    }
    @objc private func showHelper() { onAction?(.locate) }
    @objc private func press(_ sender: NSButton) {
        if sender === later { onAction?(.later); return }
        if phase == .verified { onAction?(.finish); return }
        if phase == .checking || phase == .complete { return }
        let open = (sender === primary) == (phase == .intro)
        if open { onAction?(.settings) }
        else if phase != .searching { onAction?(.verify) }
    }
}

private extension NSBox {
    static func separator() -> NSBox {
        let line = NSBox()
        line.boxType = .separator
        return line
    }
}
