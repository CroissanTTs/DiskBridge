// SPDX-License-Identifier: MIT
import AppKit

private final class SettingsSurface: NSView {
    override var isFlipped: Bool { true }
    override func draw(_ dirtyRect: NSRect) {
        NSColor.windowBackgroundColor.setFill()
        bounds.fill()
        let card = NSBezierPath(roundedRect: NSRect(x: 20, y: 102, width: bounds.width - 40, height: 204),
                                xRadius: 14, yRadius: 14)
        let dark = effectiveAppearance.bestMatch(from: [.aqua, .darkAqua]) == .darkAqua
        NSColor.white.withAlphaComponent(dark ? 0.07 : 0.74).setFill()
        card.fill()
        NSColor.labelColor.withAlphaComponent(0.07).setStroke()
        card.stroke()
        NSColor.separatorColor.setFill()
        for y in [170, 238] {
            NSRect(x: 66, y: CGFloat(y), width: bounds.width - 101, height: 0.5).fill()
        }
    }
}

/// Created only on demand. Closing it never turns off automatic writes.
@MainActor final class SettingsPanel: NSObject, NSWindowDelegate {
    enum Action: Equatable {
        case login(Bool), visibility(Bool), automatic(Bool)
        case system, devices, finder, help
    }

    let window: NSWindow
    var onAction: ((Action) -> Void)?
    var onFocus: (() -> Void)?
    var onClose: (() -> Void)?
    private let surface = SettingsSurface(frame: NSRect(x: 0, y: 0, width: 462, height: 407))
    private let loginSwitch = NSSwitch()
    private let iconSwitch = NSSwitch()
    private let writeSwitch = NSSwitch()
    private let loginHint = NSTextField(labelWithString: "")
    private let iconHint = NSTextField(labelWithString: "")
    private let writeHint = NSTextField(labelWithString: "")
    private let status = NSTextField(labelWithString: "")
    private let warningIcon = NSImageView(frame: .init(x: 24, y: 321, width: 18, height: 18))
    private let finderButton = NSButton()
    let devicesButton = NSButton()

    init(icon: NSImage?, version: String) {
        window = NSWindow(contentRect: surface.bounds, styleMask: [.titled, .closable, .fullSizeContentView],
                          backing: .buffered, defer: false)
        super.init()
        window.title = "Disk Bridge 设置"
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
        label(NSTextField(labelWithString: "设置   ·   \(version)"), .init(x: 84, y: 65, width: 320, height: 18))
        let help = NSButton(title: "", target: self, action: #selector(showHelp))
        help.bezelStyle = .helpButton
        help.frame = NSRect(x: 408, y: 46, width: 28, height: 28)
        help.toolTip = "使用说明、磁盘权限和安全推出"
        help.setAccessibilityLabel("Disk Bridge 使用说明")
        surface.addSubview(help)

        row(0, title: "登录时自动启动", symbol: "power", hint: loginHint,
            toggle: loginSwitch, id: "login")
        row(1, title: "显示菜单栏图标", symbol: "menubar.rectangle", hint: iconHint,
            toggle: iconSwitch, id: "icon")
        row(2, title: "NTFS 自动写入", symbol: "externaldrive", hint: writeHint,
            toggle: writeSwitch, id: "automatic")
        label(status, .init(x: 24, y: 321, width: 414, height: 20), font: .systemFont(ofSize: 12))
        warningIcon.image = NSImage(systemSymbolName: "exclamationmark.triangle.fill", accessibilityDescription: "写入警告")
        warningIcon.contentTintColor = .systemOrange
        warningIcon.isHidden = true
        surface.addSubview(warningIcon)
        let loginItems = NSButton(title: "系统登录项…", target: self, action: #selector(openSystem))
        loginItems.isBordered = false
        loginItems.contentTintColor = .linkColor
        loginItems.alignment = .left
        loginItems.font = .systemFont(ofSize: 12)
        loginItems.frame = NSRect(x: 24, y: 356, width: 119, height: 29)
        surface.addSubview(loginItems)

        button(finderButton, title: "打开访达", x: 222, action: #selector(openFinder))
        button(devicesButton, title: "硬盘菜单", x: 336, action: #selector(showDrives))
        devicesButton.image = NSImage(systemSymbolName: "chevron.down", accessibilityDescription: nil)?
            .withSymbolConfiguration(.init(pointSize: 10, weight: .medium))
        devicesButton.imagePosition = .imageTrailing
        devicesButton.setAccessibilityLabel("硬盘菜单，可打开卷或安全推出")
        devicesButton.toolTip = "查看硬盘、打开卷、安全推出或退出 Disk Bridge"
        window.center()
    }

    private func label(_ field: NSTextField, _ rect: NSRect, font: NSFont = .systemFont(ofSize: 12),
                       color: NSColor = .secondaryLabelColor) {
        field.font = font
        field.frame = rect
        field.textColor = color
        field.lineBreakMode = .byTruncatingTail
        surface.addSubview(field)
    }

    private func button(_ button: NSButton, title: String, x: CGFloat, action: Selector) {
        button.title = title
        button.bezelStyle = .rounded
        button.frame = .init(x: x, y: 353, width: 108, height: 34)
        button.target = self
        button.action = action
        surface.addSubview(button)
    }

    private func row(_ index: Int, title: String, symbol: String, hint: NSTextField,
                     toggle: NSSwitch, id: String) {
        let y = 102 + CGFloat(index) * 68
        let glyph = NSImageView(frame: .init(x: 33, y: y + 22, width: 22, height: 22))
        glyph.image = NSImage(systemSymbolName: symbol, accessibilityDescription: nil)?
            .withSymbolConfiguration(.init(pointSize: 16, weight: .medium))
        glyph.contentTintColor = .controlAccentColor
        glyph.setAccessibilityElement(false)
        surface.addSubview(glyph)
        label(NSTextField(labelWithString: title), .init(x: 66, y: y + 12, width: 300, height: 21),
              font: .systemFont(ofSize: 14, weight: .medium), color: .labelColor)
        label(hint, .init(x: 66, y: y + 36, width: 312, height: 19))
        toggle.identifier = .init(id)
        toggle.setAccessibilityLabel(title)
        toggle.target = self
        toggle.action = #selector(toggleChanged(_:))
        toggle.sizeToFit()
        toggle.setFrameOrigin(.init(x: 423 - toggle.frame.width, y: y + 34 - floor(toggle.frame.height / 2)))
        surface.addSubview(toggle)
    }

    /// Keep an error visible for this window's lifetime, even if another
    /// volume changes or the user pauses automatic writes.
    func showWarning(_ message: String) {
        warningIcon.isHidden = false
        status.frame = .init(x: 49, y: 321, width: 389, height: 20)
        status.font = .systemFont(ofSize: 12, weight: .medium)
        status.textColor = .labelColor
        status.stringValue = message
        status.toolTip = message
    }

    func update(login: Bool, system: Startup.SystemState, visible: Bool, automatic: Bool,
                authorized: Bool, busy: Bool, message: String) {
        loginSwitch.state = login ? .on : .off
        iconSwitch.state = visible ? .on : .off
        writeSwitch.state = automatic ? .on : .off
        switch system {
        case .available:
            loginHint.stringValue = login ? "登录 Mac 后在后台运行。" : "下次登录后，需手动打开 Disk Bridge。"
        case .needsApproval:
            loginHint.stringValue = "系统已停用登录项，请在系统设置中允许。"
        case .unavailable:
            loginHint.stringValue = "无法确认启动状态，请检查系统登录项。"
        }
        loginHint.textColor = system == .available ? .secondaryLabelColor : .labelColor
        iconHint.stringValue = visible ? "按住 ⌘ 把图标拖出菜单栏，应用仍会运行。" :
            "从「应用程序」或 Spotlight 打开此设置。"
        writeHint.stringValue = authorized
            ? (automatic ? "通过检查的外接 NTFS 数据卷可在访达读写。" : "新接入的 NTFS 卷保持系统原有状态。")
            : "打开后先验证磁盘权限，再由你确认启用。"
        #if DISKBRIDGE_DIRECT_TRIAL
        if authorized && automatic { writeHint.stringValue = "测试范围仅限 Data 的 Bench 文件夹。" }
        #endif
        for (toggle, hint) in [(loginSwitch, loginHint), (iconSwitch, iconHint), (writeSwitch, writeHint)] {
            toggle.setAccessibilityHelp(hint.stringValue)
        }
        writeSwitch.isEnabled = !busy
        finderButton.isEnabled = !busy
        devicesButton.isEnabled = !busy
        guard warningIcon.isHidden else { return }
        status.stringValue = message.replacingOccurrences(of: "\n", with: "  ·  ")
        status.toolTip = message
        status.textColor = busy ? .labelColor : .secondaryLabelColor
    }

    @objc private func toggleChanged(_ sender: NSSwitch) {
        let enabled = sender.state == .on
        if sender === loginSwitch { onAction?(.login(enabled)) }
        else if sender === iconSwitch { onAction?(.visibility(enabled)) }
        else if sender === writeSwitch { onAction?(.automatic(enabled)) }
    }

    @objc private func openSystem() { onAction?(.system) }
    @objc private func showHelp() { onAction?(.help) }
    @objc private func showDrives() { onAction?(.devices) }
    @objc private func openFinder() { onAction?(.finder) }
    func windowDidBecomeKey(_ notification: Notification) { onFocus?() }
    func windowWillClose(_ notification: Notification) { onClose?() }

    func show() {
        NSApp.activate()
        window.makeKeyAndOrderFront(nil)
    }

    func showGuide(scope: String) {
        guard window.attachedSheet == nil else { return }
        let dialog = NSAlert()
        dialog.messageText = "使用 Disk Bridge"
        dialog.informativeText = """
        \(scope)

        macOS 将本机的读写入口归为网络宗卷。若系统询问，请允许 Disk Bridge 访问网络宗卷。完全磁盘访问权限只需授予 DiskBridge Access。

        隐藏图标后，可通过 Spotlight 打开 Disk Bridge。保存并关闭文件，在「硬盘菜单」中选择「安全推出整盘」，等到提示已安全推出后再拔盘。
        """
        dialog.addButton(withTitle: "知道了")
        dialog.beginSheetModal(for: window)
    }
}
