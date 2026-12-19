// SPDX-License-Identifier: MIT
import Foundation
import Darwin

struct Attachment: Hashable, Sendable {
    let whole: UInt64
    let media: UInt64
    init(_ v: TrayVolume) { whole = v.connection; media = v.media }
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

    // Unmount and mount generate more notifications than there are devices.
    // Remember the IOKit attachment, never a disk number or a volume label.
    mutating func admit(_ devices: [TrayVolume], enabled: Bool) -> [TrayVolume] {
        guard enabled else { return [] }
        var candidates: [TrayVolume] = []
        for v in devices {
            guard v.connection != 0, v.media != 0, v.connection != v.media,
                  v.format == "NTFS", v.mountedBy == "ntfs", !v.child.apfs,
                  v.child.device.hasPrefix(v.child.whole + "s"),
                  v.child.device.wholeMatch(of: /disk[1-9][0-9]*s[1-9][0-9]*/) != nil,
                  v.readOnly, !v.blocked, v.session == nil, Catalog.validMount(v.mount),
                  attempted.insert(Attachment(v)).inserted else { continue }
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

    var warning: String? {
        phase == .denied ? "请在「隐私与安全性 → 文件与文件夹」中检查 Disk Bridge 的网络宗卷权限，再刷新设备" : nil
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
    private static func live(_ point: String, _ expected: UInt64) -> Bool {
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

struct ProgressView: Sendable {
    enum State: String, Sendable {
        case starting, checking, acquiring, recovering, ready, busy, stopped, verifying
        case detached, failed, paused, ejected, released, disconnected, interrupted
    }
    let original: TrayVolume
    private(set) var state = State.starting
    private(set) var endpoint: UInt64 = 0
    private(set) var path = ""
    private(set) var detail = ""
    private(set) var nativeBusy = false
    private(set) var verifiedGiB: UInt64 = 0
    init(_ device: TrayVolume) { original = device }

    var canOpen: Bool { state == .ready || state == .busy }
    var canEject: Bool { canOpen || state == .stopped }
    var mayUnplug: Bool { state == .ejected }
    var terminal: Bool { [.paused, .ejected, .failed, .released, .disconnected, .interrupted].contains(state) }
    // With no menu bar button, errors on an active writer need a visible
    // route. Normal read-only refusals and open documents stay quiet.
    func backgroundWarning(workerFailed: Bool = false) -> String? {
        guard !path.isEmpty else { return nil }
        if state == .stopped || state == .interrupted { return hint }
        if state == .failed || workerFailed {
            return "写入未通过核验，请保留原件和恢复日志"
        }
        return nil
    }

    var needsPrivacy: Bool {
        state == .failed && (detail.hasPrefix("1 access:") || detail.hasPrefix("13 access:"))
    }
    var status: String {
        switch state {
        case .starting, .checking: "正在检查 NTFS"
        case .acquiring: "正在挂载"
        case .recovering: "正在恢复上次写入"
        case .ready, .busy: "可读写"
        case .stopped: "写入已停止"
        case .verifying: verifiedGiB == 0 ? "正在核验，请勿拔盘" : "核验已读 \(verifiedGiB) GiB，请勿拔盘"
        case .interrupted: "挂载意外中断，已切回只读"
        case .paused: "只读"
        case .ejected: "已安全推出"
        case .released: "已卸载"
        case .detached, .disconnected: "已卸载，未推出整盘"
        case .failed: "未启用写入"
        }
    }
    var hint: String? {
        switch state {
        case .interrupted: return "连接曾中断，保存可能不完整。请检查文件后再刷新"
        case .busy: return "文件正被占用，关闭后可重试"
        case .stopped: return "保存可能失败，请保留本机恢复日志"
        case .disconnected, .detached: return "请检查同一硬盘上的其他分区"
        case .failed:
            if needsPrivacy { return "请在完全磁盘访问权限中开启 DiskBridge Access" }
            if detail.contains("access service") { return "请检查 Disk Bridge 后台服务是否已获准运行" }
            if detail.contains("journal space") { return "本机恢复日志需至少 5 GiB 可用空间" }
            if detail.contains("hibernation") { return "发现 Windows 休眠文件，保持只读" }
            if detail.contains("system volume") { return "Windows 系统卷保持只读" }
            if detail.contains("busy") { return "请关闭占用文件的应用并刷新" }
            if detail.contains("driver") { return "卷已由其他驱动接管" }
            if detail.contains("preflight") { return "NTFS 未通过写入检查，保持只读" }
            return "请保留本机日志并核对硬盘状态"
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
        case .verifying: guard canEject else { return false }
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
