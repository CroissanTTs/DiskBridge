// SPDX-License-Identifier: MIT
// Real filesystem operations only inside a temporary home and Applications.
import Foundation

@main struct RemovalCases {
    static func main() throws {
        let fm = FileManager.default
        let root = fm.temporaryDirectory.resolvingSymlinksInPath().appendingPathComponent(UUID().uuidString)
        defer { try? fm.removeItem(at: root) }
        let app = root.appendingPathComponent(InstallPlan.menu)
        let home = root.appendingPathComponent("home")
        let cache = home.appendingPathComponent("Library/Caches/app.diskbridge.direct")
        let journal = home.appendingPathComponent("Library/Application Support/DiskBridge Direct")
        let disk = journal.appendingPathComponent(String(repeating: "a", count: 64))
        let lease = disk.appendingPathComponent("lease")
        let key = disk.appendingPathComponent("key")
        let suite = "DiskBridge.uninstall." + UUID().uuidString
        let prefs = UserDefaults(suiteName: suite)!
        defer { prefs.removePersistentDomain(forName: suite) }
        func folder(_ url: URL) throws {
            try fm.createDirectory(at: url, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
        }
        func exists(_ item: URL) -> Bool { fm.fileExists(atPath: item.path) }
        func trash(_ url: URL) throws {
            precondition([journal.path, cache.path, app.path].contains(url.path))
            try fm.moveItem(at: url, to: root.appendingPathComponent(UUID().uuidString))
        }
        func target(_ installed: Bool) throws -> RemovalPaths {
            try RemovalPaths(root: root, home: home, installed: installed)
        }
        func clean(_ paths: RemovalPaths, logs: Bool = false) -> RemovalResult {
            paths.cleanUserData(defaults: prefs, domain: suite, includeLogs: logs, trash: trash)
        }
        func record() throws {
            try folder(disk)
            for (entry, size) in [(lease, 0), (key, 32)] {
                try Data(repeating: 1, count: size).write(to: entry)
                try fm.setAttributes([.posixPermissions: 0o600], ofItemAtPath: entry.path)
            }
        }
        try folder(app)
        try folder(cache)
        try record()
        let peer = cache.deletingLastPathComponent().appendingPathComponent("app.diskbridge.direct.other")
        try folder(peer)
        prefs.set(true, forKey: "authorized")
        precondition((try? target(false)) == nil, "DMG rescue must refuse an installed copy")
        let installed = try target(true)
        precondition(clean(installed).isEmpty)
        precondition(exists(app) && exists(key) && !exists(cache) && exists(peer))
        precondition(prefs.object(forKey: "authorized") == nil)
        let saved = root.appendingPathComponent("moved")
        try fm.moveItem(at: app, to: saved)
        try folder(app)
        precondition(!installed.moveApp(trash: trash) && exists(app), "Path was replaced")
        try fm.removeItem(at: app)
        try fm.moveItem(at: saved, to: app)
        precondition(!installed.moveApp(trash: { _ in }) && exists(app), "Always verify the move")
        precondition(installed.moveApp(trash: trash) && !exists(app))
        precondition((try? target(true)) == nil)
        let rescue = try target(false)
        precondition(rescue.moveApp(trash: { _ in fatalError("A DMG must never move an app") }))
        print("PASS app identity, user defaults, exact cache, preserve recovery by default, rescue without app")

        for foreign in ["session", "rotation", "pending", "finished", "note.txt"] {
            let extra = disk.appendingPathComponent(foreign)
            try folder(extra)
            precondition(clean(rescue, logs: true) == [.journals] && exists(key) && exists(extra))
            try fm.removeItem(at: extra)
        }
        let fd = open(lease.path, O_RDWR)
        precondition(fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0)
        precondition(clean(rescue, logs: true) == [.journals] && exists(lease))
        close(fd)
        let link = root.appendingPathComponent("alias")
        try fm.linkItem(at: key, to: link)
        precondition(clean(rescue, logs: true) == [.journals] && exists(key))
        try fm.removeItem(at: link)
        try fm.createSymbolicLink(at: cache, withDestinationURL: peer)
        precondition(clean(rescue, logs: true) == [.cache] && exists(peer) && !exists(journal))
        try fm.removeItem(at: cache)
        try fm.createSymbolicLink(at: journal, withDestinationURL: peer)
        precondition(clean(rescue, logs: true) == [.journals] && exists(peer))
        try fm.removeItem(at: journal)
        try fm.createSymbolicLink(at: app, withDestinationURL: peer)
        precondition((try? target(true)) == nil && (try? target(false)) == nil && !rescue.matchesApp())
        precondition(!rescue.moveApp(trash: trash) && exists(peer))
        print("PASS locked, pending, unrecognized, hard-linked and redirected paths preserved, opt-in clean logs")
    }
}
