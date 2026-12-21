// SPDX-License-Identifier: MIT
// Inspect a mounted app, a user-owned Finder copy and service-only payloads.
// This executable has no UI, administrator prompt or device access.
import Foundation

@main struct DistributionCases {
    static func main() throws {
        let args = CommandLine.arguments
        precondition(args.count == 7)
        let fm = FileManager.default
        func url(_ index: Int) -> URL { URL(fileURLWithPath: args[index]) }
        let app = url(1), copy = url(2), payload = url(3), previous = url(4)
        let seal = args[6]
        let runner = SetupInstaller(plan: releasePlan, app: app, seal: seal)
        let system = try runner.inspect()
        print("READ ONLY host preflight \(system)")
        if args[5] != "any" {
            precondition(String(describing: system) == args[5], "Unexpected installed version")
        }
        precondition(!runner.atDestination && app.lastPathComponent == "Disk Bridge.app")
        precondition(!fm.fileExists(atPath: payload.appendingPathComponent("Applications").path))
        let pairing = payload.appendingPathComponent(InstallPlan.pairing)
        try Data(seal.utf8).write(to: pairing)
        precondition(releasePlan.state(in: payload, receipt: releasePlan.version, legacyReceipt: nil,
                                       seal: seal, owner: getuid()) == .current)
        if let version = releasePlan.previous {
            if let pin = releasePlan.previousSeal {
                try Data(pin.utf8).write(to: previous.appendingPathComponent(InstallPlan.pairing))
            }
            let fromDMG = releasePlan.previousSeal != nil
            precondition(releasePlan.state(in: previous, receipt: fromDMG ? version : nil, legacyReceipt: fromDMG ? nil : version,
                                           seal: seal, owner: getuid()) == .previous)
        }
        try fm.createDirectory(at: copy.deletingLastPathComponent(), withIntermediateDirectories: false)
        try fm.copyItem(at: app, to: copy)
        let dragged = SetupInstaller(plan: releasePlan, app: copy, seal: seal)
        precondition(!dragged.atDestination)
        precondition(InstallPlan.atDestination(copy, in: copy.deletingLastPathComponent().deletingLastPathComponent()))
        let state = try dragged.inspect()
        precondition(state == system)
        let resources = copy.appendingPathComponent("Contents/Resources")
        for op in releasePlan.packages.keys {
            precondition(releasePlan.validPackage(op, at: resources.appendingPathComponent(op.rawValue + ".pkg")))
        }
        let modified = resources.appendingPathComponent("Install.pkg")
        try Data("damaged package".utf8).write(to: modified)
        precondition(!releasePlan.validPackage(.install, at: modified))
        do {
            _ = try dragged.inspect()
            fatalError("Modified application passed checks")
        } catch SetupIssue.invalid {}
        print("PASS real Disk Bridge on read-only image, Finder copy, service-only package, update and tamper rejection")
    }
}
