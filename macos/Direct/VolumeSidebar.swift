// SPDX-License-Identifier: MIT
import Foundation

struct SidebarVolume: Hashable, Sendable {
    let path: String
    let endpoint: UInt64
    var name: String { String(path.dropFirst("/Volumes/".count)) }

    func marker(owner: UUID) -> String {
        "\(owner.uuidString)/\(endpoint)/\(name)"
    }
}

struct SidebarItem: Equatable {
    let id: UInt32
    let name: String
    let marker: String?

    func owned(by owner: UUID) -> SidebarVolume? {
        guard let marker, !name.isEmpty, !name.contains("/"), name != ".", name != ".." else { return nil }
        let fields = marker.split(separator: "/", omittingEmptySubsequences: false)
        guard fields.count == 3, fields[0] == owner.uuidString, fields[2] == name,
              let stamp = UInt64(fields[1]), stamp != 0 else { return nil }
        return SidebarVolume(path: "/Volumes/" + name, endpoint: stamp)
    }
}

protocol SidebarList {
    func items() -> [SidebarItem]?
    func live(_ target: SidebarVolume) -> Bool
    func add(_ volume: SidebarVolume, marker: String) -> Bool
    func remove(_ item: SidebarItem) -> Bool
}

enum SidebarSync {
    static func removeOwned(by owner: UUID, list: SidebarList) -> Bool {
        guard apply(from: [], to: [], owner: owner, list: list), let items = list.items() else { return false }
        return !items.contains { $0.owned(by: owner) != nil }
    }

    // Only add on a new mount or an explicit preference change. A user's
    // removal during this mount survives refreshes and unrelated disk events.
    static func apply(from previous: Set<SidebarVolume>, to wanted: Set<SidebarVolume>,
                      owner: UUID, list: SidebarList) -> Bool {
        guard var rows = list.items() else { return false }
        var success = true
        for row in rows {
            guard let old = row.owned(by: owner), !wanted.contains(old),
                  previous.contains(old) || !list.live(old) else { continue }
            if list.remove(row) { rows.removeAll { $0 == row } }
            else { success = false }
        }
        for disk in wanted.subtracting(previous) {
            guard disk.endpoint != 0, list.live(disk) else { continue }
            // A pre-existing user pin always wins, even if Finder cannot
            // resolve its bookmark right now. Never adopt or move it.
            if rows.contains(where: { $0.name.caseInsensitiveCompare(disk.name) == .orderedSame }) { continue }
            let token = disk.marker(owner: owner)
            guard list.add(disk, marker: token) else {
                if list.live(disk) { success = false }
                continue
            }
            // Disk Arbitration may have finished detaching while the Finder
            // service was busy. Clean up only the row from this transaction.
            if !list.live(disk) {
                guard let after = list.items() else { return false }
                for row in after where row.marker == token && row.name == disk.name {
                    if !list.remove(row) { success = false }
                }
            }
        }
        return success
    }
}
