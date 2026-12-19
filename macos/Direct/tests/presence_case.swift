// SPDX-License-Identifier: MIT
import AppKit

@main struct PresenceCases {
    @MainActor static func main() {
        let application = NSApplication.shared
        application.setActivationPolicy(.prohibited)
        let name = "DiskBridge.test.presence." + UUID().uuidString
        let prefs = UserDefaults(suiteName: name)!
        defer { prefs.removePersistentDomain(forName: name) }
        prefs.set(true, forKey: "automaticExternalNTFS.fullVolume.v1")
        prefs.set(true, forKey: "automaticExternalNTFS.fullVolume.v1.authorized")
        let bar = NSStatusBar.system
        let item = bar.statusItem(withLength: NSStatusItem.squareLength)
        defer { bar.removeStatusItem(item) }
        let presence = MenuPresence(item: item, preferences: prefs)
        var changes = [Bool]()
        presence.onChange = { changes.append($0) }
        guard item.behavior.contains(.removalAllowed),
              !item.behavior.contains(.terminationOnRemoval) else {
            print("FAIL: removal must hide, never terminate")
            exit(1)
        }
        precondition(presence.visible && item.isVisible)
        // AppKit writes isVisible when a Command-drag removes the status item.
        item.isVisible = false
        precondition(!presence.visible && changes == [false])
        precondition(prefs.object(forKey: MenuPresence.key) as? Bool == false)
        presence.setVisible(false)
        precondition(changes == [false])
        let another = bar.statusItem(withLength: NSStatusItem.squareLength)
        defer { bar.removeStatusItem(another) }
        let relaunched = MenuPresence(item: another, preferences: prefs)
        precondition(!another.isVisible && !relaunched.visible)
        relaunched.setVisible(true)
        precondition(another.isVisible && prefs.bool(forKey: MenuPresence.key))
        presence.setVisible(true)
        precondition(changes == [false, true])
        precondition(prefs.bool(forKey: "automaticExternalNTFS.fullVolume.v1"))
        precondition(prefs.bool(forKey: "automaticExternalNTFS.fullVolume.v1.authorized"))
        presence.stopObserving()
        item.isVisible = false
        precondition(prefs.bool(forKey: MenuPresence.key) && changes == [false, true])
        print("PASS status item removal, visibility restore, relaunch, independent write consent and shutdown")
    }
}
