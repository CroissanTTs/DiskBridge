// SPDX-License-Identifier: MIT
import AppKit

@main struct SetupWindowTests {
    @MainActor static func main() throws {
        _ = NSApplication.shared
        NSApp.setActivationPolicy(.prohibited)
        let dir = URL(fileURLWithPath: CommandLine.arguments[1])
        let icon = NSImage(contentsOfFile: CommandLine.arguments[2])!
        var total = 0
        for theme: NSAppearance.Name in [.aqua, .darkAqua] {
            NSApp.appearance = NSAppearance(named: theme)
            let name = theme == .aqua ? "day" : "night"
            for lang: AppLanguage in [.simplified, .traditional, .english] {
                let view = SetupWindow(icon: icon, version: "0.4.0 (55)")
                var commands: [SetupWindow.Action] = []
                view.onAction = { commands.append($0) }
                view.choose(lang)
                let cases: [(String, SetupWindow.Page, SetupWindow.Action?)] = [
                    ("scan", .checking, nil), ("install", .ready(.fresh), .perform(.install)),
                    ("detected", .ready(.fresh), .perform(.install)),
                    ("copy", .copy, .showApplications), ("offline", .offline, .refresh),
                    ("update", .ready(.previous), .perform(.update)), ("current", .ready(.current), .close),
                    ("conflict", .ready(.conflict), .refresh), ("busy", .issue(.inUse), .refresh),
                    ("cancel", .issue(.cancelled), .refresh), ("invalid", .issue(.invalid), .refresh),
                    ("error", .issue(.failed), .refresh), ("incomplete", .issue(.incomplete), .refresh),
                    ("running", .progress(.install), nil), ("removing", .progress(.remove), nil),
                    ("removed", .removed, .close), ("done", .installed, .open),
                ]
                for (id, state, action) in cases {
                    view.detected = id == "detected"
                    commands.removeAll()
                    view.show(state)
                    let content = view.window.contentView!
                    content.layoutSubtreeIfNeeded()
                    var primary: NSButton?
                    var uninstall: NSButton?
                    func visit(_ node: NSView) {
                        if node.isHidden { return }
                        if let f = node as? NSTextField {
                            let box = content.convert(f.bounds, from: f)
                            precondition(content.bounds.insetBy(dx: -1, dy: -1).contains(box), "clipped: \(f.stringValue)")
                            if f.maximumNumberOfLines == 1 { precondition(f.intrinsicContentSize.width <= box.width + 2, f.stringValue) }
                            if lang == .english {
                                precondition(f.stringValue.range(of: #"\p{script=Han}"#, options: .regularExpression) == nil)
                            }
                        }
                        if let b = node as? NSButton {
                            precondition(!b.title.contains("Setup.app") && !b.title.contains("安装助手"))
                            if b.keyEquivalent == "\r" && b.isEnabled { primary = b }
                            if b.title == lang(.setupUninstall) { uninstall = b }
                            precondition(content.bounds.insetBy(dx: -2, dy: -2).contains(content.convert(b.bounds, from: b)))
                        }
                        for child in node.subviews { visit(child) }
                    }
                    visit(content)
                    precondition(commands.isEmpty)
                    if let action {
                        let b = primary!
                        precondition(b.sendAction(b.action, to: b.target) && commands == [action])
                    } else { precondition(primary == nil) }
                    if id == "current" || id == "offline" {
                        let b = uninstall!
                        precondition(b.sendAction(b.action, to: b.target) && commands.last == .confirmRemoval)
                    } else { precondition(uninstall == nil) }
                    let bitmap = content.bitmapImageRepForCachingDisplay(in: content.bounds)!
                    content.cacheDisplay(in: content.bounds, to: bitmap)
                    try bitmap.representation(using: .png, properties: [:])!.write(
                        to: dir.appendingPathComponent("\(lang.rawValue)-\(name)-\(id).png"))
                    total += 1
                }
            }
        }
        print("PASS \(total) native setup views, isolated actions, no automatic installation or removal")
    }
}
