// SPDX-License-Identifier: MIT
import AppKit

@main struct SettingsCases {
    @MainActor static func main() throws {
        _ = NSApplication.shared
        NSApp.setActivationPolicy(.prohibited)
        let args = CommandLine.arguments
        let icon = NSImage(contentsOfFile: args[1])!
        let out = URL(fileURLWithPath: args[2], isDirectory: true)
        let version = args.count == 4 ? args[3] : "Disk Bridge"
        let panel = SettingsPanel(icon: icon, version: version)
        let canvas = panel.window.contentView!
        var buttons = [NSButton](), toggles = [NSSwitch](), labels = [NSTextField]()
        func walk(_ v: NSView) {
            if let b = v as? NSButton { buttons.append(b) }
            if let b = v as? NSSwitch { toggles.append(b) }
            if let l = v as? NSTextField { labels.append(l) }
            for c in v.subviews { walk(c) }
        }
        walk(canvas)
        guard toggles.count == 3 else {
            print("FAIL settings must expose independent login, visibility and write controls")
            exit(1)
        }
        let ids = toggles.map { $0.identifier?.rawValue }
        precondition(ids == ["login", "icon", "automatic"])
        guard buttons.contains(where: { $0.bezelStyle == .helpButton && $0.isEnabled }) else {
            print("FAIL settings lost the volume permissions and safe eject help")
            exit(1)
        }
        for tone in ["light", "dark"] {
            let style = NSAppearance(named: tone == "light" ? .aqua : .darkAqua)!
            NSApp.appearance = style
            panel.window.appearance = style
            for mode in ["normal", "hidden", "disabled", "approval", "missing", "verify", "permission"] {
                let approval: Startup.SystemState = mode == "approval" ? .needsApproval :
                    mode == "missing" ? .unavailable : .available
                let busy = mode == "verify"
                let access = mode != "permission"
                let login = mode != "disabled" && approval == .available, visible = mode != "hidden"
                let message = busy ? "核验已读 64 GiB，请勿拔盘" : "已连接 2 个外接卷"
                var actions = [SettingsPanel.Action]()
                panel.onAction = { actions.append($0) }
                panel.update(login: login, system: approval, visible: visible, automatic: access,
                             authorized: access, busy: busy, message: message)
                canvas.layoutSubtreeIfNeeded()
                precondition(actions.isEmpty)
                precondition(toggles.map { $0.state == .on } == [login, visible, access])
                precondition(toggles[2].isEnabled == !busy)
                precondition(labels.contains { $0.stringValue == message })
                if !visible { precondition(labels.contains { $0.stringValue.contains("Spotlight") }) }
                if !access { precondition(labels.contains { $0.stringValue.contains("验证") }) }
                if mode == "approval" { precondition(labels.contains { $0.stringValue.contains("系统设置") }) }
                if mode == "missing" { precondition(labels.contains { $0.stringValue.contains("检查") }) }
                for control in (toggles as [NSView]) + buttons + labels where !control.isHidden {
                    let area = canvas.convert(control.bounds, from: control)
                    precondition(canvas.bounds.insetBy(dx: -1, dy: -1).contains(area))
                }
                let rep = canvas.bitmapImageRepForCachingDisplay(in: canvas.bounds)!
                canvas.cacheDisplay(in: canvas.bounds, to: rep)
                try rep.representation(using: .png, properties: [:])!.write(
                    to: out.appendingPathComponent("settings-\(mode)-\(tone).png"))
                for toggle in toggles where toggle.isEnabled {
                    toggle.state = toggle.state == .on ? .off : .on
                    precondition(toggle.sendAction(toggle.action, to: toggle.target))
                }
                for b in buttons where b.isEnabled { b.performClick(nil) }
                precondition(actions.contains(.visibility(!visible)))
                precondition(actions.contains(.login(!login)))
                precondition(actions.contains(.automatic(!access)) == !busy)
                precondition(actions.contains(.help))
                precondition(actions.contains(.system))
                precondition(actions.contains(.devices) == !busy)
                precondition(actions.contains(.finder) == !busy)
            }
            let alert = SettingsPanel(icon: icon, version: version)
            alert.window.appearance = style
            let warning = "写入未通过核验，请保留原件和恢复日志 · Data"
            alert.showWarning(warning)
            alert.update(login: true, system: .available, visible: false, automatic: true,
                         authorized: true, busy: false, message: "已连接 2 个外接卷")
            let view = alert.window.contentView!
            view.layoutSubtreeIfNeeded()
            let status = view.subviews.compactMap { $0 as? NSTextField }.first { $0.stringValue == warning }!
            precondition(status.toolTip == warning && status.intrinsicContentSize.width <= status.frame.width)
            let image = view.bitmapImageRepForCachingDisplay(in: view.bounds)!
            view.cacheDisplay(in: view.bounds, to: image)
            try image.representation(using: .png, properties: [:])!.write(
                to: out.appendingPathComponent("settings-warning-\(tone).png"))
        }
        print("PASS 16 native settings states, login preference, independent controls and sticky hidden warnings")
    }
}
