// SPDX-License-Identifier: MIT
import AppKit

private final class SetupSurface: NSView {
    override var isFlipped: Bool { true }
    override func draw(_ rect: NSRect) {
        NSColor.windowBackgroundColor.setFill()
        rect.fill()
        let wash = NSColor.systemTeal.withAlphaComponent(0.09)
        NSGradient(starting: wash, ending: wash.withAlphaComponent(0))?.draw(
            in: NSRect(x: 0, y: 0, width: bounds.width, height: 167), angle: 90)
    }
}

@MainActor final class SetupWindow: NSObject, NSWindowDelegate {
    enum Page: Equatable {
        case checking, copy, offline, ready(InstallPlan.State), progress(SetupOperation), issue(SetupIssue), installed, removed
        case review(rescue: Bool), uninstalling, uninstalled(RemovalResult)
        var busy: Bool { if case .progress = self { return true }; return self == .uninstalling }
        var canRemove: Bool { self == .ready(.current) || self == .offline }
        var reviewing: Bool { if case .review = self { return true }; return false }
        var finished: Bool { if case .uninstalled = self { return true }; return false }
    }
    enum Action: Equatable {
        case perform(SetupOperation), confirmRemoval, showApplications, open, refresh, close
        case reviewRescue, uninstall(includeLogs: Bool), privacy
    }

    let window: NSWindow
    private let content: SetupSurface
    private let languages = LanguagePicker()
    private let heading = NSTextField(labelWithString: "")
    private let subhead = NSTextField(wrappingLabelWithString: "")
    private let hint = NSTextField(wrappingLabelWithString: "")
    private let icon = NSImageView()
    private let symbol = NSImageView()
    private let service = NSTextField(labelWithString: "DiskBridge Access")
    private let admin = NSTextField(wrappingLabelWithString: "")
    private let card = SetupSurface()
    private let primary = NSButton()
    private let close = NSButton()
    private let remove = NSButton()
    private let logs = NSButton(checkboxWithTitle: "", target: nil, action: nil)
    private let spinner = NSProgressIndicator()
    private var action: Action?
    var detected = false
    var allowRescue = false
    private(set) var page: Page = .checking
    private(set) var language = AppLanguage.system
    var onAction: ((Action) -> Void)?

    init(icon image: NSImage?, version: String) {
        let rect = NSRect(x: 0, y: 0, width: 510, height: 360)
        content = SetupSurface(frame: rect)
        window = NSWindow(contentRect: rect, styleMask: [.titled, .closable, .fullSizeContentView],
                          backing: .buffered, defer: false)
        super.init()
        window.title = "Disk Bridge"
        window.titlebarAppearsTransparent = true
        window.titleVisibility = .hidden
        window.isMovableByWindowBackground = true
        window.isReleasedWhenClosed = false
        window.contentView = content
        window.delegate = self
        window.center()

        func place(_ v: NSView, _ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat, in parent: NSView? = nil) {
            v.frame = NSRect(x: x, y: y, width: w, height: h)
            (parent ?? content).addSubview(v)
        }
        let build = NSTextField(labelWithString: "macOS  ·  " + version)
        build.textColor = .secondaryLabelColor
        build.font = .systemFont(ofSize: 12, weight: .medium)
        place(build, 30, 41, 292, 18)
        languages.controlSize = .small
        languages.onSelect = { [weak self] in self?.choose($0) }
        place(languages, 344, 36, 140, 26)
        icon.image = image
        icon.imageScaling = .scaleProportionallyDown
        place(icon, 22, 68, 86, 86)
        heading.font = .systemFont(ofSize: 23, weight: .semibold)
        place(heading, 118, 78, 365, 31)
        subhead.font = .systemFont(ofSize: 13)
        subhead.textColor = .secondaryLabelColor
        place(subhead, 118, 111, 362, 43)
        card.wantsLayer = true
        card.layer?.cornerRadius = 14
        card.layer?.masksToBounds = true
        place(card, 30, 168, 450, 66)
        symbol.contentTintColor = .systemTeal
        place(symbol, 15, 17, 32, 32, in: card)
        service.font = .systemFont(ofSize: 14, weight: .semibold)
        place(service, 58, 9, 372, 21, in: card)
        admin.font = .systemFont(ofSize: 12)
        admin.textColor = .secondaryLabelColor
        admin.maximumNumberOfLines = 0
        place(admin, 58, 30, 377, 35, in: card)
        hint.font = .systemFont(ofSize: 13)
        place(hint, 30, 248, 450, 60)
        logs.identifier = .init("include-logs")
        logs.font = .systemFont(ofSize: 13)
        place(logs, 30, 244, 450, 23)
        for b in [close, primary, remove] {
            b.bezelStyle = .rounded
            b.target = self
            b.action = #selector(pressed(_:))
            content.addSubview(b)
        }
        close.keyEquivalent = "\u{1b}"
        primary.keyEquivalent = "\r"
        primary.bezelColor = .controlAccentColor
        spinner.isIndeterminate = true
        spinner.style = .spinning
        spinner.controlSize = .small
        spinner.isDisplayedWhenStopped = false
        place(spinner, 456, rect.height - 42, 18, 18)
        choose(.system)
    }

    func choose(_ option: AppLanguage) {
        language = option
        languages.display(option)
        show(page)
    }

    func show(_ state: Page) {
        if state != page { logs.state = .off }
        page = state
        let locked = state.busy
        let working = locked || state == .checking
        let title: Phrase
        let note: Phrase
        var button: Phrase = .setupRetry
        var command: Action? = .refresh
        var warning = false
        var subtitle: Phrase = detected ? .setupDetected : .setupTagline
        var cardTitle = "DiskBridge Access"
        var cardDetail: String?
        switch state {
        case .copy:
            title = .setupCopyTitle; note = .setupCopyDetail; button = .setupCopyButton; command = .showApplications
        case .offline:
            title = .setupOffline; note = .setupOfflineInfo; warning = true
        case .checking:
            title = .setupCheck; note = .setupLater; command = nil
        case .ready(.fresh):
            title = .setupTitle; note = .setupLater; button = .setupContinue; command = .perform(.install)
        case .ready(.previous):
            title = .setupUpdate; note = .setupUpdateInfo; button = .setupUpgrade; command = .perform(.update)
        case .ready(.orphan):
            title = .setupOrphan; note = .setupOrphanInfo; button = .setupClean; command = .perform(.clean)
        case .ready(.current):
            title = .setupInstalled; note = .setupCurrentInfo; button = .setupClose; command = .close
        case .installed:
            title = .setupInstalled; note = .setupDoneInfo
            button = .setupOpen; command = .open
        case .ready(.conflict):
            title = .setupAttention; note = .setupConflict; warning = true
        case .progress(let operation):
            title = operation.progress; note = .setupWait; command = nil
        case .removed:
            title = .setupRemoved; note = .setupRemoveInfo
            button = .setupClose; command = .close
            subtitle = .setupPreserved
        case .review(let rescue):
            title = rescue ? .reviewRescue : .reviewRemoval
            subtitle = .removalScope
            note = .logsProtected
            cardTitle = language(.removalTasks)
            cardDetail = language(rescue ? .rescueFiles : .removalFiles)
            button = rescue ? .rescueConfirm : .setupRemove
            command = .uninstall(includeLogs: false)
        case .uninstalling:
            title = .removingApp; note = .removalWait; command = nil
            subtitle = .setupPreserved
            cardTitle = language(.removalTasks)
            cardDetail = language(.logsProtected)
        case .uninstalled(let result):
            warning = !result.subtracting(.journals).isEmpty
            title = warning ? .removalPartial : .removedApp
            subtitle = .setupPreserved
            note = .reviewPrivacy; button = .openPrivacy; command = .privacy
            cardTitle = language(warning ? .removalReview : .removalChecked)
            let items: [(RemovalResult, Phrase)] = [
                (.service, .residualService), (.login, .residualLogin), (.sidebar, .residualSidebar),
                (.preferences, .residualPrefs), (.cache, .residualCache), (.app, .residualApp), (.journals, .residualLogs)
            ]
            cardDetail = warning
                ? items.compactMap { result.contains($0.0) ? language($0.1) : nil }.joined(separator: " · ")
                : language(result.contains(.journals) ? .logsRetained : .removalComplete)
        case .issue(let issue):
            title = .setupAttention; note = issue.message; warning = issue != .cancelled
        }
        action = command
        heading.stringValue = language(title)
        subhead.stringValue = language(subtitle)
        logs.title = language(.includeLogs)
        logs.isHidden = !state.reviewing
        hint.frame = state.reviewing ? NSRect(x: 30, y: 270, width: 450, height: 39)
                                    : NSRect(x: 30, y: 248, width: 450, height: 60)
        hint.font = .systemFont(ofSize: state.reviewing ? 12 : 13)
        hint.stringValue = language(state == .ready(.fresh) && detected ? .setupOnDemand : note)
        hint.textColor = state.reviewing ? .secondaryLabelColor : .labelColor
        let done = state == .ready(.current) || state == .installed || state == .removed || state.finished
        let shape = state.reviewing ? "trash" : (warning ? "exclamationmark.triangle" : (done ? "checkmark.shield.fill" : "lock.shield"))
        symbol.contentTintColor = warning ? .systemOrange : .systemTeal
        symbol.image = NSImage(systemSymbolName: shape, accessibilityDescription: nil)?
            .withSymbolConfiguration(.init(pointSize: 24, weight: .medium))
        let detail: Phrase = switch state {
        case .copy: .setupCopyCard
        case .offline: .setupFilesChecked
        case .removed: .setupFilesRemoved
        case .ready(.current), .ready(.orphan), .installed: .setupFilesChecked
        case .ready(.conflict), .issue: .setupNoChange
        default: .setupAdmin
        }
        service.stringValue = cardTitle
        admin.stringValue = cardDetail ?? language(detail)
        admin.toolTip = admin.stringValue
        languages.isEnabled = !locked
        window.standardWindowButton(.closeButton)?.isEnabled = !locked
        primary.title = language(button)
        primary.identifier = state.reviewing ? .init("confirm-uninstall") : nil
        primary.keyEquivalent = state.reviewing ? "" : "\r"
        primary.bezelColor = state.reviewing ? .systemRed : .controlAccentColor
        primary.isEnabled = command != nil
        primary.isHidden = working
        close.title = language(state.reviewing ? .setupCancel : (detected && state != .removed ? .later : .setupClose))
        close.isHidden = locked || state == .removed || state == .ready(.current)
        let rescue = state == .copy && allowRescue
        remove.isHidden = !state.canRemove && !rescue
        remove.title = language(rescue ? .rescueButton : .setupUninstall)
        for b in [primary, close, remove] {
            b.sizeToFit()
            var f = b.frame
            f.origin.y = content.bounds.height - 20 - f.height
            f.origin.x = b === primary ? 484 - f.width : (b === close || close.isHidden ? 26 : close.frame.maxX + 6)
            b.frame = f
        }
        if working { spinner.startAnimation(nil) } else { spinner.stopAnimation(nil) }
        content.layoutSubtreeIfNeeded()
    }
    func windowShouldClose(_ sender: NSWindow) -> Bool {
        if !page.busy { onAction?(.close) }
        return false
    }
    @objc private func pressed(_ sender: NSButton) {
        guard !page.busy && sender.isEnabled && !sender.isHidden else { return }
        if sender === close { onAction?(.close) }
        else if sender === remove && page.canRemove { onAction?(.confirmRemoval) }
        else if sender === remove && page == .copy && allowRescue { onAction?(.reviewRescue) }
        else if sender === primary && page.reviewing { onAction?(.uninstall(includeLogs: logs.state == .on)) }
        else if sender === primary, let action { onAction?(action) }
    }
}
