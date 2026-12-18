// SPDX-License-Identifier: MIT
import Foundation
import DiskBridgeCore
@preconcurrency import FSKit

func checked(_ code:Int32) throws {
    if code != 0 { throw posix(code) }
}

func deviceError(_ error: Error) -> Int32 {
    let ns=error as NSError
    if ns.domain == NSPOSIXErrorDomain && ns.code > 0 && ns.code <= Int(Int32.max) { return Int32(ns.code) }
    return EIO
}

protocol ByteResource:AnyObject {
    var bsdName:String { get }
    var isWritable:Bool { get }
    var writeScope:MediaScope { get }
    var blockSize:UInt64 { get }
    var blockCount:UInt64 { get }
    func read(into buffer:UnsafeMutableRawBufferPointer,startingAt offset:off_t,length:Int) throws -> Int
    func write(from buffer:UnsafeRawBufferPointer,startingAt offset:off_t,length:Int) throws -> Int
    func metadataFlush() throws
}
extension FSBlockDeviceResource:ByteResource {
    var writeScope:MediaScope { MediaScope.resolve(bsd:bsdName,blockSize:blockSize,blocks:blockCount) }
}

// Only direct device I/O is used for NTFS ranges. Neither delayed writes
// nor FSKit's metadata-buffer read/write path is used on these intervals.
// The C++ channel drains every direct write before asking for a flush.
final class BlockAccess: @unchecked Sendable {
    let resource: any ByteResource
    init(_ name:any ByteResource){ resource=name }

    func callbacks(writable: Bool) throws -> DBDevice {
        var d=DBDevice()
        let total=resource.blockCount.multipliedReportingOverflow(by:resource.blockSize)
        try requireValid(!total.overflow && resource.blockSize<=4096 && resource.blockSize>=512,EIO)
        d.capacity=total.partialValue
        d.sector=UInt32(resource.blockSize)
        d.context=Unmanaged.passUnretained(self).toOpaque()
        d.read = { ctx, offset, target, count in
            guard let ctx,let target,offset <= Int64.max else { return EINVAL }
            return autoreleasepool {
                let block=Unmanaged<BlockAccess>.fromOpaque(ctx).takeUnretainedValue().resource
                do {
                    let buffer=UnsafeMutableRawBufferPointer(start:target,count:count)
                    let result=try block.read(into:buffer,startingAt:off_t(offset),length:count)
                    return result==count ? 0:EIO
                } catch { return deviceError(error) }
            }
        }
        if writable {
            try requireValid(resource.isWritable,EROFS)
            d.write = { ctx, offset, source, count in
                guard let ctx,let source,offset <= Int64.max else { return EINVAL }
                return autoreleasepool {
                    let block=Unmanaged<BlockAccess>.fromOpaque(ctx).takeUnretainedValue().resource
                    do {
                        let buffer=UnsafeRawBufferPointer(start:source,count:count)
                        let result=try block.write(from:buffer,startingAt:off_t(offset),length:count)
                        return result==count ? 0:EIO
                    } catch { return deviceError(error) }
                }
            }
            d.flush = { ctx in
                guard let ctx else { return EINVAL }
                return autoreleasepool {
                    let block=Unmanaged<BlockAccess>.fromOpaque(ctx).takeUnretainedValue().resource
                    do { try block.metadataFlush();return 0 }
                    catch { return deviceError(error) }
                }
            }
        }
        return d
    }
    func identify() throws -> Identity {
        var d=try callbacks(writable:false)
        var key=[CChar](repeating:0,count:65)
        var label=[CChar](repeating:0,count:1024)
        try withExtendedLifetime(self) {
            try checked(db_identify(&d,&key,65,&label,1024))
        }
        return try Identity(key:stringFrom(key),label:stringFrom(label))
    }
}

func stringFrom(_ bytes:[CChar]) -> String {
    String(decoding:bytes.prefix { $0 != 0 }.map { UInt8(bitPattern:$0) },as:UTF8.self)
}
struct Identity {
    let key:String
    let label:String
    let uuid:UUID
    init(key:String,label:String) throws {
        try requireValid(AccessStore.accepts(key))
        self.key=key; self.label=label
        var digits=String(key.prefix(32))
        for pos in [20,16,12,8] { digits.insert("-",at:digits.index(digits.startIndex,offsetBy:pos)) }
        guard let id=UUID(uuidString:digits) else { throw posix(EIO) }
        uuid=id
    }
}

final class Mount {
    let access:BlockAccess
    let handle:OpaquePointer
    let id:Identity
    let nonce=UUID().uuidString
    let store:AccessStore?
    let root:UInt64
    let writable:Bool
    private var denial:String?
    private var closed=false

    init(access:BlockAccess,identity:Identity,readOnly:Bool,grants:AccessStore?) throws {
        self.access=access
        id=identity
        store=grants
        var opened:OpaquePointer?
        let policy=grants?.policy(identity.key) ?? .unavailable
        let approved=policy == .automatic
        if readOnly { denial="requested" }
        else if grants==nil { denial="group" }
        else if !access.resource.isWritable { denial="resource" }
        else if access.resource.writeScope == .protected { denial="check:scope" }
        else if policy == .unavailable { denial="check:preference" }
        else if approved,let grants {
            var io=try access.callbacks(writable:true)
            let result=db_mount(&io,identity.key,grants.directory.path,6,&opened)
            if result != 0 {denial=result==EBUSY ? "journal:busy":"check:failed"}
        }
        if opened==nil {
            var ro=try access.callbacks(writable:false)
            try checked(db_mount(&ro,identity.key,nil,6,&opened))
        }
        guard let ptr=opened else {throw posix(EIO)}
        handle=ptr
        var state=DBState()
        let code=db_state(ptr,&state)
        if code != 0 {db_drop(ptr);throw posix(code)}
        root=state.root
        writable=state.writable != 0
        if !writable && (denial==nil || denial=="check:failed") {
            let verdict=db_preflight(ptr)
            if verdict==0 { denial=approved ? "journal:conflict":"preference" }
            else {
                let text=String(cString:db_detail(ptr))
                if state.flags & 1 != 0 {denial="check:dirty"}
                else if text.contains("hibernation"){denial="check:hibernation"}
                else if text.contains("NTFS journal"){denial="check:log"}
                else if text.contains("backup boot"){denial="check:boot"}
                else if text.contains("MFT mirror"){denial="check:mirror"}
                else if verdict==ENOTSUP {denial="check:layout"}
                else {denial="check:failed"}
            }
        }
    }
    deinit {withExtendedLifetime(access){db_drop(handle)}}
    func finish() throws {
        if !closed {try checked(db_finish(handle));closed=true}
    }
    func state() throws -> DBState{
        var result=DBState()
        try checked(db_state(handle,&result))
        return result
    }
    func status(readOnly:Bool) throws -> AccessState{
        let current=try state()
        // An unsafe volume cannot acquire a write preference. A manual
        // exception changes the next mount only, never a live file handle.
        let policy=store?.policy(id.key) ?? .unavailable
        let restricted=readOnly && current.writable != 0
        let eligible=current.stopped==0 && !restricted && (denial==nil || denial=="preference")
        let permission=eligible && policy == .automatic
        let notice=restricted ? "requested":(eligible && policy == .unavailable ? "check:preference":denial)
        return AccessState(bsd:access.resource.bsdName,token:nonce,identity:id.key,
            mode:current.stopped != 0 ? "stopped" : (!readOnly && current.writable != 0 ? "read-write":"read-only"),
            reason:notice,recovery:current.recovered != 0 ? "interrupted":nil,
            canGrant:eligible && denial=="preference" && policy == .readOnly,nextWrite:permission,
            writing:current.pending != 0)
    }
    func metrics() throws -> Data {
        var m=DBMetrics()
        try checked(db_metrics(handle,&m))
        let summary:[String:UInt64]=[
            "directBytes":m.directBytes,"speculative":m.speculative,"hits":m.hits,"misses":m.misses,
            "retries":m.retries,"streamed":m.streamed,"stored":m.stored,"writes":m.writes,
            "barriers":m.barriers,"waitNanos":m.waitNanos,"readBytes":m.readBytes,"writeBytes":m.writeBytes,
            "readRequests":m.readRequests,"writeRequests":m.writeRequests,"deviceReadBytes":m.deviceReadBytes,
            "deviceWriteBytes":m.deviceWriteBytes,"deviceReads":m.deviceReads,"deviceWrites":m.deviceWrites
        ]
        return try JSONEncoder().encode(summary)
    }
}
