// SPDX-License-Identifier: MIT
import Foundation

// No Finder settings or system lists are used in this test.
private final class List: SidebarList {
    var rows = [SidebarItem]()
    var current = Set<SidebarVolume>()
    var allow = true, available = true, lostDuringAdd = false
    var insertions = 0, removals = 0
    func items() -> [SidebarItem]? { available ? rows : nil }
    func live(_ target: SidebarVolume) -> Bool { current.contains(target) }
    func add(_ volume: SidebarVolume, marker: String) -> Bool {
        precondition(live(volume))
        guard allow else { return false }
        insertions += 1
        rows.append(SidebarItem(id: UInt32(100 + insertions), name: volume.name, marker: marker))
        if lostDuringAdd { current.remove(volume) }
        return true
    }
    func remove(_ item: SidebarItem) -> Bool {
        precondition(item.marker != nil && rows.contains(item))
        removals += 1
        rows.removeAll { $0 == item }
        return true
    }
}

@main struct SidebarCases {
    static func main() {
        let a = SidebarVolume(path: "/Volumes/Data", endpoint: 41)
        let b = SidebarVolume(path: "/Volumes/Data 1", endpoint: 42)
        let c = SidebarVolume(path: "/Volumes/工程 资料", endpoint: 43)
        let next = SidebarVolume(path: a.path, endpoint: 99)
        let owner = UUID()
        let list = List()
        let manual = SidebarItem(id: 5, name: "Archive", marker: nil)
        list.rows = [manual]
        var before = Set<SidebarVolume>()
        @discardableResult func update(_ want: Set<SidebarVolume>) -> Bool {
            defer { before = want }
            return SidebarSync.apply(from: before, to: want, owner: owner, list: list)
        }
        list.current = [a,b,c]
        precondition(update([a,b,c]))
        precondition(Set(list.rows.map(\.name)) == ["Archive","Data","Data 1","工程 资料"])
        precondition(update([a,b,c]) && list.insertions == 3)
        list.current.remove(a)
        precondition(update([b,c]) && list.removals == 1)
        precondition(list.rows.contains(manual) && !list.rows.contains { $0.name == a.name })
        // If the user removes or replaces a row, do not undo that choice.
        list.rows.removeAll { $0.name == b.name }
        precondition(update([b,c]) && list.insertions == 3)
        // A new device must not put a manually removed row back.
        list.current.insert(next)
        precondition(update([b,c,next]) && list.insertions == 4)
        precondition(!list.rows.contains { $0.name == b.name })
        let pinned = SidebarItem(id: 6, name: b.name.lowercased(), marker: nil)
        list.rows.append(pinned)
        precondition(update([]) && list.rows == [manual,pinned])
        precondition(update([b]) && list.insertions == 4)
        precondition(update([]) && list.rows == [manual,pinned])
        list.current = [a]
        precondition(update([a]))
        let stale = list.rows.last!
        // The app can restart after a crash. Reusing a path must not adopt a
        // previous session, remove a renamed item or touch another owner.
        before = []
        list.current = [next]
        let renamed = SidebarItem(id: 7, name: "Personal", marker: stale.marker)
        let unrelated = SidebarItem(id: 8, name: c.name, marker: c.marker(owner: UUID()))
        list.rows += [renamed,unrelated]
        precondition(update([next]) && !list.rows.contains(stale))
        precondition(list.rows.contains { $0.marker == next.marker(owner: owner) })
        precondition(update([]) && list.rows == [manual,pinned,renamed,unrelated])
        let original = list.rows
        list.allow = false
        precondition(!update([next]) && list.rows == original)
        precondition(update([]))
        list.allow = true
        list.available = false
        precondition(!update([next]) && list.rows == original)
        list.available = true
        precondition(update([]))
        list.lostDuringAdd = true
        precondition(update([next]) && list.rows == original)
        precondition(update([a]) && list.rows == original)
        let unverified = SidebarVolume(path: "/Volumes/Not Ready", endpoint: 0)
        list.current = [unverified]
        let count = list.insertions
        precondition(update([unverified]) && list.insertions == count && list.rows == original)
        list.rows.append(stale)
        list.current = [a]
        precondition(!SidebarSync.removeOwned(by: owner, list: list) && list.rows.contains(stale))
        list.current = []
        precondition(SidebarSync.removeOwned(by: owner, list: list) && list.rows == original)
        list.available = false
        precondition(!SidebarSync.removeOwned(by: owner, list: list) && list.rows == original)
        print("PASS sidebar lifecycle, names, manual pins, disabled mode, stale entries and mount races")
    }
}
