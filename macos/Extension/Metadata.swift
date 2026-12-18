// SPDX-License-Identifier: MIT
import Foundation
import DiskBridgeCore
@preconcurrency import FSKit

final class Node: FSItem {
    let reference:UInt64
    let session:String
    let directory:Bool

    init(_ entry:DBEntry,nonce:String) {
        reference=entry.ref
        directory=entry.directory != 0
        session=nonce
        super.init()
    }
}

func component(_ name:FSFileName) throws -> String {
    guard let s=String(data:name.data,encoding:.utf8),!s.isEmpty,!s.utf8.contains(0),!s.contains("/") else {
        throw posix(EINVAL)
    }
    try requireValid(s.utf8.count<1024,ENAMETOOLONG)
    return s
}

private let epoch:Int = 11_644_473_600
func timespecValue(_ ticks: UInt64) -> timespec {
    timespec(tv_sec:Int(ticks / 10_000_000)-epoch,tv_nsec:Int(ticks % 10_000_000)*100)
}

func ticks(_ time:timespec) throws -> UInt64 {
    try requireValid(time.tv_sec >= -epoch && time.tv_sec <= 910_692_730_085 &&
        time.tv_nsec>=0 && time.tv_nsec<1_000_000_000,EINVAL)
    return UInt64(time.tv_sec+epoch)*10_000_000 + UInt64(time.tv_nsec/100)
}
struct Requested {
    var changes=DBUpdates(size:.max,birth:.max,modified:.max,changed:.max,accessed:.max,hidden:0)
    var applied:FSItem.Attribute=[]
    init(_ a:FSItem.SetAttributesRequest,directory:Bool,updating:Bool=false) throws {
        // Consume only flag changes representable by the NTFS hidden bit.
        // A zero default at creation must not unhide a system directory.
        if a.isValid(.flags) && a.flags & ~UInt32(UF_HIDDEN)==0 && (updating || a.flags != 0) {
            changes.hidden=a.flags==0 ? 2:1
            applied.insert(.flags)
        }
        if !directory && a.isValid(.size) {
            try requireValid(a.size<=Int64.max,EFBIG)
            changes.size=a.size; applied.insert(.size)
        }
        if a.isValid(.birthTime){changes.birth=try ticks(a.birthTime);applied.insert(.birthTime)}
        if a.isValid(.modifyTime){changes.modified=try ticks(a.modifyTime);applied.insert(.modifyTime)}
        if a.isValid(.changeTime){changes.changed=try ticks(a.changeTime);applied.insert(.changeTime)}
        if a.isValid(.accessTime){changes.accessed=try ticks(a.accessTime);applied.insert(.accessTime)}
    }
}

extension Mount {
    func reference(_ item:FSItem) throws -> UInt64 {
        guard let entry=item as? Node,entry.session==nonce else { throw posix(ESTALE) }
        return entry.reference
    }
    func identifier(_ ref:UInt64) -> FSItem.Identifier {
        if ref==root {return .rootDirectory}
        return FSItem.Identifier(rawValue:ref) ?? .invalid
    }
    func info(_ ref:UInt64) throws -> DBEntry {
        var result=DBEntry()
        try checked(db_stat(handle,ref,&result))
        return result
    }
    func attributes(_ entry:DBEntry) -> FSItem.Attributes {
        let result=FSItem.Attributes()
        let folder=entry.directory != 0
        result.type=folder ? .directory:.file
        result.fileID=identifier(entry.ref)
        result.parentID=entry.ref==root ? .parentOfRoot:identifier(entry.parent)
        result.linkCount=folder ? max(2,entry.links):max(1,entry.links)
        result.uid=geteuid()
        result.gid=getegid()
        result.mode=folder ? 0o755:(entry.flags & 1 == 0 ? 0o644:0o444)
        // Windows root records are normally hidden system files. Applying
        // that bit to the mount point hides the whole volume from Finder.
        result.flags=entry.ref != root && entry.flags & 2 != 0 ? UInt32(UF_HIDDEN):0
        result.size=entry.length
        result.allocSize=entry.allocated
        result.birthTime=timespecValue(entry.birth)
        result.changeTime=timespecValue(entry.changed)
        result.modifyTime=timespecValue(entry.modified)
        result.accessTime=timespecValue(entry.accessed)
        result.supportsLimitedXAttrs=false
        return result
    }
}

final class DirectoryPage {
    let volume:Mount
    let packer:FSDirectoryEntryPacker
    let withAttributes:Bool
    var packed=0
    var full=false
    init(_ m:Mount,_ p:FSDirectoryEntryPacker,details:Bool) {
        volume=m;packer=p;withAttributes=details
    }
    func fill(directory:UInt64,cookie:UInt64) throws {
        let code=db_list(volume.handle,directory,cookie,withAttributes ? 0:1,withAttributes ? 1:0,
            Unmanaged.passUnretained(self).toOpaque()) { context,name,metadata,next in
            guard let context,let name,let metadata else {return 1}
            let page=Unmanaged<DirectoryPage>.fromOpaque(context).takeUnretainedValue()
            let entry=metadata.pointee
            let complete=page.packer.packEntry(name:FSFileName(string:String(cString:name)),
                itemType:entry.directory != 0 ? .directory:.file,
                itemID:page.volume.identifier(entry.ref),nextCookie:FSDirectoryCookie(next),
                attributes:page.withAttributes ? page.volume.attributes(entry):nil)
            if complete {page.packed+=1} else {page.full=true}
            return complete ? 0:1
        }
        if code==EINVAL && cookie != 0 { throw FSError(.invalidDirectoryCookie) }
        try checked(code)
        if full && packed==0 { throw posix(ERANGE) }
    }
}

final class Values {
    var names:[FSFileName]=[]
    var bytes:Data?
    func read(_ m:Mount,_ ref:UInt64,_ key:String?) throws {
        try checked(db_properties(m.handle,ref,key,Unmanaged.passUnretained(self).toOpaque()) {
            ctx,name,ptr,size in
            guard let ctx,let name else {return 1}
            let data=Unmanaged<Values>.fromOpaque(ctx).takeUnretainedValue()
            data.names.append(FSFileName(string:String(cString:name)))
            data.bytes=ptr.map{Data(bytes:$0,count:size)} ?? Data()
            return 0
        })
    }
}
