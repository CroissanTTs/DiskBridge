// SPDX-License-Identifier: MIT
import AppKit

/// Visibility belongs to the user. Removing the item must never close the
/// volume workers or change their permission to write.
@MainActor final class MenuPresence {
    static let key = "showMenuBarIcon"
    private let item: NSStatusItem
    private let preferences: UserDefaults
    private var observation: NSKeyValueObservation?
    private(set) var visible: Bool
    var onChange: ((Bool) -> Void)?

    init(item: NSStatusItem, preferences: UserDefaults) {
        self.item = item
        self.preferences = preferences
        visible = preferences.object(forKey: Self.key) as? Bool ?? true
        item.behavior = [.removalAllowed]
        item.isVisible = visible
        // Command-drag changes the same AppKit property as the settings
        // switch. Observe it on the UI thread so the two stay in sync.
        observation = item.observe(\.isVisible, options: [.new]) { [weak self] _, _ in
            MainActor.assumeIsolated { self?.visibilityChanged() }
        }
    }

    func setVisible(_ requested: Bool) {
        if item.isVisible != requested { item.isVisible = requested }
        visibilityChanged()
    }

    private func visibilityChanged() {
        guard visible != item.isVisible else { return }
        visible = item.isVisible
        preferences.set(visible, forKey: Self.key)
        onChange?(visible)
    }

    func stopObserving() {
        observation?.invalidate()
        observation = nil
    }
}
