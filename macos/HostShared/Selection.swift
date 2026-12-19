// SPDX-License-Identifier: MIT
import Foundation
#if !DISKBRIDGE_DIRECT
@preconcurrency import FSKit
#endif

struct ModuleReport:Codable,Sendable,Equatable{
    let installed:Bool
    let enabled:Bool
    let locationMatches:Bool
    let groupAvailable:Bool
    let otherNTFS:Bool

    #if !DISKBRIDGE_DIRECT
    static func inspect() async throws -> ModuleReport {
        let modules=try await FSClient.shared.installedExtensions
        let active=modules.filter{$0.bundleIdentifier==moduleID}
        let helper=URL(fileURLWithPath:CommandLine.arguments[0]).resolvingSymlinksInPath()
        let expected=helper.deletingLastPathComponent().deletingLastPathComponent()
            .appendingPathComponent("Extensions/DiskBridgeNTFS.appex").resolvingSymlinksInPath()
        var conflict=false
        for ext in modules where ext.isEnabled && ext.bundleIdentifier != moduleID {
            let id=ext.bundleIdentifier.lowercased()
            let conf=Bundle(url:ext.url)?.infoDictionary?["EXAppExtensionAttributes"] as? [String:Any]
            let name=(conf?["FSShortName"] as? String ?? "").lowercased()
            if id.contains("ntfs") || id.contains("volisle") || name.contains("ntfs") || name=="volisle" {conflict=true}
        }
        let same=active.count==1 && active.first?.url.resolvingSymlinksInPath().path==expected.path
        return ModuleReport(installed:!active.isEmpty,enabled:active.count==1 && active[0].isEnabled,
            locationMatches:same,groupAvailable:(try? AccessStore()) != nil,otherNTFS:conflict)
    }
    #endif
}

func decoded<T>(_ value:inout T) throws -> String {
    try withUnsafeBytes(of:&value){raw in
        let part=raw.prefix{$0 != 0}
        guard part.count<raw.count, let text=String(bytes:part,encoding:.utf8) else { throw posix(EINVAL) }
        return text
    }
}

#if !DISKBRIDGE_DIRECT
final class Selection {
    private let fd:Int32
    private let device:String
    private let mount:String
    init(_ bsd:String,_ folder:String) throws {
        try requireValid(bsd.wholeMatch(of:/disk[0-9]+(?:s[0-9]+)*/ ) != nil &&
            folder.hasPrefix("/Volumes/") && !folder.dropFirst(9).isEmpty &&
            !folder.dropFirst(9).contains(where:{$0=="/" || $0.isNewline}))
        fd=open(folder,O_DIRECTORY|O_NOFOLLOW|O_RDONLY|O_CLOEXEC)
        guard fd>=0 else {throw posix(errno)}
        device=bsd;mount=folder
    }
    deinit {close(fd)}

    func attribute(_ name:String) throws -> Data {
        var desc=statfs()
        if fstatfs(fd,&desc) != 0 { throw posix(errno) }
        let kind=try decoded(&desc.f_fstypename)
        let disk=try decoded(&desc.f_mntfromname)
        let path=try decoded(&desc.f_mntonname)
        try requireValid(kind==filesystemType && disk=="/dev/"+device &&
            path.utf8.elementsEqual(mount.utf8),ESTALE)
        var bytes=Data(count:16*1024)
        let count=bytes.withUnsafeMutableBytes{ buffer in
            fgetxattr(fd,name,buffer.baseAddress,buffer.count,0,0)
        }
        guard count>0 else {throw posix(errno==0 ? EIO:errno)}
        bytes.count=count
        return bytes
    }

    func read() throws -> AccessState {
        let state=try JSONDecoder().decode(AccessState.self,from:attribute(nativeStatusName))
        try requireValid(state.bsd==device && UUID(uuidString:state.token) != nil &&
            AccessStore.accepts(state.identity),ESTALE)
        return state
    }

    func protectEvents(_ token:String) throws -> Bool {
        let mountState=try read()
        try requireValid(mountState.token==token,ESTALE)
        try requireValid(!mountState.writing,EBUSY)
        try requireValid(mountState.mode=="read-write" &&
            mountState.recovery==nil && mountState.reason==nil,EPERM)
        return try EventsNotice.install(root:fd){
            let now=try self.read()
            try requireValid(now.token==token && now.identity==mountState.identity &&
                now.mode=="read-write" && now.reason==nil && now.recovery==nil,ESTALE)
        }
    }

    func update(_ token:String,allow:Bool) throws -> AccessState {
        let store=try AccessStore()
        let initial=try read()
        try requireValid(initial.token==token && initial.nextWrite != allow,ESTALE)
        if allow{
            try requireValid(initial.mode=="read-only" && initial.reason=="preference" &&
                initial.canGrant && !initial.writing,EPERM)
        }
        try store.setGrant(initial.identity,enable:allow)
        do{
            let check=try read()
            try requireValid(check.token==token && check.identity==initial.identity && check.nextWrite==allow,ESTALE)
            return check
        }catch{
            if allow{try store.setGrant(initial.identity,enable:false)}
            throw error
        }
    }
}

#endif
