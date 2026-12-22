// SPDX-License-Identifier: MIT
import AppKit

@MainActor struct RemovalAccount {
    let defaults: UserDefaults
    let domain: String
    let sidebar: FinderSidebar
    let unregister: () -> Bool
    let trash: @Sendable (URL) throws -> Void

    func clean(_ paths: RemovalPaths, includeLogs: Bool) async -> RemovalResult {
        var findings: RemovalResult = []
        if !unregister() { findings.insert(.login) }
        if !(await sidebar.removeOwned()) {
            // Preserve the owner token for a future retry. Never guess which
            // Finder entries belong to this account by their display name.
            findings.insert(.sidebar)
        }
        let owner = defaults.string(forKey: "finderSidebarOwner")
        findings.formUnion(paths.cleanUserData(defaults: defaults, domain: domain,
                                              includeLogs: includeLogs, trash: trash))
        if findings.contains(.sidebar), let owner {
            defaults.set(owner, forKey: "finderSidebarOwner")
            findings.insert(.preferences)
        }
        return findings
    }
}

/// The app Finder copied is the menu app. Stay in the same process when
/// configuration finishes. Nothing in a disk image can start a volume worker.
@MainActor final class FirstRun: NSObject, NSApplicationDelegate {
    enum Reason { case image, drive, permissions, manage, uninstall }
    private var reason: Reason = .image
    private var runner: SetupInstaller?
    private var panel: SetupWindow?
    private var review: (RemovalPaths, InstallPlan.State)?
    #if DISKBRIDGE_SETUP_TESTS
    var testPanel: SetupWindow? { panel }
    var injectedTray: Tray?
    var testAccount: RemovalAccount?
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

    private func show(_ page: SetupWindow.Page, rescue: Bool = false) {
        if panel == nil {
            let version = Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? ""
            let build = Bundle.main.infoDictionary?["CFBundleVersion"] as? String ?? ""
            let view = SetupWindow(icon: NSApp.applicationIconImage, version: "\(version) (\(build))")
            view.onAction = { [weak self] action in self?.select(action) }
            view.choose(AppLanguage.read(from: .standard))
            view.detected = reason == .drive
            panel = view
        }
        panel?.allowRescue = rescue
        panel?.show(page)
        reveal()
    }

    private func check() {
        guard !working else { return }
        revision += 1
        let ticket = revision
        let app = Bundle.main.bundleURL
        let uninstall = reason == .uninstall
        let installed = tray != nil
        review = nil
        if panel != nil || reason == .manage || reason == .permissions || uninstall { show(.checking) }
        Task {
            do {
                let (next, state, online, paths) = try await Task.detached(priority: .userInitiated) {
                    let next = SetupInstaller(plan: releasePlan, app: app, seal: try MenuIdentity.running())
                    let state = try next.inspect()
                    let online = state == .current ? try next.operational() : false
                    let paths: RemovalPaths?
                    if uninstall {
                        guard state != .conflict, state != .previous || next.plan.previousSeal != nil
                            else { throw SetupIssue.conflict }
                        try next.requireIdle()
                        paths = try next.removalPaths(installed: installed)
                    } else {
                        paths = installed ? nil : try? next.removalPaths(installed: false)
                    }
                    return (next, state, online, paths)
                }.value
                guard ticket == revision else { return }
                if reason == .drive && tray?.hasSetupDrive != true {
                    finish(verified: false)
                    return
                }
                runner = next
                tray?.acknowledgeDrives()
                if uninstall, let paths {
                    review = (paths, state)
                    show(.review(rescue: !installed))
                } else if !installed && paths != nil {
                    show(.copy, rescue: true)
                } else if state == .current && !online { show(.offline) }
                else if !next.atDestination {
                    show(state == .current || state == .orphan ? .ready(state) : .copy)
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
            if tray != nil, panel.page != .removed, !panel.page.finished {
                finish(verified: panel.page == .ready(.current) || panel.page == .installed)
            } else { NSApp.terminate(nil) }
        case .showApplications:
            guard panel.page == .copy else { return }
            NSWorkspace.shared.open(URL(fileURLWithPath: "/Applications"))
            NSApp.terminate(nil)
        case .refresh: check()
        case .reviewRescue:
            guard tray == nil, panel.page == .copy, panel.allowRescue else { return }
            reason = .uninstall
            check()
        case .uninstall(let includeLogs):
            guard reason == .uninstall, let review, panel.page == .review(rescue: !review.0.installed)
                else { return }
            uninstall(review.0, state: review.1, includeLogs: includeLogs)
        case .privacy:
            guard panel.page.finished,
                  let url = URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_AllFiles")
                else { return }
            NSWorkspace.shared.open(url)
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

    private func uninstall(_ paths: RemovalPaths, state: InstallPlan.State, includeLogs: Bool) {
        guard let panel, let runner, !working else { return }
        #if DISKBRIDGE_SETUP_TESTS
        guard let account = testAccount else { fatalError("Missing isolated removal fixture") }
        #else
        let account = RemovalAccount(defaults: .standard, domain: "app.diskbridge.direct",
                                     sidebar: tray?.removalSidebar ?? FinderSidebar(preferences: .standard),
                                     unregister: { Startup.unregisterForRemoval() }, trash: RemovalPaths.trash)
        #endif
        let prompt = panel.language(.removalPrompt)
        revision += 1
        review = nil
        panel.show(.uninstalling)
        Task {
            do {
                // Recheck after review, after authorization, and immediately
                // before touching the user-owned app. Never force an eject.
                try await Task.detached(priority: .userInitiated) {
                    guard paths.matchesApp(), try runner.inspect() == state else { throw SetupIssue.conflict }
                    try runner.requireIdle()
                    switch state {
                    case .current, .previous: try runner.perform(.remove, prompt: prompt, removing: state)
                    case .orphan: try runner.perform(.clean, prompt: prompt, removing: state)
                    case .fresh: break
                    case .conflict: throw SetupIssue.conflict
                    }
                    guard paths.matchesApp(), try runner.inspect() == .fresh else { throw SetupIssue.incomplete }
                    try runner.requireIdle()
                }.value
            } catch {
                panel.show(.issue(error as? SetupIssue ?? .failed))
                return
            }
            tray?.prepareToLeave()
            var findings = await account.clean(paths, includeLogs: includeLogs)
            let trash = account.trash
            let final = await Task.detached(priority: .userInitiated) { () -> RemovalResult in
                var result: RemovalResult = []
                do {
                    try runner.requireIdle()
                    guard try runner.inspect() == .fresh, paths.moveApp(trash: trash) else {
                        throw SetupIssue.incomplete
                    }
                } catch { result.insert(.app) }
                // After a successful move the running app's original URL
                // no longer exists. Check the independent system state.
                if (try? runner.inspectSystem()) != .fresh { result.insert(.service) }
                return result
            }.value
            findings.formUnion(final)
            panel.show(.uninstalled(findings))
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
                if operation == .clean {
                    // Cleanup never authorizes a replacement, even if a drive is attached.
                    panel.show(runner.atDestination ? .ready(.fresh) : .copy)
                } else if operation == .remove {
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
        review = nil
        let restore = reason == .uninstall
        reason = .image
        tray?.finishManaging(language, verified: verified, permissions: permissions, returnToSettings: restore)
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
