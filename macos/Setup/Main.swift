// SPDX-License-Identifier: MIT
import AppKit

/// The app Finder copied is the menu app. Stay in the same process when
/// configuration finishes. Nothing in a disk image can start a volume worker.
@MainActor final class FirstRun: NSObject, NSApplicationDelegate {
    enum Reason { case image, drive, permissions, manage }
    private var reason: Reason = .image
    private var runner: SetupInstaller?
    private var panel: SetupWindow?
    #if DISKBRIDGE_SETUP_TESTS
    var testPanel: SetupWindow? { panel }
    var injectedTray: Tray?
    #endif
    private var tray: Tray?
    private var login = false
    private var revision = 0
    var working: Bool { panel?.page.busy == true }

    func applicationDidFinishLaunching(_ notification: Notification) {
        login = Startup.loginEvent(NSAppleEventManager.shared().currentAppleEvent)
        // Start the ordinary menu immediately. A new installation can stay
        // here indefinitely without probing, installing or starting Access.
        if SetupInstaller.launchedFromApplications { openMenu() }
        else { check() }
    }

    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        working ? .terminateCancel : .terminateNow
    }

    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows: Bool) -> Bool {
        reveal()
        return true
    }

    func checkService(_ request: Reason) {
        guard tray != nil, request != .image, !working else { return }
        reason = request
        check()
    }

    func inventoryChanged() {
        guard let tray, reason == .drive, let panel, !working, panel.window.attachedSheet == nil else { return }
        if tray.hasSetupDrive { tray.acknowledgeDrives() }
        else { finish(verified: false) }
    }

    func reveal() {
        #if !DISKBRIDGE_SETUP_TESTS
        guard let panel else { return }
        panel.window.makeKeyAndOrderFront(nil)
        NSApp.activate()
        #endif
    }

    private func show(_ page: SetupWindow.Page) {
        if panel == nil {
            let version = Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? ""
            let build = Bundle.main.infoDictionary?["CFBundleVersion"] as? String ?? ""
            let view = SetupWindow(icon: NSApp.applicationIconImage, version: "\(version) (\(build))")
            view.onAction = { [weak self] action in self?.select(action) }
            view.choose(AppLanguage.read(from: .standard))
            view.detected = reason == .drive
            panel = view
        }
        panel?.show(page)
        reveal()
    }

    private func check() {
        guard !working else { return }
        revision += 1
        let ticket = revision
        let app = Bundle.main.bundleURL
        if panel != nil || reason == .manage || reason == .permissions { show(.checking) }
        Task {
            do {
                let (next, state, online) = try await Task.detached(priority: .userInitiated) {
                    let next = SetupInstaller(plan: releasePlan, app: app, seal: try MenuIdentity.running())
                    let state = try next.inspect()
                    let online = state == .current ? try next.operational() : false
                    return (next, state, online)
                }.value
                guard ticket == revision else { return }
                if reason == .drive && tray?.hasSetupDrive != true {
                    finish(verified: false)
                    return
                }
                runner = next
                tray?.acknowledgeDrives()
                if state == .current && !online { show(.offline) }
                else if !next.atDestination {
                    // A matching DMG can remove its own service after the
                    // user has already moved the app to the Trash.
                    show(state == .current ? .ready(.current) : .copy)
                } else if state == .current && reason != .manage {
                    finish(verified: true, permissions: true)
                } else { show(.ready(state)) }
            } catch {
                guard ticket == revision else { return }
                if reason == .drive && tray?.hasSetupDrive != true { finish(verified: false); return }
                tray?.acknowledgeDrives()
                show(.issue(error as? SetupIssue ?? .failed))
            }
        }
    }

    private func select(_ action: SetupWindow.Action) {
        guard let panel, !working, panel.window.attachedSheet == nil else { return }
        switch action {
        case .close:
            if tray != nil, panel.page != .removed {
                finish(verified: panel.page == .ready(.current) || panel.page == .installed)
            } else { NSApp.terminate(nil) }
        case .showApplications:
            guard panel.page == .copy else { return }
            NSWorkspace.shared.open(URL(fileURLWithPath: "/Applications"))
            NSApp.terminate(nil)
        case .refresh: check()
        case .open:
            if panel.page == .installed { finish(verified: true) }
        case .perform(let operation):
            guard operation != .remove, case .ready(let state) = panel.page, state.allows(operation) else { return }
            if reason == .drive && tray?.hasSetupDrive != true { finish(verified: false); return }
            perform(operation)
        case .confirmRemoval:
            guard panel.page.canRemove else { return }
            let lang = panel.language
            let sheet = NSAlert()
            sheet.alertStyle = .warning
            sheet.messageText = lang(.setupRemoveTitle)
            sheet.informativeText = lang(.setupRemoveBody)
            sheet.addButton(withTitle: lang(.setupCancel))
            sheet.addButton(withTitle: lang(.setupRemove)).hasDestructiveAction = true
            sheet.beginSheetModal(for: panel.window) { [weak self] response in
                if response == .alertSecondButtonReturn { self?.perform(.remove) }
            }
        }
    }

    private func perform(_ operation: SetupOperation) {
        guard let panel, let runner, !working else { return }
        let prompt = panel.language(operation.prompt)
        revision += 1
        panel.show(.progress(operation))
        Task {
            do {
                try await Task.detached(priority: .userInitiated) {
                    try runner.perform(operation, prompt: prompt)
                }.value
                if operation == .remove {
                    if runner.atDestination { _ = Startup.unregisterForRemoval() }
                    panel.show(.removed)
                } else {
                    if tray?.hasSetupDrive == true { finish(verified: true, permissions: true) }
                    else if reason == .drive { finish(verified: true) }
                    else { panel.show(.installed) }
                }
            } catch { panel.show(.issue(error as? SetupIssue ?? .failed)) }
        }
    }

    private func finish(verified: Bool, permissions: Bool = false) {
        revision += 1
        let language = panel?.language
        panel?.window.orderOut(nil)
        panel = nil
        runner = nil
        reason = .image
        tray?.finishManaging(language, verified: verified, permissions: permissions)
    }

    private func openMenu() {
        guard tray == nil else { return }
        #if DISKBRIDGE_SETUP_TESTS
        guard let service = injectedTray else { fatalError("Missing isolated tray fixture") }
        #else
        let service = Tray(loginLaunch: { [login] in login })
        #endif
        tray = service
        service.serviceController = self
        NSApp.delegate = service
        service.applicationWillFinishLaunching(Notification(name: NSApplication.willFinishLaunchingNotification))
        service.applicationDidFinishLaunching(Notification(name: NSApplication.didFinishLaunchingNotification))
    }
}
