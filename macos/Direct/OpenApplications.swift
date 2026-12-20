// SPDX-License-Identifier: MIT
import AppKit
import Darwin

/// A mount path can be reused by a new drive. Require the worker's NFS
/// filesystem ID or the matching native device and registry identities.
struct EjectMount: Sendable {
    let volume: TrayVolume
    let endpoint: UInt64

    init(_ volume: TrayVolume, endpoint: UInt64 = 0) {
        self.volume = volume
        self.endpoint = endpoint
    }

    func current() -> Bool {
        guard volume.connection != 0, volume.media != 0, Catalog.validMount(volume.mount),
              (try? Catalog.registryID(volume.child.whole)) == volume.connection,
              (try? Catalog.registryID(volume.child.device)) == volume.media else { return false }
        if volume.mountedBy == "nfs" {
            return endpoint != 0 && EntryAccess.live(volume.mount, endpoint)
        }
        guard endpoint == 0, let kind = volume.mountedBy else { return false }
        return (try? Catalog.activeMount(device: volume.child.device, path: volume.mount))?.kind == kind
    }
}

enum OpenApplications {
    struct ProcessInfo: Equatable {
        let name: String
        let second: UInt64
        let microsecond: UInt64
    }

    // Only ask about the selected mount for this user. Never enumerate its
    // directory, invoke a privileged tool, or collect open file names.
    static func holders(_ path: String, flags: UInt32) -> [pid_t] {
        guard getuid() != 0, !path.isEmpty else { return [] }
        var ids = [pid_t](repeating: 0, count: 1024)
        let size = ids.withUnsafeMutableBytes { bytes in
            proc_listpidspath(UInt32(PROC_UID_ONLY), getuid(), path, flags,
                              bytes.baseAddress, Int32(bytes.count))
        }
        guard size > 0, size % Int32(MemoryLayout<pid_t>.stride) == 0 else { return [] }
        return ids.prefix(Int(size) / MemoryLayout<pid_t>.stride).filter { $0 > 1 && $0 != getpid() }
    }

    static func process(_ pid: pid_t) -> ProcessInfo? {
        guard pid > 1, pid != getpid() else { return nil }
        var info = proc_bsdinfo()
        let length = Int32(MemoryLayout.size(ofValue: info))
        guard proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, length) == length,
              info.pbi_uid == getuid() else { return nil }
        var bytes = [UInt8](repeating: 0, count: 256)
        let count = proc_name(pid, &bytes, UInt32(bytes.count))
        guard count > 0 else { return nil }
        let executable = String(decoding: bytes.prefix(Int(count)), as: UTF8.self)
        let name = NSRunningApplication(processIdentifier: pid)?.localizedName ?? executable
        return ProcessInfo(name: name, second: info.pbi_start_tvsec, microsecond: info.pbi_start_tvusec)
    }

    static func find(_ mount: EjectMount) -> [String] {
        guard mount.current() else { return [] }
        let flags = UInt32(PROC_LISTPIDSPATH_PATH_IS_VOLUME | PROC_LISTPIDSPATH_EXCLUDE_EVTONLY)
        let pids = Set(holders(mount.volume.mount, flags: flags))
        let first = pids.prefix(64).compactMap { pid in process(pid).map { (pid, $0) } }
        guard !first.isEmpty else { return [] }
        // Verify PID start times as well as the mount. Neither a recycled
        // process ID nor a reused mount path should name an unrelated app.
        let remaining = Set(holders(mount.volume.mount, flags: flags))
        let stable = first.filter { remaining.contains($0.0) && process($0.0) == $0.1 }
        guard mount.current() else { return [] }
        return Set(stable.map { $0.1.name }).sorted { $0.localizedStandardCompare($1) == .orderedAscending }
    }
}
