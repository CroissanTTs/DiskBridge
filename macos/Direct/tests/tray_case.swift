// SPDX-License-Identifier: MIT
import AppKit
import ServiceManagement
import Synchronization
import UserNotifications

@MainActor private final class TestLogin: LoginRegistration {
    var status: SMAppService.Status = .enabled
    func register() throws { status = .enabled }
    func unregister() throws { status = .notRegistered }
}

/// Exercise the delegate with isolated preferences and a synthetic listing.
/// No system login item, genuine device, mount or eject is involved.
@main struct TrayCases {
    @MainActor static func main() async throws {
        if CommandLine.arguments.last == "--check-access" {
            guard Array(CommandLine.arguments.dropFirst()) == ["disk9900s1", "124", "123", "--check-access"] else { exit(1) }
            return
        }
        if CommandLine.arguments.count == 4 {
            try volumeFixture()
            return
        }
        _ = NSApplication.shared
        NSApp.setActivationPolicy(.prohibited)
        let unverified = CommandLine.arguments.last == "--pending-setup"
        let native = CommandLine.arguments.last == "--native-eject"
        let eject = CommandLine.arguments.last == "--eject"
        let multiple = CommandLine.arguments.last == "--mixed-eject"
        let late = CommandLine.arguments.last == "--failed-eject"
        let renameMode = CommandLine.arguments.last ?? ""
        let rename = ["--rename", "--rename-offline", "--rename-stale", "--rename-failed"].contains(renameMode)
        let active = rename || eject || multiple || late || (CommandLine.arguments.count == 2 && !unverified && !native)
        if active || unverified {
            // A private copy of this test binary must be the only worker a
            // synthetic NTFS listing could start. Do not try an installed app.
            let base = Bundle.main.bundleURL.resolvingSymlinksInPath()
            precondition(base.path == URL(fileURLWithPath: CommandLine.arguments[1]).resolvingSymlinksInPath().path)
            let fixture = base.appendingPathComponent("Contents/Helpers/DiskBridgeVolume")
            let source = URL(fileURLWithPath: CommandLine.arguments[0])
            precondition(trySameFile(fixture, source))
        }
        let suite = "DiskBridge.test.tray." + UUID().uuidString
        let mode = Bundle.main.bundleURL.appendingPathComponent("rename-fixture")
        let renamed = Bundle.main.bundleURL.appendingPathComponent("rename-done")
        if rename { try Data(renameMode.utf8).write(to: mode, options: .withoutOverwriting) }
        defer {
            if rename {
                try? FileManager.default.removeItem(at: mode)
                try? FileManager.default.removeItem(at: renamed)
            }
        }
        let prefs = UserDefaults(suiteName: suite)!
        defer { prefs.removePersistentDomain(forName: suite) }
        AppLanguage.simplified.save(in: prefs)
        func switchLanguage(_ language: AppLanguage, from window: NSWindow) {
            func find(_ view: NSView) -> LanguagePicker? {
                if let picker = view as? LanguagePicker { return picker }
                for child in view.subviews {
                    if let picker = find(child) { return picker }
                }
                return nil
            }
            let picker = find(window.contentView!)!
            picker.selectItem(at: AppLanguage.allCases.firstIndex(of: language)!)
            precondition(picker.sendAction(picker.action, to: picker.target))
            precondition(AppLanguage.read(from: prefs) == language)
        }
        let scope = AccessScope.whole
        if !unverified {
            prefs.set(true, forKey: scope.approvedKey)
            prefs.set(true, forKey: scope.key)
        }
        prefs.set(false, forKey: MenuPresence.key)
        let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
        defer { NSStatusBar.system.removeStatusItem(item) }
        let service = TestLogin()
        let start = Startup(service: service, preferences: prefs)
        @MainActor final class Attempts {
            var count = 0
            var live = 0
            var alerts = [UNNotificationRequest]()
            var removed = Set<String>()
        }
        let attempts = Attempts()
        let setupDrive = Mutex<String?>(nil)
        let releaseInventory = DispatchSemaphore(value: 0)
        let log = EjectDiagnostics { entry in
            multiple && entry.volume.media != 125 ? [] : ["WPS Office"]
        }
        log.notifications.transport = .init(settings: { .authorized }, request: { false },
            add: { attempts.alerts.append($0) }, remove: { attempts.removed.insert($0) })
        let tray = Tray(item: item, preferences: prefs, startup: start, readVolumes: {
            let simulated = setupDrive.withLock { $0 }
            if unverified && simulated == nil { return [] }
            if simulated == "slow" { _ = releaseInventory.wait(timeout: .now() + 18) }
            let ntfs = active || simulated == "NTFS" || simulated == "slow"
            let restored = rename && FileManager.default.fileExists(atPath: renamed.path)
            var devices = [TrayVolume(child: .init(whole: "disk9900", device: "disk9900s1", apfs: !ntfs),
                        connection: 123, media: 124, name: restored ? "资料备份 2026" : "Sample",
                        mount: restored ? "/Volumes/资料备份 2026 1" : "/Volumes/Sample",
                        format: ntfs ? "NTFS" : "APFS", readOnly: ntfs, blocked: false, session: nil,
                        mountedBy: ntfs ? "ntfs" : "apfs")]
            if multiple {
                devices.append(TrayVolume(child: .init(whole: "disk9900", device: "disk9900s2", apfs: false),
                    connection: 123, media: 125, name: "Backup", mount: "/Volumes/Backup",
                    format: "exFAT", readOnly: false, blocked: false, session: nil, mountedBy: "exfat"))
            }
            return devices
        }, loginLaunch: { true }, diagnostics: log, confirmEject: { _, _ in
            attempts.count += 1
            return attempts.count > 1
        }, confirmRename: { volume, old, language in
            precondition(rename && old == "Source" && volume.media == 124 && volume.mount == "/Volumes/Fixture")
            attempts.count += 1
            if attempts.count == 1 { return nil }
            return "资料备份 2026"
        }, liveForRename: { path, stamp in
            precondition(rename && path == "/Volumes/Fixture" && stamp == 942)
            attempts.live += 1
            // The mount disappears while the user confirms the second prompt.
            return attempts.live != 3
        }, ejectDisk: { devices in
            precondition(!rename)
            if multiple {
                precondition(devices.count == 2 && devices.contains { $0.media == 124 && $0.mountedBy == "ntfs" && $0.readOnly })
                throw posix(EBUSY)
            }
            throw posix(ESTALE)
        })
        tray.applicationDidFinishLaunching(.init(name: NSApplication.didFinishLaunchingNotification))
        if unverified {
            try await Task.sleep(for: .milliseconds(2100))
            guard !NSApp.windows.contains(where: { $0.isVisible && $0.title.hasPrefix("Disk Bridge") }) else {
                print("FAIL a hidden login prompted for unfinished setup without a user action")
                exit(1)
            }
            _ = tray.applicationShouldHandleReopen(NSApp, hasVisibleWindows: false)
            let window = NSApp.windows.first { $0.title == "Disk Bridge 设置" && $0.isVisible }!
            let toggle = window.contentView!.subviews.compactMap { $0 as? NSSwitch }.first {
                $0.identifier?.rawValue == "automatic"
            }!
            precondition(toggle.isEnabled && toggle.state == .off && !item.isVisible)
            toggle.state = .on
            precondition(toggle.sendAction(toggle.action, to: toggle.target))
            precondition(toggle.state == .off && !prefs.bool(forKey: scope.approvedKey))
            precondition(NSApp.windows.contains { $0.title == "Disk Bridge" && $0.isVisible })
            let setup = NSApp.windows.first { $0.title == "Disk Bridge" && $0.isVisible }!
            switchLanguage(.english, from: setup)
            precondition(window.title == "Disk Bridge Settings" && !prefs.bool(forKey: scope.approvedKey))
            precondition(!prefs.bool(forKey: scope.key) && toggle.state == .off)
            switchLanguage(.traditional, from: window)
            precondition(setup.isVisible && !prefs.bool(forKey: scope.approvedKey))
            switchLanguage(.english, from: setup)
            func button(_ title: String) -> NSButton? {
                func find(_ view: NSView) -> NSButton? {
                    guard !view.isHidden else { return nil }
                    if let b = view as? NSButton, b.title == title && b.isEnabled { return b }
                    for child in view.subviews {
                        if let match = find(child) { return match }
                    }
                    return nil
                }
                return find(setup.contentView!)
            }
            // Unlike performClick, sendAction won't stop the async main run
            // loop when the button animates inside this headless test.
            func press(_ title: String) {
                let b = button(title)!
                precondition(b.sendAction(b.action, to: b.target))
            }
            press("Verify Access")
            try await eventually("no drive left setup stuck") { button("Rescan") != nil }
            setupDrive.withLock { $0 = "APFS" }
            press("Rescan")
            precondition(button("Rescan") == nil)
            try await eventually("APFS is not an eligible NTFS drive") { button("Rescan") != nil }
            precondition(button("Finish & Enable") == nil && !prefs.bool(forKey: scope.approvedKey))
            setupDrive.withLock { $0 = "slow" }
            press("Rescan")
            try await eventually("stalled inventory left the verification button disabled", attempts: 390) {
                button("Verify Access") != nil
            }
            setupDrive.withLock { $0 = "APFS" }
            releaseInventory.signal()
            try await Task.sleep(for: .milliseconds(500))
            precondition(button("Verify Access") != nil && button("Finish & Enable") == nil)
            press("Set Up Later")
            precondition(!setup.isVisible && !prefs.bool(forKey: scope.key))
            toggle.state = .on
            precondition(toggle.sendAction(toggle.action, to: toggle.target) && setup.isVisible)
            press("Verify Access")
            try await eventually("setup could not be resumed") { button("Rescan") != nil }
            setupDrive.withLock { $0 = "NTFS" }
            NSWorkspace.shared.notificationCenter.post(name: NSWorkspace.didMountNotification, object: nil)
            try await eventually("attaching an eligible drive did not resume verification") {
                button("Finish & Enable") != nil
            }
            precondition(!prefs.bool(forKey: scope.approvedKey) && !prefs.bool(forKey: scope.key))
            setup.performClose(nil)
            precondition(!setup.isVisible && !prefs.bool(forKey: scope.approvedKey))
            print("PASS empty inventory, APFS rescan, timeout, stale response, defer, resume and NTFS arrival without enabling writes")
            print("PASS quiet login and live first-run language selection without granting access")
            return
        }
        guard !item.isVisible && item.behavior.contains(.removalAllowed) &&
              !item.behavior.contains(.terminationOnRemoval) else {
            print("FAIL hidden login restored a visible or non-removable status item")
            exit(1)
        }
        func panel() -> NSWindow? {
            NSApp.windows.first(where: { $0.title == "Disk Bridge 设置" })
        }
        precondition(panel() == nil, "a background login must not open settings")
        _ = tray.applicationShouldHandleReopen(NSApp, hasVisibleWindows: false)
        let window = panel()!
        let entries = window.contentView!.subviews
        func flip(_ id: String) {
            let toggle = entries.compactMap { $0 as? NSSwitch }.first { $0.identifier?.rawValue == id }!
            precondition(toggle.isEnabled)
            toggle.state = toggle.state == .on ? .off : .on
            precondition(toggle.sendAction(toggle.action, to: toggle.target))
        }
        let menu = entries.compactMap { $0 as? NSButton }.first { $0.title == "硬盘菜单" }!.menu!
        func writable() -> Bool {
            menu.items.contains { entry in
                guard case let .open(volume)? = entry.representedObject as? MenuAction else { return false }
                return volume.mountedBy == "nfs" && !volume.readOnly && volume.mount == "/Volumes/Fixture"
            }
        }
        if active { try await eventually("the simulated volume never became writable", writable) }
        if rename {
            func request() {
                let matches = menu.items.indices.filter { index in
                    if case let .rename(v, stamp)? = menu.items[index].representedObject as? MenuAction {
                        return v.media == 124 && stamp == 942
                    }
                    return false
                }
                precondition(matches.count == 1)
                menu.performActionForItem(at: matches[0])
            }
            request()
            precondition(writable() && attempts.count == 1)
            request()
            precondition(writable() && attempts.count == 2 && attempts.live == 3)
            request()
            precondition(tray.applicationShouldTerminate(NSApp) == .terminateCancel)
            try await eventually("busy rename must leave the same mount available") {
                writable() && menu.items.contains { $0.title == Phrase.labelBusy.simplified }
            }
            precondition(attempts.alerts.isEmpty && log.reports.isEmpty)
            request()
            let expected: Phrase = switch renameMode {
            case "--rename-offline": .labelOffline
            case "--rename-stale": .labelStale
            case "--rename-failed": .labelUnverified
            default: .labelSaved
            }
            try await eventually("missing rename result") {
                menu.items.contains { $0.title == expected.simplified }
            }
            if renameMode == "--rename" {
                try await eventually("renamed partition was not taken over again") {
                    menu.items.contains { row in
                        if case let .rename(v, stamp)? = row.representedObject as? MenuAction {
                            return stamp == 943 && v.media == 124 && v.name == "资料备份 2026" &&
                                v.mount == "/Volumes/资料备份 2026 1" && !v.readOnly
                        }
                        return false
                    }
                }
                let pause = menu.items.firstIndex { ($0.representedObject as? MenuAction) == .automatic }!
                menu.performActionForItem(at: pause)
                try await eventually("worker did not restore read-only mount") {
                    menu.items.contains { item in
                        guard case let .open(v)? = item.representedObject as? MenuAction else { return false }
                        return v.mountedBy == "ntfs" && v.readOnly
                    }
                }
            } else {
                try await Task.sleep(for: .milliseconds(900))
                precondition(!writable() && !menu.items.contains { $0.title.contains("已安全推出") })
            }
            precondition(attempts.count == 4 && attempts.alerts.isEmpty && log.reports.isEmpty)
            window.close()
            precondition(tray.applicationShouldTerminate(NSApp) == .terminateNow)
            print("PASS rename menu, cancel, replaced endpoint, busy file and \(renameMode)")
            return
        }
        precondition(!menu.items.contains { row in
            if case .rename? = row.representedObject as? MenuAction { return true }
            return false
        })
        try await eventually("no eject command after discovery") {
            menu.items.contains { row in
                if case let .eject(group)? = row.representedObject as? MenuAction { return group.first?.name == "Sample" }
                return false
            }
        }
        if eject || native || multiple || late {
            func performEject() {
                let index = menu.items.firstIndex { item in
                    if case .eject? = item.representedObject as? MenuAction { return item.isEnabled }
                    return false
                }!
                menu.performActionForItem(at: index)
            }
            precondition(attempts.alerts.isEmpty)
            performEject()
            precondition(attempts.count == 1 && attempts.alerts.isEmpty && log.reports.isEmpty)
            let marker = Bundle.main.bundleURL.appendingPathComponent("fail-eject-once")
            if late { try Data().write(to: marker, options: .withoutOverwriting) }
            defer { if late { try? FileManager.default.removeItem(at: marker) } }
            performEject()
            try await eventually("no notification for failed eject") { attempts.alerts.count == 1 }
            let alert = attempts.alerts[0]
            let report = log.reports[123]!
            precondition(alert.identifier == report.id.uuidString)
            precondition(alert.content.title.contains(multiple ? "Backup" : "Sample"))
            precondition(alert.content.body.contains("WPS Office") == (eject || multiple))
            precondition(report.reason == (native ? .changed : late ? .verification : .inUse))
            precondition(!alert.content.body.contains("/Volumes"))
            if late {
                precondition(alert.content.body.contains("核验"))
                precondition(!writable() && !item.isVisible)
                precondition(entries.compactMap { $0 as? NSTextField }.contains { $0.stringValue.contains("核验") })
                precondition(tray.applicationShouldTerminate(NSApp) == .terminateNow)
                print("PASS verification failure takes priority over occupancy and never reports success")
                return
            }
            let summary = report.summary(in: .simplified)
            precondition(entries.compactMap { $0 as? NSTextField }.contains { $0.stringValue.contains(summary) })
            guard let index = menu.items.firstIndex(where: { $0.title.contains(report.clock) }),
                  index > 0, menu.items[index].indentationLevel == 1,
                  menu.items[index-1].title.contains(multiple ? "Backup" : "Sample"),
                  !menu.items.contains(where: { $0.title == Phrase.filesBusy.simplified }) else {
                print("FAIL show the explanation only once under its drive in the commands menu")
                exit(1)
            }
            window.close()
            log.notifications.open(alert.identifier)
            try await eventually("notification click did not restore hidden settings") {
                NSApp.windows.contains { newWindow in
                    newWindow !== window && newWindow.isVisible && newWindow.title == "Disk Bridge 设置" &&
                    newWindow.contentView!.subviews.compactMap { $0 as? NSTextField }.contains {
                        $0.stringValue.contains(summary)
                    }
                }
            }
            if eject {
                precondition(writable() && !item.isVisible)
                performEject()
                try await eventually("second eject did not finish") {
                    attempts.removed.contains(alert.identifier) &&
                    menu.items.contains { $0.title.contains("已安全推出") }
                }
                precondition(log.reports.isEmpty && attempts.alerts.count == 1 && !writable())
                // The synthetic catalog still reports the same physical
                // disk, mounted natively read-only after the worker exits.
                try await eventually("a remounted disk still says it is safe to unplug") {
                    let mounted = menu.items.contains { item in
                        guard case let .open(v)? = item.representedObject as? MenuAction else { return false }
                        return v.connection == 123 && v.media == 124 && v.mounted && v.readOnly && v.mountedBy == "ntfs"
                    }
                    return mounted && !menu.items.contains { $0.title.contains("已安全推出") }
                }
            }
            NSApp.windows.first { $0.title == "Disk Bridge 设置" && $0.isVisible }?.close()
            precondition(tray.applicationShouldTerminate(NSApp) == .terminateNow)
            print(multiple ? "PASS mixed NTFS and exFAT restore, sibling attribution and one notification" :
                  eject ? "PASS controlled busy refusal, notification, hidden panel and successful retry" :
                          "PASS canceled and changed native eject with no false app attribution")
            return
        }
        let choices = menu.items.compactMap { $0.representedObject as? MenuAction }
        precondition(choices.contains(.quit) && choices.contains(.refresh))
        precondition(choices.contains { if case .eject(let group) = $0 { return group.first?.name == "Sample" }; return false })
        for choice in [AppLanguage.english, .traditional, .system, .simplified] {
            switchLanguage(choice, from: window)
            precondition(window.title == choice(.settingsTitle))
            precondition(menu.items.contains { $0.title == choice(.ejectAll) })
            precondition(menu.items.contains { $0.title == choice(.refresh) })
            precondition(menu.items.compactMap { $0.representedObject as? MenuAction } == choices)
            precondition(!item.isVisible && prefs.bool(forKey: scope.approvedKey))
            precondition(start.enabled && prefs.bool(forKey: scope.key))
            if active { precondition(writable()) }
        }
        flip("login")
        precondition(!start.enabled && !item.isVisible && prefs.bool(forKey: scope.key))
        flip("icon")
        precondition(item.isVisible && !start.enabled)
        precondition(item.button?.target === tray && item.button?.action != nil && item.button?.image != nil)
        item.isVisible = false
        precondition(!prefs.bool(forKey: MenuPresence.key) && prefs.bool(forKey: scope.key))
        precondition(entries.compactMap { $0 as? NSSwitch }.first { $0.identifier?.rawValue == "icon" }?.state == .off)
        if active {
            window.close()
            precondition(!tray.applicationShouldTerminateAfterLastWindowClosed(NSApp))
            // Wait through a second catalog refresh after the window is gone.
            try await Task.sleep(for: .milliseconds(2200))
            precondition(writable() && !item.isVisible && !start.enabled)
            precondition(!NSApp.windows.contains { $0.title == "Disk Bridge 设置" && $0.isVisible })
            try Data().write(to: Bundle.main.bundleURL.appendingPathComponent("simulate-failure"))
            try await eventually("missing warning for a failed hidden writer") {
                NSApp.windows.contains { window in
                    window.title == "Disk Bridge 设置" && window.isVisible &&
                    window.contentView!.subviews.compactMap { $0 as? NSTextField }.contains {
                        $0.stringValue.contains("写入未通过核验") && $0.stringValue.contains("Sample")
                    }
                }
            }
            precondition(!writable() && !item.isVisible && prefs.bool(forKey: scope.key))
            let warningPanel = NSApp.windows.first { $0.title == "Disk Bridge 设置" && $0.isVisible }!
            let controls = warningPanel.contentView!.subviews
            for choice in [AppLanguage.traditional, .english, .simplified] {
                switchLanguage(choice, from: warningPanel)
                precondition(controls.compactMap { $0 as? NSTextField }.contains {
                    $0.stringValue == choice(Phrase.writeUnverified.naming("Sample"))
                })
            }
            let auto = controls.compactMap { $0 as? NSSwitch }.first { $0.identifier?.rawValue == "automatic" }!
            auto.state = .off
            precondition(auto.sendAction(auto.action, to: auto.target))
            guard controls.compactMap({ $0 as? NSTextField }).contains(where: {
                $0.stringValue.contains("写入未通过核验") && $0.toolTip?.contains("Sample") == true
            }) else {
                print("FAIL ordinary status replaced the warning before the user dismissed it")
                exit(1)
            }
            warningPanel.close()
            _ = tray.applicationShouldHandleReopen(NSApp, hasVisibleWindows: false)
            let restored = NSApp.windows.first { $0.title == "Disk Bridge 设置" && $0.isVisible }!
            precondition(restored.contentView!.subviews.compactMap { $0 as? NSTextField }.contains {
                $0.stringValue == "已暂停自动写入"
            })
            restored.close()
            precondition(tray.applicationShouldTerminate(NSApp) == .terminateNow)
            precondition(attempts.alerts.isEmpty && log.reports.isEmpty)
            print("PASS simulated writer survived language changes, login-off, icon removal and panel close, then surfaced a late failure")
            return
        }
        flip("automatic")
        precondition(!prefs.bool(forKey: scope.key) && prefs.bool(forKey: scope.approvedKey))
        flip("automatic")
        precondition(!item.isVisible && prefs.bool(forKey: scope.key))
        switchLanguage(.english, from: window)
        window.close()
        _ = tray.applicationShouldHandleReopen(NSApp, hasVisibleWindows: false)
        let next = NSApp.windows.first { $0 !== window && $0.title == "Disk Bridge Settings" }
        precondition(next != nil && !item.isVisible && !start.enabled)
        next?.close()
        precondition(tray.applicationShouldTerminate(NSApp) == .terminateNow)
        print("PASS hidden login, reopen in English, independent switches, unchanged volume and eject actions")
    }

    @MainActor private static func eventually(_ message: String, attempts: Int = 100, _ predicate: () -> Bool) async throws {
        for _ in 0..<attempts {
            if predicate() { return }
            try await Task.sleep(for: .milliseconds(30))
        }
        print("FAIL " + message)
        exit(1)
    }

    private static func trySameFile(_ a: URL, _ b: URL) -> Bool {
        var first = stat(), second = stat()
        return lstat(a.path, &first) == 0 && lstat(b.path, &second) == 0 &&
            first.st_dev == second.st_dev && first.st_ino == second.st_ino
    }

    private static func volumeFixture() throws {
        let args = CommandLine.arguments
        guard Array(args.dropFirst()) == ["disk9900s1", "124", "123"] else { exit(1) }
        let marker = URL(fileURLWithPath: args[0]).deletingLastPathComponent()
            .deletingLastPathComponent().deletingLastPathComponent().appendingPathComponent("simulate-failure")
        let output = FileHandle.standardOutput
        let dir = marker.deletingLastPathComponent()
        let mode = try? String(contentsOf: dir.appendingPathComponent("rename-fixture"), encoding: .utf8)
        let done = dir.appendingPathComponent("rename-done")
        let restored = FileManager.default.fileExists(atPath: done.path)
        var greeting = "checking\t\nacquiring\t\n"
        if mode != nil {
            greeting += restored ? "endpoint\t943\nlabel\t资料备份 2026\n" : "endpoint\t942\nlabel\tSource\n"
        }
        greeting += restored ? "ready\t/Volumes/资料备份 2026 1\n" : "ready\t/Volumes/Fixture\n"
        try output.write(contentsOf: Data(greeting.utf8))
        var input = pollfd(fd: STDIN_FILENO, events: Int16(POLLIN), revents: 0)
        var requests = 0
        for _ in 0..<600 {
            if poll(&input, 1, 20) != 0 {
                var cmd: UInt8 = 0
                guard read(STDIN_FILENO, &cmd, 1) == 1 else { exit(2) }
                if cmd == 110, let mode {
                    let data = try FileHandle.standardInput.read(upToCount: 194)
                    guard !restored, data == VolumeLabel.command(from: "Source", to: "资料备份 2026")?.dropFirst()
                    else { exit(5) }
                    requests += 1
                    if requests == 1 {
                        try output.write(contentsOf: Data("busy\tin-use\n".utf8))
                        continue
                    }
                    try output.write(contentsOf: Data("verifying\t\nrenaming\t\n".utf8))
                    if mode == "--rename-failed" {
                        try output.write(contentsOf: Data("failed\t5 rename verification\n".utf8))
                        exit(3)
                    }
                    if mode == "--rename-offline" {
                        try output.write(contentsOf: Data("renameOffline\t\n".utf8))
                    } else if mode == "--rename-stale" {
                        try output.write(contentsOf: Data("renamed\t/Volumes/Sample\n".utf8))
                    } else {
                        try Data().write(to: done, options: .withoutOverwriting)
                        try output.write(contentsOf: Data("renamed\t/Volumes/资料备份 2026 1\n".utf8))
                    }
                    return
                }
                if cmd == 112 {
                    try output.write(contentsOf: Data("verifying\t\npaused\t\n".utf8))
                    return
                }
                guard cmd == 101 else { exit(2) }
                if FileManager.default.fileExists(atPath: marker.deletingLastPathComponent()
                    .appendingPathComponent("fail-eject-once").path) {
                    try output.write(contentsOf: Data("verifying\t\nfailed\t5 final flush\n".utf8))
                    exit(3)
                }
                requests += 1
                if requests == 1 {
                    try output.write(contentsOf: Data("busy\tin-use\n".utf8))
                } else {
                    try output.write(contentsOf: Data("verifying\t\nejected\t\n".utf8))
                    return
                }
            }
            if FileManager.default.fileExists(atPath: marker.path) {
                try output.write(contentsOf: Data("verifying\t\nfailed\t5 final verification\n".utf8))
                exit(3)
            }
        }
        exit(4)
    }
}
