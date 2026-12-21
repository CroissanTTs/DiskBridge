// SPDX-License-Identifier: MIT
// Render the first-run guide with synthetic states and no system permission requests.
import AppKit

@main struct AccessPanelTest {
    @MainActor static func main() throws {
        _ = NSApplication.shared
        NSApp.setActivationPolicy(.prohibited)
        let args = CommandLine.arguments
        precondition(args.count == 4)
        let language = AppLanguage(rawValue: args[3])!
        let directory = URL(fileURLWithPath: args[2], isDirectory: true)
        let icon = NSImage(contentsOfFile: args[1])!
        for appearance: NSAppearance.Name in [.aqua, .darkAqua] {
            NSApp.appearance = NSAppearance(named: appearance)
            let name = appearance == .aqua ? "light" : "dark"
            let panel = AccessPanel(icon: icon, scope: AccessScope.current.explanation, language: language)
            var choices: [AppLanguage] = []
            panel.languages.onSelect = { choices.append($0) }
            var actions: [AccessPanel.Action] = []
            panel.onAction = { actions.append($0) }
            let states: [AccessSetup.Phase] = [.intro, .settings, .searching, .waiting, .checking, .denied,
                                               .changed, .unavailable, .verified]
            for phase in states {
                panel.update(phase)
                let content = panel.window.contentView!
                let picker = panel.languages
                precondition(picker.isDescendant(of: content) && picker.numberOfItems == 4)
                precondition(picker.titleOfSelectedItem == picker.itemTitles[AppLanguage.allCases.firstIndex(of: language)!])
                let title = panel.window.title
                let oldActions = actions
                choices = []
                for option in AppLanguage.allCases {
                    picker.selectItem(at: AppLanguage.allCases.firstIndex(of: option)!)
                    precondition(picker.sendAction(picker.action, to: picker.target))
                    panel.setLanguage(option)
                }
                precondition(choices == AppLanguage.allCases && actions == oldActions && panel.window.title == title)
                panel.setLanguage(language)
                content.layoutSubtreeIfNeeded()
                let image = content.bitmapImageRepForCachingDisplay(in: content.bounds)!
                content.cacheDisplay(in: content.bounds, to: image)
                try image.representation(using: .png, properties: [:])!.write(
                    to: directory.appendingPathComponent("setup-\(phase)-\(name).png"))
                var fields = [String]()
                var buttons: [NSButton] = []
                func visit(_ v: NSView) {
                    if v.isHidden { return }
                    if let field = v as? NSTextField {
                        fields.append(field.stringValue)
                        let bounds = content.convert(field.bounds, from: field)
                        precondition(content.bounds.insetBy(dx: -1, dy: -1).contains(bounds))
                        if field.maximumNumberOfLines == 1 {
                            precondition(field.intrinsicContentSize.width <= bounds.width + 1)
                        }
                    }
                    if let b = v as? NSButton {
                        let area = content.convert(b.bounds, from: b)
                        precondition(area.minX >= 0 && area.maxX <= content.bounds.width && area.minY >= 0)
                        if b.isEnabled && !(b is NSPopUpButton) { buttons.append(b) }
                    }
                    for child in v.subviews { visit(child) }
                }
                visit(content)
                if phase == .waiting {
                    guard let retry = buttons.first(where: { $0.keyEquivalent == "\r" }) else {
                        print("FAIL no eligible NTFS drive left the default button disabled")
                        exit(1)
                    }
                    actions = []
                    precondition(retry.title == language(.detectAgain))
                    retry.performClick(nil)
                    precondition(actions == [.verify], "Rescan must not grant access or open System Settings")
                    precondition(fields.contains { $0.contains(language(.later)) && $0.contains("NTFS") })
                }
                precondition(fields.contains { $0.contains(language(.allVolumes)) })
                let heading: Phrase = phase == .verified ? .verified : (phase == .waiting ? .connectDrive : .accessTitle)
                precondition(fields.contains(language(heading)))
                if language == .english {
                    let strings = fields + buttons.map { $0.title }
                    precondition(strings.allSatisfy { $0.range(of: #"\p{script=Han}"#, options: .regularExpression) == nil })
                }
                actions = []
                for b in buttons { b.performClick(nil) }
                precondition(actions.contains(.finish) == (phase == .verified))
                precondition(actions.contains(.settings) == (phase != .verified && phase != .checking))
                precondition(actions.contains(.verify) == ![.searching,.checking,.verified].contains(phase))
                precondition(actions.contains(.later) && actions.contains(.locate))
            }
            // Returning from the verified state is a transition check, not a
            // separate screen. It must not overwrite the original intro image.
            panel.update(.intro)
            func buttonTitles(_ view: NSView) -> [String] {
                if view.isHidden { return [] }
                if let button = view as? NSButton { return [button.title] }
                return view.subviews.flatMap { buttonTitles($0) }
            }
            let labels = buttonTitles(panel.window.contentView!)
            precondition(labels.contains(language(.openSettings)) && !labels.contains(language(.finish)))
        }
        print("PASS \(language.rawValue) 18 setup renders, buttons, verification, retries and return to welcome")
    }
}
