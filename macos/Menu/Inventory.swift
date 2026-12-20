// SPDX-License-Identifier: MIT
import Foundation
import IOKit

struct Partition: Equatable, Sendable {
    let whole:String
    let device:String
    let apfs:Bool
}

struct TrayVolume: Sendable, Equatable {
    let child:Partition
    var connection:UInt64
    var media:UInt64
    let name:String
    let mount:String
    let format:String
    var readOnly:Bool
    var blocked:Bool
    var session:AccessState?
    var mountedBy:String? = nil
    var directMode:Phrase? = nil
    var directTip:Phrase? = nil
    var partitionBytes:UInt64? = nil
    var mounted:Bool { !mount.isEmpty }

    func grantAllowed(_ module:ModuleReport?) ->Bool {
        guard let module,let session else {return false}
        return module.installed && module.enabled && module.locationMatches && module.groupAvailable &&
            !module.otherNTFS && format=="NTFS" && mounted && readOnly && !blocked && connection != 0 &&
            session.bsd==child.device && session.mode=="read-only" && session.reason=="preference" &&
            session.canGrant && !session.nextWrite && !session.writing && session.recovery==nil
    }
    func canProtectEvents(_ module:ModuleReport?)->Bool {
        guard let module,let session else{return false}
        return module.installed && module.enabled && module.locationMatches && module.groupAvailable &&
            !module.otherNTFS && format=="NTFS" && mounted && !blocked && !readOnly && connection != 0 &&
            media != 0 && session.bsd==child.device && session.mode=="read-write" &&
            !session.writing && session.reason==nil && session.recovery==nil
    }
    func sameMount(as current:Self)->Bool {
        connection != 0 && connection==current.connection && child==current.child && media != 0 && media==current.media &&
        name.utf8.elementsEqual(current.name.utf8) &&
        mount.utf8.elementsEqual(current.mount.utf8) && format==current.format &&
        session?.token==current.session?.token && session?.identity==current.session?.identity
    }
    var mode: String { modeText.simplified }
    var tip: String? { tipText?.simplified }
    var modeText: Phrase {
        if let directMode {return directMode}
        if !mounted{return .unmounted}
        if session?.mode=="stopped" || blocked{return .protected}
        if let session, (session.mode=="read-only") != readOnly {return .uncertain}
        return readOnly ? .readOnly : .readWrite
    }
    var tipText: Phrase? {
        if let directTip {return directTip}
        guard let s=session else{return nil}
        if s.mode=="stopped"{return .stoppedLog}
        if s.recovery != nil {return .recovered}
        if s.writing {return .writing}
        if !readOnly && !s.nextWrite{return .reconnectReadOnly}
        if readOnly && s.nextWrite && s.reason=="preference" {return .reconnectApply}
        switch s.reason {
        case nil:return nil
        case "preference":return .setReadOnly
        case "check:scope":return .scopeUncertain
        case "check:preference":return .unconfirmed
        case "check:dirty":return .dirty
        case "check:hibernation":return .hibernated
        case "check:boot":return .bootMismatch
        case "check:mirror":return .mirrorMismatch
        case "check:log":return .unknownLog
        case "check:layout":return .unsupportedLayout
        case "requested","resource":return .systemReadOnly
        case "group":return .noAccessDirectory
        case "journal:busy","journal:conflict":return .retainJournal
        default:return .checkFailed
        }
    }
}

enum Catalog {
    typealias Row=[String:Any]
    static func validMount(_ path:String)->Bool{
        guard path.hasPrefix("/Volumes/") else{return false}
        let leaf=path.dropFirst(9)
        return !leaf.isEmpty && leaf != "." && leaf != ".." && !leaf.contains("/") &&
            !leaf.unicodeScalars.contains(where:{CharacterSet.controlCharacters.contains($0)})
    }
    static func cleanLabel(_ input:String)->String {
        String(input.unicodeScalars.prefix(120).map{
            switch $0.properties.generalCategory {
            case .control,.format,.lineSeparator,.paragraphSeparator:return Character(" ")
            default:return Character($0)
            }
        }).trimmingCharacters(in:.whitespaces)
    }
    static func children(_ physical:[Row],_ external:[Row])->[Partition]{
        var result:[Partition]=[]
        func partition(_ id:String,_ disk:String)->Bool {
            id.hasPrefix(disk+"s") && id.wholeMatch(of:/disk[0-9]+s[0-9]+/) != nil
        }
        for row in physical {
            guard let whole=row["DeviceIdentifier"] as? String,whole.wholeMatch(of:/disk[0-9]+/) != nil else{continue}
            let parts=(row["Partitions"] as? [Row]) ?? []
            for child in parts.isEmpty ? [row]:parts {
                guard let id=child["DeviceIdentifier"] as? String,
                      (parts.isEmpty ? id==whole:partition(id,whole)),
                      let type=child["Content"] as? String else { continue }
                if type=="Apple_APFS" {
                    for container in external {
                        guard let disk=container["DeviceIdentifier"] as? String,disk.wholeMatch(of:/disk[0-9]+/) != nil,
                            let stores=container["APFSPhysicalStores"] as? [Row], stores.count==1,
                            stores[0]["DeviceIdentifier"] as? String==id else{ continue }
                        for v in container["APFSVolumes"] as? [Row] ?? [] {
                            guard let volume=v["DeviceIdentifier"] as? String,partition(volume,disk) else{continue}
                            result.append(Partition(whole:whole,device:volume,apfs:true))
                        }
                    }
                }else if ["Microsoft Basic Data","EBD0A0A2-B9E5-4433-87C0-68B6B72699C7","Windows_NTFS","Windows_FAT_32","DOS_FAT_32","DOS_FAT_16","Apple_HFS","Apple_HFSX","Apple_UFS","ExFAT"].contains(type) {
                    result.append(Partition(whole:whole,device:id,apfs:false))
                }
            }
        }
        return result.filter{candidate in result.filter{$0.device==candidate.device}.count==1}
    }
    static func registryID(_ whole:String)throws -> UInt64{
        guard let query=IOBSDNameMatching(kIOMainPortDefault,0,whole) else {throw posix(ENODEV)}
        let service=IOServiceGetMatchingService(kIOMainPortDefault,query)
        try requireValid(service != 0,ENODEV)
        defer{IOObjectRelease(service)}
        var id:UInt64=0
        try requireValid(IORegistryEntryGetRegistryEntryID(service,&id)==KERN_SUCCESS && id != 0,ENODEV)
        return id
    }
    private static func diskutil(_ args:[String])throws -> Data {
        let task=Process(),output=Pipe()
        task.executableURL=URL(fileURLWithPath:"/usr/sbin/diskutil")
        task.arguments=args
        task.standardOutput=output
        task.standardInput=FileHandle.nullDevice
        task.standardError=FileHandle.nullDevice
        try task.run()
        let data=output.fileHandleForReading.readDataToEndOfFile()
        task.waitUntilExit()
        try requireValid(task.terminationStatus==0,EIO)
        return data
    }
    private static func plist(_ args:[String]) throws -> Row{
        let data=try diskutil(args)
        guard let v=try PropertyListSerialization.propertyList(from:data,format:nil) as? Row else{throw posix(EIO)}
        return v
    }
    static func snapshots() throws -> [TrayVolume]{
        let disks=try plist(["list","-plist","external","physical"])["AllDisksAndPartitions"] as? [Row] ?? []
        if disks.isEmpty{return []}
        let all=try plist(["list","-plist","external"])["AllDisksAndPartitions"] as? [Row] ?? []
        return children(disks,all).compactMap{try? snapshot($0)}
    }
    private static func snapshot(_ child:Partition) throws -> TrayVolume{
        let connection=try registryID(child.whole), media=try registryID(child.device)
        let d=try plist(["info","-plist",child.device])
        guard d["DeviceIdentifier"] as? String==child.device,d["Internal"] as? Bool==false,
              let mount=d["MountPoint"] as? String,validMount(mount) || mount.isEmpty else {throw posix(ENODEV)}
        if child.apfs {
            let stores=d["APFSPhysicalStores"] as? [Row] ?? []
            try requireValid(stores.count==1 && ((stores[0]["APFSPhysicalStore"] as? String) ?? (stores[0]["DeviceIdentifier"] as? String))?.hasPrefix(child.whole+"s")==true,ESTALE)
            try requireValid((d["APFSVolumeRoles"] as? [String] ?? []).isEmpty,EPERM)
        }else if child.device != child.whole {
            try requireValid(d["ParentWholeDisk"] as? String==child.whole,ESTALE)
        }
        let raw=cleanLabel(d["VolumeName"] as? String ?? "")
        let active=try activeMount(device:child.device,path:mount)
        #if DISKBRIDGE_DIRECT
        let requested:AccessState?=nil
        #else
        let requested=active?.kind==filesystemType ? try? Selection(child.device,mount).read():nil
        #endif
        let type=((d["FilesystemType"] as? String) ?? "").lowercased()
        let fs:String
        if requested != nil || type.contains("ntfs") || type.contains("volisle") || active?.kind=="ntfs" || active?.kind==filesystemType || active?.kind=="volisle"{fs="NTFS"}
        else if child.apfs {fs="APFS"}
        else if type=="exfat" {fs="exFAT"}
        else if type=="msdos" && !mount.isEmpty {fs="FAT"}
        else {fs=mount.isEmpty ? "":cleanLabel(type.uppercased())}
        let healthy=["verified","not supported",""].contains((d["SMARTStatus"] as? String ?? "").lowercased())
        let blocked = !healthy || d["WritableMedia"] as? Bool != true ||
            ((active?.kind==filesystemType || type==filesystemType) && requested==nil)
        try requireValid(try registryID(child.whole)==connection && registryID(child.device)==media,ESTALE)
        return TrayVolume(child:child,connection:connection,media:media,name:raw.isEmpty ? child.device:raw,mount:mount,
            format:fs,readOnly:active?.readOnly != false || d["WritableVolume"] as? Bool != true,blocked:blocked,session:requested,mountedBy:active?.kind,
            partitionBytes:(d["Size"] as? NSNumber)?.uint64Value)
    }
    static func refresh(_ expected:TrayVolume)throws -> TrayVolume{
        let current=try snapshots().filter{expected.sameMount(as:$0)}
        guard current.count==1,let item=current.first else{throw posix(ESTALE)}
        return item
    }
    // Consult the kernel mount table without opening unrelated or sleeping volumes.
    static func activeMount(device:String,path:String)throws ->(kind:String,readOnly:Bool)? {
        guard !path.isEmpty else{return nil}
        var base:UnsafeMutablePointer<statfs>?
        let count=getmntinfo_r_np(&base,MNT_NOWAIT)
        guard count>0, let base else{throw posix(EIO)}
        defer{free(base)}
        for i in 0..<Int(count) {
            var row=base[i]
            guard (try? decoded(&row.f_mntfromname))=="/dev/"+device,
                  let actual=try? decoded(&row.f_mntonname),actual.utf8.elementsEqual(path.utf8) else{continue}
            return (try decoded(&row.f_fstypename),row.f_flags & UInt32(MNT_RDONLY) != 0)
        }
        throw posix(ESTALE)
    }
    static func validateEject(_ before:[TrayVolume],now:[TrayVolume])throws -> String {
        guard let first=before.first,first.connection != 0,before.contains(where:\.mounted),
              first.child.whole.wholeMatch(of:/disk[0-9]+/) != nil else{throw posix(ESTALE)}
        let group=now.filter{$0.child.whole==first.child.whole}
        try requireValid(group.count==before.count && Set(group.map(\.child.device)).count==group.count,ESTALE)
        for v in group {
            try requireValid(v.connection==first.connection && before.filter{$0.sameMount(as:v)}.count==1,ESTALE)
            try requireValid(v.session?.writing != true && v.session?.mode != "stopped",EBUSY)
        }
        return first.child.whole
    }
    static func eject(_ expected:[TrayVolume])throws{
        let disk=try validateEject(expected,now:snapshots())
        for v in expected {try requireValid(try registryID(v.child.device)==v.media,ESTALE)}
        try requireValid(try registryID(disk)==expected.first?.connection,ESTALE)
        _=try diskutil(["eject",disk])
    }
}
