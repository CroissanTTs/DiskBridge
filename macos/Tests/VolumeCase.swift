// SPDX-License-Identifier: MIT
// This process has no entitlement and mounts no volume. The only writable
// resource is a new, private copy of a regular file.
import Foundation
import DiskBridgeCore
@preconcurrency import FSKit

private final class ImageResource: ByteResource {
    let bsdName="diskFixture"
    let blockSize:UInt64
    let blockCount:UInt64
    let fd:Int32
    var isWritable=true
    var failReads=false
    init(_ input:String,_ directory:URL,_ sector:UInt64) throws {
        let source=open(input,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK)
        guard source>=0 else {throw posix(errno)}
        defer{close(source)}
        var info=stat()
        try requireValid(fstat(source,&info)==0 && info.st_mode & S_IFMT == S_IFREG && info.st_size>0)
        let dest=directory.appendingPathComponent("copy.img").path
        guard fclonefileat(source,AT_FDCWD,dest,0)==0 else {throw posix(errno)}
        try requireValid(chmod(dest,0o600)==0)
        fd=open(dest,O_RDWR|O_CLOEXEC|O_NOFOLLOW)
        guard fd>=0 else {throw posix(errno)}
        blockSize=sector
        blockCount=UInt64(info.st_size)/sector
    }
    deinit { close(fd) }
    private func validate(_ off:off_t,_ count:Int) throws {
        try requireValid(off>=0 && count>0 && UInt64(off)%blockSize==0 && UInt64(count)%blockSize==0 &&
                         UInt64(off)+UInt64(count)<=blockSize*blockCount,EIO)
    }
    func read(into buf:UnsafeMutableRawBufferPointer,startingAt off:off_t,length:Int)throws ->Int {
        try validate(off,length)
        if failReads { return 0 }
        return pread(fd,buf.baseAddress,length,off)
    }
    func write(from buf:UnsafeRawBufferPointer,startingAt off:off_t,length:Int)throws ->Int {
        try validate(off,length)
        try requireValid(isWritable,EROFS)
        return pwrite(fd,buf.baseAddress,length,off)
    }
    func metadataFlush()throws {try requireValid(fsync(fd)==0,EIO)}
}

private final class Reply<T>:@unchecked Sendable {
    var result:Result<T,Error>?
    func put(_ value:T?,_ error:Error?) {
        precondition(result==nil)
        if let error { result = .failure(error) }
        else if let value { result = .success(value) }
    }
    func get()throws ->T{
        guard let result else {throw posix(ENOMSG)}
        return try result.get()
    }
}
private func done(_ run: (@escaping @Sendable(Error?)->Void)->Void)throws {
    let answer=Reply<Bool>()
    run { answer.put(true,$0) }
    _=try answer.get()
}
private func rejected(_ number:Int32,_ task:()throws->Void)throws {
    do{ try task() }
    catch {try requireValid(deviceError(error)==number,EIO);return}
    throw posix(EPROTO)
}
private func property(_ v:BridgeVolume,_ item:FSItem,_ name:String)throws ->Data{
    let result=Reply<Data>()
    v.getXattr(named:FSFileName(string:name),of:item){result.put($0,$1)}
    return try result.get()
}
private func session(_ v:BridgeVolume,_ root:FSItem)throws -> AccessState {
    try JSONDecoder().decode(AccessState.self,from:property(v,root,nativeStatusName))
}
private func make(_ v:BridgeVolume,_ parent:FSItem,_ name:String,_ folder:Bool=false)throws ->FSItem {
    let answer=Reply<FSItem>()
    let attrs=FSItem.SetAttributesRequest()
    attrs.modifyTime=timespec(tv_sec:1_766_000_000,tv_nsec:123400)
    v.createItem(named:FSFileName(string:name),type:folder ? .directory:.file,inDirectory:parent,attributes:attrs){
        value,_,error in answer.put(value,error)
    }
    let item=try answer.get()
    try requireValid(attrs.wasAttributeConsumed(.modifyTime))
    return item
}
private func lookup(_ v:BridgeVolume,_ parent:FSItem,_ name:String)throws ->FSItem {
    let answer=Reply<FSItem>()
    v.lookupItem(named:FSFileName(string:name),inDirectory:parent){value,_,error in answer.put(value,error)}
    return try answer.get()
}
private func info(_ v:BridgeVolume,_ item:FSItem)throws -> FSItem.Attributes{
    let answer=Reply<FSItem.Attributes>()
    v.getAttributes(FSItem.GetAttributesRequest(),of:item){answer.put($0,$1)}
    return try answer.get()
}

@main
struct VolumeCase {
    static func main()throws{
        let args=CommandLine.arguments
        guard args.count==3, let sector=UInt64(args[2]),[512,4096].contains(sector),geteuid() != 0 else{throw posix(EINVAL)}
        let fm=FileManager.default
        let tmp=fm.temporaryDirectory.resolvingSymlinksInPath().appendingPathComponent("db-swift-"+UUID().uuidString)
        try requireValid(!tmp.path.hasPrefix("/Volumes/"))
        try fm.createDirectory(at:tmp,withIntermediateDirectories:false,attributes:[.posixPermissions:0o700])
        defer{try? fm.removeItem(at:tmp)}
        let image=try ImageResource(args[1],tmp,sector)
        let device=BlockAccess(image)
        image.failReads=true
        try rejected(EIO){_=try device.identify()}
        image.failReads=false
        let identity=try device.identify()
        let store=try AccessStore(base:tmp)
        let v=BridgeVolume(device,identity,readOnly:false,permissions:store)
        let first=try v.attach(readOnly:false)
        let initial=try session(v,first)
        try requireValid(initial.mode=="read-only" && initial.canGrant && !initial.nextWrite)
        try rejected(EROFS){_=try make(v,first,"no")}
        try store.setGrant(identity.key,enable:true)
        try requireValid(try session(v,first).nextWrite)
        try rejected(EROFS){_=try make(v,first,"not-yet")}
        try v.shutdown()
        let requested=try v.attach(readOnly:true)
        try requireValid(try session(v,requested).reason=="requested")
        try v.shutdown()
        image.isWritable=false
        let hardware=try v.attach(readOnly:false)
        try requireValid(try session(v,hardware).reason=="resource")
        try v.shutdown()
        image.isWritable=true
        let root=try v.attach(readOnly:false)
        try requireValid(try session(v,root).mode=="read-write")
        try requireValid(try info(v,root).flags & UInt32(UF_HIDDEN) == 0)
        try rejected(ESTALE){_=try info(v,first)}
        let events=try make(v,root,".fseventsd",true)
        try requireValid(try info(v,events).flags==UInt32(UF_HIDDEN))
        for flag in [UInt32(0),UInt32(UF_HIDDEN)] {
            let attrs=FSItem.SetAttributesRequest()
            attrs.flags=flag
            let changed=Reply<FSItem.Attributes>()
            v.setAttributes(attrs,on:events){changed.put($0,$1)}
            try requireValid(try changed.get().flags==flag && attrs.consumedAttributes.contains(.flags))
        }
        let album=try make(v,root,"照片 📷",true)
        let file=try make(v,album,"夏天.HEIC")
        try requireValid(try info(v,file).fileID != .invalid)
        let data=Data((0..<1_111_111).map{UInt8(truncatingIfNeeded:$0)})
        let result=Reply<Int>()
        v.write(contents:data,to:file,at:0){result.put($0,$1)}
        try requireValid(try result.get()==data.count)
        try requireValid(try info(v,file).size==data.count)
        let key=FSFileName(string:"com.apple.FinderInfo")
        let value=Data(repeating:13,count:32)
        try done {v.setXattr(named:key,to:value,on:file,policy:.mustCreate,replyHandler:$0)}
        try rejected(EEXIST){try done{v.setXattr(named:key,to:value,on:file,policy:.mustCreate,replyHandler:$0)}}
        let rename=Reply<FSFileName>()
        v.renameItem(file,inDirectory:album,named:FSFileName(string:"夏天.HEIC"),to:FSFileName(string:"冬日.heic"),
                     inDirectory:album,overItem:nil){rename.put($0,$1)}
        _=try rename.get()
        try done{v.synchronize(flags:.wait,replyHandler:$0)}
        try store.setGrant(identity.key,enable:false)
        let pending=try session(v,root)
        try requireValid(!pending.nextWrite && pending.mode=="read-write")
        try v.shutdown()
        let last=try v.attach(readOnly:false)
        let eventsAgain=try lookup(v,last,".fseventsd")
        try requireValid(try info(v,eventsAgain).flags==UInt32(UF_HIDDEN))
        let folder=try lookup(v,last,"照片 📷")
        let restored=try lookup(v,folder,"冬日.HEIC")
        try rejected(ENOENT){_=try lookup(v,folder,"夏天.HEIC")}
        try requireValid(try property(v,restored,"com.apple.FinderInfo")==value)
        var output=Data(count:data.count+7)
        let count=try output.withUnsafeMutableBytes {try v.transfer(restored,at:0,length:$0.count,into:$0)}
        try requireValid(count==data.count && output.prefix(count)==data)
        try rejected(EROFS){try done{v.removeItem(restored,named:FSFileName(string:"冬日.heic"),fromDirectory:folder,replyHandler:$0)}}
        try v.shutdown()
        print("Swift volume callbacks, permissions, stale refs, Unicode, xattrs and remount on private clone OK")
    }
}
