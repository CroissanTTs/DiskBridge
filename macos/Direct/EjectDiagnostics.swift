// SPDX-License-Identifier: MIT
import Foundation

/// One failed attempt per physical attachment. Only an explicit retry can
/// replace it. Probing is best effort and never controls the disk operation.
@MainActor final class EjectDiagnostics {
    let notifications: EjectNotifications
    private(set) var reports: [UInt64: EjectReport] = [:]
    var language: AppLanguage = .system
    var onChange: (() -> Void)?

    private let inspect: @Sendable (EjectMount) -> [String]
    private let timeout: Duration
    // A sibling can turn out to hold the open file. Don't briefly put a
    // warning on the first partition while the lookup is still running.
    private var pending = [UInt64: (event: EjectReport, timer: Task<Void, Never>)]()
    private var active = 0

    init(notifications: EjectNotifications = EjectNotifications(),
         timeout: Duration = .seconds(1),
         inspect: @escaping @Sendable (EjectMount) -> [String] = OpenApplications.find) {
        self.notifications = notifications
        self.timeout = timeout
        self.inspect = inspect
        notifications.current = { [weak self] id in
            self?.reports.values.contains { $0.id.uuidString == id } == true
        }
    }

    var latest: EjectReport? { reports.values.max { $0.time < $1.time } }

    func hasAttempt(_ connection: UInt64) -> Bool {
        pending[connection] != nil || reports[connection] != nil
    }

    func clear(_ connection: UInt64) {
        pending.removeValue(forKey: connection)?.timer.cancel()
        guard let stale = reports.removeValue(forKey: connection) else { return }
        notifications.remove(stale)
    }

    func retain(_ live: Set<Attachment>) {
        for item in pending.values where !live.contains(item.event.target) {
            clear(item.event.target.whole)
        }
        for report in reports.values where !live.contains(report.target) {
            clear(report.target.whole)
        }
    }

    func record(_ volume: TrayVolume, reason: EjectReason, mounts: [EjectMount] = []) {
        let key = volume.connection
        guard key != 0, volume.media != 0, !hasAttempt(key) else { return }
        let report = EjectReport(volume, reason: reason)
        let eligible = mounts.filter {
            $0.volume.connection == key && $0.volume.child.whole == volume.child.whole &&
                $0.volume.media != 0 && $0.volume.mounted
        }
        guard reason.canInspect, !eligible.isEmpty, active < 2 else {
            publish(report)
            return
        }

        // A kernel lookup can stall on a disappearing drive. Do not wait for
        // it on the UI actor, and never queue unlimited additional lookups.
        active += 1
        let timer = Task { [weak self, timeout] in
            try? await Task.sleep(for: timeout)
            if !Task.isCancelled { self?.finish(report, volume, []) }
        }
        pending[key] = (report, timer)
        Task { [weak self, inspect] in
            defer { self?.active -= 1 }
            // A whole-disk refusal can come from any sibling partition.
            // Report only apps seen on the specific partition we name.
            for mount in eligible {
                guard self?.pending[key]?.event.id == report.id else { return }
                let apps = await Task.detached(priority: .utility) { inspect(mount) }.value
                if !apps.isEmpty {
                    self?.finish(report, mount.volume, apps)
                    return
                }
            }
            self?.finish(report, volume, [])
        }
    }

    private func finish(_ report: EjectReport, _ volume: TrayVolume, _ apps: [String]) {
        guard pending[volume.connection]?.event.id == report.id else { return }
        pending.removeValue(forKey: volume.connection)?.timer.cancel()
        let result = EjectReport(volume, reason: report.reason, at: report.time, apps: apps, id: report.id)
        publish(result)
    }

    private func publish(_ report: EjectReport) {
        reports[report.target.whole] = report
        onChange?()
        Task { [weak self] in
            guard let self else { return }
            await notifications.send(report, language: language)
        }
    }
}
