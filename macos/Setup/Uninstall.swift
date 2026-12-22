// SPDX-License-Identifier: MIT
import Darwin
import Foundation

/// Findings are reported individually. A preserved journal is never evidence
/// that it is safe to discard an unfinished transaction.
struct RemovalResult: OptionSet, Sendable {
    let rawValue: UInt8
    static let login = Self(rawValue: 1)
    static let sidebar = Self(rawValue: 2)
    static let preferences = Self(rawValue: 4)
    static let cache = Self(rawValue: 8)
    static let journals = Self(rawValue: 16)
    static let app = Self(rawValue: 32)
    static let service = Self(rawValue: 64)
}

/// Only runs as the logged-in user. Capture the Finder copy before presenting
/// the review screen. The rescue path is restricted to an absent application.
struct RemovalPaths: Sendable {
    private struct Identity: Equatable, Sendable {
        let device: dev_t
        let inode: ino_t
        init(_ info: stat) { device = info.st_dev; inode = info.st_ino }
    }
    private let app: URL
    private let library: URL
    private let copy: Identity?
    var installed: Bool { copy != nil }

    init(root: URL, home: URL, installed: Bool) throws {
        app = root.appendingPathComponent(InstallPlan.menu)
        library = home.appendingPathComponent("Library")
        copy = try Self.snapshot(app)
        guard installed == (copy != nil) else { throw SetupIssue.conflict }
    }

    private static func snapshot(_ path: URL) throws -> Identity? {
        let parent = path.deletingLastPathComponent()
        guard parent.resolvingSymlinksInPath().path == parent.path else { throw SetupIssue.conflict }
        var info = stat()
        if lstat(path.path, &info) != 0 {
            if errno == ENOENT { return nil }
            throw SetupIssue.conflict
        }
        guard info.st_mode & S_IFMT == S_IFDIR, path.resolvingSymlinksInPath().path == path.path
            else { throw SetupIssue.conflict }
        return Identity(info)
    }

    func matchesApp() -> Bool {
        do { return try Self.snapshot(app) == copy } catch { return false }
    }

    static func trash(_ url: URL) throws {
        try FileManager.default.trashItem(at: url, resultingItemURL: nil)
    }

    func moveApp(trash: (URL) throws -> Void = Self.trash) -> Bool {
        guard matchesApp() else { return false }
        guard installed else { return true }
        do {
            try trash(app)
            return try Self.snapshot(app) == nil
        } catch { return false }
    }

    /// The private log format in ledger.cpp leaves only a 32-byte key and
    /// an empty lease after a clean close. Keep the entire folder if even
    /// one volume is busy, has a session, or has an unknown entry.
    private func lockRetired(_ root: URL, locks: inout [Int32]) throws {
        let fm = FileManager.default
        func check(_ file: URL, bytes: off_t? = nil) throws -> stat {
            var s = stat()
            guard lstat(file.path, &s) == 0, s.st_uid == getuid(), s.st_mode & 0o077 == 0,
                  s.st_mode & S_IFMT == (bytes == nil ? S_IFDIR : S_IFREG),
                  bytes == nil || (s.st_size == bytes && s.st_nlink == 1) else { throw SetupIssue.conflict }
            return s
        }
        let directory = try check(root)
        for name in try fm.contentsOfDirectory(atPath: root.path) {
            guard name.utf8.count == 64 && name.utf8.allSatisfy({ (48...57).contains($0) || (97...102).contains($0) })
                else { throw SetupIssue.conflict }
            let folder = root.appendingPathComponent(name)
            let volume = try check(folder)
            guard volume.st_dev == directory.st_dev else { throw SetupIssue.conflict }
            let lease = folder.appendingPathComponent("lease")
            let expected = try check(lease, bytes: 0)
            let fd = open(lease.path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK)
            guard fd >= 0 else { throw SetupIssue.conflict }
            locks.append(fd)
            var held = stat()
            guard flock(fd, LOCK_EX | LOCK_NB) == 0, fstat(fd, &held) == 0,
                  Identity(held) == Identity(expected), held.st_dev == directory.st_dev,
                  try Set(fm.contentsOfDirectory(atPath: folder.path)) == ["key", "lease"],
                  try check(folder.appendingPathComponent("key"), bytes: 32).st_dev == directory.st_dev,
                  try Identity(check(folder)) == Identity(volume) else { throw SetupIssue.conflict }
        }
    }

    private func moveFolder(_ name: String, recovery: Bool, trash: (URL) throws -> Void) -> Bool {
        let folder = library.appendingPathComponent(name)
        var locks: [Int32] = []
        defer { for fd in locks { close(fd) } }
        do {
            guard let original = try Self.snapshot(folder) else { return true }
            var entry = stat(), parent = stat()
            guard lstat(folder.path, &entry) == 0, entry.st_uid == getuid(),
                  lstat(folder.deletingLastPathComponent().path, &parent) == 0,
                  parent.st_uid == getuid(), parent.st_dev == entry.st_dev else { return false }
            if recovery { try lockRetired(folder, locks: &locks) }
            guard try Self.snapshot(folder) == original else { return false }
            try trash(folder)
            return try Self.snapshot(folder) == nil
        } catch { return false }
    }

    func cleanUserData(defaults: UserDefaults, domain: String, includeLogs: Bool,
                       trash: (URL) throws -> Void = Self.trash) -> RemovalResult {
        var result: RemovalResult = []
        guard matchesApp() else { return [.app, .preferences, .cache] }
        defaults.removePersistentDomain(forName: domain)
        if !defaults.synchronize() || defaults.persistentDomain(forName: domain)?.isEmpty == false {
            result.insert(.preferences)
        }
        if !moveFolder("Caches/app.diskbridge.direct", recovery: false, trash: trash) { result.insert(.cache) }
        if includeLogs && !moveFolder("Application Support/DiskBridge Direct", recovery: true, trash: trash) {
            result.insert(.journals)
        }
        return result
    }
}
