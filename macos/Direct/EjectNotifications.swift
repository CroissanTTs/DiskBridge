// SPDX-License-Identifier: MIT
import UserNotifications

/// Install the delegate before applicationDidFinishLaunching. Authorization is
/// requested only when a failed explicit eject actually needs a notification.
@MainActor final class EjectNotifications: NSObject, UNUserNotificationCenterDelegate {
    struct Transport {
        var settings: @MainActor () async -> UNAuthorizationStatus
        var request: @MainActor () async throws -> Bool
        var add: @MainActor (UNNotificationRequest) async throws -> Void
        var remove: @MainActor (String) -> Void
    }

    var transport: Transport?
    var current: (String) -> Bool = { _ in false }
    var onOpen: ((String) -> Void)?
    private var asking: Task<Bool, Never>?
    private var requested = false

    func install() {
        let center = UNUserNotificationCenter.current()
        center.delegate = self
        transport = Transport(
            settings: { await center.notificationSettings().authorizationStatus },
            request: { try await center.requestAuthorization(options: [.alert]) },
            add: { try await center.add($0) },
            remove: {
                center.removePendingNotificationRequests(withIdentifiers: [$0])
                center.removeDeliveredNotifications(withIdentifiers: [$0])
            })
    }

    private func authorized(_ service: Transport, id: String) async -> Bool {
        let status = await service.settings()
        guard current(id) else { return false }
        switch status {
        case .authorized, .provisional: return true
        case .notDetermined:
            if let asking { return await asking.value }
            guard !requested else { return false }
            requested = true
            let prompt = Task { (try? await service.request()) == true }
            asking = prompt
            let allowed = await prompt.value
            asking = nil
            return allowed
        default: return false
        }
    }

    func send(_ report: EjectReport, language: AppLanguage) async {
        let id = report.id.uuidString
        guard let transport, current(id), await authorized(transport, id: id), current(id) else { return }
        let banner = report.banner(in: language)
        let content = UNMutableNotificationContent()
        content.title = banner.title
        content.body = banner.body
        // The panel already has the report, even if macOS refuses delivery.
        try? await transport.add(UNNotificationRequest(identifier: id, content: content, trigger: nil))
        if !current(id) { transport.remove(id) }
    }

    func remove(_ report: EjectReport) { transport?.remove(report.id.uuidString) }

    func open(_ identifier: String) {
        guard current(identifier) else { return }
        onOpen?(identifier)
    }

    nonisolated func userNotificationCenter(_ center: UNUserNotificationCenter,
                                             willPresent notification: UNNotification) async -> UNNotificationPresentationOptions {
        let id = notification.request.identifier
        return await MainActor.run { current(id) ? [.banner, .list] : [] }
    }

    nonisolated func userNotificationCenter(_ center: UNUserNotificationCenter,
                                             didReceive response: UNNotificationResponse) async {
        guard response.actionIdentifier == UNNotificationDefaultActionIdentifier else { return }
        await open(response.notification.request.identifier)
    }
}
