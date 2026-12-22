// SPDX-License-Identifier: MIT
import AppKit

private final class SettingsSurface: NSView {
    override var isFlipped: Bool { true }
    override func draw(_ dirtyRect: NSRect) {
        NSColor.windowBackgroundColor.setFill()
        bounds.fill()
        let card = NSBezierPath(roundedRect: NSRect(x: 20, y: 102, width: bounds.width - 40, height: 340),
                                xRadius: 14, yRadius: 14)
        let dark = effectiveAppearance.bestMatch(from: [.aqua, .darkAqua]) == .darkAqua
        NSColor.white.withAlphaComponent(dark ? 0.07 : 0.74).setFill()
        card.fill()
        NSColor.labelColor.withAlphaComponent(0.07).setStroke()
        card.stroke()
        NSColor.separatorColor.setFill()
        for y in [170, 238, 306, 374] {
            NSRect(x: 66, y: CGFloat(y), width: bounds.width - 101, height: 0.5).fill()
        }
    }
}

/// Created only on demand. Closing it never turns off automatic writes.
@MainActor final class SettingsPanel: NSObject, NSWindowDelegate {
    enum Action: Equatable {
        case login(Bool), visibility(Bool), automatic(Bool), sidebar(Bool)
        case system, devices, finder, help
        #if DISKBRIDGE_DRAG
        case uninstall
        #endif
    }

    let window: NSWindow
    var onAction: ((Action) -> Void)?
    var onFocus: (() -> Void)?
    var onClose: (() -> Void)?
    #if DISKBRIDGE_DRAG
    private static let baseHeight: CGFloat = 596
    private let uninstall = NSButton()
    #else
    private static let baseHeight: CGFloat = 560
    #endif
    private let surface = SettingsSurface(frame: NSRect(x: 0, y: 0, width: 478, height: SettingsPanel.baseHeight))
    private let loginSwitch = NSSwitch()
    private let iconSwitch = NSSwitch()
    private let writeSwitch = NSSwitch()
    private let sidebarSwitch = NSSwitch()
    private let sidebarHint = NSTextField(labelWithString: "")
    private let loginHint = NSTextField(labelWithString: "")
    private let iconHint = NSTextField(labelWithString: "")
    private let writeHint = NSTextField(labelWithString: "")
    private let status = NSTextField(wrappingLabelWithString: "")
    private var warning: Phrase?
    private var language: AppLanguage
    private let version: String
    private let versionLabel = NSTextField(labelWithString: "")
    private let help = NSButton()
    private let loginItems = NSButton()
    private let titles = (0..<5).map { _ in NSTextField(labelWithString: "") }
    private let languageHint = NSTextField(labelWithString: "")
    let languages = LanguagePicker()
    private let warningIcon = NSImageView(frame: .init(x: 24, y: 457, width: 18, height: 18))
    private let finderButton = NSButton()
    let devicesButton = NSButton()

    init(icon: NSImage?, version: String, language: AppLanguage) {
        self.version = version
        self.language = language
        window = NSWindow(contentRect: surface.bounds, styleMask: [.titled, .closable, .fullSizeContentView],
                          backing: .buffered, defer: false)
        super.init()
        window.titleVisibility = .hidden
        window.titlebarAppearsTransparent = true
        window.isMovableByWindowBackground = true
        window.isReleasedWhenClosed = false
        window.collectionBehavior = [.moveToActiveSpace]
        window.contentView = surface
        window.delegate = self

        let logo = NSImageView(frame: .init(x: 18, y: 32, width: 56, height: 56))
        logo.image = icon
        logo.imageScaling = .scaleProportionallyUpOrDown
        logo.setAccessibilityElement(false)
        surface.addSubview(logo)
        label(NSTextField(labelWithString: "Disk Bridge"), .init(x: 84, y: 37, width: 300, height: 25),
              font: .systemFont(ofSize: 20, weight: .semibold), color: .labelColor)
        label(versionLabel, .init(x: 84, y: 65, width: 320, height: 18))
        help.bezelStyle = .helpButton
        help.frame = NSRect(x: 424, y: 46, width: 28, height: 28)
        help.target = self
        help.action = #selector(showHelp)
        surface.addSubview(help)

        row(0, symbol: "power", hint: loginHint, toggle: loginSwitch, id: "login")
        row(1, symbol: "menubar.rectangle", hint: iconHint, toggle: iconSwitch, id: "icon")
        row(2, symbol: "externaldrive", hint: writeHint, toggle: writeSwitch, id: "automatic")
        row(3, symbol: "sidebar.left", hint: sidebarHint, toggle: sidebarSwitch, id: "sidebar")
        row(4, symbol: "globe", hint: languageHint)
        languages.frame = NSRect(x: 288, y: 393, width: 156, height: 30)
        surface.addSubview(languages)
        label(status, .init(x: 24, y: 457, width: 430, height: 38), font: .systemFont(ofSize: 12))
        status.maximumNumberOfLines = 0
        status.lineBreakMode = .byWordWrapping
        warningIcon.contentTintColor = .systemOrange
        warningIcon.isHidden = true
        surface.addSubview(warningIcon)
        loginItems.target = self
        loginItems.action = #selector(openSystem)
        loginItems.isBordered = false
        loginItems.contentTintColor = .linkColor
        loginItems.alignment = .left
        loginItems.font = .systemFont(ofSize: 12)
        loginItems.frame = NSRect(x: 24, y: 509, width: 160, height: 29)
        surface.addSubview(loginItems)

        button(finderButton, x: 197, action: #selector(openFinder))
        button(devicesButton, x: 330, action: #selector(showDrives))
        devicesButton.image = NSImage(systemSymbolName: "chevron.down", accessibilityDescription: nil)?
            .withSymbolConfiguration(.init(pointSize: 10, weight: .medium))
        devicesButton.imagePosition = .imageTrailing
        #if DISKBRIDGE_DRAG
        uninstall.identifier = .init("uninstall")
        uninstall.target = self
        uninstall.action = #selector(reviewRemoval)
        uninstall.isBordered = false
        uninstall.image = NSImage(systemSymbolName: "trash", accessibilityDescription: nil)?
            .withSymbolConfiguration(.init(pointSize: 12, weight: .regular))
        uninstall.imagePosition = .imageLeading
        uninstall.contentTintColor = .secondaryLabelColor
        uninstall.font = .systemFont(ofSize: 12)
        surface.addSubview(uninstall)
        #endif
        setLanguage(language)
        window.center()
    }

    func setLanguage(_ choice: AppLanguage) {
        language = choice
        languages.display(choice)
        window.title = language(.settingsTitle)
        versionLabel.stringValue = language(.settingsLabel) + "   ·   " + version
        help.toolTip = language(.helpTip)
        help.setAccessibilityLabel(language(.helpLabel))
        let names: [Phrase] = [.launch, .showIcon, .automatic, .showSidebar, .interfaceLanguage]
        for (field, name) in zip(titles, names) { field.stringValue = language(name) }
        for (toggle, field) in zip([loginSwitch, iconSwitch, writeSwitch, sidebarSwitch], titles) {
            toggle.setAccessibilityLabel(field.stringValue)
        }
        languageHint.stringValue = language(.languageHint)
        sidebarHint.stringValue = language(.sidebarHint)
        sidebarSwitch.toolTip = language(.guideSidebar)
        loginItems.title = language(.systemLogin)
        #if DISKBRIDGE_DRAG
        uninstall.title = language(.uninstallApp)
        uninstall.sizeToFit()
        uninstall.setFrameOrigin(.init(x: 24, y: surface.bounds.height - 40))
        #endif
        finderButton.title = language(.openFinder)
        devicesButton.title = language(.driveMenu)
        devicesButton.setAccessibilityLabel(language(.driveLabel))
        devicesButton.toolTip = language(.driveTip)
        warningIcon.image = NSImage(systemSymbolName: "exclamationmark.triangle.fill",
                                    accessibilityDescription: language(.writeWarning))
        if let warning { showWarning(warning) }
    }

    private func label(_ field: NSTextField, _ rect: NSRect, font: NSFont = .systemFont(ofSize: 12),
                       color: NSColor = .secondaryLabelColor) {
        field.font = font
        field.frame = rect
        field.textColor = color
        field.lineBreakMode = .byTruncatingTail
        surface.addSubview(field)
    }

    private func button(_ button: NSButton, x: CGFloat, action: Selector) {
        button.bezelStyle = .rounded
        button.frame = .init(x: x, y: 506, width: 126, height: 34)
        button.target = self
        button.action = action
        surface.addSubview(button)
    }

    private func row(_ index: Int, symbol: String, hint: NSTextField,
                     toggle: NSSwitch? = nil, id: String = "") {
        let y = 102 + CGFloat(index) * 68
        let glyph = NSImageView(frame: .init(x: 33, y: y + 22, width: 22, height: 22))
        glyph.image = NSImage(systemSymbolName: symbol, accessibilityDescription: nil)?
            .withSymbolConfiguration(.init(pointSize: 16, weight: .medium))
        glyph.contentTintColor = .controlAccentColor
        glyph.setAccessibilityElement(false)
        surface.addSubview(glyph)
        let width: CGFloat = toggle == nil ? 214 : 322
        label(titles[index], .init(x: 66, y: y + 12, width: width, height: 21),
              font: .systemFont(ofSize: 14, weight: .medium), color: .labelColor)
        label(hint, .init(x: 66, y: y + 36, width: width, height: 19))
        guard let toggle else { return }
        toggle.identifier = .init(id)
        toggle.target = self
        toggle.action = #selector(toggleChanged(_:))
        toggle.sizeToFit()
        toggle.setFrameOrigin(.init(x: 439 - toggle.frame.width, y: y + 34 - floor(toggle.frame.height / 2)))
        surface.addSubview(toggle)
    }

    /// Keep an error visible for this window's lifetime, even if another
    /// volume changes or the user pauses automatic writes.
    func showWarning(_ phrase: Phrase) {
        warning = phrase
        let message = language(phrase)
        warningIcon.isHidden = false
        status.frame = .init(x: 49, y: 457, width: 405, height: 38)
        status.font = .systemFont(ofSize: 12, weight: .medium)
        status.textColor = .labelColor
        setMessage(message)
    }

    /// A disk warning and a permission hint can arrive together. Preserve
    /// the top edge so the switches stay put while the message wraps.
    private func setMessage(_ message: String) {
        status.stringValue = message
        status.toolTip = message
        let width = status.frame.width
        let box = NSRect(x: 0, y: 0, width: width, height: 300)
        let required = ceil(status.cell?.cellSize(forBounds: box).height ?? 0) + 2
        let extra = max(0, required - 38)
        status.setFrameSize(.init(width: width, height: 38 + extra))
        let height = Self.baseHeight + extra
        guard window.frame.height != height else { return }
        let old = window.frame
        window.setFrame(.init(x: old.minX, y: old.maxY - height, width: old.width, height: height),
                        display: window.isVisible)
        for button in [finderButton, devicesButton, loginItems] {
            button.setFrameOrigin(.init(x: button.frame.minX, y: (button === loginItems ? 509 : 506) + extra))
        }
        #if DISKBRIDGE_DRAG
        uninstall.setFrameOrigin(.init(x: 24, y: height - 40))
        #endif
    }

    func update(login: Bool, system: Startup.SystemState, visible: Bool, automatic: Bool, sidebar: Bool = true,
                authorized: Bool, busy: Bool, message: String) {
        loginSwitch.state = login ? .on : .off
        iconSwitch.state = visible ? .on : .off
        writeSwitch.state = automatic ? .on : .off
        sidebarSwitch.state = sidebar ? .on : .off
        switch system {
        case .available:
            loginHint.stringValue = login ? language(.launchEnabled) : language(.launchDisabled)
        case .needsApproval:
            loginHint.stringValue = language(.launchDenied)
        case .unavailable:
            loginHint.stringValue = language(.launchUnknown)
        }
        loginHint.textColor = system == .available ? .secondaryLabelColor : .labelColor
        iconHint.stringValue = visible ? language(.iconHint) :
            language(.hiddenHint)
        writeHint.stringValue = authorized
            ? (automatic ? language(.activeHint) : language(.nativeHint))
            : language(.verifyHint)
        #if DISKBRIDGE_DIRECT_TRIAL
        if authorized && automatic { writeHint.stringValue = language(.trialHint) }
        #endif
        for (toggle, hint) in [(loginSwitch, loginHint), (iconSwitch, iconHint), (writeSwitch, writeHint),
                               (sidebarSwitch, sidebarHint)] {
            toggle.setAccessibilityHelp(hint.stringValue)
        }
        writeSwitch.isEnabled = !busy
        finderButton.isEnabled = !busy
        devicesButton.isEnabled = !busy
        #if DISKBRIDGE_DRAG
        uninstall.isEnabled = !busy
        #endif
        guard warningIcon.isHidden else { return }
        setMessage(message)
        status.textColor = busy ? .labelColor : .secondaryLabelColor
    }

    @objc private func toggleChanged(_ sender: NSSwitch) {
        let enabled = sender.state == .on
        if sender === loginSwitch { onAction?(.login(enabled)) }
        else if sender === iconSwitch { onAction?(.visibility(enabled)) }
        else if sender === writeSwitch { onAction?(.automatic(enabled)) }
        else if sender === sidebarSwitch { onAction?(.sidebar(enabled)) }
    }

    @objc private func openSystem() { onAction?(.system) }
    #if DISKBRIDGE_DRAG
    @objc private func reviewRemoval() { onAction?(.uninstall) }
    #endif
    @objc private func showHelp() { onAction?(.help) }
    @objc private func showDrives() { onAction?(.devices) }
    @objc private func openFinder() { onAction?(.finder) }
    func windowDidBecomeKey(_ notification: Notification) { onFocus?() }
    func windowWillClose(_ notification: Notification) { onClose?() }

    func show() {
        NSApp.activate()
        window.makeKeyAndOrderFront(nil)
    }

    func showGuide(scope: Phrase) {
        guard window.attachedSheet == nil else { return }
        let dialog = NSAlert()
        dialog.messageText = language(.guideTitle)
        dialog.informativeText = [scope, .guidePrivacy, .guideSidebar, .guideEject].map(language.callAsFunction).joined(separator: "\n\n")
        dialog.addButton(withTitle: language(.ok))
        dialog.beginSheetModal(for: window)
    }
}
