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

    init(icon: NSImage?, scope: String) {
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
        let header = NSStackView(views: [mark, names, NSView()])
        header.spacing = 12
        add(header, gap: 16)
        label(explanation, 13, .labelColor)
        explanation.stringValue = "在访达写入 NTFS 硬盘时，磁盘服务需要直接访问外接分区。这项系统权限也允许访问其他受保护文件。" + scope
        add(explanation)
        let helper = NSTextField(labelWithString: "DiskBridge Access")
        helper.font = .systemFont(ofSize: 14, weight: .semibold)
        let helperHint = NSTextField(labelWithString: "只为此服务开启权限")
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
        locate.title = "在访达中显示"
        locate.controlSize = .small
        locate.bezelStyle = .rounded
        locate.target = self
        locate.action = #selector(showHelper)
        add(card, gap: 14)
        label(hint, 13, .labelColor)
        hint.stringValue = "1. 打开「隐私与安全性 → 完全磁盘访问权限」。\n2. 开启 DiskBridge Access。找不到时，点「＋」添加上面的应用。\n3. 接入外接 NTFS 数据盘，返回这里验证权限。"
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
        later.title = "稍后设置"
        later.keyEquivalent = "\u{1b}"
        primary.keyEquivalent = "\r"
        primary.bezelColor = .controlAccentColor
        let buttons = NSStackView(views: [later, NSView(), secondary, primary])
        buttons.spacing = 8
        add(buttons, gap: 0)
        update(.intro)
        window.center()
    }
    func update(_ step: AccessSetup.Phase) {
        phase = step
        let verified = step == .verified || step == .complete
        let pending = step == .waiting || step == .checking
        title.stringValue = verified ? "磁盘访问已验证" : "开启完全磁盘访问"
        let item = verified ? "checkmark.shield.fill" : "externaldrive.badge.checkmark"
        symbol.image = NSImage(systemSymbolName: item, accessibilityDescription: nil)?
            .withSymbolConfiguration(.init(pointSize: 20, weight: .medium))
        symbol.contentTintColor = .systemTeal
        status.textColor = .secondaryLabelColor
        switch step {
        case .intro:
            status.stringValue = "点击下方按钮后才会打开系统设置。验证时只读检查，不会写入或格式化硬盘。"
        case .settings:
            status.stringValue = "开启后请返回这里点击「验证权限」。如果没有打开设置，可以再次点击。"
        case .waiting:
            status.stringValue = "等待外接 NTFS 数据盘。接入后将自动验证，无需选择硬盘。"
        case .checking:
            status.stringValue = "正在通过磁盘服务只读验证，请保持连接…"
        case .denied:
            status.stringValue = "尚未获得磁盘访问权限。请确认开启的是 DiskBridge Access，然后重新验证。"
            status.textColor = .systemOrange
        case .changed:
            status.stringValue = "硬盘已断开或挂载状态改变。请重新接入 NTFS 数据盘，再点「验证权限」。"
        case .unavailable:
            status.stringValue = "现在无法验证。请检查后台服务和硬盘状态，再试一次。"
        case .verified, .complete:
            status.stringValue = "点击「完成并启用」后，通过安全检查的外接 NTFS 数据盘将自动接入。如系统询问，请允许访问可移动宗卷和网络宗卷。"
        }
        let first = step == .intro
        let open = first ? "打开系统设置…" : "重新打开设置…"
        primary.title = verified ? "完成并启用" : (first ? open : (pending ? "等待验证" : "验证权限"))
        primary.isEnabled = !pending
        secondary.title = first ? "已开启，验证权限" : open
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
        else if phase != .waiting { onAction?(.verify) }
    }
}

private extension NSBox {
    static func separator() -> NSBox {
        let line = NSBox()
        line.boxType = .separator
        return line
    }
}
