// SPDX-License-Identifier: MIT
import AppKit
import ServiceManagement

@MainActor protocol LoginRegistration {
    var status: SMAppService.Status { get }
    func register() throws
    func unregister() throws
}

extension SMAppService: LoginRegistration {}

/// Only the first launch offers the historical default. The system owns
/// the actual setting, including changes made outside Disk Bridge.
@MainActor final class Startup {
    enum SystemState: Equatable { case available, needsApproval, unavailable }
    enum Opening: Equatable { case background, quickPanel, settings }
    static let removalArgument = "--diskbridge-unregister-login"
    private static let initialized = "loginItem.initialized.v1"
    private let service: any LoginRegistration
    private let preferences: UserDefaults
    private var failedStatus: SMAppService.Status?
    private(set) var enabled = false
    private(set) var system: SystemState = .available

    init(service: any LoginRegistration = SMAppService.mainApp, preferences: UserDefaults = .standard) {
        self.service = service
        self.preferences = preferences
    }

    func initialize() {
        refresh()
        guard !preferences.bool(forKey: Self.initialized) else { return }
        preferences.set(true, forKey: Self.initialized)
        if !enabled && system == .available { setEnabled(true) }
    }

    func refresh() { readStatus() }

    private func readStatus(afterRequest requested: Bool? = nil) {
        let status = service.status
        enabled = status == .enabled
        if status != failedStatus { failedStatus = nil }
        switch status {
        case .enabled, .notRegistered, .notFound:
            if let requested, enabled != requested { failedStatus = status }
            system = failedStatus == nil ? .available : .unavailable
        case .requiresApproval: system = .needsApproval
        @unknown default: system = .unavailable
        }
    }

    func setEnabled(_ requested: Bool) {
        preferences.set(true, forKey: Self.initialized)
        failedStatus = nil
        refresh()
        guard enabled != requested, system == .available else { return }
        // Another app or System Settings can change registration in parallel.
        // Always read back the actual state, including when the API throws.
        if requested { try? service.register() }
        else { try? service.unregister() }
        readStatus(afterRequest: requested)
    }

    /// Called only by the receipt-checked removal package as the console user.
    static func unregisterForRemoval(_ service: any LoginRegistration = SMAppService.mainApp) -> Bool {
        if service.status == .enabled || service.status == .requiresApproval {
            do { try service.unregister() }
            catch { return false }
        }
        return service.status == .notRegistered || service.status == .notFound
    }

    static func loginEvent(_ event: NSAppleEventDescriptor?) -> Bool {
        guard let event, event.eventID == AEEventID(kAEOpenApplication) else { return false }
        return event.paramDescriptor(forKeyword: AEKeyword(keyAEPropData))?.enumCodeValue ==
            OSType(keyAELaunchedAsLogInItem) ||
            event.paramDescriptor(forKeyword: AEKeyword(keyAELaunchedAsLogInItem)) != nil
    }

    static func opening(reopen: Bool, login: Bool, icon: Bool) -> Opening {
        if reopen { return icon ? .quickPanel : .settings }
        return !login && !icon ? .settings : .background
    }
}
