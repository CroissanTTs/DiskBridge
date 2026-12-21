// SPDX-License-Identifier: MIT
import Foundation

@main struct SetupPlanTests {
    static func main() throws {
        let base = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        let fm = FileManager.default
        try fm.createDirectory(at: base, withIntermediateDirectories: false)
        defer { try? fm.removeItem(at: base) }
        let menu = base.appendingPathComponent(InstallPlan.menu)
        let helper = InstallPlan.helper + "/Contents/MacOS/DiskBridgeAccess"
        let worker = InstallPlan.helper + "/Contents/Helpers/DiskBridgeVolume"
        let first = Data("old".utf8), next = Data("current".utf8)
        let stamp = base.appendingPathComponent(InstallPlan.pairing)
        let seal = String(repeating: "1", count: 40)
        func hashes(_ paths: [String], _ data: Data) -> [String: String] {
            Dictionary(uniqueKeysWithValues: paths.map { ($0, InstallPlan.digest(data)) })
        }
        let plan = InstallPlan(version: "0.4.0.55", files: hashes([worker, helper, InstallPlan.daemon], next),
                               previous: "0.4.0.52", previousSeal: nil, old: hashes([helper, InstallPlan.daemon], first),
                               packages: [.install: InstallPlan.digest(next), .update: InstallPlan.digest(first)])
        func state(_ receipt: String? = nil, legacy: String? = nil) -> InstallPlan.State {
            plan.state(in: base, receipt: receipt, legacyReceipt: legacy, seal: seal, owner: getuid())
        }
        func populate(_ data: Data) throws {
            for path in data == next ? [helper, worker, InstallPlan.daemon] : [helper, InstallPlan.daemon] {
                let target = base.appendingPathComponent(path)
                try fm.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
                try data.write(to: target)
                try fm.setAttributes([.posixPermissions: path == InstallPlan.daemon ? 0o644 : 0o755], ofItemAtPath: target.path)
            }
        }
        precondition(state() == .fresh && state(plan.version) == .conflict)
        // A genuine, user-owned Finder copy is allowed to exist before the service.
        try fm.createDirectory(at: menu, withIntermediateDirectories: true)
        precondition(state() == .fresh)
        precondition(InstallPlan.atDestination(menu, in: base))
        let alias = base.appendingPathComponent("Disk Bridge.app")
        try fm.createSymbolicLink(at: alias, withDestinationURL: menu)
        precondition(!InstallPlan.atDestination(alias, in: base))
        let location = base.appendingPathComponent("Library")
        try fm.createSymbolicLink(atPath: location.path, withDestinationPath: "missing")
        precondition(state() == .conflict)
        try fm.removeItem(at: location)
        try populate(first)
        precondition(state() == .conflict && state(legacy: "0.4.0.51") == .conflict)
        precondition(state(legacy: "0.4.0.52") == .previous && state("0.4.0.52") == .conflict)
        precondition(state(plan.version, legacy: "0.4.0.52") == .conflict)
        try populate(next)
        precondition(state(plan.version) == .conflict && state(legacy: "0.4.0.52") == .conflict)
        try Data(seal.utf8).write(to: stamp)
        precondition(state(plan.version) == .current && state() == .conflict)
        let migration = InstallPlan(version: plan.version, files: plan.files, previous: "0.4.0.54",
                                    previousSeal: seal, old: plan.files, packages: plan.packages)
        func predecessor() -> InstallPlan.State {
            migration.state(in: base, receipt: "0.4.0.54", legacyReceipt: nil,
                            seal: String(repeating: "b", count: 40), owner: getuid())
        }
        precondition(predecessor() == .previous)
        try fm.removeItem(at: menu)
        precondition(state(plan.version) == .current, "The matching image can still remove its own service after trashing the app")
        try Data(String(repeating: "b", count: 40).utf8).write(to: stamp)
        precondition(state(plan.version) == .conflict && predecessor() == .conflict)
        try Data(seal.utf8).write(to: stamp)
        try fm.setAttributes([.posixPermissions: 0o666], ofItemAtPath: stamp.path)
        precondition(state(plan.version) == .conflict)
        try fm.setAttributes([.posixPermissions: 0o644], ofItemAtPath: stamp.path)
        let file = base.appendingPathComponent(worker)
        let extra = file.deletingLastPathComponent().appendingPathComponent("unexpected")
        try next.write(to: extra)
        precondition(state(plan.version) == .conflict)
        try fm.removeItem(at: extra)
        try fm.setAttributes([.posixPermissions: 0o777], ofItemAtPath: file.path)
        precondition(state(plan.version) == .conflict)
        try fm.removeItem(at: file)
        try fm.createSymbolicLink(at: file, withDestinationURL: base.appendingPathComponent(helper))
        precondition(state(plan.version) == .conflict)
        let payload = base.appendingPathComponent("Install.pkg")
        try next.write(to: payload)
        precondition(plan.validPackage(.install, at: payload))
        precondition(!plan.validPackage(.update, at: payload) && !plan.validPackage(.remove, at: payload))
        try first.write(to: payload)
        precondition(!plan.validPackage(.install, at: payload))
        try fm.removeItem(at: payload)
        try fm.createSymbolicLink(at: payload, withDestinationURL: base.appendingPathComponent(helper))
        precondition(!plan.validPackage(.install, at: payload))
        precondition(InstallPlan.State.previous.allows(.update) && !InstallPlan.State.previous.allows(.remove))
        precondition(InstallPlan.State.current.allows(.remove) && !InstallPlan.State.current.allows(.install))
        precondition(InstallPlan.State.fresh.allows(.install) && !InstallPlan.State.fresh.allows(.update))
        precondition(SetupOperation.allCases.allSatisfy { !InstallPlan.State.conflict.allows($0) })
        print("PASS Finder user copy, destination, fresh, upgrade, removal without app, mixed receipts, ownership, modes and substitution")
    }
}
