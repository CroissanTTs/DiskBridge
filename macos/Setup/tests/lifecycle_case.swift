// SPDX-License-Identifier: MIT
// The real FirstRun, menu, access panel and service controls. No PackageKit,
// launchctl, genuine device, login registration, or system privacy operations.
import AppKit
import os
import ServiceManagement

enum SetupIssue: Error, Sendable { case inUse, conflict, invalid, cancelled, failed, incomplete }
private struct Host: Sendable {
    var state: InstallPlan.State = .fresh
    var destination = true
    var online = false
    var scans = 0
    var inspections = 0
    var requests = [SetupOperation]()
    var failNext: SetupIssue?
    var occupied = false
    var root: URL?
    var leftover = false
    var gate: DispatchSemaphore?
    var devices = [TrayVolume]()
}
private let host = OSAllocatedUnfairLock(initialState: Host())
let releasePlan = InstallPlan(version: "x", files: [:], previous: nil, previousSeal: nil, old: [:], packages: [:])
enum MenuIdentity { static func running() throws -> String { "test" } }
struct SetupInstaller: Sendable {
    let plan: InstallPlan
    let app: URL
    let seal: String
    static var launchedFromApplications: Bool { host.withLock { $0.destination } }
    var atDestination: Bool { Self.launchedFromApplications }
    func inspect() throws -> InstallPlan.State {
        let gate = host.withLock { value in
            value.inspections += 1
            return value.gate
        }
        if let gate { precondition(gate.wait(timeout: .now() + 4) == .success) }
        return host.withLock { $0.state }
    }
    func operational() throws -> Bool { host.withLock { $0.online } }
    func inspectSystem() throws -> InstallPlan.State { host.withLock { $0.leftover ? .conflict : $0.state } }
    func requireIdle() throws {
        if host.withLock({ $0.occupied }) { throw SetupIssue.inUse }
    }
    func removalPaths(installed: Bool) throws -> RemovalPaths {
        guard let root = host.withLock({ $0.root }) else { throw SetupIssue.conflict }
        return try RemovalPaths(root: root, home: root.appendingPathComponent("home"), installed: installed)
    }
    func perform(_ operation: SetupOperation, prompt: String, removing: InstallPlan.State? = nil) throws {
        precondition(!prompt.isEmpty)
        try host.withLock { value in
            precondition(value.state.allows(operation) && (value.destination || operation.removesFiles))
            if let removing { precondition(removing == value.state && operation.removesFiles) }
            value.requests.append(operation)
            if let error = value.failNext {
                value.failNext = nil
                throw error
            }
            value.state = operation.removesFiles ? .fresh : .current
            value.online = !operation.removesFiles
        }
    }
}

@MainActor private final class TestLogin: LoginRegistration {
    var status: SMAppService.Status = .enabled
    func register() throws { fatalError("No registration expected") }
    func unregister() throws { fatalError("No removal expected") }
}

@main @MainActor struct LaunchTest {
    static func main() async throws {
        let app = NSApplication.shared
        app.setActivationPolicy(.prohibited)
        let begin = Notification(name: NSApplication.didFinishLaunchingNotification)
        let original = getpid()
        func wait(_ description: String, _ predicate: () -> Bool) async throws {
            for _ in 0..<500 {
                if predicate() { return }
                try await Task.sleep(for: .milliseconds(10))
            }
            fatalError(description)
        }
        func device(_ connection: UInt64, _ format: String = "NTFS", _ driver: String = "ntfs",
                    partition: Int = 1, blocked: Bool = false) -> TrayVolume {
            TrayVolume(child: Partition(whole: "disk9900", device: "disk9900s\(partition)", apfs: format == "APFS"),
                       connection: connection, media: 1000 + connection + UInt64(partition), name: "Example",
                       mount: "/Volumes/Example", format: format, readOnly: true, blocked: blocked,
                       session: nil, mountedBy: driver)
        }
        func button(_ window: NSWindow, line: Int = #line, matching: (NSButton) -> Bool) -> NSButton {
            var seen = [String]()
            func search(_ node: NSView) -> NSButton? {
                if node.isHidden { return nil }
                if let b = node as? NSButton {
                    seen.append(b.title)
                    if b.isEnabled && matching(b) { return b }
                }
                return node.subviews.compactMap(search).first
            }
            guard let match = search(window.contentView!) else { fatalError("Missing button on line \(line): \(seen)") }
            return match
        }
        func press(_ b: NSButton) { precondition(b.sendAction(b.action, to: b.target)) }
        func checkDMG() async throws {
            host.withLock { $0.destination = false }
            let mounted = FirstRun()
            mounted.applicationDidFinishLaunching(begin)
            try await wait("Mounted app should request a drag") { mounted.testPanel?.page == .copy }
            host.withLock { $0.state = .current; $0.online = true }
            let existing = FirstRun()
            existing.applicationDidFinishLaunching(begin)
            try await wait("Matching image should offer removal") { existing.testPanel?.page == .ready(.current) }
            precondition(host.withLock { $0.requests.isEmpty && $0.scans == 0 })
        }
        try await checkDMG()
        host.withLock { $0 = Host() }
        let suite = "DiskBridge.lifecycle." + UUID().uuidString
        let prefs = UserDefaults(suiteName: suite)!
        defer { prefs.removePersistentDomain(forName: suite) }
        AppLanguage.english.save(in: prefs)
        prefs.set(false, forKey: MenuPresence.key)
        let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
        defer { NSStatusBar.system.removeStatusItem(item) }
        let startup = Startup(service: TestLogin(), preferences: prefs)
        let setup = FirstRun()
        let tray = Tray(item: item, preferences: prefs, startup: startup, readVolumes: {
            host.withLock { $0.scans += 1; return $0.devices }
        }, loginLaunch: { true }, ejectDisk: { _ in fatalError("Never eject a volume in setup") })
        app.delegate = setup
        setup.injectedTray = tray
        tray.testAdmission = { _ in fatalError("Unverified preferences must never launch a worker") }
        setup.applicationDidFinishLaunching(begin)
        func inspectCount() -> Int { host.withLock { $0.inspections } }
        func calls() -> [SetupOperation] { host.withLock { $0.requests } }
        func quiet() -> Bool { setup.testPanel == nil && !tray.testManaging && tray.testAccess?.isVisible != true }
        func scan(_ devices: [TrayVolume]) async throws {
            host.withLock { $0.devices = devices }
            tray.testScan()
            try await wait("Volume observation did not finish") { !tray.testChecking }
        }
        func primary() { press(button(setup.testPanel!.window) { $0.keyEquivalent == "\r" }) }
        func dismiss() { press(button(setup.testPanel!.window) { $0.keyEquivalent == "\u{1b}" }) }
        func deferAccess() { press(button(tray.testAccess!) { $0.title == AppLanguage.read(from: prefs)(.later) }) }
        try await Task.sleep(for: .milliseconds(2300))
        precondition(quiet() && inspectCount() == 0 && calls().isEmpty && app.delegate === tray)
        try await scan([device(1, "APFS", "apfs"), device(2, "exFAT", "exfat"), device(3, "NTFS", "volisle"),
                        device(4, blocked: true)])
        precondition(quiet() && inspectCount() == 0)
        let blocked = DispatchSemaphore(value: 0)
        host.withLock { $0.gate = blocked }
        try await scan([device(5)])
        try await wait("Missing preflight") { inspectCount() == 1 }
        try await scan([])
        host.withLock { $0.gate = nil }
        blocked.signal()
        try await wait("Late preflight displayed a stale prompt") { quiet() }
        print("PASS no service probe before NTFS, filtered APFS/exFAT/other driver/blocked media, disconnect during inspection")
        try await scan([device(6), device(6, partition: 2)])
        try await wait("First NTFS was ignored") { setup.testPanel?.page == .ready(.fresh) }
        precondition(calls().isEmpty && setup.testPanel?.detected == true)
        dismiss()
        try await scan([device(6)])
        try await scan([])
        try await scan([device(6, partition: 2)])
        precondition(quiet() && inspectCount() == 2 && calls().isEmpty)
        try await scan([device(7)])
        try await wait("Replug should explain setup") { setup.testPanel?.page == .ready(.fresh) }
        try await scan([])
        try await wait("Unplug should dismiss automatic setup") { quiet() }
        try await scan([device(8)])
        try await wait("Missing next eligible drive") { setup.testPanel?.page == .ready(.fresh) }
        host.withLock { $0.failNext = .cancelled }
        primary()
        precondition(setup.working && tray.applicationShouldTerminate(app) == .terminateCancel)
        try await wait("Expected cancellation") { setup.testPanel?.page == .issue(.cancelled) }
        precondition(calls() == [.install])
        primary()
        try await wait("Cannot retry") { setup.testPanel?.page == .ready(.fresh) }
        precondition(calls() == [.install], "Check Again must not re-prompt for administrator privileges")
        primary()
        try await wait("Missing access phase") { tray.testAccess?.isVisible == true }
        precondition(getpid() == original && calls() == [.install, .install] && app.delegate === tray)
        deferAccess()
        try await scan([device(8)])
        precondition(quiet() && !prefs.bool(forKey: AccessScope.current.approvedKey))
        try await scan([device(9)])
        try await wait("Missing permission reminder") { tray.testAccess?.isVisible == true }
        deferAccess()
        precondition(calls() == [.install, .install], "Service was installed twice")
        print("PASS later, same physical connection, repeated scans, reconnect, explicit retry, no automatic grant, same process")
        try await scan([])
        tray.testManage()
        try await wait("Cannot manage configured service") { setup.testPanel?.page == .ready(.current) }
        primary()
        try await wait("Could not close management") { quiet() }
        host.withLock { $0.online = false }
        tray.testManage()
        try await wait("Offline service not detected") { setup.testPanel?.page == .offline }
        dismiss()
        host.withLock { $0.state = .previous; $0.online = false }
        try await scan([device(10)])
        try await wait("Missing update") { setup.testPanel?.page == .ready(.previous) }
        primary()
        try await wait("Upgrade did not resume the permission flow") { tray.testAccess?.isVisible == true }
        precondition(calls() == [.install, .install, .update])
        deferAccess()
        try await scan([])
        host.withLock { $0.state = .conflict }
        tray.testManage()
        try await wait("Mismatched service accepted") { setup.testPanel?.page == .ready(.conflict) }
        dismiss()
        precondition(quiet() && !prefs.bool(forKey: AccessScope.current.key))
        host.withLock { $0 = Host(state: .orphan) }
        tray.testManage()
        try await wait("Missing explicit cleanup action") { setup.testPanel?.page == .ready(.orphan) }
        precondition(calls().isEmpty)
        primary()
        try await wait("Cleanup didn't return to setup") { setup.testPanel?.page == .ready(.fresh) }
        precondition(calls() == [.clean] && !prefs.bool(forKey: AccessScope.current.approvedKey))
        dismiss()
        host.withLock { $0 = Host() }
        tray.testManage()
        try await wait("Explicit service setup should work without a drive") { setup.testPanel?.page == .ready(.fresh) }
        precondition(setup.testPanel?.detected == false && calls().isEmpty)
        primary()
        try await wait("No-drive setup forced a permissions window") { setup.testPanel?.page == .installed }
        precondition(tray.testAccess?.isVisible != true && calls() == [.install])
        primary()
        try await scan([])
        precondition(quiet() && !prefs.bool(forKey: AccessScope.current.approvedKey))
        try await scan([device(11)])
        try await wait("Manual install did not defer verification to the next drive") { tray.testAccess?.isVisible == true }
        precondition(calls() == [.install] && inspectCount() == 1)
        deferAccess()
        tray.applicationWillTerminate(.init(name: NSApplication.willTerminateNotification))
        print("PASS offscreen menu, manual management, unavailable service, upgrade and conflicting files")
        print("PASS explicit no-drive configuration, deferred permissions on first attachment")

        // A previously verified user paused automatic writes. Launch from
        // Applications with a drive already present, then opt in explicitly.
        let plugged = device(12)
        host.withLock { $0 = Host(state: .previous, devices: [plugged]) }
        prefs.set(true, forKey: AccessScope.current.approvedKey)
        prefs.set(false, forKey: AccessScope.current.key)
        prefs.set(true, forKey: MenuPresence.key)
        let next = FirstRun()
        var admissions = [UInt64]()
        let paused = Tray(item: item, preferences: prefs, startup: startup, readVolumes: {
            host.withLock { $0.scans += 1; return $0.devices }
        }, loginLaunch: { false }, ejectDisk: { _ in fatalError("Unexpected eject") })
        paused.testAdmission = { admissions.append($0.connection) }
        next.injectedTray = paused
        app.delegate = next
        next.applicationDidFinishLaunching(begin)
        try await wait("Paused drive was not observed") { !paused.testChecking && paused.hasSetupDrive }
        precondition(inspectCount() == 0 && next.testPanel == nil && !paused.testManaging && admissions.isEmpty)
        paused.testAutomatic(true)
        try await wait("Re-enable must inspect the old service") { next.testPanel?.page == .ready(.previous) }
        precondition(admissions.isEmpty && calls().isEmpty)
        press(button(next.testPanel!.window) { $0.keyEquivalent == "\u{1b}" })
        paused.testScan()
        try await wait("Rescan did not finish") { !paused.testChecking }
        precondition(next.testPanel == nil && admissions.isEmpty && calls().isEmpty)
        paused.testAutomatic(false)
        paused.testAutomatic(true)
        try await wait("Explicit second attempt suppressed by Later") { next.testPanel?.page == .ready(.previous) }
        press(button(next.testPanel!.window) { $0.keyEquivalent == "\r" })
        try await wait("Previously approved drive did not resume after the verified upgrade") { admissions == [12] }
        precondition(next.testPanel == nil && calls() == [.update] && paused.testAccess == nil)
        paused.testScan()
        try await wait("Rescan did not finish") { !paused.testChecking }
        precondition(admissions == [12] && inspectCount() == 2)
        paused.applicationWillTerminate(.init(name: NSApplication.willTerminateNotification))
        print("PASS prior pause, explicit retry, verified service required and single admission after update")

        // Normal Finder launch with default menu visibility. No installed
        // service is inspected at startup, even with saved write consent.
        host.withLock { $0 = Host(state: .current, online: true) }
        prefs.removeObject(forKey: MenuPresence.key)
        let ready = FirstRun()
        let active = Tray(item: item, preferences: prefs, startup: startup, readVolumes: {
            host.withLock { $0.scans += 1; return $0.devices }
        }, loginLaunch: { false }, ejectDisk: { _ in fatalError("Unexpected eject") })
        active.testAdmission = { admissions.append($0.connection) }
        ready.injectedTray = active
        app.delegate = ready
        ready.applicationDidFinishLaunching(begin)
        try await wait("First launch scan missing") { !active.testChecking }
        precondition(ready.testPanel == nil && active.testAccess == nil && inspectCount() == 0)
        let newDevice = device(13)
        host.withLock { $0.devices = [newDevice] }
        for _ in 0..<8 { active.testMount() }
        try await wait("Missed the mounted drive") { admissions == [12, 13] }
        try await Task.sleep(for: .milliseconds(2150))
        precondition(admissions == [12, 13] && ready.testPanel == nil && active.testAccess == nil)
        precondition(inspectCount() == 1 && calls().isEmpty)
        active.applicationWillTerminate(.init(name: NSApplication.willTerminateNotification))
        print("PASS idle Finder launch, eight coalesced mount events, existing permission, one preflight and no setup UI")

        let fm = FileManager.default
        let root = fm.temporaryDirectory.resolvingSymlinksInPath().appendingPathComponent(UUID().uuidString)
        defer { try? fm.removeItem(at: root) }
        let copy = root.appendingPathComponent(InstallPlan.menu)
        try fm.createDirectory(at: copy, withIntermediateDirectories: true)
        let account = "DiskBridge.cleanup." + UUID().uuidString
        let user = UserDefaults(suiteName: account)!
        defer { user.removePersistentDomain(forName: account) }
        user.set(true, forKey: "remember")
        var unregisters = 0
        let restricted = RemovalAccount(defaults: user, domain: account, sidebar: FinderSidebar(preferences: user),
                                        unregister: { unregisters += 1; return true }, trash: { item in
            precondition(item.path == copy.path)
            try FileManager.default.moveItem(at: item, to: root.appendingPathComponent("trash"))
        })
        let remove = FirstRun()
        let uninstallTray = Tray(item: item, preferences: prefs, startup: startup, readVolumes: { [] },
                                 loginLaunch: { true }, ejectDisk: { _ in fatalError("Never force eject") })
        host.withLock { $0 = Host(state: .current, online: true, root: root) }
        remove.injectedTray = uninstallTray
        remove.testAccount = restricted
        app.delegate = remove
        remove.applicationDidFinishLaunching(begin)
        func clickRemove() {
            let panel = uninstallTray.testSettings()
            press(button(panel) { $0.identifier?.rawValue == "uninstall" })
        }
        func confirm(_ flow: FirstRun) {
            press(button(flow.testPanel!.window) { $0.identifier?.rawValue == "confirm-uninstall" })
        }
        clickRemove()
        try await wait("Missing uninstall review") { remove.testPanel?.page == .review(rescue: false) }
        press(button(remove.testPanel!.window) { $0.keyEquivalent == "\u{1b}" })
        precondition(calls().isEmpty && user.bool(forKey: "remember") && unregisters == 0)
        precondition(uninstallTray.testSettingsShows == 2 && !uninstallTray.testManaging)
        clickRemove()
        try await wait("Missing second review") { remove.testPanel?.page == .review(rescue: false) }
        host.withLock { $0.occupied = true }
        confirm(remove)
        try await wait("Newly occupied volume ignored") { remove.testPanel?.page == .issue(.inUse) }
        precondition(calls().isEmpty && user.bool(forKey: "remember"))
        host.withLock { $0.occupied = false; $0.failNext = .cancelled }
        press(button(remove.testPanel!.window) { $0.keyEquivalent == "\r" })
        try await wait("Retry should return to review") { remove.testPanel?.page == .review(rescue: false) }
        confirm(remove)
        try await wait("Cancellation ignored") { remove.testPanel?.page == .issue(.cancelled) }
        precondition(calls() == [.remove] && unregisters == 0 && user.bool(forKey: "remember"))
        press(button(remove.testPanel!.window) { $0.keyEquivalent == "\r" })
        try await wait("Confirmation required after cancellation") { remove.testPanel?.page == .review(rescue: false) }
        confirm(remove)
        precondition(remove.working && uninstallTray.applicationShouldTerminate(app) == .terminateCancel)
        try await wait("Uninstall did not finish") { remove.testPanel?.page == .uninstalled([]) }
        precondition(calls() == [.remove, .remove] && !user.bool(forKey: "remember") && unregisters == 1)
        precondition(!fm.fileExists(atPath: copy.path))
        uninstallTray.applicationWillTerminate(.init(name: NSApplication.willTerminateNotification))
        print("PASS actual settings entry, cancellation, in-use recheck, admin refusal, confirmed uninstall")

        for state: InstallPlan.State in [.current, .orphan, .fresh, .conflict] {
            user.set(true, forKey: "remember")
            host.withLock { $0 = Host(state: state, destination: false, root: root) }
            let rescue = FirstRun()
            rescue.testAccount = restricted
            rescue.applicationDidFinishLaunching(begin)
            try await wait("DMG rescue link missing") { rescue.testPanel?.page == .copy }
            press(button(rescue.testPanel!.window) { $0.title == rescue.testPanel!.language(.rescueButton) })
            if state == .conflict {
                try await wait("Conflict must stop cleanup") { rescue.testPanel?.page == .issue(.conflict) }
                precondition(calls().isEmpty && user.bool(forKey: "remember"))
                continue
            }
            try await wait("No rescue confirmation") { rescue.testPanel?.page == .review(rescue: true) }
            precondition(calls().isEmpty && user.bool(forKey: "remember"))
            confirm(rescue)
            try await wait("DMG rescue failed") { rescue.testPanel?.page == .uninstalled([]) }
            precondition(calls() == (state == .current ? [.remove] : state == .orphan ? [.clean] : []))
            precondition(!user.bool(forKey: "remember") && !fm.fileExists(atPath: copy.path))
        }
        precondition(unregisters == 4)
        host.withLock { $0 = Host(state: .fresh, destination: false, root: root, leftover: true) }
        let partial = FirstRun()
        partial.testAccount = RemovalAccount(defaults: user, domain: account, sidebar: FinderSidebar(preferences: user),
                                             unregister: { false }, trash: { _ in fatalError("No app here") })
        partial.applicationDidFinishLaunching(begin)
        try await wait("Missing DMG start page") { partial.testPanel?.page == .copy }
        press(button(partial.testPanel!.window) { $0.title == partial.testPanel!.language(.rescueButton) })
        try await wait("Missing cleanup review") { partial.testPanel?.page == .review(rescue: true) }
        confirm(partial)
        try await wait("Failed cleanup reported as success") {
            partial.testPanel?.page == .uninstalled([.login, .service])
        }
        precondition(calls().isEmpty)
        print("PASS retained login item and service after cleanup reported separately")
        print("PASS DMG rescue with current service, orphan, no service and conflict without installation")
    }
}
