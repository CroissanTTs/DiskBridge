// SPDX-License-Identifier: MIT
import Foundation

enum EjectReason: Equatable, Sendable {
    case inUse, changed, denied, otherPartitions, verification, interrupted, unknown

    static func classify(_ error: Error) -> Self {
        let e = error as NSError
        guard e.domain == NSPOSIXErrorDomain else { return .unknown }
        switch Int32(exactly: e.code) {
        case ESTALE, ENODEV, ENOENT: return .changed
        case EACCES, EPERM: return .denied
        case EBUSY: return .inUse
        default: return .unknown
        }
    }

    var canInspect: Bool { self == .inUse || self == .unknown }

    var instruction: Phrase {
        switch self {
        case .inUse: .ejectUnknownApp
        case .changed: .ejectChanged
        case .denied: .ejectDenied
        case .otherPartitions: .verifiedOther
        case .verification: .writeUnverified
        case .interrupted: .lostConnection
        case .unknown: .ejectUnknown
        }
    }
}

/// Session-only snapshot. The displayed time belongs to the failed action,
/// not the later completion of a lookup or a system permission dialog.
struct EjectReport: Equatable, Sendable {
    let id: UUID
    let target: Attachment
    let name: String
    let time: Date
    let reason: EjectReason
    let apps: [String]

    init(_ volume: TrayVolume, reason: EjectReason, at time: Date = Date(),
         apps: [String] = [], id: UUID = UUID()) {
        self.id = id
        target = Attachment(volume)
        name = Self.safeName(volume.name) ?? "Disk Bridge"
        self.time = time
        self.reason = reason
        var seen = Set<String>()
        self.apps = reason.canInspect ? apps.compactMap(Self.safeName).filter { seen.insert($0).inserted } : []
    }

    private static func safeName(_ raw: String) -> String? {
        guard !raw.contains("/"), !raw.contains("\\") else { return nil }
        let clean = Catalog.cleanLabel(raw)
        guard !clean.isEmpty else { return nil }
        return clean.count > 36 ? String(clean.prefix(35)) + "…" : clean
    }

    var clock: String {
        let parts = Calendar.current.dateComponents([.hour, .minute, .second], from: time)
        return String(format: "%02d:%02d:%02d", parts.hour ?? 0, parts.minute ?? 0, parts.second ?? 0)
    }

    private func appList(in language: AppLanguage) -> String {
        let names = apps.prefix(2).joined(separator: language.resolved == .english ? ", " : "、")
        return apps.count > 2 ? "\(names) +\(apps.count - 2)" : names
    }

    func message(in language: AppLanguage) -> String {
        if !apps.isEmpty {
            return language(.ejectApps) + " · " + appList(in: language)
        }
        return language(reason.instruction)
    }

    func summary(in language: AppLanguage) -> String {
        "\(clock) · \(name) · \(language(.notEjected)) · \(message(in: language))"
    }

    func banner(in language: AppLanguage) -> (title: String, body: String) {
        let title = "\(name) · \(language(.notEjected))"
        guard !apps.isEmpty else { return (title, message(in: language)) }
        return (title, language(.ejectInUse(appList(in: language))))
    }
}
