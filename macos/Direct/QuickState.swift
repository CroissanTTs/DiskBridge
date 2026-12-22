// SPDX-License-Identifier: MIT
import Foundation

/// Project only actions admitted by the tray. A row built for a previous
/// attachment must never operate on another disk with the same volume name.
struct QuickState: Equatable {
    struct Entry: Equatable {
        var name, subtitle, status: String
        var tip: String?
        let report: EjectReport?
        var open: MenuAction?
        var eject: MenuAction?
        var multiple, readable, writable: Bool
    }
    let entries: [Entry]
    let automatic, checking, failed: Bool
    let language: AppLanguage
    let message: String
    private let actions: [MenuAction]

    static func allowed(_ action: MenuAction, failed: Bool) -> Bool {
        switch action {
        case .open, .eject, .rename: return !failed
        default: return true
        }
    }

    static func display(_ volumes: [TrayVolume], failed: Bool) -> [TrayVolume] {
        guard failed else { return volumes }
        // Do not turn an old mount into a green "writable" badge during a
        // failed rescan. Keep recovery/verification warnings on unmounted rows.
        return volumes.map { item in
            guard item.mounted else { return item }
            var stale = item
            stale.directMode = .stale
            stale.blocked = true
            return stale
        }
    }

    static func details(_ volume: TrayVolume, reports: [UInt64: EjectReport]) -> (Phrase?, EjectReport?) {
        guard let report = reports[volume.connection], report.target == Attachment(volume) else {
            return (volume.tipText, nil)
        }
        let tip = volume.tipText
        let redundant = tip == .filesBusy || tip == report.reason.instruction
        return (redundant ? nil : tip, report)
    }

    init(volumes: [TrayVolume], actions: [MenuAction], enabled: Bool, checking: Bool,
         failed: Bool, message: String, language: AppLanguage = .simplified,
         reports: [UInt64: EjectReport] = [:]) {
        self.language = language
        let actions = actions.filter { Self.allowed($0, failed: failed) }
        self.actions = actions
        automatic = enabled
        self.checking = checking
        self.failed = failed
        if failed && !volumes.isEmpty {
            self.message = [language(.rescan), message].filter { !$0.isEmpty }.joined(separator: "\n")
        } else { self.message = message }
        let volumes = Self.display(volumes, failed: failed)
        let disks = Dictionary(grouping: volumes, by: \.child.whole)
        entries = volumes.map { v in
            let all = disks[v.child.whole] ?? [v]
            let open = MenuAction.open(v)
            var eject: MenuAction?
            if v == all.last {
                let disk = MenuAction.eject(all)
                if actions.contains(disk) { eject = disk }
            }
            // Use the existing diskutil snapshot. Never stat a remote mount
            // or query free space from the main thread while opening the UI.
            var fields = [v.format].filter { !$0.isEmpty }
            if let n = v.partitionBytes, n > 0, !v.child.apfs {
                if n >= 1_000_000_000_000 {
                    fields.append(String(format: "%.1f TB", Double(n) / 1e12))
                } else if n >= 1_000_000_000 {
                    fields.append(String(format: "%.0f GB", Double(n) / 1e9))
                } else {
                    fields.append(String(format: "%.0f MB", Double(n) / 1e6))
                }
            }
            let (tip, report) = Self.details(v, reports: reports)
            return Entry(name: v.name, subtitle: fields.joined(separator: " · "), status: language(v.modeText),
                         tip: tip.map(language.callAsFunction), report: report,
                         open: v.mounted && actions.contains(open) ? open : nil, eject: eject,
                         multiple: all.count > 1, readable: v.mounted && !failed,
                         writable: v.mounted && !v.readOnly && !v.blocked &&
                            (v.tipText == nil || v.tipText == .filesBusy))
        }
    }

    func can(_ action: MenuAction) -> Bool { actions.contains(action) }
}
