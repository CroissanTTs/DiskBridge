// SPDX-License-Identifier: MIT
import Foundation

/// Consent belongs to a scope, never to a device name or to an older,
/// narrower grant. Remember a pause without discarding verified access.
enum AccessScope {
    case whole
    #if DISKBRIDGE_DIRECT_TRIAL || DISKBRIDGE_SETUP_TESTS
    case trial
    #endif
    #if DISKBRIDGE_DIRECT_TRIAL
    static let current = Self.trial
    #else
    static let current = Self.whole
    #endif

    var key: String {
        #if DISKBRIDGE_DIRECT_TRIAL || DISKBRIDGE_SETUP_TESTS
        if self == .trial { return "trialExternalNTFS" }
        #endif
        return "automaticExternalNTFS.fullVolume.v1"
    }
    var approvedKey: String { key + ".authorized" }
    func approved(in read: (String) -> Bool) -> Bool { read(approvedKey) }

    var explanation: Phrase {
        switch self {
        #if DISKBRIDGE_DIRECT_TRIAL || DISKBRIDGE_SETUP_TESTS
        case .trial: .trialScope
        #endif
        case .whole: .allVolumes
        }
    }
}

/// Opening Settings is not evidence of access. Only the installed broker's
/// read-only check on a live external NTFS attachment can unlock Finish.
struct AccessSetup {
    enum Phase { case intro, settings, searching, waiting, checking, denied, changed, unavailable, verified, complete }
    enum Result: Sendable { case granted, denied, changed, unavailable }
    private(set) var phase: Phase
    private var generation: UInt64 = 0
    private var confirming = false
    var complete: Bool { phase == .complete }
    var wantsDrive: Bool { phase == .searching || phase == .waiting }

    init(complete: Bool = false) { phase = complete ? .complete : .intro }

    mutating func openSettings() {
        guard !complete && phase != .checking && phase != .verified else { return }
        phase = .settings
    }
    mutating func verify() {
        guard !complete && phase != .checking && phase != .verified else { return }
        phase = .searching
    }
    mutating func begin(attached: Bool) -> UInt64? {
        guard wantsDrive else { return nil }
        // A successful inventory with no eligible drive is an actionable
        // result. Keep listening for mounts without starting a permission check.
        guard attached else { phase = .waiting; return nil }
        confirming = false
        generation &+= 1
        phase = .checking
        return generation
    }
    @discardableResult
    mutating func result(_ value: Result, ticket: UInt64) -> Bool {
        guard phase == .checking && generation == ticket else { return false }
        switch value {
        case .granted: phase = confirming ? .complete : .verified
        case .denied: phase = .denied
        case .changed: phase = .changed
        case .unavailable: phase = .unavailable
        }
        return true
    }
    mutating func confirm() -> UInt64? {
        guard phase == .verified else { return nil }
        generation &+= 1
        confirming = true
        phase = .checking
        return generation
    }
    mutating func catalogUnavailable() {
        if wantsDrive { phase = .unavailable }
    }
    mutating func postpone() {
        guard !complete else { return }
        phase = .intro
    }
    mutating func revoke() {
        generation &+= 1
        phase = .denied
    }
}

// Only the system broker opens a device. The child has a fixed identity,
// accepts no user path and exits before releasing its verification result.
enum AccessCheck {
    static var worker: URL {
        #if DISKBRIDGE_DRAG && !DISKBRIDGE_SETUP_TESTS
        URL(fileURLWithPath: "/" + InstallPlan.helper + "/Contents/Helpers/DiskBridgeVolume")
        #else
        Bundle.main.bundleURL.appendingPathComponent("Contents/Helpers/DiskBridgeVolume")
        #endif
    }

    static func run(device: String, media: UInt64, connection: UInt64) -> AccessSetup.Result {
        let job = Process()
        job.executableURL = worker
        job.arguments = [device, String(media), String(connection), "--check-access"]
        job.environment = ["PATH": "/usr/bin:/bin:/usr/sbin:/sbin", "LC_ALL": "C"]
        job.standardInput = FileHandle.nullDevice
        job.standardOutput = FileHandle.nullDevice
        job.standardError = FileHandle.nullDevice
        let ended = DispatchSemaphore(value: 0)
        job.terminationHandler = { _ in ended.signal() }
        do { try job.run() } catch { return .unavailable }
        if ended.wait(timeout: .now() + 20) == .timedOut {
            if job.isRunning { job.terminate() }
            return .unavailable
        }
        guard job.terminationReason == .exit else { return .unavailable }
        switch job.terminationStatus {
        case 0: return .granted
        case 77: return .denied
        case 75: return .changed
        default: return .unavailable
        }
    }
}
