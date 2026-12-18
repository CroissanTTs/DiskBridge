// SPDX-License-Identifier: MIT
import Foundation
import Security

let nativeStatusName = "app.diskbridge.native.session"
let nativeCountersName = "app.diskbridge.native.metrics"
let moduleID = "app.diskbridge.desktop.filesystem"
let filesystemType = "diskbridgentfs"

func posix(_ code: Int32) -> NSError {
    NSError(domain: NSPOSIXErrorDomain, code: Int(code))
}
func requireValid(_ valid: Bool, _ code: Int32 = EINVAL) throws {
    if !valid { throw posix(code) }
}

struct AccessState: Codable, Equatable, Sendable {
    let bsd: String
    let token: String
    let identity: String
    let mode: String
    let reason: String?
    let recovery: String?
    let canGrant: Bool
    let nextWrite: Bool
    let writing: Bool
}

// Only the configured app group is used. A missing group, permission error or
// unsafe path disables grants. Credentials from other drivers are not imported.
struct AccessStore {
    let directory: URL
    static func accepts(_ identity: String) -> Bool {
        identity.utf8.count == 64 && identity.utf8.allSatisfy { (48...57).contains($0) || (97...102).contains($0) }
    }
    init() throws {
        guard let task = SecTaskCreateFromSelf(nil),
              let groups = SecTaskCopyValueForEntitlement(task, "com.apple.security.application-groups" as CFString,nil) as? [String],
              groups.count == 1, let group = groups.first, group.hasSuffix(".app.diskbridge.desktop"),
              let base = FileManager.default.containerURL(forSecurityApplicationGroupIdentifier: group)
        else { throw posix(EACCES) }
        try self.init(base:base)
    }
    init(base:URL) throws {
        directory = base.appendingPathComponent("NativeVolumes-v1",isDirectory:true)
        if mkdir(directory.path,0o700) != 0 && errno != EEXIST { throw posix(errno) }
        var info = stat()
        try requireValid(lstat(directory.path,&info) == 0 && (info.st_mode & S_IFMT) == S_IFDIR &&
            (info.st_mode & 0o077) == 0 && info.st_uid == geteuid(), EACCES)
    }
    func grantURL(_ identity:String) throws -> URL {
        try requireValid(Self.accepts(identity))
        return directory.appendingPathComponent("permit-" + identity,isDirectory:false)
    }
    func authorized(_ identity:String) -> Bool {
        guard let url = try? grantURL(identity) else { return false }
        let file = open(url.path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)
        guard file >= 0 else { return false }
        defer { close(file) }
        var info = stat()
        guard fstat(file,&info) == 0, (info.st_mode & S_IFMT) == S_IFREG,
              info.st_uid == geteuid(), info.st_nlink == 1, (info.st_mode & 0o077) == 0,
              info.st_size == 64 else { return false }
        var bytes = [UInt8](repeating:0,count:64)
        return read(file,&bytes,64) == 64 && bytes.elementsEqual(identity.utf8)
    }
    func setGrant(_ identity:String, enable:Bool) throws {
        let url = try grantURL(identity)
        let parent = open(directory.path,O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW)
        guard parent >= 0 else { throw posix(errno) }
        defer { close(parent) }
        if enable {
            let file=openat(parent,url.lastPathComponent,O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW,0o600)
            guard file >= 0 else { throw posix(errno) }
            var retained=false
            defer {
                close(file)
                if !retained { _ = unlinkat(parent,url.lastPathComponent,0) }
            }
            let count=identity.withCString { write(file,$0,64) }
            try requireValid(count==64 && fcntl(file,F_FULLFSYNC)==0,EIO)
            try requireValid(fcntl(parent,F_FULLFSYNC)==0 && authorized(identity),EIO)
            retained=true
        } else {
            if unlinkat(parent,url.lastPathComponent,0) != 0 && errno != ENOENT { throw posix(errno) }
            try requireValid(fcntl(parent,F_FULLFSYNC)==0 && !authorized(identity),EIO)
        }
    }
}
