// SPDX-License-Identifier: MIT
import AppKit
import Darwin
import ServiceManagement

@MainActor private final class Job {
    let process = Process()
    let control = Pipe()
    let events = Pipe()
    var view: ProgressView
    var resumingLabel: String?

    init(_ volume: TrayVolume) {
        view = ProgressView(volume)
        process.executableURL = AccessCheck.worker
        process.qualityOfService = .userInitiated
        process.arguments = [volume.child.device, String(volume.media), String(volume.connection)]
        process.environment = ["PATH": "/usr/bin:/bin:/sbin:/usr/sbin", "LC_ALL": "C"]
        process.standardInput = control
        process.standardOutput = events
        process.standardError = FileHandle.nullDevice
    }
    @discardableResult func send(_ command: UInt8) -> Bool {
        sendFrame(Data([command]))
    }
    func sendFrame(_ frame: Data) -> Bool {
        guard process.isRunning else { return false }
        let fd = control.fileHandleForWriting.fileDescriptor
        return frame.withUnsafeBytes { Darwin.write(fd, $0.baseAddress, $0.count) == $0.count }
    }
}

@MainActor final class Tray: NSObject, NSApplicationDelegate, NSMenuDelegate, NSPopoverDelegate {
    private let status: NSStatusItem
    private let preferences: UserDefaults
    private var language: AppLanguage
    private let startup: Startup
    private let readVolumes: @Sendable () throws -> [TrayVolume]
    private let loginLaunch: () -> Bool
    private let diagnostics: EjectDiagnostics
    private let confirmEject: @MainActor ([TrayVolume], AppLanguage) -> Bool
    private let confirmRename: @MainActor (TrayVolume, String, AppLanguage) -> String?
    private let liveForRename: (String, UInt64) -> Bool
    private let ejectDisk: @Sendable ([TrayVolume]) throws -> Void
    private var selectedFailure: String?
    private var selectedReport: EjectReport? {
        diagnostics.reports.values.first { $0.id.uuidString == selectedFailure } ?? diagnostics.latest
    }
    private let menu = NSMenu()
    private lazy var presence = MenuPresence(item: status, preferences: preferences)
    private lazy var sidebar = FinderSidebar(preferences: preferences)
    private var preferencesPanel: SettingsPanel?
    private var version: String {
        let info = Bundle.main.infoDictionary
        guard let release = info?["CFBundleShortVersionString"] as? String else { return "" }
        guard let build = info?["CFBundleVersion"] as? String else { return release }
        return "\(release) (\(build))"
    }
    private var physical = [TrayVolume]()
    private var schedule = Connections()
    private var setupDrives = SetupDrives()
    private var workers = [Attachment: Job]()
    private var problems = [Attachment: ProgressView]()
    private var refreshTask: Task<Void, Never>?
    private var settleTask: Task<Void, Never>?
    private var discoveryTimeout: Task<Void, Never>?
    private var verifyPanel: NSPanel?
    private var verifyMessage: NSTextField?
    private var access = AccessSetup()
    private var accessPanel: AccessPanel?
    private var checkedVolume: TrayVolume?
    private let scopePolicy = AccessScope.current
    private var approvedKey: String { scopePolicy.approvedKey }
    private var automatic: Bool { enabled && access.complete }
    private var rendered = [MenuRow]()
    private var enabled = false
    private var checking = true
    private var failed = false
    private var quitting = false
    private var setupInProgress: Bool { accessPanel?.window.isVisible == true }
    private var entryAccess = EntryAccess()
    private var notice: String {
        [last, workers.isEmpty ? nil : entryAccess.warning, sidebar.warning].compactMap { $0 }.map(language.callAsFunction)
            .joined(separator: "\n")
    }
    private var driveNotice = DriveNotice()
    private var last: Phrase? {
        get { driveNotice.text }
        set { driveNotice = DriveNotice(newValue) }
    }
    private struct EjectAttempt {
        let group: [TrayVolume]
        let managed: Set<Attachment>
        var singleWorker: Bool { managed.count == 1 && group.count == 1 }
    }
    private var ejecting: EjectAttempt?
    private struct RenameAttempt {
        let id: Attachment
        let device, name: String
    }
    private var renaming: RenameAttempt?
    private var resumeAfterRename: RenameAttempt?
    #if DISKBRIDGE_DRAG
    weak var serviceController: FirstRun?
    private var serviceVerified = false
    private var managingService = false
    private weak var serviceItem: NSMenuItem?
    private var canManageService: Bool { !busy && !setupInProgress && workers.isEmpty }
    private var busy: Bool { quitting || ejecting != nil || renaming != nil || managingService }

    var hasSetupDrive: Bool { setupDrives.available }
    var removalSidebar: FinderSidebar { sidebar }
    func prepareToLeave() {
        presence.stopObserving()
        preferencesPanel?.window.close()
        refreshTask?.cancel()
        settleTask?.cancel()
        discoveryTimeout?.cancel()
        NSWorkspace.shared.notificationCenter.removeObserver(self)
    }
    func acknowledgeDrives() { setupDrives.acknowledge() }
    #if DISKBRIDGE_SETUP_TESTS
    var testAccess: NSWindow? { accessPanel?.window }
    var testChecking: Bool { checking }
    var testManaging: Bool { managingService }
    var testServiceAction: NSMenuItem? { serviceItem }
    var testAdmission: ((TrayVolume) -> Void)?
    private(set) var testSettingsShows = 0
    func testScan() { setupDrives.invalidate(); refresh() }
    func testMount() { changed(Notification(name: NSWorkspace.didMountNotification)) }
    func testManage() { manageService() }
    func testSettings() -> NSWindow {
        showSettings()
        return preferencesPanel!.window
    }
    func testAutomatic(_ enabled: Bool) { setAutomatic(enabled) }
    #endif

    @objc private func manageService() { beginService(.manage) }

    private func beginService(_ reason: FirstRun.Reason) {
        guard let serviceController, canManageService else { return }
        managingService = true
        popup?.close()
        render()
        serviceController.checkService(reason)
    }

    func finishManaging(_ option: AppLanguage?, verified: Bool, permissions: Bool, returnToSettings: Bool) {
        managingService = false
        serviceVerified = verified
        if let option { changeLanguage(option) }
        if verified && permissions && !access.complete { presentAccess() }
        if returnToSettings { showSettings() }
        render()
        refresh()
    }
    #else
    private let serviceVerified = true
    private var busy: Bool { quitting || ejecting != nil || renaming != nil }
    #endif

    private var key: String { scopePolicy.key }
    private var scope: Phrase { scopePolicy.explanation }

    init(item: NSStatusItem = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength),
         preferences: UserDefaults = .standard, startup: Startup? = nil,
         readVolumes: @escaping @Sendable () throws -> [TrayVolume] = { try Catalog.snapshots() },
         loginLaunch: @escaping () -> Bool = { Startup.loginEvent(NSAppleEventManager.shared().currentAppleEvent) },
         diagnostics: EjectDiagnostics = EjectDiagnostics(),
         confirmEject: @escaping @MainActor ([TrayVolume], AppLanguage) -> Bool = Tray.confirm,
         confirmRename: @escaping @MainActor (TrayVolume, String, AppLanguage) -> String? = RenamePanel.ask,
         liveForRename: @escaping (String, UInt64) -> Bool = EntryAccess.live,
         ejectDisk: @escaping @Sendable ([TrayVolume]) throws -> Void = Catalog.eject) {
        self.status = item
        self.preferences = preferences
        self.language = AppLanguage.read(from: preferences)
        self.startup = startup ?? Startup(preferences: preferences)
        self.readVolumes = readVolumes
        self.loginLaunch = loginLaunch
        self.diagnostics = diagnostics
        self.confirmEject = confirmEject
        self.confirmRename = confirmRename
        self.liveForRename = liveForRename
        self.ejectDisk = ejectDisk
        super.init()
        diagnostics.language = language
        diagnostics.onChange = { [weak self] in self?.render() }
        diagnostics.notifications.onOpen = { [weak self] id in
            guard let self else { return }
            selectedFailure = id
            renderSettings()
            showPanel()
            (popup?.contentViewController as? QuickPanel)?.revealFailure(id)
        }
    }

    func applicationWillFinishLaunching(_ notification: Notification) {
        guard Bundle.main.bundleURL.pathExtension == "app", Bundle.main.bundleIdentifier != nil,
              diagnostics.notifications.transport == nil else { return }
        diagnostics.notifications.install()
    }

    func applicationDidFinishLaunching(_ notification: Notification) {
        signal(SIGPIPE, SIG_IGN)
        let login = loginLaunch()
        sidebar.onChange = { [weak self] in self?.render() }
        syncSidebar()
        presence.onChange = { [weak self] visible in
            guard let self else { return }
            if !visible { popup?.close() }
            renderSettings()
        }
        startup.initialize()
        status.button?.image = StatusIcon.image()
        status.button?.toolTip = "Disk Bridge"
        status.button?.setAccessibilityLabel("Disk Bridge")
        status.button?.target = self
        status.button?.action = #selector(clickStatus(_:))
        status.button?.sendAction(on: [.leftMouseUp, .rightMouseUp])
        menu.autoenablesItems = false
        menu.delegate = self
        let center = NSWorkspace.shared.notificationCenter
        for name in [NSWorkspace.didMountNotification, NSWorkspace.didUnmountNotification,
                     NSWorkspace.didRenameVolumeNotification, NSWorkspace.didWakeNotification,
                     NSWorkspace.sessionDidBecomeActiveNotification] {
            center.addObserver(self, selector: #selector(changed(_:)), name: name, object: nil)
        }
        access = AccessSetup(complete: scopePolicy.approved(in: preferences.bool(forKey:)))
        enabled = access.complete && preferences.bool(forKey: key)
        render()
        refresh()
        finishDiscovery()
        if Startup.opening(reopen: false, login: login, icon: presence.visible) == .settings {
            showSettings()
        }
    }
    @objc private func changed(_ notification: Notification) {
        // A completion based on an earlier mount must not present setup
        // while a new snapshot is pending.
        setupDrives.invalidate()
        refresh(delay: 550)
        if notification.name != NSWorkspace.didUnmountNotification { finishDiscovery() }
    }
    // Disk Arbitration can announce a mount before diskutil and the mount
    // table agree. Make one later observation, never poll an idle machine
    // or reset attempts for disks that already failed admission.
    private func finishDiscovery() {
        settleTask?.cancel()
        guard automatic || !access.complete else { return }
        settleTask = Task { [weak self] in
            try? await Task.sleep(for: .seconds(2))
            guard !Task.isCancelled, let self, !checking, !busy,
                  automatic || !access.complete else { return }
            refresh()
        }
    }
    private func offerSetup(_ waiting: [TrayVolume]) {
        setupDrives.observe(waiting)
        #if DISKBRIDGE_DRAG
        if managingService {
            serviceController?.inventoryChanged()
            return
        }
        #endif
        if setupInProgress { setupDrives.acknowledge(); return }
        guard !busy && workers.isEmpty && setupDrives.shouldOffer else { return }
        // A deliberate pause after verification is never an invitation
        // to ask for access again. An explicit menu action is still available.
        guard !access.complete || (automatic && !serviceVerified) else { return }
        #if DISKBRIDGE_DRAG
        if !serviceVerified { beginService(.drive); return }
        #endif
        if !access.complete { presentAccess() }
    }
    private func refresh(delay: Int = 0) {
        refreshTask?.cancel()
        checking = true
        refreshTask = Task { [weak self] in
            if delay > 0 { try? await Task.sleep(for: .milliseconds(delay)) }
            guard let self, !Task.isCancelled else { return }
            let read = readVolumes
            let current = await Task.detached(priority: .utility) { try? read() }.value
            guard !Task.isCancelled else { return }
            checking = false
            failed = current == nil
            driveNotice.reconcile(current)
            if let current {
                physical = current
                let keys = Set(current.map(Attachment.init))
                diagnostics.retain(keys.union(workers.keys))
                problems = problems.filter { keys.contains($0.key) }
                schedule.retainRecent(keys.union(workers.keys))
                let waiting = Connections.waiting(current, serving: workers.values.map { $0.view.original })
                offerSetup(waiting)
                if serviceVerified {
                    checkAccessIfNeeded(waiting)
                    // Only re-admit the exact partition, after the native
                    // read-only mount has also adopted the new name.
                    let resume = resumeAfterRename
                    if let resume, !busy {
                        resumeAfterRename = nil
                        if automatic, let current = waiting.first(where: { Attachment($0) == resume.id }),
                           current.child.device == resume.device, Connections.eligible(current),
                           VolumeLabel.matches(resume.name, mount: current.mount) {
                            schedule.retry([resume.id])
                        } else if automatic {
                            last = .labelOffline
                        }
                    }
                    for candidate in schedule.admit(waiting, enabled: automatic && !busy) {
                        start(candidate, resuming: Attachment(candidate) == resume?.id ? resume?.name : nil)
                    }
                }
            } else {
                setupDrives.invalidate()
                if access.wantsDrive {
                    discoveryTimeout?.cancel()
                    access.catalogUnavailable()
                    accessPanel?.update(access.phase)
                }
            }
            render()
        }
    }
    private func start(_ volume: TrayVolume, resuming: String? = nil) {
        let id = Attachment(volume)
        guard serviceVerified, automatic, !busy, workers[id] == nil, !workers.values.contains(where: {
            $0.view.original.child.device == volume.child.device
        }) else { return }
        #if DISKBRIDGE_DRAG && DISKBRIDGE_SETUP_TESTS
        if let testAdmission { testAdmission(volume); return }
        #endif
        last = resuming == nil ? nil : .labelSaved
        problems[id] = nil
        let job = Job(volume)
        job.resumingLabel = resuming
        do { try job.process.run() }
        catch {
            job.view.apply("failed\t5 access service")
            problems[id] = job.view
            if resuming != nil { last = .labelOffline }
            return
        }
        workers[id] = job
        let pipe = job.events.fileHandleForReading
        Task { [weak self] in
            do {
                for try await line in pipe.bytes.lines {
                    guard let self, workers[id] === job, job.view.apply(line) else { continue }
                    update(job)
                }
            } catch {}
            let process = job.process
            let exit = await Task.detached { process.waitUntilExit(); return process.terminationStatus }.value
            self?.completed(id, job, exit)
        }
    }
    private func syncSidebar() {
        guard sidebar.enabled && entryAccess.checked else { sidebar.update([]); return }
        let volumes = workers.values.compactMap { job -> SidebarVolume? in
            let view = job.view
            guard view.canOpen, job.process.isRunning, view.endpoint != 0,
                  Catalog.validMount(view.path) else { return nil }
            return SidebarVolume(path: view.path, endpoint: view.endpoint)
        }
        sidebar.update(Set(volumes))
    }

    private func checkEntry(_ job: Job) {
        guard enabled, !busy, job.process.isRunning, entryAccess.begin(job.view) else { return }
        let id = Attachment(job.view.original)
        let path = job.view.path
        let stamp = job.view.endpoint
        // The system prompt may wait on a locked screen. Keep serving I/O
        // and supervision independently of both this task and the menu.
        Task { [weak self, weak job] in
            let result = await Task.detached(priority: .userInitiated) {
                EntryAccess.verify(path, stamp)
            }.value
            guard let self else { return }
            let current = job != nil && workers[id] === job && job?.view.endpoint == stamp
            entryAccess.finish(current ? result : .changed)
            syncSidebar()
            if !current, let other = workers.values.first(where: { $0.view.canOpen }) { checkEntry(other) }
            render()
        }
    }
    private func update(_ job: Job) {
        if job.view.state == .ready {
            if let name = job.resumingLabel {
                job.resumingLabel = nil
                if job.view.label?.utf8.elementsEqual(name.utf8) == true &&
                    VolumeLabel.matches(name, mount: job.view.path) {
                    last = .labelSaved
                } else {
                    last = .labelStale
                    job.send(112)
                }
            }
            checkEntry(job)
        }
        syncSidebar()
        if job.view.state == .busy || job.view.state == .stopped {
            let view = job.view
            if renaming?.id == Attachment(view.original) {
                renaming = nil
                if view.state == .stopped { last = .saveFailed }
                else if view.refusal == .inUse { last = .labelBusy }
                else if view.refusal == .changed { last = .labelCancelled }
                else { last = .labelBlocked }
                showRenameFeedback()
                refresh(delay: 350)
            } else if ejecting?.managed.contains(Attachment(view.original)) == true {
                let mount = EjectMount(view.volume, endpoint: view.endpoint)
                failEject(view.volume, view.state == .stopped ? .verification : view.refusal, [mount])
            } else if !diagnostics.hasAttempt(view.original.connection) || view.state == .stopped {
                last = view.hint
            }
            abortQuit()
        }
        if job.view.state == .verifying && job.view.verifiedGiB > 0 {
            if workers.values.filter({ $0.view.state == .verifying }).count == 1 {
                verifyMessage?.stringValue = language(job.view.status)
            }
        } else if job.view.state == .verifying {
            Task { [weak self] in
                try? await Task.sleep(for: .milliseconds(800))
                if job.view.state == .verifying { self?.showVerification() }
            }
        }
        if job.view.state == .stopped { warnIfHidden(job.view) }
        if job.view.state == .renaming { verifyMessage?.stringValue = language(.renaming) }
        if job.view.canOpen && !enabled && job.view.state != .busy { job.send(112) }
        render()
    }
    private func completed(_ id: Attachment, _ job: Job, _ exit: Int32) {
        guard workers[id] === job else { return }
        workers[id] = nil
        syncSidebar()
        let view = job.view
        let requested = ejecting?.managed.contains(id) == true
        let change = renaming?.id == id ? renaming : nil
        if change != nil { renaming = nil }
        let retry = exit != 0 && automatic && !busy && schedule.retryNativeBusy(view)
        if retry {
            last = .systemBusy
        } else if exit != 0 || !view.terminal || view.state == .failed {
            problems[id] = view
            last = view.hint ?? .serviceExit
            if requested { failEject(view.original, .verification) }
            abortQuit()
            if view.needsPrivacy && automatic {
                access.revoke()
                preferences.removeObject(forKey: approvedKey)
                Task { [weak self] in
                    try? await Task.sleep(for: .milliseconds(900))
                    guard let self, access.phase == .denied, !setupInProgress else { return }
                    presentAccess()
                }
            }
        } else if let change, view.state == .renamed || view.state == .renameOffline {
            physical.removeAll { Attachment($0) == id }
            if let path = view.restoredPath, VolumeLabel.matches(change.name, mount: path) {
                resumeAfterRename = change
                last = .labelSaved
            } else {
                last = view.restoredPath == nil ? .labelOffline : .labelStale
            }
            showRenameFeedback()
        } else if view.state == .interrupted {
            problems[id] = view
            last = view.hint ?? view.status
            if requested { failEject(view.original, .interrupted) }
            abortQuit()
        } else if view.mayUnplug {
            physical.removeAll { $0.connection == id.whole }
            driveNotice = DriveNotice(.diskEjected(view.original.name), ejected: [view.original])
            diagnostics.clear(id.whole)
            if requested { ejecting = nil }
        } else if view.state == .disconnected {
            if requested { failEject(view.original, .otherPartitions) }
            else { last = .verifiedOther }
        } else if requested && (ejecting?.singleWorker == true || view.state != .paused) {
            failEject(view.original, .changed)
        }
        if change != nil && (exit != 0 || !view.terminal || view.state == .failed) {
            last = .labelUnverified
            showRenameFeedback()
        } else if job.resumingLabel != nil && !retry {
            last = .labelOffline
            showRenameFeedback()
        } else {
            warnIfHidden(view, workerFailed: exit != 0 || !view.terminal)
        }
        if !workers.values.contains(where: { $0.view.state == .verifying }) {
            verifyPanel?.orderOut(nil)
            verifyPanel = nil
            verifyMessage = nil
        }
        if requested, let request = ejecting, !request.singleWorker, request.managed.allSatisfy({ workers[$0] == nil }) {
            finishEject(request.group, request.managed)
        }
        if quitting && workers.isEmpty { NSApp.reply(toApplicationShouldTerminate: true) }
        render()
        refresh(delay: retry ? 1800 : 350)
    }
    private func abortQuit() {
        if quitting { quitting = false; NSApp.reply(toApplicationShouldTerminate: false) }
    }
    private func showVerification() {
        guard verifyPanel == nil else { return }
        let panel = NSPanel(contentRect: NSRect(x: 0, y: 0, width: 364, height: 94),
                            styleMask: [.titled, .nonactivatingPanel], backing: .buffered, defer: false)
        panel.title = "Disk Bridge"
        panel.isReleasedWhenClosed = false
        panel.hidesOnDeactivate = false
        let spinner = NSProgressIndicator(frame: NSRect(x: 20, y: 32, width: 24, height: 24))
        spinner.style = .spinning
        spinner.startAnimation(nil)
        let message = NSTextField(wrappingLabelWithString: language(.verifying))
        message.maximumNumberOfLines = 3
        message.frame = NSRect(x: 58, y: 20, width: 286, height: 53)
        panel.contentView?.addSubview(message)
        panel.contentView?.addSubview(spinner)
        panel.center()
        panel.orderFrontRegardless()
        verifyMessage = message
        verifyPanel = panel
    }
    private var volumes: [TrayVolume] {
        var rows = physical.filter { workers[Attachment($0)] == nil }
        for i in rows.indices {
            if let issue = problems[Attachment(rows[i])] {
                rows[i].directTip = issue.hint ?? .mountStopped
            } else if rows[i].format == "NTFS" && rows[i].mounted && rows[i].mountedBy != "ntfs" {
                rows[i].directTip = .managed
            }
        }
        rows += workers.values.map { $0.view.volume }
        return rows.sorted { $0.child.device < $1.child.device }
    }
    private func rows() -> [MenuRow] {
        let display = QuickState.display(volumes, failed: failed)
        let items = MenuModel.rows(display, module: nil, checking: checking, failed: failed,
                                   working: false, language: language) { [language, reports = diagnostics.reports] volume in
            let (tip, report) = QuickState.details(volume, reports: reports)
            let note = report.map { "\($0.clock) · \(language(.notEjected)) · \($0.message(in: language))" }
            return [tip.map(language.callAsFunction), note].compactMap { $0 }
        }
        var result: [MenuRow] = []
        for var item in items {
            if case .tools = item.action {
                item.title = language(.settings)
                item.shortcut = ","
                item.symbol = "gearshape"
            }
            if case .settings = item.action {
                if let last { result.append(MenuRow(title: language(last))) }
                if !workers.isEmpty, let warning = entryAccess.warning { result.append(MenuRow(title: language(warning))) }
                result.append(MenuRow(title: language(.autoMenu), action: .automatic,
                                      symbol: automatic ? "checkmark.circle.fill" : "circle"))
                if !access.complete {
                    result.append(MenuRow(title: language(.continueSetup), action: .privacy, symbol: "lock.shield"))
                }
                result.append(MenuRow(title: language(.systemServices), action: .background, symbol: "gearshape"))
                continue
            }
            if case let .eject(group) = item.action,
               group.contains(where: { workers[Attachment($0)]?.view.canEject == false }) { item.action = nil }
            result.append(item)
            if case let .open(volume) = item.action,
               let job = workers[Attachment(volume)], automatic, job.process.isRunning,
               job.view.canRename, job.view.volume == volume {
                result.append(MenuRow(title: language(.renameMenu), action: .rename(volume, job.view.endpoint),
                                      symbol: "pencil", indent: 1))
            }
        }
        for job in workers.values where job.view.state == .stopped {
            if !display.contains(where: { $0.connection == job.view.original.connection && $0.mounted }) {
                result.insert(MenuRow(title: language(.unmountStopped), action: .eject([job.view.volume]), symbol: "eject"), at: 1)
            }
        }
        for i in result.indices {
            if let action = result[i].action, busy || !QuickState.allowed(action, failed: failed) {
                result[i].action = nil
            }
        }
        return result
    }
    private var popup: NSPopover?
    private var lastClose: TimeInterval = 0

    @objc private func clickStatus(_ sender: NSStatusBarButton) {
        let event = NSApp.currentEvent
        if event?.type == .rightMouseUp || event?.modifierFlags.contains(.control) == true {
            showCommands()
        } else if popup?.isShown == true {
            popup?.performClose(nil)
        } else if (event?.timestamp ?? .infinity) - lastClose > 0.16 {
            showPanel()
        }
    }

    private func quickState(_ choices: [MenuRow]) -> QuickState {
        QuickState(volumes: volumes, actions: choices.compactMap(\.action), enabled: automatic,
                   checking: checking, failed: failed, message: notice, language: language,
                   reports: diagnostics.reports)
    }

    private func showPanel() {
        guard presence.visible, let button = status.button else { showSettings(); return }
        if popup?.isShown == true { return }
        #if DISKBRIDGE_DIRECT_TRIAL
        let trial = true
        #else
        let trial = false
        #endif
        let controller = QuickPanel(trial: trial, icon: NSApp.applicationIconImage, version: version)
        controller.send = { [weak self] event in
            guard let self else { return }
            switch event {
            case .menu: showCommands()
            case .command(let action):
                if action != .refresh { popup?.performClose(nil) }
                performAction(action)
            }
        }
        controller.present(quickState(rows()))
        let next = NSPopover()
        next.behavior = .transient
        next.animates = !NSWorkspace.shared.accessibilityDisplayShouldReduceMotion
        next.contentViewController = controller
        next.contentSize = controller.preferredContentSize
        next.delegate = self
        popup = next
        next.show(relativeTo: button.bounds, of: button, preferredEdge: .minY)
        refresh(delay: 80)
    }
    func popoverDidClose(_ notification: Notification) {
        guard let closing = notification.object as? NSPopover, closing === popup else { return }
        lastClose = ProcessInfo.processInfo.systemUptime
        popup = nil
    }
    private func showCommands(from anchor: NSView? = nil) {
        guard let button = anchor ?? status.button else { return }
        popup?.close()
        menu.popUp(positioning: nil, at: NSPoint(x: 0, y: button.bounds.maxY), in: button)
    }
    func menuWillOpen(_ menu: NSMenu) { refresh(delay: 80) }
    func menuNeedsUpdate(_ menu: NSMenu) {
        render()
        #if DISKBRIDGE_DRAG
        // The permission window may have closed without changing disk rows.
        serviceItem?.isEnabled = canManageService
        #endif
    }
    private func render() {
        renderSettings()
        let rows = rows()
        if let popover = popup, popover.isShown,
           let panel = popover.contentViewController as? QuickPanel {
            panel.present(quickState(rows))
            if panel.preferredContentSize != popover.contentSize { popover.contentSize = panel.preferredContentSize }
        }
        guard rendered != rows else { return }
        rendered = rows
        menu.removeAllItems()
        for row in rows {
            if row.separator { menu.addItem(.separator()); continue }
            let item = NSMenuItem(title: row.title, action: row.action == nil ? nil : #selector(handle(_:)),
                                  keyEquivalent: row.shortcut)
            item.target = self
            item.representedObject = row.action
            item.isEnabled = row.action != nil
            item.indentationLevel = row.indent
            if let symbol = row.symbol {
                item.image = NSImage(systemSymbolName: symbol, accessibilityDescription: nil)
                item.image?.size = NSSize(width: 16, height: 16)
            }
            menu.addItem(item)
            #if DISKBRIDGE_DRAG
            if case .background = row.action {
                let manage = NSMenuItem(title: language(.setupManage), action: #selector(manageService), keyEquivalent: "")
                manage.target = self
                manage.image = NSImage(systemSymbolName: "wrench.and.screwdriver", accessibilityDescription: nil)
                manage.isEnabled = canManageService
                serviceItem = manage
                menu.addItem(manage)
            }
            #endif
        }
        let note = verificationText ?? notice
        status.button?.toolTip = note.isEmpty ? "Disk Bridge" : "Disk Bridge · " + note
    }
    private func setAutomatic(_ requested: Bool) {
        if requested && !access.complete { presentAccess(); return }
        let enable = requested
        preferences.set(enable, forKey: key)
        enabled = enable
        if enable {
            #if DISKBRIDGE_DRAG
            // A deliberate toggle can resume a postponed upgrade on the
            // same drive. Background scans still respect Set Up Later.
            if !serviceVerified && hasSetupDrive { beginService(.drive) }
            #endif
            retry()
        } else {
            last = workers.isEmpty ? .paused : .switching
            workers.values.forEach { $0.send(112) }
            render()
        }
    }
    private func retry() {
        schedule.retry()
        entryAccess.retry()
        for job in workers.values { checkEntry(job) }
        problems.removeAll()
        last = nil
        refresh()
    }
    private func presentAccess() {
        guard !busy, !access.complete else { return }
        #if DISKBRIDGE_DRAG
        if !serviceVerified { beginService(.permissions); return }
        #endif
        setupDrives.acknowledge()
        popup?.close()
        if accessPanel == nil {
            let panel = AccessPanel(icon: NSApp.applicationIconImage, scope: scope, language: language)
            panel.languages.onSelect = { [weak self] in self?.changeLanguage($0) }
            panel.onAction = { [weak self] in self?.accessAction($0) }
            accessPanel = panel
        }
        accessPanel?.update(access.phase)
        accessPanel?.show()
    }
    private func accessAction(_ action: AccessPanel.Action) {
        guard !access.complete else { return }
        switch action {
        case .settings:
            discoveryTimeout?.cancel()
            access.openSettings()
            accessPanel?.update(access.phase)
            if let url = URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_AllFiles") {
                NSWorkspace.shared.open(url)
            }
        case .locate:
            #if DISKBRIDGE_DRAG
            let helper = URL(fileURLWithPath: "/" + InstallPlan.broker)
            #else
            let helper = URL(fileURLWithPath: "/Library/PrivilegedHelperTools/DiskBridge Access.app")
            #endif
            NSWorkspace.shared.activateFileViewerSelecting([helper])
        case .verify:
            guard !busy else { return }
            access.verify()
            accessPanel?.update(access.phase)
            // Bound the user-initiated scan even if diskutil stalls or a
            // flurry of mount events keeps replacing the pending refresh.
            discoveryTimeout?.cancel()
            discoveryTimeout = Task { [weak self] in
                try? await Task.sleep(for: .seconds(8))
                guard !Task.isCancelled, let self, access.phase == .searching else { return }
                access.catalogUnavailable()
                accessPanel?.update(access.phase)
            }
            refresh(delay: 350)
            finishDiscovery()
        case .later:
            setupDrives.acknowledge()
            discoveryTimeout?.cancel()
            access.postpone()
            checkedVolume = nil
            accessPanel?.hide()
            preferences.set(false, forKey: key)
            last = .incomplete
            render()
        case .finish:
            guard !busy, let device = checkedVolume, let ticket = access.confirm() else { return }
            // The user may have changed the switch or unplugged the disk
            // while reading the last screen. Recheck the same attachment.
            checkAccess(device, ticket: ticket)
        }
    }
    private func checkAccessIfNeeded(_ waiting: [TrayVolume]) {
        guard serviceVerified, !busy, access.wantsDrive else { return }
        discoveryTimeout?.cancel()
        // Use the same eligibility rules without consuming a mount attempt.
        let device = waiting.first(where: Connections.eligible)
        guard let ticket = access.begin(attached: device != nil), let device else {
            accessPanel?.update(access.phase)
            return
        }
        checkAccess(device, ticket: ticket)
    }
    private func checkAccess(_ device: TrayVolume, ticket: UInt64) {
        guard serviceVerified else { return }
        accessPanel?.update(access.phase)
        let bsd = device.child.device, media = device.media, connection = device.connection
        Task { [weak self] in
            let result = await Task.detached(priority: .userInitiated) {
                AccessCheck.run(device: bsd, media: media, connection: connection)
            }.value
            guard let self else { return }
            let same = physical.contains { $0.media == media && $0.connection == connection && $0.child.device == bsd }
            guard access.result(same ? result : .changed, ticket: ticket) else { return }
            checkedVolume = access.phase == .verified ? device : nil
            if access.complete {
                preferences.set(true, forKey: approvedKey)
                accessPanel?.hide()
                accessPanel = nil
                setAutomatic(true)
                return
            }
            accessPanel?.update(access.phase)
            render()
        }
    }
    private func settings(privacy: Bool) {
        if privacy { presentAccess(); return }
        SMAppService.openSystemSettingsLoginItems()
    }

    private func warnIfHidden(_ view: ProgressView, workerFailed: Bool = false) {
        guard !presence.visible, let warning = view.backgroundWarning(workerFailed: workerFailed) else { return }
        last = warning.naming(String(view.original.name.prefix(24)))
        // Surface the failure without stealing focus from the editor.
        showSettings(warning: last)
    }

    private func showSettings(warning: Phrase? = nil) {
        #if DISKBRIDGE_DRAG
        if managingService { serviceController?.reveal(); return }
        #endif
        if setupInProgress && warning == nil { accessPanel?.show(); return }
        popup?.close()
        if preferencesPanel == nil {
            let panel = SettingsPanel(icon: NSApp.applicationIconImage, version: version, language: language)
            panel.languages.onSelect = { [weak self] in self?.changeLanguage($0) }
            // Use the same live menu and device identity checks even without
            // an NSStatusBarButton to anchor the menu.
            panel.devicesButton.menu = menu
            panel.onAction = { [weak self] in self?.settingsAction($0) }
            panel.onFocus = { [weak self] in
                self?.startup.refresh()
                self?.renderSettings()
            }
            panel.onClose = { [weak self] in self?.preferencesPanel = nil }
            preferencesPanel = panel
        }
        if let warning { preferencesPanel?.showWarning(warning) }
        startup.refresh()
        renderSettings()
        #if DISKBRIDGE_SETUP_TESTS && DISKBRIDGE_DRAG
        testSettingsShows += 1
        #else
        if warning == nil { preferencesPanel?.show() }
        else { preferencesPanel?.window.orderFrontRegardless() }
        #endif
    }

    private var verificationText: String? {
        workers.values.first(where: { $0.view.state == .verifying || $0.view.state == .renaming })
            .map { language($0.view.status) }
    }

    private func changeLanguage(_ option: AppLanguage) {
        guard language != option else { return }
        language = option
        diagnostics.language = option
        option.save(in: preferences)
        // Refresh existing views in place. Do not reopen a connection, start a
        // permission check or lose the warning from a completed writer.
        preferencesPanel?.setLanguage(option)
        accessPanel?.setLanguage(option)
        verifyMessage?.stringValue = verificationText ?? language(.verifying)
        render()
    }

    private func renderSettings() {
        guard let panel = preferencesPanel else { return }
        let message: String
        if let progress = verificationText { message = progress }
        else if let report = selectedReport {
            message = [report.summary(in: language), notice].filter { !$0.isEmpty }.joined(separator: "\n")
        }
        else if !notice.isEmpty { message = notice }
        else if failed { message = language(.rescan) }
        else if checking { message = language(.checkingDrives) }
        else if volumes.isEmpty { message = language(.empty) }
        else { message = language(.volumeCount(volumes.count)) }
        panel.update(login: startup.enabled, system: startup.system, visible: presence.visible,
                     automatic: automatic, sidebar: sidebar.enabled, authorized: access.complete, busy: busy, message: message)
    }

    private func settingsAction(_ action: SettingsPanel.Action) {
        guard let panel = preferencesPanel else { return }
        defer { renderSettings() }
        switch action {
        #if DISKBRIDGE_DRAG
        case .uninstall:
            guard canManageService else {
                guard panel.window.attachedSheet == nil else { return }
                let notice = NSAlert()
                notice.messageText = language(.setupAttention)
                notice.informativeText = language(.setupInUse)
                notice.addButton(withTitle: language(.ok))
                notice.beginSheetModal(for: panel.window)
                return
            }
            panel.window.orderOut(nil)
            beginService(.uninstall)
        #endif
        case .login(let requested):
            startup.setEnabled(requested)
            if requested && startup.system == .needsApproval { settings(privacy: false) }
        case .visibility(let shown):
            presence.setVisible(shown)
        case .sidebar(let shown):
            sidebar.enabled = shown
            syncSidebar()
            render()
        case .automatic(let requested):
            guard !busy, !setupInProgress else { return }
            setAutomatic(requested)
        case .help: panel.showGuide(scope: scope)
        case .system: settings(privacy: false)
        case .devices:
            guard !busy else { return }
            showCommands(from: panel.devicesButton)
        case .finder:
            guard !busy else { return }
            let available = volumes.filter { $0.mounted && $0.mountedBy == "nfs" }
            if !failed, available.count == 1, let only = available.first { open(only) }
            else { NSWorkspace.shared.open(URL(fileURLWithPath: "/Volumes", isDirectory: true)) }
        }
    }
    private func open(_ device: TrayVolume) {
        guard Catalog.validMount(device.mount) else { return }
        if let job = workers[Attachment(device)] {
            guard job.process.isRunning, job.view.canOpen,
                  job.view.path == device.mount, Catalog.directMounted(device.mount) else { refresh(); return }
        } else {
            guard let active = try? Catalog.activeMount(device: device.child.device, path: device.mount),
                  active.kind == device.mountedBy else { refresh(); return }
        }
        NSWorkspace.shared.open(URL(fileURLWithPath: device.mount, isDirectory: true))
    }
    private static func confirm(_ group: [TrayVolume], _ language: AppLanguage) -> Bool {
        let box = NSAlert()
        box.messageText = language(.ejectQuestion)
        box.informativeText = language(.ejectExplanation(group.map(\.name)))
        box.addButton(withTitle: language(.ejectAction))
        box.addButton(withTitle: language(.cancel))
        NSApp.activate()
        return box.runModal() == .alertFirstButtonReturn
    }

    private func showRenameFeedback() {
        render()
        if preferencesPanel?.window.isVisible != true, popup?.isShown != true { showPanel() }
    }

    private func rename(_ volume: TrayVolume, endpoint: UInt64) {
        let id = Attachment(volume)
        func current(_ job: Job) -> Bool {
            !busy && !failed && automatic && workers[id] === job && job.process.isRunning &&
                job.view.canRename && job.view.volume == volume && job.view.endpoint == endpoint &&
                liveForRename(volume.mount, endpoint)
        }
        guard let job = workers[id], current(job), let old = job.view.label else {
            last = .labelCancelled
            showRenameFeedback()
            refresh()
            return
        }
        guard let name = confirmRename(volume, old, language) else { return }
        guard current(job), let frame = VolumeLabel.command(from: old, to: name), job.sendFrame(frame) else {
            last = .labelCancelled
            showRenameFeedback()
            refresh()
            return
        }
        renaming = RenameAttempt(id: id, device: volume.child.device, name: name)
        last = .renaming
        render()
    }

    private func failEject(_ volume: TrayVolume, _ reason: EjectReason, _ mounts: [EjectMount] = []) {
        ejecting = nil
        if last == .unmounting { last = nil }
        diagnostics.record(volume, reason: reason, mounts: mounts)
    }

    private func eject(_ group: [TrayVolume]) {
        guard !busy, let disk = group.first, confirmEject(group, language), !busy else { return }
        // The confirmation can run a nested event loop. A different disk
        // might now occupy the same BSD number, with the same display name.
        diagnostics.clear(disk.connection)
        selectedFailure = nil
        guard !failed, group == volumes.filter({ $0.child.whole == disk.child.whole }) else {
            failEject(disk, .changed)
            refresh()
            return
        }
        let jobs = group.compactMap { workers[Attachment($0)] }
        guard jobs.allSatisfy({ $0.view.canEject }) else {
            failEject(disk, .changed)
            return
        }
        let keys = Set(jobs.map { Attachment($0.view.original) })
        let attempt = EjectAttempt(group: group, managed: keys)
        ejecting = attempt
        last = .unmounting
        if jobs.isEmpty { finishEject(group, keys) }
        for job in jobs {
            // Single worker ejects directly. Siblings must restore the
            // native read-only mounts before a single whole-disk eject.
            guard job.send(attempt.singleWorker ? 101 : 112) else {
                failEject(job.view.volume, .unknown)
                break
            }
        }
        render()
    }

    private func finishEject(_ before: [TrayVolume], _ restored: Set<Attachment>) {
        guard let disk = before.first else { return }
        Task {
            let result = await Task.detached { [readVolumes, ejectDisk] () -> (EjectReason, [EjectMount])? in
                var expected: [TrayVolume] = []
                do {
                    let live = try readVolumes()
                    for v in before {
                        if restored.contains(Attachment(v)) {
                            guard let fresh = live.first(where: { Attachment($0) == Attachment(v) }),
                                  fresh.child == v.child, fresh.mountedBy == "ntfs", fresh.readOnly,
                                  fresh.format == "NTFS", fresh.mounted else { throw posix(ESTALE) }
                            expected.append(fresh)
                        } else { expected.append(v) }
                    }
                    try ejectDisk(expected)
                    return nil
                } catch {
                    return (EjectReason.classify(error), expected.map { EjectMount($0) })
                }
            }.value
            if let (reason, mounts) = result {
                failEject(disk, reason, mounts)
            } else {
                diagnostics.clear(disk.connection)
                driveNotice = DriveNotice(.ejected, ejected: before)
                ejecting = nil
            }
            refresh()
            render()
        }
    }
    @objc private func handle(_ sender: NSMenuItem) {
        guard let action = sender.representedObject as? MenuAction else { return }
        performAction(action)
    }
    private func performAction(_ action: MenuAction) {
        // Revalidate even if a disk was replaced with the menu still open.
        guard !busy, rows().contains(where: { $0.action == action }) else { refresh(); return }
        switch action {
        case .open(let device): open(device)
        case .tools: showSettings()
        case .refresh: retry()
        case .automatic: setAutomatic(!automatic)
        case .privacy: settings(privacy: true)
        case .settings, .background: settings(privacy: false)
        case .eject(let group): eject(group)
        case .rename(let volume, let endpoint): rename(volume, endpoint: endpoint)
        case .quit: NSApp.terminate(nil)
        case .permit, .protectEvents: break
        }
    }
    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows: Bool) -> Bool {
        #if DISKBRIDGE_DRAG
        if managingService { serviceController?.reveal(); return true }
        #endif
        if let verifyPanel { verifyPanel.orderFrontRegardless() }
        else if setupInProgress { accessPanel?.show() }
        else if preferencesPanel != nil ||
                Startup.opening(reopen: true, login: false, icon: presence.visible) == .settings { showSettings() }
        else if !access.complete && setupDrives.available { presentAccess() }
        else { showPanel() }
        return true
    }
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { false }
    func applicationWillTerminate(_ notification: Notification) {
        NSWorkspace.shared.notificationCenter.removeObserver(self)
        diagnostics.retain([])
        presence.stopObserving()
        refreshTask?.cancel()
        settleTask?.cancel()
        discoveryTimeout?.cancel()
    }
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        #if DISKBRIDGE_DRAG
        if serviceController?.working == true { return .terminateCancel }
        #endif
        if ejecting != nil || renaming != nil { return .terminateCancel }
        popup?.close()
        if workers.isEmpty { return .terminateNow }
        quitting = true
        workers.values.forEach { $0.send(112) }
        render()
        return .terminateLater
    }
}

extension Catalog {
    static func directMounted(_ path: String) -> Bool {
        guard validMount(path) else { return false }
        var ptr: UnsafeMutablePointer<statfs>?
        let count = getmntinfo_r_np(&ptr, MNT_NOWAIT)
        guard count > 0, let ptr else { return false }
        defer { free(ptr) }
        for i in 0..<Int(count) {
            var row = ptr[i]
            guard (try? decoded(&row.f_mntonname)) == path, (try? decoded(&row.f_fstypename)) == "nfs",
                  let source = try? decoded(&row.f_mntfromname) else { continue }
            let mask = UInt32(MNT_NODEV | MNT_NOEXEC | MNT_NOSUID)
            return source.hasPrefix("</private/tmp/db-svc-") && source.contains("/svc>:/DiskBridge-") &&
                row.f_owner == getuid() && row.f_flags & (mask | UInt32(MNT_RDONLY)) == mask
        }
        return false
    }
}
