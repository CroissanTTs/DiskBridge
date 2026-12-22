// SPDX-License-Identifier: MIT
import Foundation
import os

private struct FinderList: SidebarList {
    func items() -> [SidebarItem]? {
        DBVolumeRows()?.map { SidebarItem(id: $0.identifier, name: $0.name, marker: $0.marker) }
    }

    func live(_ target: SidebarVolume) -> Bool {
        Catalog.directMounted(target.path) && EntryAccess.live(target.path, target.endpoint)
    }

    func add(_ volume: SidebarVolume, marker: String) -> Bool {
        guard EntryAccess.verify(volume.path, volume.endpoint) == .checked else { return false }
        return DBInsertVolume(volume.path, marker)
    }

    func remove(_ item: SidebarItem) -> Bool {
        guard let marker = item.marker else { return false }
        return DBRemoveVolume(item.id, item.name, marker)
    }
}

@MainActor final class FinderSidebar {
    private let preferences: UserDefaults
    private let queue = DispatchQueue(label: "app.diskbridge.direct.sidebar", qos: .utility)
    private let ownerKey = "finderSidebarOwner"
    private let setting = "showVolumesInFinderSidebar"
    private var previous: Set<SidebarVolume>?
    private var revision = 0
    private(set) var warning: Phrase?
    var onChange: (() -> Void)?

    init(preferences: UserDefaults) { self.preferences = preferences }

    // Drain earlier changes before discarding this account's ownership key.
    func removeOwned() async -> Bool {
        guard let token = preferences.string(forKey: ownerKey) else { return true }
        guard let owner = UUID(uuidString: token) else { return false }
        return await withCheckedContinuation { (continuation: CheckedContinuation<Bool, Never>) in
            // A nonresponsive Finder must not keep an uninstall window locked.
            let pending = OSAllocatedUnfairLock(initialState: Optional(continuation))
            let finish: @Sendable (Bool) -> Void = { success in
                let waiting = pending.withLock { value in
                    defer { value = nil }
                    return value
                }
                waiting?.resume(returning: success)
            }
            DispatchQueue.global(qos: .utility).asyncAfter(deadline: .now() + 5) { finish(false) }
            queue.async {
                guard pending.withLock({ $0 != nil }) else { return }
                finish(SidebarSync.removeOwned(by: owner, list: FinderList()))
            }
        }
    }

    var enabled: Bool {
        get { preferences.object(forKey: setting) == nil || preferences.bool(forKey: setting) }
        set { preferences.set(newValue, forKey: setting) }
    }

    // Finder and the privacy prompt can stall independently. The menu, disk
    // worker, verification, and eject protocol never wait on the sidebar.
    func update(_ volumes: Set<SidebarVolume>) {
        let wanted = enabled ? volumes : []
        guard wanted != previous else { return }
        let prior = previous ?? []
        previous = wanted
        revision &+= 1
        let revision = self.revision
        if wanted.isEmpty { warning = nil }
        guard Bundle.main.bundleIdentifier == "app.diskbridge.direct",
              Bundle.main.bundleURL.pathExtension == "app" else { return }
        let owner: UUID
        if let stored = preferences.string(forKey: ownerKey), let existing = UUID(uuidString: stored) {
            owner = existing
        } else {
            guard !wanted.isEmpty else { return }
            owner = UUID()
            preferences.set(owner.uuidString, forKey: ownerKey)
        }
        queue.async { [weak self] in
            let ok = autoreleasepool {
                SidebarSync.apply(from: prior, to: wanted, owner: owner, list: FinderList())
            }
            Task { @MainActor in
                guard let self, self.revision == revision else { return }
                self.warning = !ok && !wanted.isEmpty ? .sidebarUnavailable : nil
                self.onChange?()
            }
        }
    }
}
