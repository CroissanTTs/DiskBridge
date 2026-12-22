// SPDX-License-Identifier: MIT
import AppKit

@main struct SettingsCases {
    @MainActor static func main() throws {
        _ = NSApplication.shared
        NSApp.setActivationPolicy(.prohibited)
        let args = CommandLine.arguments
        let icon = NSImage(contentsOfFile: args[1])!
        let out = URL(fileURLWithPath: args[2], isDirectory: true)
        let version = args[3]
        let language = AppLanguage(rawValue: args[4])!
        let panel = SettingsPanel(icon: icon, version: version, language: language)
        let canvas = panel.window.contentView!
        var buttons = [NSButton](), toggles = [NSSwitch](), labels = [NSTextField]()
        func walk(_ v: NSView) {
            if let b = v as? NSButton { buttons.append(b) }
            if let b = v as? NSSwitch { toggles.append(b) }
            if let l = v as? NSTextField { labels.append(l) }
            for c in v.subviews { walk(c) }
        }
        walk(canvas)
        #if DISKBRIDGE_DRAG
        let removal = buttons.first { $0.identifier?.rawValue == "uninstall" }
        precondition(removal?.title == language(.uninstallApp) && removal!.frame.minY > panel.devicesButton.frame.maxY)
        #else
        precondition(!buttons.contains { $0.identifier?.rawValue == "uninstall" })
        #endif
        guard let languages = buttons.compactMap({ $0 as? NSPopUpButton }).first,
              languages.numberOfItems == 4,
              languages.itemTitles.suffix(3) == ["简体中文", "繁體中文", "English"] else {
            print("FAIL settings must offer system default, Simplified Chinese, Traditional Chinese and English")
            exit(1)
        }
        guard toggles.count == 4 else {
            print("FAIL settings must expose independent login, visibility, write and sidebar controls")
            exit(1)
        }
        let ids = toggles.map { $0.identifier?.rawValue }
        precondition(ids == ["login", "icon", "automatic", "sidebar"])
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
                let showSidebar = mode != "disabled" && mode != "approval"
                let login = mode != "disabled" && approval == .available, visible = mode != "hidden"
                let message = language(busy ? .verified(64) : .volumeCount(2))
                var actions = [SettingsPanel.Action]()
                var selections = [AppLanguage]()
                let menuItems = languages.itemArray
                panel.languages.onSelect = { selections.append($0) }
                for choice in AppLanguage.allCases {
                    let index = AppLanguage.allCases.firstIndex(of: choice)!
                    languages.selectItem(at: index)
                    precondition(languages.sendAction(languages.action, to: languages.target))
                    panel.setLanguage(choice)
                    guard languages.selectedItem === menuItems[index],
                          languages.itemTitles.first == choice(.systemLanguage),
                          languages.accessibilityLabel() == choice(.interfaceLanguage) else {
                        print("FAIL language change replaced the selected menu item or left its label stale")
                        exit(1)
                    }
                    precondition(panel.window.title == choice(.settingsTitle))
                }
                precondition(selections == AppLanguage.allCases)
                panel.setLanguage(language)
                panel.onAction = { actions.append($0) }
                panel.update(login: login, system: approval, visible: visible, automatic: access, sidebar: showSidebar,
                             authorized: access, busy: busy, message: message)
                canvas.layoutSubtreeIfNeeded()
                precondition(actions.isEmpty)
                precondition(toggles.map { $0.state == .on } == [login, visible, access, showSidebar])
                precondition(toggles[2].isEnabled == !busy)
                precondition(labels.contains { $0.stringValue == message })
                if !visible { precondition(labels.contains { $0.stringValue.contains("Spotlight") }) }
                if !access { precondition(labels.contains { $0.stringValue == language(.verifyHint) }) }
                if mode == "approval" { precondition(labels.contains { $0.stringValue == language(.launchDenied) }) }
                if mode == "missing" { precondition(labels.contains { $0.stringValue == language(.launchUnknown) }) }
                for control in (toggles as [NSView]) + buttons + labels where !control.isHidden {
                    let area = canvas.convert(control.bounds, from: control)
                    precondition(canvas.bounds.insetBy(dx: -1, dy: -1).contains(area))
                }
                for field in labels {
                    if field.intrinsicContentSize.width > field.bounds.width + 1 {
                        print("FAIL clipped settings label", language.rawValue, field.stringValue, field.intrinsicContentSize.width, field.bounds.width)
                        exit(1)
                    }
                }
                for button in buttons where !(button is NSPopUpButton) && !button.title.isEmpty {
                    if button.intrinsicContentSize.width > button.bounds.width + 1 {
                        print("FAIL clipped settings button", language.rawValue, button.title, button.intrinsicContentSize.width, button.bounds.width)
                        exit(1)
                    }
                }
                if language == .english {
                    let strings = labels.map { $0.stringValue } + buttons.map { $0.title }
                    precondition(strings.allSatisfy { $0.range(of: #"\p{script=Han}"#, options: .regularExpression) == nil })
                }
                let rep = canvas.bitmapImageRepForCachingDisplay(in: canvas.bounds)!
                canvas.cacheDisplay(in: canvas.bounds, to: rep)
                try rep.representation(using: .png, properties: [:])!.write(
                    to: out.appendingPathComponent("settings-\(mode)-\(tone).png"))
                for toggle in toggles where toggle.isEnabled {
                    toggle.state = toggle.state == .on ? .off : .on
                    precondition(toggle.sendAction(toggle.action, to: toggle.target))
                }
                for b in buttons where b.isEnabled && !(b is NSPopUpButton) { b.performClick(nil) }
                precondition(actions.contains(.visibility(!visible)))
                precondition(actions.contains(.login(!login)))
                precondition(actions.contains(.automatic(!access)) == !busy)
                precondition(actions.contains(.sidebar(!showSidebar)))
                precondition(actions.contains(.help))
                precondition(actions.contains(.system))
                precondition(actions.contains(.devices) == !busy)
                precondition(actions.contains(.finder) == !busy)
                #if DISKBRIDGE_DRAG
                precondition(actions.contains(.uninstall) == !busy)
                #endif
            }
            let longNotice = [Phrase.lostConnection, .networkAccess].map(language.callAsFunction).joined(separator: "\n")
            panel.update(login: true, system: .available, visible: false, automatic: true,
                         authorized: true, busy: false, message: longNotice)
            let notice = labels.first { $0.stringValue == longNotice }!
            let measured = NSTextField(wrappingLabelWithString: longNotice)
            measured.font = notice.font
            measured.preferredMaxLayoutWidth = notice.bounds.width
            let needed = measured.cell!.cellSize(forBounds: .init(x: 0, y: 0, width: notice.bounds.width, height: 300))
            guard notice.frame.height >= needed.height && notice.frame.maxY < panel.devicesButton.frame.minY else {
                print("FAIL long localized status clipped", language.rawValue, notice.frame.height, needed.height)
                exit(1)
            }
            let rep = canvas.bitmapImageRepForCachingDisplay(in: canvas.bounds)!
            canvas.cacheDisplay(in: canvas.bounds, to: rep)
            try rep.representation(using: .png, properties: [:])!.write(
                to: out.appendingPathComponent("settings-notice-\(tone).png"))
            panel.update(login: true, system: .available, visible: false, automatic: true,
                         authorized: true, busy: false, message: language(.empty))
            #if DISKBRIDGE_DRAG
            precondition(canvas.frame.height == 596 && removal!.frame.minY > panel.devicesButton.frame.maxY)
            #else
            precondition(canvas.frame.height == 560)
            #endif
            let alert = SettingsPanel(icon: icon, version: version, language: language)
            alert.window.appearance = style
            let issue = Phrase.writeUnverified.naming("Data")
            let warning = language(issue)
            alert.showWarning(issue)
            alert.setLanguage(.traditional)
            alert.setLanguage(language)
            alert.update(login: true, system: .available, visible: false, automatic: true,
                         authorized: true, busy: false, message: language(.volumeCount(2)))
            let view = alert.window.contentView!
            view.layoutSubtreeIfNeeded()
            let status = view.subviews.compactMap { $0 as? NSTextField }.first { $0.stringValue == warning }!
            precondition(status.toolTip == warning && status.intrinsicContentSize.width <= status.frame.width)
            let image = view.bitmapImageRepForCachingDisplay(in: view.bounds)!
            view.cacheDisplay(in: view.bounds, to: image)
            try image.representation(using: .png, properties: [:])!.write(
                to: out.appendingPathComponent("settings-warning-\(tone).png"))
        }
        print("PASS \(language.rawValue) 18 native settings states, login preference, independent controls and sticky hidden warnings")
    }
}
