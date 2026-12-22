// SPDX-License-Identifier: MIT
import Foundation
import Darwin

struct Attachment: Hashable, Sendable {
    let whole: UInt64
    let media: UInt64
    init(_ v: TrayVolume) { whole = v.connection; media = v.media }
}

/// A successful eject only describes the old mount. On unlock the system
/// can restore a read-only mount with the original attachment identifiers.
/// A missing inventory or an ambiguous name invalidates the success notice.
struct DriveNotice {
    private(set) var text: Phrase?
    private let ejected: [TrayVolume]
    init(_ text: Phrase? = nil, ejected: [TrayVolume] = []) {
        self.text = text
        self.ejected = ejected
    }
    mutating func reconcile(_ snapshot: [TrayVolume]?) {
        guard !ejected.isEmpty else { return }
        guard let snapshot else { self = Self(); return }
        for current in snapshot where current.mounted {
            if ejected.contains(where: { old in
                (old.connection != 0 && old.connection == current.connection) ||
                old.child.whole == current.child.whole ||
                old.name.caseInsensitiveCompare(current.name) == .orderedSame
            }) {
                self = Self()
                return
            }
        }
    }
}

/// In-memory only. Ask once per physical connection, not per partition,
/// notification, rescan or mount point. This never spends a mount attempt.
struct SetupDrives {
    private var current = Set<UInt64>()
    private var seen = Set<UInt64>()
    var available: Bool { !current.isEmpty }
    var shouldOffer: Bool { !current.isSubset(of: seen) }
    mutating func observe(_ drives: [TrayVolume]) {
        current = Set(drives.lazy.filter(Connections.eligible).map(\.connection))
    }
    mutating func invalidate() { current.removeAll(keepingCapacity: true) }
    mutating func acknowledge() {
        if seen.count > 512 { seen.formIntersection(current) }
        seen.formUnion(current)
    }
}

struct Connections {
    private var attempted = Set<Attachment>()
    private var retried = Set<Attachment>()
    mutating func retry() { attempted.removeAll(); retried.removeAll() }
    mutating func retry(_ keys: Set<Attachment>) { attempted.subtract(keys); retried.subtract(keys) }
    mutating func retryNativeBusy(_ view: ProgressView) -> Bool {
        let id = Attachment(view.original)
        guard view.nativeBusy, attempted.contains(id), retried.insert(id).inserted else { return false }
        attempted.remove(id)
        return true
    }
    mutating func retainRecent(_ live: Set<Attachment>) {
        if attempted.count > 512 { attempted.formIntersection(live); retried.formIntersection(live) }
    }

    // The BSD number may be recycled before an old worker drains its pipe.
    // Delay that candidate until the completion refresh, without spending
    // the new attachment's one automatic attempt. Siblings can proceed.
    static func waiting(_ devices: [TrayVolume], serving: [TrayVolume]) -> [TrayVolume] {
        let attached = Set(serving.map(Attachment.init))
        let busy = Set(serving.map { $0.child.device })
        return devices.filter { !attached.contains(Attachment($0)) && !busy.contains($0.child.device) }
    }

    static func eligible(_ v: TrayVolume) -> Bool {
        v.connection != 0 && v.media != 0 && v.connection != v.media &&
        v.format == "NTFS" && v.mountedBy == "ntfs" && !v.child.apfs &&
        v.child.device.hasPrefix(v.child.whole + "s") &&
        v.child.device.wholeMatch(of: /disk[1-9][0-9]*s[1-9][0-9]*/) != nil &&
        v.readOnly && !v.blocked && v.session == nil && Catalog.validMount(v.mount)
    }

    // Unmount and mount generate more notifications than there are devices.
    // Remember the IOKit attachment, never a disk number or a volume label.
    mutating func admit(_ devices: [TrayVolume], enabled: Bool) -> [TrayVolume] {
        guard enabled else { return [] }
        var candidates: [TrayVolume] = []
        for v in devices {
            guard Self.eligible(v), attempted.insert(Attachment(v)).inserted else { continue }
            candidates.append(v)
        }
        return candidates
    }
}

// Ask macOS to check this application's access while the first mount is
// visible, instead of discovering a pending privacy prompt on quit. Never
// enumerate the directory or hold it open while serving files. The worker's
// live f_fsid is distinct from a disk name, media ID or NTFS serial.
struct EntryAccess {
    enum Outcome { case checked, denied, changed }
    private enum Phase { case idle, pending, checked, denied }
    private var phase = Phase.idle
    var checked: Bool { phase == .checked }

    var warning: Phrase? {
        phase == .denied ? .networkAccess : nil
    }
    mutating func begin(_ view: ProgressView) -> Bool {
        guard phase == .idle, view.canOpen, view.endpoint != 0, Catalog.validMount(view.path) else { return false }
        phase = .pending
        return true
    }
    mutating func finish(_ outcome: Outcome) {
        guard phase == .pending else { return }
        switch outcome {
        case .checked: phase = .checked
        case .denied: phase = .denied
        case .changed: phase = .idle
        }
    }
    mutating func retry() {
        if phase == .denied { phase = .idle }
    }

    struct Location {
        let stamp: UInt64
        var path, kind: String
        var owner: uid_t
        var flags: UInt32

        func matches(_ point: String, _ expected: UInt64) -> Bool {
            let protections = UInt32(MNT_NOSUID | MNT_NODEV | MNT_NOEXEC)
            return stamp != 0 && stamp == expected && kind == "nfs" &&
                Catalog.validMount(point) && path.utf8.elementsEqual(point.utf8) &&
                owner == getuid() && owner != 0 && flags & (protections | UInt32(MNT_RDONLY)) == protections
        }

        static func read(_ row: inout statfs) -> Self? {
            guard MemoryLayout<fsid_t>.size == 8,
                  let type = try? decoded(&row.f_fstypename), type == "nfs",
                  let point = try? decoded(&row.f_mntonname) else { return nil }
            let key = withUnsafeBytes(of: &row.f_fsid) { $0.loadUnaligned(as: UInt64.self) }
            return Self(stamp: key, path: point, kind: type, owner: row.f_owner, flags: row.f_flags)
        }
    }
    static func result(_ code: Int32) -> Outcome {
        code == EPERM || code == EACCES ? .denied : .changed
    }
    static func live(_ point: String, _ expected: UInt64) -> Bool {
        var base: UnsafeMutablePointer<statfs>?
        let count = getmntinfo_r_np(&base, MNT_NOWAIT)
        guard count > 0, let base else { return false }
        defer { free(base) }
        return (0..<Int(count)).contains { Location.read(&base[$0])?.matches(point, expected) == true }
    }
    static func verify(_ point: String, _ expected: UInt64) -> Outcome {
        guard live(point, expected) else { return .changed }
        let fd = Darwin.open(point, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK)
        if fd < 0 {
            let failure = result(errno)
            return live(point, expected) ? failure : .changed
        }
        defer { Darwin.close(fd) }
        var entry = statfs()
        guard fstatfs(fd, &entry) == 0, Location.read(&entry)?.matches(point, expected) == true else { return .changed }
        return .checked
    }
}

enum VolumeLabel {
    static let limit = 32
    private static let reserved = Set("<>:\"/\\|?*,".utf16)

    // Mirror the core's checkLabel. Validate UTF-16 units, including both
    // halves of an emoji, without trimming or normalizing the stored name.
    static func valid(_ value: String) -> Bool {
        let units = value.utf16
        guard units.count <= limit, let first = units.first, let last = units.last,
              first != 45, first != 46, first != 32, last != 46, last != 32 else { return false }
        return units.allSatisfy {
            switch $0 {
            case 0...31, 0x7f...0xa0, 0xad, 0x61c, 0x1680, 0x180e, 0x2000...0x200f,
                 0x2028...0x202f, 0x205f...0x206f, 0x3000, 0xfeff: false
            default: !reserved.contains($0)
            }
        }
    }
    static func command(from old: String, to new: String) -> Data? {
        guard old != new, old.isEmpty || valid(old), valid(new) else { return nil }
        // Single write below PIPE_BUF. The receiver refuses incomplete
        // frames instead of interpreting label bytes as control commands.
        var data = Data([110, UInt8(old.utf8.count), UInt8(new.utf8.count)])
        data.append(contentsOf: old.utf8)
        data.append(contentsOf: new.utf8)
        data.append(Data(count: 3 + 6 * limit - data.count))
        return data
    }
    static func matches(_ name: String, mount: String) -> Bool {
        guard valid(name), Catalog.validMount(mount) else { return false }
        let leaf = mount.dropFirst(9)
        if leaf == name { return true }
        guard let space = leaf.lastIndex(of: " "), leaf[..<space] == name else { return false }
        let suffix = leaf[leaf.index(after: space)...]
        return suffix.wholeMatch(of: /[1-9][0-9]*/) != nil
    }
}

struct ProgressView: Sendable {
    enum State: String, Sendable {
        case starting, checking, acquiring, recovering, ready, busy, stopped, verifying
        case detached, failed, paused, ejected, released, disconnected, interrupted
        case renaming, renamed, renameOffline
    }
    let original: TrayVolume
    private(set) var state = State.starting
    private(set) var endpoint: UInt64 = 0
    private(set) var label: String?
    private(set) var restoredPath: String?
    private(set) var path = ""
    private(set) var detail = ""
    private(set) var refusal: EjectReason = .unknown
    private(set) var nativeBusy = false
    private(set) var verifiedGiB: UInt64 = 0
    init(_ device: TrayVolume) { original = device }

    var canOpen: Bool { state == .ready || state == .busy }
    var canRename: Bool { canOpen && label != nil && endpoint != 0 && Connections.eligible(original) }
    var canEject: Bool { canOpen || state == .stopped }
    var mayUnplug: Bool { state == .ejected }
    var terminal: Bool {
        [.paused, .ejected, .failed, .released, .disconnected, .interrupted, .renamed, .renameOffline].contains(state)
    }
    // With no menu bar button, errors on an active writer need a visible
    // route. Normal read-only refusals and open documents stay quiet.
    func backgroundWarning(workerFailed: Bool = false) -> Phrase? {
        guard !path.isEmpty else { return nil }
        if state == .stopped || state == .interrupted { return hint }
        if state == .failed || workerFailed {
            return .writeUnverified
        }
        return nil
    }

    var needsPrivacy: Bool {
        state == .failed && (detail.hasPrefix("1 access:") || detail.hasPrefix("13 access:"))
    }
    var status: Phrase {
        switch state {
        case .starting, .checking: .checkNTFS
        case .acquiring: .mounting
        case .recovering: .recovering
        case .ready, .busy: .readWrite
        case .stopped: .writesStopped
        case .verifying: verifiedGiB == 0 ? .verifying : .verified(verifiedGiB)
        case .renaming: .renaming
        case .renamed: .labelSaved
        case .renameOffline: .labelOffline
        case .interrupted: .interrupted
        case .paused: .readOnly
        case .ejected: .ejected
        case .released: .released
        case .detached, .disconnected: .otherPartitions
        case .failed: .noWrite
        }
    }
    var hint: Phrase? {
        switch state {
        case .interrupted: return .lostConnection
        case .busy: return refusal == .inUse ? .filesBusy : refusal.instruction
        case .stopped: return .saveFailed
        case .disconnected, .detached: return .checkOther
        case .failed:
            if needsPrivacy { return .allowAccess }
            if detail.contains("access service") { return .checkService }
            if detail.contains("journal space") { return .needSpace }
            if detail.contains("hibernation") { return .windowsSleeping }
            if detail.contains("system volume") { return .windowsSystem }
            if detail.contains("busy") { return .closeApps }
            if detail.contains("driver") { return .otherOwner }
            if detail.contains("preflight") { return .ntfsRefused }
            return .checkDisk
        default: return nil
        }
    }
    var volume: TrayVolume {
        var v = TrayVolume(child: original.child, connection: original.connection,
            media: original.media, name: original.name, mount: canOpen ? path : "", format: "NTFS",
            readOnly: !canOpen, blocked: !canOpen, session: nil, mountedBy: "nfs")
        v.partitionBytes = original.partitionBytes
        v.directMode = status
        v.directTip = hint
        return v
    }

    @discardableResult
    mutating func apply(_ line: String) -> Bool {
        guard !terminal, line.utf8.count <= 1024, !line.contains("\n"), !line.contains("\r") else { return false }
        let parts = line.split(separator: "\t", maxSplits: 1, omittingEmptySubsequences: false)
        guard parts.count == 2 else { return false }
        if parts[0] == "endpoint" {
            guard [.acquiring, .recovering].contains(state), endpoint == 0,
                  let id = UInt64(parts[1]), id != 0, String(id) == parts[1] else { return false }
            endpoint = id
            return true
        }
        if parts[0] == "label" {
            let text = String(parts[1])
            guard [.acquiring, .recovering].contains(state), endpoint != 0, label == nil,
                  text.isEmpty || VolumeLabel.valid(text) else { return false }
            label = text
            return true
        }
        if parts[0] == "verifiedGiB" {
            guard state == .verifying, let size = UInt64(parts[1]), size > verifiedGiB,
                  String(size) == parts[1] else { return false }
            verifiedGiB = size
            return true
        }
        guard let next = State(rawValue: String(parts[0])) else { return false }
        let value = String(parts[1])
        switch next {
        case .starting: return false
        case .checking: guard state == .starting else { return false }
        case .acquiring: guard state == .checking else { return false }
        case .recovering: guard state == .acquiring else { return false }
        case .ready:
            guard [.acquiring, .recovering].contains(state), Catalog.validMount(value) else { return false }
            path = value
        case .stopped: guard canOpen else { return false }
        case .busy:
            if state == .stopped { return true }
            guard canOpen else { return false }
            switch value {
            case "in-use": refusal = .inUse
            case "changed": refusal = .changed
            case "denied": refusal = .denied
            default: refusal = .unknown
            }
        case .verifying: guard canEject else { return false }
        case .renaming: guard state == .verifying, label != nil, value.isEmpty else { return false }
        case .renamed:
            guard state == .renaming, Catalog.validMount(value) else { return false }
            restoredPath = value
        case .renameOffline: guard state == .renaming, value.isEmpty else { return false }
        case .ejected, .paused, .released, .disconnected, .interrupted: guard state == .verifying else { return false }
        case .detached: guard !canOpen else { return false }
        case .failed:
            // Claim.acquire emits this specific refusal only before a disk
            // descriptor can be handed to the writer. Never retry later I/O.
            nativeBusy = state == .acquiring && value.hasPrefix("\(EBUSY) busy:")
            detail = value
        }
        state = next
        return true
    }
}
