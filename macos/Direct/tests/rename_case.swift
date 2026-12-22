// SPDX-License-Identifier: MIT
// Native alert and accessory, without showing a window or accessing disks.
import AppKit

@MainActor private final class Backdrop: NSView {
    override func draw(_ rect: NSRect) {
        NSColor.windowBackgroundColor.setFill()
        bounds.fill()
    }
}

@main struct RenameCases {
    @MainActor static func main() throws {
        _ = NSApplication.shared
        NSApp.setActivationPolicy(.prohibited)
        let args = CommandLine.arguments
        let lang = AppLanguage(rawValue: args[3])!
        let base = URL(fileURLWithPath: args[2], isDirectory: true)
        let old = "Studio 100%"
        let mounted = old + " 1"
        let sample = TrayVolume(child: Partition(whole: "disk21", device: "disk21s2", apfs: false),
            connection: 91, media: 92, name: old, mount: "/Volumes/" + mounted, format: "NTFS",
            readOnly: false, blocked: false, session: nil, mountedBy: "nfs")
        for style: NSAppearance.Name in [.aqua, .darkAqua] {
            let tone = style == .aqua ? "light" : "dark"
            NSApp.appearance = NSAppearance(named: style)
            let prompt = RenamePanel(sample, old, lang)
            let box = prompt.box
            box.icon = NSImage(contentsOfFile: args[1])!
            box.layout()
            let window = box.window
            let content = window.contentView!
            window.appearance = NSApp.appearance
            // The window server normally supplies this material. Include
            // an opaque backdrop in our offscreen capture for light text.
            let background = Backdrop(frame: content.bounds)
            content.addSubview(background, positioned: .below, relativeTo: nil)
            precondition(!window.isVisible && box.messageText.contains(mounted))
            precondition(box.buttons.map(\.title) == [lang(.renameAction), lang(.cancel)])
            precondition(window.initialFirstResponder === prompt.field && prompt.field.stringValue == old)
            precondition(!box.buttons[0].isEnabled && box.buttons[1].isEnabled)
            precondition(!QuickState.allowed(.rename(sample, 1), failed: true))
            let full = String(repeating: "🌉", count: 16)
            for (file, text, enabled) in [("empty", "", false), ("full", full, true),
                                         ("too-long", full+"1", false), ("invalid", "a/b", false),
                                         ("edges", "a.", false), ("valid", "Studio B", true)] {
                prompt.field.stringValue = text
                prompt.controlTextDidChange(Notification(name: NSControl.textDidChangeNotification,
                                                          object: prompt.field))
                content.layoutSubtreeIfNeeded()
                precondition(box.buttons[0].isEnabled == enabled)
                let hint = prompt.hint
                let height = hint.cell!.cellSize(forBounds: NSRect(x: 0, y: 0, width: hint.bounds.width,
                                                                   height: 1000)).height
                precondition(height <= hint.bounds.height + 1, "clipped rename hint \(hint.stringValue)")
                precondition(!hint.frame.intersects(prompt.field.frame))
                let frame = box.accessoryView!.convert(box.accessoryView!.bounds, to: content)
                precondition(content.bounds.contains(frame))
                let rep = content.bitmapImageRepForCachingDisplay(in: content.bounds)!
                content.cacheDisplay(in: content.bounds, to: rep)
                try rep.representation(using: .png, properties: [:])!.write(
                    to: base.appendingPathComponent("\(tone)-\(file).png"), options: .withoutOverwriting)
            }
            window.orderOut(nil)
        }
        print("PASS \(lang.rawValue) 12 offscreen rename states, selection, collision suffix and text validation")
    }
}
