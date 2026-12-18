// SPDX-License-Identifier: MIT
import Foundation
@preconcurrency import FSKit

@main
struct Control {
    static func run(_ args:[String]) async throws -> Data {
        let coder=JSONEncoder()
        coder.outputFormatting=[.sortedKeys]
        if args==["status"]{return try await coder.encode(ModuleReport.inspect())}
        try requireValid(args.count==3 || args.count==4)
        let selection=try Selection(args[1],args[2])
        switch (args[0],args.count){
        case ("volume",3):return try coder.encode(selection.read())
        case ("metrics",3):return try selection.attribute(nativeCountersName)
        case ("protect-events",4):
            let created=try selection.protectEvents(args[3])
            return try coder.encode(["created":created,"hidden":true])
        case ("allow",4),("revoke",4):
            let on=args[0]=="allow"
            if on {
                let report=try await ModuleReport.inspect()
                try requireValid(report.enabled && report.locationMatches && report.groupAvailable &&
                    !report.otherNTFS,EPERM)
            }
            return try coder.encode(selection.update(args[3],allow:on))
        default:throw posix(EINVAL)
        }
    }
    static func main() async {
        do {
            let output=try await run(Array(CommandLine.arguments.dropFirst()))
            FileHandle.standardOutput.write(output + Data([10]))
        }catch{
            let problem=error as NSError
            FileHandle.standardError.write(Data("DiskBridgeControl failed (\(problem.domain) \(problem.code))\n".utf8))
            exit(1)
        }
    }
}
