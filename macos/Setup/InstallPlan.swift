// SPDX-License-Identifier: MIT
import CryptoKit
import Darwin
import Foundation

enum SetupOperation: String, CaseIterable, Sendable {
    case install = "Install", update = "Update", remove = "Remove", clean = "Clean"
    var removesFiles: Bool { self == .remove || self == .clean }
}

/// The build generates one immutable plan for the packages in this particular
/// app. Neither the admin prompt nor the installer accepts a package from the user.
struct InstallPlan: Sendable {
    enum State: Equatable, Sendable {
        case fresh, previous, current, orphan, conflict

        func allows(_ operation: SetupOperation) -> Bool {
            switch (self, operation) {
            case (.fresh, .install), (.previous, .update), (.current, .remove), (.orphan, .clean): true
            default: false
            }
        }
    }

    let version: String
    let files: [String: String]
    let previous: String?
    let previousSeal: String?
    let old: [String: String]
    let packages: [SetupOperation: String]
    // Each item is one complete, immutable service file set. These hashes
    // authorize only the separate, receipt-free orphan cleanup.
    var orphans: [[String: String]] = []
    static let menu = "Applications/Disk Bridge.app"
    static let broker = "Library/PrivilegedHelperTools/DiskBridge Access"
    // Builds through 58 kept an extra application in the system directory.
    static let helper = "Library/PrivilegedHelperTools/DiskBridge Access.app"
    static let daemon = "Library/LaunchDaemons/app.diskbridge.direct.access.plist"
    static let legacy = ["Applications/DiskBridge Direct.app", "Library/LaunchAgents/app.diskbridge.direct.menu.plist"]
    static let receiptID = "app.diskbridge.direct.service"
    static let oldReceiptID = "app.diskbridge.direct.install"
    static let pairing = "Library/PrivilegedHelperTools/app.diskbridge.direct.menu.cdhash"

    static func atDestination(_ app: URL, in root: URL = URL(fileURLWithPath: "/")) -> Bool {
        let expected = root.appendingPathComponent(menu).path
        var metadata = stat()
        return app.path == expected && app.resolvingSymlinksInPath().path == expected &&
            lstat(expected, &metadata) == 0 && metadata.st_mode & S_IFMT == S_IFDIR
    }

    static func digest(_ bytes: Data) -> String {
        SHA256.hash(data: bytes).map { String(format: "%02x", $0) }.joined()
    }

    static func regular(_ url: URL, matches hash: String) -> Bool {
        var status = stat()
        guard lstat(url.path, &status) == 0, status.st_mode & S_IFMT == S_IFREG, status.st_nlink == 1,
              status.st_size > 0, status.st_size < 64 * 1024 * 1024,
              let data = try? Data(contentsOf: url), data.count == status.st_size else { return false }
        return digest(data) == hash
    }

    func validPackage(_ op: SetupOperation, at url: URL) -> Bool {
        guard let hash = packages[op], url.lastPathComponent == op.rawValue + ".pkg" else { return false }
        return Self.regular(url, matches: hash)
    }

    func state(in root: URL, receipt: String?, legacyReceipt: String?, seal: String, owner: uid_t = 0) -> State {
        func path(_ relative: String) -> URL { root.appendingPathComponent(relative) }
        func vacant(_ relative: String) -> Bool {
            var st = stat()
            return lstat(path(relative).path, &st) != 0 && errno == ENOENT
        }
        for base in ["Applications", "Library", "Library/LaunchAgents", "Library/LaunchDaemons", "Library/PrivilegedHelperTools"] {
            var st = stat()
            if lstat(path(base).path, &st) == 0 {
                guard st.st_mode & S_IFMT == S_IFDIR else { return .conflict }
            } else if errno != ENOENT { return .conflict }
        }
        guard Self.legacy.allSatisfy(vacant), receipt == nil || legacyReceipt == nil else { return .conflict }
        func paired(to hash: String) -> Bool {
            var stamp = stat()
            guard hash.utf8.count == 40 && hash.utf8.allSatisfy({ (48...57).contains($0) || (97...102).contains($0) }),
                  lstat(path(Self.pairing).path, &stamp) == 0, stamp.st_uid == owner,
                  stamp.st_mode & 0o6133 == 0, stamp.st_size == 40,
                  Self.regular(path(Self.pairing), matches: Self.digest(Data(hash.utf8))) else { return false }
            return true
        }
        // Only walk known paths. Never follow an unexpected entry or let
        // PackageKit replace an app containing extra documents or binaries.
        func exact(_ relative: String, _ expected: [String: String]) -> Bool {
            let url = path(relative)
            var st = stat()
            guard lstat(url.path, &st) == 0, st.st_uid == owner, st.st_mode & 0o6022 == 0 else { return false }
            if let hash = expected[relative] {
                let executable = relative == Self.broker || relative.contains("/MacOS/") || relative.contains("/Helpers/")
                return (st.st_mode & 0o111 != 0) == executable && Self.regular(url, matches: hash)
            }
            guard st.st_mode & S_IFMT == S_IFDIR,
                  let entries = try? FileManager.default.contentsOfDirectory(atPath: url.path) else { return false }
            let prefix = relative + "/"
            let wanted = Set(expected.keys.filter { $0.hasPrefix(prefix) }.compactMap {
                $0.dropFirst(prefix.count).split(separator: "/").first.map(String.init)
            })
            return !wanted.isEmpty && Set(entries) == wanted && entries.allSatisfy { exact(prefix + $0, expected) }
        }
        func matches(_ expected: [String: String]) -> Bool {
            guard exact(Self.daemon, expected) else { return false }
            if expected[Self.broker] != nil {
                return vacant(Self.helper) && exact(Self.broker, expected)
            }
            return vacant(Self.broker) && exact(Self.helper, expected)
        }
        if receipt == nil && legacyReceipt == nil {
            guard vacant(Self.pairing), vacant(Self.daemon) else { return .conflict }
            if vacant(Self.helper) && vacant(Self.broker) { return .fresh }
            // Cleanup is a separate, explicit removal. No missing stamp,
            // receipt or plist is ever treated as approval to upgrade.
            guard packages[.clean] != nil else { return .conflict }
            let allowed = [files] + (previousSeal == nil ? [] : [old]) + orphans
            if vacant(Self.helper) && allowed.contains(where: { $0[Self.broker] != nil && exact(Self.broker, $0) }) {
                return .orphan
            }
            if vacant(Self.broker) && allowed.contains(where: { $0[Self.broker] == nil && exact(Self.helper, $0) }) {
                return .orphan
            }
            return .conflict
        }
        if receipt == version {
            return paired(to: seal) && matches(files) ? .current : .conflict
        }
        guard let previous, packages[.update] != nil else { return .conflict }
        if let previousSeal {
            guard receipt == previous, paired(to: previousSeal) else { return .conflict }
        } else {
            guard legacyReceipt == previous, vacant(Self.pairing) else { return .conflict }
        }
        return matches(old) ? .previous : .conflict
    }
}
