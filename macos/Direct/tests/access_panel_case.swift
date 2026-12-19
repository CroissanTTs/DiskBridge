// SPDX-License-Identifier: MIT
// Render the first-run guide with synthetic states and no system permission requests.
import AppKit

@main struct AccessPanelTest {
    @MainActor static func main() throws {
        _ = NSApplication.shared
        NSApp.setActivationPolicy(.prohibited)
        let args = CommandLine.arguments
        precondition(args.count == 3)
        let directory = URL(fileURLWithPath: args[2], isDirectory: true)
        let icon = NSImage(contentsOfFile: args[1])!
        for appearance: NSAppearance.Name in [.aqua, .darkAqua] {
            NSApp.appearance = NSAppearance(named: appearance)
            let name = appearance == .aqua ? "light" : "dark"
            let panel = AccessPanel(icon: icon, scope: AccessScope.current.explanation)
            var actions: [AccessPanel.Action] = []
            panel.onAction = { actions.append($0) }
            let states: [AccessSetup.Phase] = [.intro, .settings, .waiting, .checking, .denied,
                                               .changed, .unavailable, .verified, .intro]
            for phase in states {
                panel.update(phase)
                let content = panel.window.contentView!
                content.layoutSubtreeIfNeeded()
                let image = content.bitmapImageRepForCachingDisplay(in: content.bounds)!
                content.cacheDisplay(in: content.bounds, to: image)
                try image.representation(using: .png, properties: [:])!.write(
                    to: directory.appendingPathComponent("setup-\(phase)-\(name).png"))
                var buttons: [NSButton] = []
                func visit(_ v: NSView) {
                    if v.isHidden { return }
                    if let b = v as? NSButton {
                        let area = content.convert(b.bounds, from: b)
                        precondition(area.minX >= 0 && area.maxX <= content.bounds.width && area.minY >= 0)
                        if b.isEnabled { buttons.append(b) }
                    }
                    for child in v.subviews { visit(child) }
                }
                visit(content)
                actions = []
                for b in buttons { b.performClick(nil) }
                precondition(actions.contains(.finish) == (phase == .verified))
                precondition(actions.contains(.settings) == (phase != .verified && phase != .checking))
                precondition(actions.contains(.verify) == ![.waiting,.checking,.verified].contains(phase))
                precondition(actions.contains(.later) && actions.contains(.locate))
            }
        }
        print("PASS 18 welcome, permission, waiting, retry, verification and finish renders with button checks")
    }
}
