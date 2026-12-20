// SPDX-License-Identifier: MIT
import AppKit
import Darwin
import UserNotifications

@main struct EjectCases {
    static func drive(_ name: String = "Data", _ connection: UInt64 = 201,
                      _ media: UInt64 = 202) -> TrayVolume {
        TrayVolume(child: Partition(whole: "disk9901", device: "disk9901s1", apfs: false),
                   connection: connection, media: media, name: name, mount: "/Volumes/Data",
                   format: "NTFS", readOnly: false, blocked: false, session: nil, mountedBy: "nfs")
    }

    @MainActor static func main() async throws {
        precondition(EjectReason.classify(posix(ESTALE)) == .changed)
        precondition(EjectReason.classify(posix(ENODEV)) == .changed)
        precondition(EjectReason.classify(posix(EACCES)) == .denied)
        precondition(EjectReason.classify(posix(EBUSY)) == .inUse)
        precondition(EjectReason.classify(posix(EIO)) == .unknown)
        precondition(EjectReason.classify(NSError(domain: "other", code: Int(EBUSY))) == .unknown)
        let t = Date(timeIntervalSince1970: 1_750_000_000)
        let sample = drive("Data\n100%")
        let report = EjectReport(sample, reason: .inUse, at: t,
                                 apps: ["WPS Office", "WPS Office", "/Users/example/private.txt", "Finder"])
        precondition(report.apps == ["WPS Office", "Finder"])
        precondition(report.target == Attachment(sample) && report.time == t)
        precondition(report.name == "Data 100%" && report.clock.count == 8)
        for language in [AppLanguage.simplified, .traditional, .english] {
            let summary = report.summary(in: language)
            precondition(summary.contains("Data 100%") && summary.contains(report.clock))
            precondition(summary.contains("WPS Office") && summary.contains("Finder"))
            precondition(!summary.contains("private.txt") && !summary.contains("\n"))
            let alert = report.banner(in: language)
            guard alert.body.contains("WPS Office") && alert.body.contains("Finder") &&
                  !alert.body.contains("private.txt") && !alert.body.contains("/") else {
                print("FAIL banner must show application names with no file or path")
                exit(1)
            }
            let unknown = EjectReport(sample, reason: .changed, apps: ["WPS Office"])
            precondition(unknown.apps.isEmpty && !unknown.summary(in: language).contains("WPS Office"))
        }
        precondition(EjectReport(sample, reason: .verification, apps: ["Reader"]).apps.isEmpty)
        precondition(EjectReport(sample, reason: .inUse).message(in: .simplified).contains("未能识别"))
        precondition(EjectReport(sample, reason: .unknown).message(in: .english).contains("unknown"))
        print("PASS eject causes, local occurrence time, trilingual details and app-only banner")

        // The two ordinary test files live in a private temporary directory.
        // Ask Darwin only about these files, never enumerate the host volume.
        let fm = FileManager.default
        let base = fm.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try fm.createDirectory(at: base, withIntermediateDirectories: false, attributes: [.posixPermissions: 0o700])
        defer { try? fm.removeItem(at: base) }
        let a = base.appendingPathComponent("说明.txt")
        let b = base.appendingPathComponent("copy.txt")
        try Data("A".utf8).write(to: a)
        try Data("B".utf8).write(to: b)
        let child = Process(), input = Pipe()
        let file = try FileHandle(forWritingTo: a)
        child.executableURL = URL(fileURLWithPath: "/bin/cat")
        child.standardOutput = file
        child.standardInput = input
        try child.run()
        try file.close()
        let pid = child.processIdentifier
        defer { try? input.fileHandleForWriting.close(); child.waitUntilExit() }
        let flags = UInt32(PROC_LISTPIDSPATH_EXCLUDE_EVTONLY)
        let pids = OpenApplications.holders(a.path, flags: flags)
        precondition(pids.contains(pid))
        precondition(!OpenApplications.holders(b.path, flags: flags).contains(pid))
        precondition(OpenApplications.process(pid)?.name == "cat")
        let before = base.appendingPathComponent("before.txt")
        try fm.moveItem(at: a, to: before)
        try fm.moveItem(at: b, to: a)
        precondition(!OpenApplications.holders(a.path, flags: flags).contains(pid))
        precondition(OpenApplications.holders(before.path, flags: flags).contains(pid))
        try input.fileHandleForWriting.close()
        child.waitUntilExit()
        precondition(!OpenApplications.holders(before.path, flags: flags).contains(pid))
        precondition(OpenApplications.process(getpid()) == nil)
        print("PASS open reference, replacement and release on isolated files")
        try await notifications()
    }

    @MainActor private static func notifications() async throws {
        @MainActor final class State {
            var permission = UNAuthorizationStatus.denied
            var allowed = false
            var asks = 0
            var attempts = 0
            var requests = [UNNotificationRequest]()
            var cleared = Set<String>()
            var failSubmission = false
            var response: String?
        }
        let state = State()
        let notifications = EjectNotifications()
        notifications.transport = .init(settings: { state.permission }, request: {
            state.asks += 1
            return state.allowed
        }, add: { request in
            state.attempts += 1
            if state.failSubmission { throw posix(EIO) }
            state.requests.append(request)
        }, remove: { state.cleared.insert($0) })
        notifications.onOpen = { state.response = $0 }

        let log = EjectDiagnostics(notifications: notifications, timeout: .milliseconds(250)) { _ in
            ["WPS Office", "/Volumes/Data/private.docx"]
        }
        log.language = .english
        let a = drive(), b = drive("Data", 301, 302)
        precondition(log.reports.isEmpty && state.attempts == 0 && state.asks == 0)
        log.record(a, reason: .inUse, mounts: [EjectMount(a)])
        try await wait { log.reports[a.connection]?.apps == ["WPS Office"] }
        precondition(state.requests.isEmpty && state.asks == 0)
        log.clear(a.connection)

        state.permission = .notDetermined
        state.allowed = true
        log.record(a, reason: .inUse, mounts: [EjectMount(a)])
        log.record(a, reason: .unknown)
        try await wait { state.requests.count == 1 }
        let request = state.requests[0]
        precondition(state.asks == 1 && request.trigger == nil && request.content.sound == nil)
        precondition(request.content.body.contains("WPS Office") && !request.content.body.contains("/"))
        precondition(request.content.userInfo.isEmpty && !request.identifier.contains("Data"))
        notifications.open(request.identifier)
        precondition(state.response == request.identifier)
        state.response = nil

        state.permission = .authorized
        log.record(b, reason: .changed, mounts: [EjectMount(b)])
        try await wait { state.requests.count == 2 }
        precondition(state.asks == 1 && log.reports.count == 2 && log.reports[b.connection]?.apps.isEmpty == true)
        precondition(!state.requests[1].content.body.contains("WPS"))
        log.retain([Attachment(b)])
        precondition(log.reports[a.connection] == nil && state.cleared.contains(request.identifier))
        notifications.open(request.identifier)
        precondition(state.response == nil)
        log.clear(b.connection)
        state.failSubmission = true
        log.record(b, reason: .verification)
        try await wait { state.attempts == 3 }
        precondition(log.reports[b.connection]?.reason == .verification)
        log.clear(b.connection)

        let other = drive("Backup", 201, 211)
        let partitions = EjectDiagnostics { _ in ["Preview"] }
        partitions.record(a, reason: .unknown, mounts: [EjectMount(other)])
        guard partitions.latest == nil && partitions.reports.isEmpty else {
            print("FAIL don't show an unconfirmed failure on a different partition during lookup")
            exit(1)
        }
        try await wait { partitions.latest?.apps == ["Preview"] }
        guard partitions.latest?.target == Attachment(other), partitions.latest?.name == "Backup" else {
            print("FAIL the occupied partition should be named, not its first sibling")
            exit(1)
        }
        partitions.retain([Attachment(a)])
        precondition(partitions.reports.isEmpty)
        print("PASS attribution to the occupied partition of one physical drive")

        let slow = EjectDiagnostics(notifications: EjectNotifications(), timeout: .milliseconds(20)) { _ in
            Thread.sleep(forTimeInterval: 0.18)
            return ["Outdated"]
        }
        slow.record(a, reason: .inUse, mounts: [EjectMount(a)])
        slow.clear(a.connection)
        slow.record(a, reason: .changed)
        slow.record(b, reason: .inUse, mounts: [EjectMount(b)])
        try await Task.sleep(for: .milliseconds(300))
        precondition(slow.reports[a.connection]?.reason == .changed && slow.reports[b.connection]?.apps == [])
        let delayed = EjectNotifications()
        let delayedLog = EjectDiagnostics(notifications: delayed)
        @MainActor final class Prompt {
            var resume: CheckedContinuation<Bool, Never>?
            var asks = 0
            var sent = 0
        }
        let prompt = Prompt()
        delayed.transport = .init(settings: { .notDetermined }, request: {
            prompt.asks += 1
            return await withCheckedContinuation { prompt.resume = $0 }
        }, add: { _ in prompt.sent += 1 }, remove: { _ in })
        delayedLog.record(a, reason: .inUse)
        try await wait { prompt.resume != nil }
        delayedLog.clear(a.connection)
        prompt.resume?.resume(returning: true)
        try await Task.sleep(for: .milliseconds(60))
        precondition(prompt.sent == 0 && prompt.asks == 1)
        print("PASS successful retry during authorization prevents stale banner")

        let denied = EjectNotifications()
        let disabled = EjectDiagnostics(notifications: denied)
        let optOut = Prompt()
        denied.transport = .init(settings: { .notDetermined }, request: {
            optOut.asks += 1
            return false
        }, add: { _ in optOut.sent += 1 }, remove: { _ in })
        disabled.record(a, reason: .unknown)
        try await wait { optOut.asks == 1 }
        disabled.record(b, reason: .changed)
        try await Task.sleep(for: .milliseconds(50))
        precondition(optOut.asks == 1 && optOut.sent == 0 && disabled.reports.count == 2)
        print("PASS permission denied once keeps both local reports and does not nag")
        print("PASS permission, notification privacy, duplicate events, retry, same-name drives, timeout and stale responses")
    }

    @MainActor private static func wait(_ check: () -> Bool) async throws {
        for _ in 0..<120 {
            if check() { return }
            try await Task.sleep(for: .milliseconds(10))
        }
        preconditionFailure("Timed out waiting for a diagnostic event")
    }
}
