// SPDX-License-Identifier: MIT
import AppKit
import Darwin

@MainActor private final class Job {
    let process = Process()
    let control = Pipe()
    let events = Pipe()
    var view: ProgressView

    init(_ volume: TrayVolume) {
        view = ProgressView(volume)
        process.executableURL = Bundle.main.bundleURL.appendingPathComponent("Contents/Helpers/DiskBridgeVolume")
        process.qualityOfService = .userInitiated
        process.arguments = [volume.child.device, String(volume.media), String(volume.connection)]
        process.environment = ["PATH": "/usr/bin:/bin:/sbin:/usr/sbin", "LC_ALL": "C"]
        process.standardInput = control
        process.standardOutput = events
        process.standardError = FileHandle.nullDevice
    }
    func send(_ command: UInt8) {
        if process.isRunning { try? control.fileHandleForWriting.write(contentsOf: Data([command])) }
    }
}

@MainActor final class Tray: NSObject, NSApplicationDelegate, NSMenuDelegate, NSPopoverDelegate {
    private let status = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
    private let menu = NSMenu()
    private var physical = [TrayVolume]()
    private var schedule = Connections()
    private var workers = [Attachment: Job]()
    private var problems = [Attachment: ProgressView]()
    private var refreshTask: Task<Void, Never>?
    private var settleTask: Task<Void, Never>?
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
        guard !workers.isEmpty, let warning = entryAccess.warning else { return last }
        return last.isEmpty ? warning : last + "\n" + warning
    }
    private var last = ""
    private var ejecting: (group: [TrayVolume], managed: Set<Attachment>)?
    private var busy: Bool { quitting || ejecting != nil }
    private let preferences = UserDefaults.standard
    private var key: String { scopePolicy.key }
    private var scope: String { scopePolicy.explanation }

    func applicationDidFinishLaunching(_ notification: Notification) {
        signal(SIGPIPE, SIG_IGN)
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
        if !access.complete && (preferences.object(forKey: key) == nil || preferences.bool(forKey: key)) {
            // Never launch Settings from a timer. First let the installation
            // window settle, then show only the explanation.
            Task { [weak self] in
                try? await Task.sleep(for: .milliseconds(1800))
                guard let self, accessPanel == nil, !access.complete, !busy else { return }
                presentAccess()
            }
        }
    }
    @objc private func changed(_ notification: Notification) {
        refresh(delay: 550)
        if notification.name != NSWorkspace.didUnmountNotification { finishDiscovery() }
    }
    // Disk Arbitration can announce a mount before diskutil and the mount
    // table agree. Make one later observation, never poll an idle machine
    // or reset attempts for disks that already failed admission.
    private func finishDiscovery() {
        settleTask?.cancel()
        guard automatic || access.phase == .waiting else { return }
        settleTask = Task { [weak self] in
            try? await Task.sleep(for: .seconds(2))
            guard !Task.isCancelled, let self, !checking, !busy,
                  automatic || access.phase == .waiting else { return }
            refresh()
        }
    }
    private func refresh(delay: Int = 0) {
        refreshTask?.cancel()
        checking = true
        refreshTask = Task { [weak self] in
            if delay > 0 { try? await Task.sleep(for: .milliseconds(delay)) }
            guard let self, !Task.isCancelled else { return }
            let current = await Task.detached(priority: .utility) { try? Catalog.snapshots() }.value
            guard !Task.isCancelled else { return }
            checking = false
            failed = current == nil
            if let current {
                physical = current
                let keys = Set(current.map(Attachment.init))
                problems = problems.filter { keys.contains($0.key) }
                schedule.retainRecent(keys.union(workers.keys))
                let waiting = Connections.waiting(current, serving: workers.values.map { $0.view.original })
                self.checkAccessIfNeeded(waiting)
                for candidate in schedule.admit(waiting, enabled: automatic && !busy) { start(candidate) }
            } else if access.phase == .waiting {
                access.catalogUnavailable()
                accessPanel?.update(access.phase)
            }
            render()
        }
    }
    private func start(_ volume: TrayVolume) {
        let id = Attachment(volume)
        guard workers[id] == nil, !workers.values.contains(where: {
            $0.view.original.child.device == volume.child.device
        }) else { return }
        last = ""
        problems[id] = nil
        let job = Job(volume)
        do { try job.process.run() }
        catch {
            job.view.apply("failed\t5 access service")
            problems[id] = job.view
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
            render()
        }
    }
    private func update(_ job: Job) {
        if job.view.state == .ready { checkEntry(job) }
        if job.view.state == .busy || job.view.state == .stopped {
            last = job.view.hint ?? ""
            abortExit()
        }
        if job.view.state == .verifying && job.view.verifiedGiB > 0 {
            if workers.values.filter({ $0.view.state == .verifying }).count == 1 {
                verifyMessage?.stringValue = job.view.status
            }
        } else if job.view.state == .verifying {
            Task { [weak self] in
                try? await Task.sleep(for: .milliseconds(800))
                if job.view.state == .verifying { self?.showVerification() }
            }
        }
        if job.view.canOpen && !enabled && job.view.state != .busy { job.send(112) }
        render()
    }
    private func completed(_ id: Attachment, _ job: Job, _ exit: Int32) {
        guard workers[id] === job else { return }
        workers[id] = nil
        let view = job.view
        let retry = exit != 0 && automatic && !busy && schedule.retryNativeBusy(view)
        if retry {
            last = "系统正在使用该卷，稍后将再检查一次"
        } else if exit != 0 || !view.terminal || view.state == .failed {
            problems[id] = view
            last = view.hint ?? "挂载服务未正常退出，请核对硬盘状态"
            abortExit()
            if view.needsPrivacy && automatic {
                access.revoke()
                preferences.removeObject(forKey: approvedKey)
                Task { [weak self] in
                    try? await Task.sleep(for: .milliseconds(900))
                    guard let self, access.phase == .denied, !setupInProgress else { return }
                    presentAccess()
                }
            }
        } else if view.state == .interrupted {
            problems[id] = view
            last = view.hint ?? view.status
            abortExit()
        } else if view.mayUnplug {
            physical.removeAll { $0.connection == id.whole }
            last = view.original.name + " 已安全推出"
        } else if view.state == .disconnected {
            last = "已完成核验，请检查其他分区后推出整盘"
        }
        if !workers.values.contains(where: { $0.view.state == .verifying }) {
            verifyPanel?.orderOut(nil)
            verifyPanel = nil
            verifyMessage = nil
        }
        if let request = ejecting, request.managed.allSatisfy({ workers[$0] == nil }) {
            finishEject(request.group, request.managed)
        }
        if quitting && workers.isEmpty { NSApp.reply(toApplicationShouldTerminate: true) }
        render()
        refresh(delay: retry ? 1800 : 350)
    }
    private func abortExit() {
        ejecting = nil
        if quitting { quitting = false; NSApp.reply(toApplicationShouldTerminate: false) }
    }
    private func showVerification() {
        guard verifyPanel == nil else { return }
        let panel = NSPanel(contentRect: NSRect(x: 0, y: 0, width: 330, height: 88),
                            styleMask: [.titled, .nonactivatingPanel], backing: .buffered, defer: false)
        panel.title = "Disk Bridge"
        panel.isReleasedWhenClosed = false
        panel.hidesOnDeactivate = false
        let spinner = NSProgressIndicator(frame: NSRect(x: 20, y: 32, width: 24, height: 24))
        spinner.style = .spinning
        spinner.startAnimation(nil)
        let message = NSTextField(labelWithString: "正在核验写入的文件，请勿拔盘")
        message.frame = NSRect(x: 58, y: 32, width: 259, height: 20)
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
                rows[i].directTip = issue.hint ?? "挂载服务未正常退出"
            } else if rows[i].format == "NTFS" && rows[i].mounted && rows[i].mountedBy != "ntfs" {
                rows[i].directTip = "已由其他驱动挂载，Disk Bridge 未接管"
            }
        }
        rows += workers.values.map { $0.view.volume }
        return rows.sorted { $0.child.device < $1.child.device }
    }
    private func rows() -> [MenuRow] {
        let display = QuickState.display(volumes, failed: failed)
        let items = MenuModel.rows(display, module: nil, checking: checking, failed: failed, working: false)
        var result: [MenuRow] = []
        for var item in items {
            if case .quit = item.action { item.title = "退出 Disk Bridge" }
            if case .tools = item.action {
                item.title = "使用说明与设置…"
                item.symbol = "info.circle"
            }
            if case .settings = item.action {
                if !last.isEmpty { result.append(MenuRow(title: last)) }
                if !workers.isEmpty, let warning = entryAccess.warning { result.append(MenuRow(title: warning)) }
                result.append(MenuRow(title: "自动写入外接 NTFS", action: .automatic,
                                      symbol: automatic ? "checkmark.circle.fill" : "circle"))
                if !access.complete {
                    result.append(MenuRow(title: "继续设置磁盘权限…", action: .privacy, symbol: "lock.shield"))
                }
                result.append(MenuRow(title: "登录项与后台服务…", action: .background, symbol: "gearshape"))
                continue
            }
            if case let .eject(group) = item.action,
               group.contains(where: { workers[Attachment($0)]?.view.canEject == false }) { item.action = nil }
            result.append(item)
        }
        for job in workers.values where job.view.state == .stopped {
            if !display.contains(where: { $0.connection == job.view.original.connection && $0.mounted }) {
                result.insert(MenuRow(title: "尝试卸载已停止的卷…", action: .eject([job.view.volume]), symbol: "eject"), at: 1)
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
                   checking: checking, failed: failed, message: notice)
    }

    private func showPanel() {
        guard let button = status.button else { return }
        if popup?.isShown == true { return }
        #if DISKBRIDGE_DIRECT_TRIAL
        let trial = true
        #else
        let trial = false
        #endif
        let info = Bundle.main.infoDictionary
        let version = [info?["CFBundleShortVersionString"], info?["CFBundleVersion"]]
            .compactMap { $0 as? String }.joined(separator: " · ")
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
    private func showCommands() {
        guard let button = status.button else { return }
        popup?.close()
        menu.popUp(positioning: nil, at: NSPoint(x: 0, y: button.bounds.maxY), in: button)
    }
    func menuWillOpen(_ menu: NSMenu) { refresh(delay: 80) }
    func menuNeedsUpdate(_ menu: NSMenu) { render() }
    private func render() {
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
        }
        let note = workers.values.first(where: { $0.view.state == .verifying })?.view.status ?? notice
        status.button?.toolTip = note.isEmpty ? "Disk Bridge" : "Disk Bridge · " + note
    }
    private func setAutomatic(_ requested: Bool) {
        if requested && !access.complete { presentAccess(); return }
        let enable = requested
        preferences.set(enable, forKey: key)
        enabled = enable
        if enable { retry() }
        else {
            last = workers.isEmpty ? "已暂停自动写入" : "正在切回只读，请勿拔盘"
            workers.values.forEach { $0.send(112) }
            render()
        }
    }
    private func retry() {
        schedule.retry()
        entryAccess.retry()
        for job in workers.values { checkEntry(job) }
        problems.removeAll()
        last = ""
        refresh()
    }
    private func presentAccess() {
        guard !busy, !access.complete else { return }
        popup?.close()
        if accessPanel == nil {
            let panel = AccessPanel(icon: NSApp.applicationIconImage, scope: scope)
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
            access.openSettings()
            accessPanel?.update(access.phase)
            if let url = URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_AllFiles") {
                NSWorkspace.shared.open(url)
            }
        case .locate:
            let helper = URL(fileURLWithPath: "/Library/PrivilegedHelperTools/DiskBridge Access.app")
            NSWorkspace.shared.activateFileViewerSelecting([helper])
        case .verify:
            guard !busy else { return }
            access.verify()
            accessPanel?.update(access.phase)
            refresh(delay: 350)
            finishDiscovery()
        case .later:
            access.postpone()
            checkedVolume = nil
            accessPanel?.hide()
            preferences.set(false, forKey: key)
            last = "设置尚未完成，可从菜单继续验证磁盘权限"
            render()
        case .finish:
            guard !busy, let device = checkedVolume, let ticket = access.confirm() else { return }
            // The user may have changed the switch or unplugged the disk
            // while reading the last screen. Recheck the same attachment.
            checkAccess(device, ticket: ticket)
        }
    }
    private func checkAccessIfNeeded(_ waiting: [TrayVolume]) {
        guard !busy, access.phase == .waiting else { return }
        // Use the same eligibility rules without consuming a mount attempt.
        var candidates = Connections()
        guard let device = candidates.admit(waiting, enabled: true).first,
              let ticket = access.begin(attached: true) else { return }
        checkAccess(device, ticket: ticket)
    }
    private func checkAccess(_ device: TrayVolume, ticket: UInt64) {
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
        if let url = URL(string: "x-apple.systempreferences:com.apple.LoginItems-Settings.extension") {
            NSWorkspace.shared.open(url)
        }
    }
    private func summary() {
        guard !setupInProgress else { return }
        let box = NSAlert()
        box.messageText = "Disk Bridge"
        let title = !access.complete ? "请先完成磁盘权限设置" : automatic ? "已开启自动写入" : "已暂停自动写入"
        let summary = QuickState.display(volumes, failed: failed).prefix(7).map { "\($0.name)  ·  \($0.format)  ·  \($0.mode)" }.joined(separator: "\n")
        let text = summary.isEmpty ? "暂无外接硬盘" : summary
        box.informativeText = "\(title)\n\(scope)\n\n\(text)\n\n系统将本机入口归为网络宗卷。如有提示，请允许 Disk Bridge 访问网络宗卷。使用后请从右上角菜单安全推出。"
        box.addButton(withTitle: "关闭")
        box.addButton(withTitle: "打开 Finder")
        box.addButton(withTitle: !access.complete ? "继续设置磁盘权限…" : "后台服务…")
        NSApp.activate()
        switch box.runModal() {
        case .alertSecondButtonReturn:
            if !failed, let single = volumes.first(where: { $0.mounted && $0.mountedBy == "nfs" }) { open(single) }
            else { NSWorkspace.shared.open(URL(fileURLWithPath: "/Volumes", isDirectory: true)) }
        case .alertThirdButtonReturn: settings(privacy: !access.complete)
        default: break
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
    private func eject(_ group: [TrayVolume]) {
        guard !busy, let disk = group.first else { return }
        let box = NSAlert()
        box.messageText = "安全推出硬盘？"
        box.informativeText = "请先保存并关闭文件。将核验写入并推出 " + group.map(\.name).joined(separator: "、") + "。"
        box.addButton(withTitle: "安全推出")
        box.addButton(withTitle: "取消")
        NSApp.activate()
        guard box.runModal() == .alertFirstButtonReturn, !busy,
              group == volumes.filter({ $0.child.whole == disk.child.whole }) else { refresh(); return }
        let jobs = group.compactMap { workers[Attachment($0)] }
        guard jobs.allSatisfy({ $0.view.canEject }) else { return }
        let keys = Set(jobs.map { Attachment($0.view.original) })
        if jobs.count == 1 && group.count == 1 {
            jobs[0].send(101)
            last = "正在卸载，请保持连接"
        } else {
            ejecting = (group, keys)
            if jobs.isEmpty { finishEject(group, keys) }
            else { jobs.forEach { $0.send(112) } }
        }
        render()
    }
    private func finishEject(_ before: [TrayVolume], _ restored: Set<Attachment>) {
        Task {
            do {
                try await Task.detached {
                    let live = try Catalog.snapshots()
                    var expected: [TrayVolume] = []
                    for v in before {
                        if restored.contains(Attachment(v)) {
                            guard let fresh = live.first(where: { Attachment($0) == Attachment(v) }),
                                  fresh.child == v.child, fresh.mountedBy == "ntfs", fresh.readOnly,
                                  fresh.format == "NTFS", fresh.mounted else { throw posix(ESTALE) }
                            expected.append(fresh)
                        } else { expected.append(v) }
                    }
                    try Catalog.eject(expected)
                }.value
                last = "已安全推出"
            } catch { last = "未推出，请关闭占用文件的应用再试" }
            ejecting = nil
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
        case .tools: summary()
        case .refresh: retry()
        case .automatic: setAutomatic(!automatic)
        case .privacy: settings(privacy: true)
        case .settings, .background: settings(privacy: false)
        case .eject(let group): eject(group)
        case .quit: NSApp.terminate(nil)
        case .permit, .protectEvents: break
        }
    }
    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows: Bool) -> Bool {
        if !access.complete { presentAccess() }
        else if verifyPanel == nil && !setupInProgress { showPanel() }
        return true
    }
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        if ejecting != nil { return .terminateCancel }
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
