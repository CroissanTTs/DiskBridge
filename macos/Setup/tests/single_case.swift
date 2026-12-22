// SPDX-License-Identifier: MIT
// Reproduce both sides of a drag upgrade, including a partly removed service.
// Every fixture is a regular file under a disposable, unprivileged directory.
import Foundation

@main struct SingleAppCases {
    static func main() throws {
        let manager = FileManager.default
        let root = manager.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try manager.createDirectory(at: root, withIntermediateDirectories: false)
        defer { try? manager.removeItem(at: root) }
        let broker = "Library/PrivilegedHelperTools/DiskBridge Access"
        let helper = InstallPlan.helper + "/Contents/MacOS/DiskBridgeAccess"
        let worker = InstallPlan.helper + "/Contents/Helpers/DiskBridgeVolume"
        let seal = String(repeating: "2", count: 40)
        let prior = String(repeating: "1", count: 40)
        func data(_ name: String) -> Data { Data(name.utf8) }
        func files(_ paths: [String]) -> [String: String] {
            Dictionary(uniqueKeysWithValues: paths.map { ($0, InstallPlan.digest(data($0))) })
        }
        let plan = InstallPlan(version: "0.4.0.59", files: files([broker, InstallPlan.daemon]),
                               previous: "0.4.0.57", previousSeal: prior,
                               old: files([helper, worker, InstallPlan.daemon]),
                               packages: Dictionary(uniqueKeysWithValues: SetupOperation.allCases.map { ($0, "test") }))
        func url(_ name: String) -> URL { root.appendingPathComponent(name) }
        func put(_ name: String, value: String? = nil) throws {
            let file = url(name)
            try manager.createDirectory(at: file.deletingLastPathComponent(), withIntermediateDirectories: true)
            try data(value ?? name).write(to: file)
            let program = [helper, worker, broker].contains(name)
            try manager.setAttributes([.posixPermissions: program ? 0o755 : 0o644], ofItemAtPath: file.path)
        }
        func check(_ expected: String, _ receipt: String? = nil) throws {
            let state = plan.state(in: root, receipt: receipt, legacyReceipt: nil, seal: seal, owner: getuid())
            guard String(describing: state) == expected else {
                print("FAIL expected \(expected), found \(state)")
                exit(1)
            }
            let allowed = SetupOperation.allCases.filter { state.allows($0) }.map(\.rawValue)
            let valid = ["fresh": ["Install"], "previous": ["Update"], "current": ["Remove"],
                         "orphan": ["Clean"], "conflict": []]
            precondition(allowed == valid[expected], "Unexpected installer operations")
        }
        try check("fresh")
        try put(broker)
        try put(InstallPlan.daemon)
        try put(InstallPlan.pairing, value: seal)
        try check("current", plan.version)
        try check("conflict", plan.previous)
        try check("conflict")
        try put(helper)
        try check("conflict", plan.version)
        try manager.removeItem(at: url(broker))
        try put(worker)
        try put(InstallPlan.pairing, value: prior)
        try check("previous", plan.previous)
        try manager.removeItem(at: url(InstallPlan.pairing))
        try check("conflict", plan.previous)
        try manager.removeItem(at: url(InstallPlan.daemon))
        try check("orphan")
        try check("conflict", plan.version)
        try put(helper + ".foreign")
        try check("conflict")
        try manager.removeItem(at: url(helper + ".foreign"))
        try put(worker, value: "partial")
        try check("conflict")
        var known = plan
        known.orphans = [[helper: InstallPlan.digest(data(helper)), worker: InstallPlan.digest(data("partial"))]]
        func rescue() -> InstallPlan.State {
            known.state(in: root, receipt: nil, legacyReceipt: nil, seal: seal, owner: getuid())
        }
        precondition(rescue() == .orphan)
        try put(helper, value: "mixed")
        precondition(rescue() == .conflict, "Never combine files from different releases")
        try put(helper)
        try put(InstallPlan.daemon)
        precondition(rescue() == .conflict, "Partial receipt cleanup is not an orphan")
        try manager.removeItem(at: url(InstallPlan.daemon))
        try put(worker)
        try put(broker)
        try check("conflict")
        try manager.removeItem(at: url(InstallPlan.helper))
        try check("orphan")
        try manager.setAttributes([.posixPermissions: 0o777], ofItemAtPath: url(broker).path)
        try check("conflict")
        try manager.removeItem(at: url(broker))
        try manager.createSymbolicLink(atPath: url(broker).path, withDestinationPath: "missing")
        try check("conflict")
        print("PASS single-app service, strict migration, orphan cleanup and refusal of unknown contents")
    }
}
