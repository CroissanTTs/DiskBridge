// SPDX-License-Identifier: MIT
// Use the same staging script with user-owned temporary files and a fake
// installer. Never run the production AppleScript or change the system.
import Foundation

@main struct AuthorizationTest {
    static func main() throws {
        precondition(getuid() != 0)
        let fm = FileManager.default
        let temp = fm.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try fm.createDirectory(at: temp, withIntermediateDirectories: false)
        defer { try? fm.removeItem(at: temp) }
        let source = temp.appendingPathComponent("O'Brien $(false) 数据.pkg")
        let data = Data("expected contents".utf8)
        try data.write(to: source)
        let digest = InstallPlan.digest(data)
        let seal = try MenuIdentity.running()
        try MenuIdentity.validate(URL(fileURLWithPath: CommandLine.arguments[0]), seal: seal)
        let other = String(repeating: "a", count: 40)
        do {
            try MenuIdentity.validate(URL(fileURLWithPath: CommandLine.arguments[0]), seal: other)
            fatalError("Unrelated menu accepted")
        } catch SetupIssue.invalid {}
        let base = temp.appendingPathComponent("PrivilegedHelperTools")
        let record = base.appendingPathComponent("app.diskbridge.direct.menu.cdhash")
        let copy = temp.appendingPathComponent("Disk Bridge.app")
        try fm.createDirectory(at: copy, withIntermediateDirectories: false)
        let stub = temp.appendingPathComponent("test-installer")
        let script = """
        #!/bin/sh
        test "$1" = -pkg && test "$3" = -target && test "$4" = / || exit 1
        test "$2" != "$original" && test "$(/bin/cat "$2")" = 'expected contents' || exit 2
        if [ -n "$clean" ]; then [ ! -e "$record" ] || exit 5
        else [ "$(/bin/cat "$record")" = "$seal" ] || exit 3
        fi
        [ "$fail" = 0 ] || exit 4
        echo verified
        """
        try script.write(to: stub, atomically: false, encoding: .utf8)
        try fm.setAttributes([.posixPermissions: 0o700], ofItemAtPath: stub.path)
        let shell = PackageAuthorization.script
        precondition(!shell.contains("allowUntrusted") && !shell.contains("xattr") && !shell.contains("sudo"))
        precondition(!shell.contains("eval ") && !shell.contains("rm -r"))
        let simulated = shell.replacingOccurrences(of: "/usr/sbin/installer", with: "'\(stub.path)'")
            .replacingOccurrences(of: "/private/var/tmp/", with: temp.path + "/")
            .replacingOccurrences(of: " -eq 0 ]", with: " -eq \(getuid()) ]")
            .replacingOccurrences(of: "/Library/PrivilegedHelperTools", with: base.path)
            .replacingOccurrences(of: "/Applications/Disk Bridge.app", with: copy.path)
            .replacingOccurrences(of: "/usr/bin/codesign", with: "/usr/bin/true")
        precondition(!simulated.contains("/usr/sbin/installer") && !simulated.contains("/Library/PrivilegedHelperTools"))
        func exercise(_ hash: String, fail: Bool = false, operation: String = "Install",
                      predecessor: String = "-") throws -> Bool {
            let job = Process(), output = Pipe()
            job.executableURL = URL(fileURLWithPath: "/bin/sh")
            job.arguments = ["-c", simulated, "diskbridge", source.path, hash, seal, operation, predecessor]
            job.environment = ["original": source.path, "record": record.path, "fail": fail ? "1" : "0", "seal": seal,
                               "clean": operation == "Clean" ? "1" : ""]
            job.standardInput = FileHandle.nullDevice
            job.standardOutput = output
            job.standardError = FileHandle.nullDevice
            try job.run()
            let result = output.fileHandleForReading.readDataToEndOfFile()
            job.waitUntilExit()
            let leftovers = try fm.contentsOfDirectory(atPath: temp.path).filter { $0.hasPrefix("DiskBridge.") }
            precondition(leftovers.isEmpty)
            return job.terminationStatus == 0 && String(decoding: result, as: UTF8.self).contains("verified")
        }
        let refused = try exercise(digest, fail: true)
        precondition(!refused && !fm.fileExists(atPath: record.path))
        let invalid = try exercise(digest, operation: "invalid")
        precondition(!invalid && !fm.fileExists(atPath: record.path))
        let allowed = try exercise(digest)
        guard allowed else { print("FAIL immutable staging did not reach simulated Installer"); exit(1) }
        let proof = try String(contentsOf: record, encoding: .utf8)
        let nlink = try fm.attributesOfItem(atPath: record.path)[.referenceCount] as? Int
        precondition(proof == seal && nlink == 1)
        let occupied = try exercise(digest)
        let recorded = try String(contentsOf: record, encoding: .utf8)
        precondition(!occupied && recorded == seal)
        let ready = try exercise(digest, operation: "Remove")
        precondition(ready)
        try Data(other.utf8).write(to: record)
        let foreign = try exercise(digest, operation: "Update", predecessor: seal)
        precondition(!foreign)
        let interrupted = try exercise(digest, fail: true, operation: "Update", predecessor: other)
        let restored = try String(contentsOf: record, encoding: .utf8)
        precondition(!interrupted && restored == other)
        let upgraded = try exercise(digest, operation: "Update", predecessor: other)
        let current = try String(contentsOf: record, encoding: .utf8)
        precondition(upgraded && current == seal)
        let refuseClean = try exercise(digest, operation: "Clean")
        precondition(!refuseClean)
        try fm.removeItem(at: record)
        let clean = try exercise(digest, operation: "Clean")
        precondition(clean && !fm.fileExists(atPath: record.path))
        let missing = try exercise(digest, operation: "Remove")
        precondition(!missing)
        let wrong = try exercise(String(repeating: "0", count: 64))
        precondition(!wrong)
        try Data("different contents".utf8).write(to: source)
        let tampered = try exercise(digest)
        precondition(!tampered)
        try fm.removeItem(at: source)
        try fm.createSymbolicLink(at: source, withDestinationURL: stub)
        let linked = try exercise(InstallPlan.digest(Data(contentsOf: stub)))
        precondition(!linked)
        let apple = NSAppleScript(source: PackageAuthorization.request)!
        var errors: NSDictionary?
        guard apple.compileAndReturnError(&errors) else { print("FAIL AppleScript \(String(describing: errors))"); exit(1) }
        precondition(PackageAuthorization.request.contains("with administrator privileges"))
        // Run a non-privileged copy of the response handler. Replacing the
        // authorization call with an error must not report a successful save.
        for (number, expected) in [(-128, "cancel"), (1, "failed"), (0, "ok")] {
            let fake = PackageAuthorization.request.replacingOccurrences(
                of: "do shell script cmd with prompt notice with administrator privileges",
                with: number == 0 ? "set ignored to cmd" : "error number \(number)")
            precondition(!fake.contains("do shell script") && !fake.contains("administrator privileges"))
            let task = Process(), pipe = Pipe()
            task.executableURL = URL(fileURLWithPath: "/usr/bin/osascript")
            task.arguments = ["-e", fake, "test", source.path, digest, "Disk Bridge", seal, "Install", "-"]
            task.standardOutput = pipe
            try task.run()
            task.waitUntilExit()
            let response = pipe.fileHandleForReading.readDataToEndOfFile()
            precondition(task.terminationStatus == 0 && String(decoding: response, as: UTF8.self) == expected + "\n")
        }
        print("PASS compiled authorization request, simulated cancel/failure/success, staging, substitution and cleanup")
    }
}
