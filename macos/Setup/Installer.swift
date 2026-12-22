// SPDX-License-Identifier: MIT
import Foundation
import Security

enum SetupIssue: Error, Sendable {
    case inUse, conflict, invalid, cancelled, failed, incomplete
}

private enum SystemCommand {
    static func run(_ executable: String, _ args: [String]) throws -> (Int32, Data) {
        let p = Process(), pipe = Pipe()
        p.executableURL = URL(fileURLWithPath: executable)
        p.arguments = args
        p.standardInput = FileHandle.nullDevice
        p.standardOutput = pipe
        p.standardError = FileHandle.nullDevice
        try p.run()
        let data = pipe.fileHandleForReading.readDataToEndOfFile()
        p.waitUntilExit()
        guard p.terminationReason == .exit else { throw SetupIssue.failed }
        return (p.terminationStatus, data)
    }
}

/// Approve this running build, not whichever file may be at the same path
/// when the user returns from the administrator dialog.
enum MenuIdentity {
    static func running() throws -> String {
        var code: SecCode?
        var disk: SecStaticCode?
        var info: CFDictionary?
        guard SecCodeCopySelf([], &code) == errSecSuccess, let code,
              SecCodeCheckValidity(code, [], nil) == errSecSuccess,
              SecCodeCopyStaticCode(code, [], &disk) == errSecSuccess, let disk,
              SecCodeCopySigningInformation(disk, SecCSFlags(rawValue: kSecCSSigningInformation), &info) == errSecSuccess,
              let fields = info as? [String: Any],
              fields[kSecCodeInfoIdentifier as String] as? String == "app.diskbridge.direct",
              let hash = fields[kSecCodeInfoUnique as String] as? Data, hash.count == 20 else { throw SetupIssue.invalid }
        let seal = hash.map { String(format: "%02x", $0) }.joined()
        var requirement: SecRequirement?
        let rule = "identifier \"app.diskbridge.direct\" and cdhash H\"\(seal)\""
        guard SecRequirementCreateWithString(rule as CFString, [], &requirement) == errSecSuccess, let requirement,
              SecCodeCheckValidity(code, [], requirement) == errSecSuccess else { throw SetupIssue.invalid }
        return seal
    }

    static func validate(_ url: URL, seal: String) throws {
        guard seal.range(of: "^[0-9a-f]{40}$", options: .regularExpression) != nil else { throw SetupIssue.invalid }
        let rule = "identifier \"app.diskbridge.direct\" and cdhash H\"\(seal)\""
        let (code, _) = try SystemCommand.run("/usr/bin/codesign",
            ["--verify", "--deep", "--strict", "-R=" + rule, url.path])
        guard code == 0 else { throw SetupIssue.invalid }
    }
}

/// A single user-initiated system operation. Only the sealed broker and
/// launch configuration are installed. Never modify the Finder copy.
enum PackageAuthorization {
    static let script = #"""
    set -eu
    umask 077
    [ "$(/usr/bin/id -u)" -eq 0 ] || exit 1
    [ -f "$1" ] && [ ! -L "$1" ] || exit 1
    [ "$(/usr/bin/stat -f %z "$1")" -lt 67108864 ] || exit 1
    [ "$(/bin/echo "$3" | /usr/bin/grep -Ec '^[0-9a-f]{40}$')" = 1 ] && [ "${#3}" -eq 40 ] || exit 1
    case "$4" in Install|Update|Remove|Clean) ;; *) exit 1 ;; esac
    stage=$(/usr/bin/mktemp -d /private/var/tmp/DiskBridge.XXXXXXXX)
    file="$stage/Component.pkg"
    base=/Library/PrivilegedHelperTools
    record="$base/app.diskbridge.direct.menu.cdhash"
    cleanup() {
        if [ -f "$stage/pin" ] && [ "$stage/pin" -ef "$record" ]; then
            if [ -f "$stage/old" ]; then /bin/mv -f "$stage/old" "$record"; else /bin/rm -f "$record"; fi
        fi
        /bin/rm -f "$stage/pin" "$stage/old" "$stage/new" "$file"
        /bin/rmdir "$stage"
    }
    trap cleanup EXIT
    [ "$(/usr/bin/stat -f %u "$stage")" -eq 0 ] || exit 1
    [ "$(/usr/bin/stat -f %Lp "$stage")" = 700 ] || exit 1
    /bin/cp -P "$1" "$file"
    [ -f "$file" ] && [ ! -L "$file" ] || exit 1
    [ "$(/usr/bin/stat -f %u "$file")" -eq 0 ] || exit 1
    actual=$(/usr/bin/shasum -a 256 "$file" | /usr/bin/cut -d ' ' -f 1)
    [ -n "$actual" ] && [ "$actual" = "$2" ] || exit 1
    [ -d /Library ] && [ ! -L /Library ] && [ ! -L "$base" ] || exit 1
    if [ "$4" = Clean ]; then
        # Never manufacture an approval just to remove an orphan.
        [ ! -e "$record" ] && [ ! -L "$record" ] || exit 1
    elif [ "$4" != Remove ]; then
        app='/Applications/Disk Bridge.app'
        [ ! -L /Applications ] && [ ! -L "$app" ] && [ -d "$app" ] || exit 1
        /usr/bin/codesign --verify --strict --deep -R="identifier \"app.diskbridge.direct\" and cdhash H\"$3\"" "$app"
        if [ ! -d "$base" ]; then /bin/mkdir -m 755 "$base"; fi
        [ "$(/usr/bin/stat -f %u "$base")" -eq 0 ] && [ ! -L "$record" ] || exit 1
        [ "$(/usr/bin/find "$base" -maxdepth 0 ! -perm -002 ! -perm -020 -print)" = "$base" ] || exit 1
        printf '%s' "$3" > "$stage/pin"
        /bin/chmod 644 "$stage/pin"
        if [ "$5" = - ]; then
            [ ! -e "$record" ] || exit 1
            /bin/ln -h "$stage/pin" "$record"
        else
            [ "$4" = Update ] && [ -f "$record" ] && [ "$5" != "$3" ] || exit 1
            [ "$(/usr/bin/stat -f %u "$record")" -eq 0 ] && [ "$(/usr/bin/stat -f %l:%z:%Lp "$record")" = 1:40:644 ] || exit 1
            [ "$(/bin/cat "$record")" = "$5" ] || exit 1
            /bin/ln -h "$record" "$stage/old"
            /bin/ln -h "$stage/pin" "$stage/new"
            /bin/mv -f "$stage/new" "$record"
        fi
    else
        [ -f "$record" ] && [ ! -L "$record" ] && [ "$(/bin/cat "$record")" = "$3" ] || exit 1
    fi
    /usr/sbin/installer -pkg "$file" -target /
    if [ "$4" = Install ] || [ "$4" = Update ]; then /bin/rm "$stage/pin"; fi
    """#

    static let request = """
    on run argv
        set programText to item 1 of argv
        set payload to item 2 of argv
        set expected to item 3 of argv
        set notice to item 4 of argv
        set buildSeal to item 5 of argv
        set operation to item 6 of argv
        set previousSeal to item 7 of argv
        set cmd to "/usr/bin/env -i PATH=/usr/bin:/bin:/usr/sbin:/sbin HOME=/var/root LC_ALL=C /bin/sh -c " & quoted form of programText & " diskbridge " & quoted form of payload & " " & quoted form of expected & " " & quoted form of buildSeal & " " & quoted form of operation & " " & quoted form of previousSeal
        try
            do shell script cmd with prompt notice with administrator privileges
            return "ok"
        on error number n
            if n is -128 then return "cancel"
            return "failed"
        end try
    end run
    """

    static func install(package: URL, expected: String, prompt: String, seal: String, operation: SetupOperation,
                        previousSeal: String?) throws {
        let (code, output) = try SystemCommand.run("/usr/bin/osascript",
            ["-e", request, script, package.path, expected, prompt, seal, operation.rawValue, previousSeal ?? "-"])
        guard code == 0 else { throw SetupIssue.failed }
        switch String(decoding: output, as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines) {
        case "ok": return
        case "cancel": throw SetupIssue.cancelled
        default: throw SetupIssue.failed
        }
    }
}

struct SetupInstaller: Sendable {
    let plan: InstallPlan
    let app: URL
    let seal: String
    private static let root = URL(fileURLWithPath: "/")
    static var launchedFromApplications: Bool { InstallPlan.atDestination(Bundle.main.bundleURL) }
    var atDestination: Bool { InstallPlan.atDestination(app) }

    private func receipt(_ id: String) throws -> String? {
        let (code, output) = try SystemCommand.run("/usr/sbin/pkgutil", ["--pkg-info-plist", id])
        if code == 1 { return nil }
        guard code == 0,
              let fields = try PropertyListSerialization.propertyList(from: output, format: nil) as? [String: Any],
              fields["pkgid"] as? String == id, fields["volume"] as? String == "/",
              let version = fields["pkg-version"] as? String else { throw SetupIssue.conflict }
        return version
    }

    private func registered(legacy: Bool = false) throws -> Bool {
        let (code, data) = try SystemCommand.run("/bin/launchctl", ["print", "system/app.diskbridge.direct.access"])
        if code == 113 { return false } // No such service. Other errors are not evidence of absence.
        let executable = legacy ? InstallPlan.helper + "/Contents/MacOS/DiskBridgeAccess" : InstallPlan.broker
        let fields = String(decoding: data, as: UTF8.self).split(separator: "\n").map { $0.trimmingCharacters(in: .whitespaces) }
        guard code == 0, fields.filter({ $0.hasPrefix("program = ") }) == ["program = /" + executable],
              fields.contains("path = /" + InstallPlan.daemon) else { throw SetupIssue.conflict }
        return true
    }

    func inspect() throws -> InstallPlan.State {
        guard getuid() != 0 && getuid() == geteuid() else { throw SetupIssue.conflict }
        try MenuIdentity.validate(app, seal: seal)
        return try inspectSystem()
    }

    func inspectSystem() throws -> InstallPlan.State {
        let state = plan.state(in: Self.root, receipt: try receipt(InstallPlan.receiptID),
                               legacyReceipt: try receipt(InstallPlan.oldReceiptID), seal: seal)
        if state == .current || state == .previous || state == .orphan {
            let legacy = FileManager.default.fileExists(atPath: "/" + InstallPlan.helper)
            let helper = Self.root.appendingPathComponent(legacy ? InstallPlan.helper : InstallPlan.broker)
            let (code, _) = try SystemCommand.run("/usr/bin/codesign", ["--verify", "--deep", "--strict", helper.path])
            guard code == 0 else { throw SetupIssue.invalid }
            _ = try registered(legacy: legacy)
        }
        if state == .fresh, try registered() { return .conflict }
        return state
    }

    func operational() throws -> Bool { try registered() }

    func removalPaths(installed: Bool) throws -> RemovalPaths {
        guard installed == atDestination, getuid() != 0, getuid() == geteuid() else { throw SetupIssue.conflict }
        return try RemovalPaths(root: Self.root, home: FileManager.default.homeDirectoryForCurrentUser, installed: installed)
    }

    func requireIdle() throws {
        let (code, processes) = try SystemCommand.run("/usr/bin/pgrep", ["-x", "(Disk Bridge|DiskBridgeDirect)"])
        let ids = String(decoding: processes, as: UTF8.self).split(separator: "\n")
        guard (code == 0 || code == 1), ids.allSatisfy({ Int32($0) == getpid() }) else { throw SetupIssue.inUse }
        let (active, _) = try SystemCommand.run("/usr/bin/pgrep", ["-x", "DiskBridgeVolume"])
        let worker = "^(/Applications/Disk Bridge[.]app|/Library/PrivilegedHelperTools/DiskBridge Access[.]app)/Contents/Helpers/DiskBridgeVolume( |$)"
        let (matching, _) = try SystemCommand.run("/usr/bin/pgrep", ["-f", worker])
        let (status, mounts) = try SystemCommand.run("/sbin/mount", [])
        guard active == 1, matching == 1, status == 0, !String(decoding: mounts, as: UTF8.self).contains("/svc>:/DiskBridge-")
            else { throw SetupIssue.inUse }
    }

    func perform(_ operation: SetupOperation, prompt: String, removing: InstallPlan.State? = nil) throws {
        let current = try inspect()
        let prior = removing == .previous && operation == .remove && plan.previousSeal != nil
        guard operation.removesFiles || atDestination, current.allows(operation) || prior,
              removing == nil || (operation.removesFiles && removing == current) else { throw SetupIssue.conflict }
        try requireIdle()
        let pkg = app.appendingPathComponent("Contents/Resources/" + operation.rawValue + ".pkg")
        guard let hash = plan.packages[operation], plan.validPackage(operation, at: pkg) else { throw SetupIssue.invalid }
        let pin = prior ? (plan.previousSeal ?? "") : seal
        try PackageAuthorization.install(package: pkg, expected: hash, prompt: prompt, seal: pin, operation: operation,
                                         previousSeal: operation == .update ? plan.previousSeal : nil)
        let state = try inspect()
        let running = try registered()
        if operation.removesFiles {
            guard state == .fresh && !running else { throw SetupIssue.incomplete }
        } else {
            guard atDestination, state == .current && running else { throw SetupIssue.incomplete }
        }
    }
}
