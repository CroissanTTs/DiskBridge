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

enum WritePolicy:Equatable { case automatic, readOnly, unavailable }

// The extension and host use the same private directory. Only a verified
// absence of preferences selects automatic mode. Any I/O error fails closed.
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
    private func openPreferences(_ identity:String) throws -> Int32 {
        try requireValid(Self.accepts(identity))
        let fd=open(directory.path,O_DIRECTORY|O_RDONLY|O_NOFOLLOW|O_CLOEXEC)
        guard fd>=0 else{throw posix(errno)}
        var info=stat()
        guard fstat(fd,&info)==0,info.st_uid==geteuid(),info.st_mode & 0o077 == 0 else{
            close(fd);throw posix(EACCES)
        }
        return fd
    }

    private func marker(_ parent:Int32,_ name:String,_ identity:String)throws -> Bool {
        var info=stat()
        if fstatat(parent,name,&info,AT_SYMLINK_NOFOLLOW) != 0 {
            if errno==ENOENT{return false}
            throw posix(errno)
        }
        try requireValid(info.st_mode & S_IFMT == S_IFREG && info.st_nlink==1,EACCES)
        let fd=openat(parent,name,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK)
        guard fd>=0 else{throw posix(errno)}
        defer{close(fd)}
        var actual=stat()
        try requireValid(fstat(fd,&actual)==0 && actual.st_ino==info.st_ino && actual.st_dev==info.st_dev &&
            actual.st_mode & S_IFMT == S_IFREG && actual.st_mode & 0o077 == 0 &&
            actual.st_uid==geteuid() && actual.st_nlink==1 && actual.st_size==64,EACCES)
        var bytes=[UInt8](repeating:0,count:64)
        try requireValid(read(fd,&bytes,64)==64 && bytes.elementsEqual(identity.utf8),EIO)
        return true
    }

    func policy(_ identity:String) -> WritePolicy {
        do{
            let parent=try openPreferences(identity)
            defer{close(parent)}
            // Never wait on a GUI process during filesystem activation.
            try requireValid(flock(parent,LOCK_SH|LOCK_NB)==0,EAGAIN)
            if try marker(parent,"readonly-"+identity,identity){return .readOnly}
            // A valid permit from a previous build is redundant. A corrupt
            // legacy marker must not be treated as an absent setting.
            _=try marker(parent,"permit-"+identity,identity)
            return .automatic
        }catch{return .unavailable}
    }

    private func protect(_ parent:Int32,_ identity:String)throws {
        let name="readonly-"+identity
        if try !marker(parent,name,identity) {
            let fd=openat(parent,name,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0o600)
            guard fd>=0 else{throw posix(errno)}
            defer{close(fd)}
            // An incomplete marker also disables writing.
            let n=identity.withCString{write(fd,$0,64)}
            try requireValid(n==64 && fcntl(fd,F_FULLFSYNC)==0,EIO)
        }
        try requireValid(fcntl(parent,F_FULLFSYNC)==0,EIO)
    }

    // Keep the existing helper protocol. A successful reset removes only
    // this volume's exception. It never creates an affirmative permit.
    func setGrant(_ identity:String, enable:Bool) throws {
        let parent=try openPreferences(identity)
        defer{close(parent)}
        try requireValid(flock(parent,LOCK_EX|LOCK_NB)==0,EAGAIN)
        let legacy="permit-"+identity, name="readonly-"+identity
        if !enable {
            try protect(parent,identity)
            // A downgrade must not re-enable a previously granted volume.
            if try marker(parent,legacy,identity) {
                try requireValid(unlinkat(parent,legacy,0)==0 && fcntl(parent,F_FULLFSYNC)==0,EIO)
            }
            try requireValid(try marker(parent,name,identity),EIO)
            return
        }
        _=try marker(parent,legacy,identity)
        try requireValid(try marker(parent,name,identity),ESTALE)
        try requireValid(unlinkat(parent,name,0)==0,EIO)
        do{
            try requireValid(fcntl(parent,F_FULLFSYNC)==0,EIO)
            try requireValid(try !marker(parent,name,identity),EIO)
        }catch{
            try protect(parent,identity)
            throw error
        }
    }
}
