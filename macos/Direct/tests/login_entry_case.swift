// SPDX-License-Identifier: MIT
import AppKit
import ServiceManagement

// Isolated state transitions only. These tests never register real login items.
@MainActor private final class LoginItem: LoginRegistration {
    var status = SMAppService.Status.notFound
    var registrations = 0
    var removals = 0
    var fail = false
    var approved = true
    func register() throws {
        registrations += 1
        if fail { throw CocoaError(.fileWriteNoPermission) }
        status = approved ? .enabled : .requiresApproval
    }
    func unregister() throws {
        removals += 1
        if fail { throw CocoaError(.fileWriteNoPermission) }
        status = .notRegistered
    }
}

@main struct LoginEntryCases {
    @MainActor static func main() {
        let key = "DiskBridge.test.login." + UUID().uuidString
        let prefs = UserDefaults(suiteName: key)!
        defer { prefs.removePersistentDomain(forName: key) }
        let item = LoginItem()
        let startup = Startup(service: item, preferences: prefs)
        startup.initialize()
        guard item.registrations == 1, startup.enabled else {
            print("FAIL first launch should register the app, not just change a preference")
            exit(1)
        }
        startup.initialize()
        precondition(item.registrations == 1)
        startup.setEnabled(false)
        precondition(item.removals == 1 && !startup.enabled)
        let next = Startup(service: item, preferences: prefs)
        next.initialize()
        precondition(!next.enabled && item.registrations == 1)
        next.setEnabled(true)
        next.setEnabled(true)
        precondition(next.enabled && item.registrations == 2)
        item.fail = true
        next.setEnabled(false)
        precondition(next.enabled && next.system == .unavailable)
        next.refresh()
        guard next.enabled && next.system == .unavailable else {
            print("FAIL refocusing the window lost the login error")
            exit(1)
        }
        item.fail = false
        item.status = .notRegistered
        next.refresh()
        precondition(!next.enabled && next.system == .available)
        next.initialize()
        precondition(!next.enabled && item.registrations == 2)
        item.approved = false
        next.setEnabled(true)
        precondition(!next.enabled && next.system == .needsApproval)
        next.setEnabled(true)
        precondition(item.registrations == 3)
        item.status = .enabled
        next.refresh()
        precondition(next.enabled && next.system == .available)
        precondition(Startup.unregisterForRemoval(item))
        precondition(Startup.unregisterForRemoval(item))
        precondition(item.removals == 3)
        prefs.removePersistentDomain(forName: key)
        item.status = .requiresApproval
        let denied = Startup(service: item, preferences: prefs)
        denied.initialize()
        precondition(!denied.enabled && denied.system == .needsApproval && item.registrations == 3)
        prefs.removePersistentDomain(forName: key)
        item.status = .notRegistered
        item.fail = true
        let failed = Startup(service: item, preferences: prefs)
        failed.initialize()
        precondition(!failed.enabled && failed.system == .unavailable)
        failed.initialize()
        precondition(item.registrations == 4)
        failed.refresh()
        precondition(failed.system == .unavailable)
        item.fail = false
        item.approved = true
        failed.setEnabled(true)
        precondition(failed.enabled && failed.system == .available && item.registrations == 5)
        precondition(Startup.opening(reopen: false, login: true, icon: false) == .background)
        precondition(Startup.opening(reopen: false, login: false, icon: false) == .settings)
        precondition(Startup.opening(reopen: true, login: false, icon: false) == .settings)
        precondition(Startup.opening(reopen: true, login: false, icon: true) == .quickPanel)
        precondition(Startup.opening(reopen: false, login: false, icon: true) == .background)
        let open = NSAppleEventDescriptor(eventClass: AEEventClass(kCoreEventClass),
            eventID: AEEventID(kAEOpenApplication), targetDescriptor: nil,
            returnID: AEReturnID(kAutoGenerateReturnID), transactionID: AETransactionID(kAnyTransactionID))
        precondition(!Startup.loginEvent(open) && !Startup.loginEvent(nil))
        open.setParam(NSAppleEventDescriptor(enumCode: OSType(keyAELaunchedAsLogInItem)),
                      forKeyword: AEKeyword(keyAEPropData))
        precondition(Startup.loginEvent(open))
        print("PASS first registration, user choice, errors, revocation, native event routing, hidden reopen")
    }
}
