// SPDX-License-Identifier: MIT
import Foundation
import DiskBridgeCore
@preconcurrency import FSKit

// FSKit can deliver operations on independent executors. One mutex owns the
// namespace, journal and item table. Replies leave the critical section first.
// Parallel block transfers never acquire this mutex.
final class BridgeVolume:FSVolume,FSVolume.Operations,FSVolume.ReadWriteOperations,FSVolume.XattrOperations,@unchecked Sendable {
    private let mutex=NSLock()
    var onActive:(@Sendable (Bool)->Void)?
    private let device:BlockAccess
    private let identity:Identity
    private let permissions:AccessStore?
    private let forced:Bool
    private var active:Mount?
    private var openItems:[UInt64:Node]=[:]
    private var versions:[UInt64:UInt64]=[:]
    private var lastFailure:Error?
    private var readOnly=true
    private var pendingReadOnly=false
    private var emulation=true

    init(_ source:BlockAccess,_ identity:Identity,readOnly:Bool,permissions:AccessStore? = try? AccessStore()) {
        self.permissions=permissions
        device=source
        self.identity=identity
        forced=readOnly
        super.init(volumeID:FSVolume.Identifier(uuid:identity.uuid),volumeName:FSFileName(string:identity.label))
    }

    var maximumLinkCount:Int {1}
    var maximumNameLength:Int {255}
    var restrictsOwnershipChanges:Bool {true}
    var truncatesLongNames:Bool {false}
    var maximumXattrSize:Int {8*1024*1024-269}
    var maximumFileSize:UInt64 {UInt64(Int64.max)}
    var enableOpenUnlinkEmulation:Bool {
        get { mutex.withLock {emulation} }
        set { mutex.withLock {emulation=newValue} }
    }
    var requestedMountOptions:FSVolume.MountOptions {
        get {mutex.withLock {readOnly ? [.readOnly]:[]}}
        set {if newValue.contains(.readOnly){requestReadOnly()}}
    }
    private func requestReadOnly(){
        mutex.withLock {
            if active==nil {pendingReadOnly=true}
            readOnly=true
        }
    }
    var supportedVolumeCapabilities: FSVolume.SupportedCapabilities {
        let caps=FSVolume.SupportedCapabilities()
        caps.caseFormat = .insensitiveCasePreserving
        caps.supports64BitObjectIDs=true
        caps.supportsPersistentObjectIDs=true
        caps.supportsFastStatFS=true
        caps.supportsHardLinks=false
        caps.supportsSymbolicLinks=false
        caps.supportsSparseFiles=false
        caps.supportsHiddenFiles=true
        caps.doesNotSupportSettingFilePermissions=true
        caps.doesNotSupportImmutableFiles=true
        caps.supportsJournal=false
        caps.supportsActiveJournal=false
        return caps
    }
    var volumeStatistics:FSStatFSResult {
        mutex.withLock {
            let info=FSStatFSResult(fileSystemTypeName:filesystemType)
            if let m=active,let state=try? m.state() {
                info.blockSize=Int(state.blockSize)
                info.totalBlocks=state.blocks;info.freeBlocks=state.freeBlocks
                info.availableBlocks=state.freeBlocks;info.usedBlocks=state.blocks-state.freeBlocks
                info.totalBytes=state.blocks*state.blockSize
                info.freeBytes=state.freeBlocks*state.blockSize
                info.availableBytes=info.freeBytes;info.usedBytes=info.totalBytes-info.freeBytes
            }else {
                info.blockSize=Int(device.resource.blockSize)
                info.totalBlocks=device.resource.blockCount
                info.totalBytes=device.resource.blockSize*device.resource.blockCount
            }
            info.ioSize=1024*1024
            return info
        }
    }
    private func node(_ info:DBEntry,_ mount:Mount) -> Node {
        if let current=openItems[info.ref]{return current}
        let item=Node(info,nonce:mount.nonce)
        openItems[info.ref]=item
        return item
    }
    private func changed(_ directory:UInt64){
        let prior=versions[directory] ?? 1
        versions[directory]=prior == .max ? 1:prior+1
    }
    private func perform<T>(editing:Bool=false,_ operation:(Mount)throws -> T) throws -> T {
        try mutex.withLock {
            guard let volume=active else {throw posix(ENXIO)}
            if editing && readOnly {throw posix(EROFS)}
            return try operation(volume)
        }
    }
    func attach(readOnly requested:Bool)throws -> Node {
        let root=try mutex.withLock {
            if let active {
                if requested {readOnly=true}
                return try node(active.info(active.root),active)
            }
            let m=try Mount(access:device,identity:identity,readOnly:forced || requested || pendingReadOnly,grants:permissions)
            let item=try node(m.info(m.root),m)
            pendingReadOnly=false
            readOnly = !m.writable
            active=m
            lastFailure=nil
            return item
        }
        onActive?(true)
        return root
    }
    func activate(options:FSTaskOptions,replyHandler reply:@escaping @Sendable (FSItem?,Error?)->Void) {
        do{reply(try attach(readOnly:protectedMount(options)),nil)}
        catch{reply(nil,error)}
    }
    func mount(options:FSTaskOptions,replyHandler reply:@escaping @Sendable (Error?)->Void){
        if protectedMount(options) || forced {requestReadOnly()}
        reply(nil)
    }
    func synchronize(flags:FSSyncFlags,replyHandler reply:@escaping @Sendable (Error?)->Void){
        do {try perform {try checked(db_sync($0.handle))};reply(nil)}
        catch {reply(error)}
    }
    func shutdown() throws {
        try mutex.withLock {
            if let lastFailure {throw lastFailure}
            guard let m=active else {return}
            do {try m.finish()}
            catch {lastFailure=error;throw error}
            openItems.removeAll();versions.removeAll()
            active=nil
            readOnly=true
        }
    }
    func unmount(replyHandler reply:@escaping @Sendable ()->Void) {
        // FSKit's unmount callback has no error argument. Retain failures for
        // deactivate and unload. db_finish leaves the recovery log intact.
        do {try shutdown()} catch {}
        reply()
    }
    func deactivate(options:FSDeactivateOptions,replyHandler reply:@escaping @Sendable (Error?)->Void) {
        do {try shutdown();onActive?(false);reply(nil)}catch{reply(error)}
    }

    func getAttributes(_ requested:FSItem.GetAttributesRequest,of item:FSItem,
                       replyHandler reply:@escaping @Sendable (FSItem.Attributes?,Error?)->Void) {
        do {reply(try perform { m in try m.attributes(m.info(m.reference(item))) },nil)}
        catch {reply(nil,error)}
    }
    func setAttributes(_ desired:FSItem.SetAttributesRequest,on item:FSItem,
                       replyHandler reply:@escaping @Sendable (FSItem.Attributes?,Error?)->Void) {
        do {
            let result=try perform(editing:true) { m in
                let ref=try m.reference(item)
                var current=try m.info(ref)
                var request=try Requested(desired,directory:current.directory != 0,updating:true)
                if !request.applied.isEmpty {
                    try checked(db_update(m.handle,ref,&request.changes,&current))
                    desired.consumedAttributes=request.applied
                }
                return m.attributes(current)
            }
            reply(result,nil)
        }catch{reply(nil,error)}
    }

    func lookupItem(named name:FSFileName,inDirectory directory:FSItem,
                    replyHandler reply:@escaping @Sendable (FSItem?,FSFileName?,Error?)->Void){
        do {
            let result=try perform { m in
                let parent=try m.reference(directory)
                let requested=try component(name)
                var e=DBEntry()
                var actual=[CChar](repeating:0,count:1024)
                try checked(db_lookup(m.handle,parent,requested,&e,&actual,1024))
                return (node(e,m),FSFileName(string:stringFrom(actual)))
            }
            reply(result.0,result.1,nil)
        }catch{reply(nil,nil,error)}
    }
    func reclaimItem(_ item:FSItem,replyHandler reply:@escaping @Sendable (Error?)->Void) {
        mutex.withLock {
            if let n=item as? Node,openItems[n.reference]===n {
                openItems[n.reference]=nil
            }
        }
        reply(nil)
    }
    func enumerateDirectory(_ directory:FSItem,startingAt cookie:FSDirectoryCookie,verifier:FSDirectoryVerifier,
                            attributes:FSItem.GetAttributesRequest?,packer:FSDirectoryEntryPacker,
                            replyHandler reply:@escaping @Sendable (FSDirectoryVerifier,Error?)->Void){
        do{
            let next=try perform { m in
                let parent=try m.reference(directory)
                let revision=versions[parent] ?? 1
                if cookie != .initial && verifier != .initial && verifier.rawValue != revision {
                    throw FSError(.invalidDirectoryCookie)
                }
                let page=DirectoryPage(m,packer,details:attributes != nil)
                try page.fill(directory:parent,cookie:cookie.rawValue)
                return FSDirectoryVerifier(revision)
            }
            reply(next,nil)
        }catch{reply(.initial,error)}
    }
    func createItem(named name:FSFileName,type:FSItem.ItemType,inDirectory directory:FSItem,
                    attributes:FSItem.SetAttributesRequest,
                    replyHandler reply:@escaping @Sendable (FSItem?,FSFileName?,Error?)->Void){
        do {
            let result=try perform(editing:true) { m in
                try requireValid(type == .directory || type == .file,ENOTSUP)
                let parent=try m.reference(directory)
                var e=DBEntry()
                let folder=type == .directory
                var update=try Requested(attributes,directory:folder)
                try checked(db_create(m.handle,parent,component(name),folder ? 1:0,&update.changes,&e))
                attributes.consumedAttributes=update.applied
                changed(parent)
                return node(e,m)
            }
            reply(result,name,nil)
        }catch{reply(nil,nil,error)}
    }
    func removeItem(_ item:FSItem,named name:FSFileName,fromDirectory directory:FSItem,
                    replyHandler reply:@escaping @Sendable (Error?)->Void){
        do{
            try perform(editing:true) {m in
                let ref=try m.reference(item),parent=try m.reference(directory)
                try checked(db_remove(m.handle,parent,component(name),ref))
                changed(parent)
                versions[ref]=nil
            }
            reply(nil)
        }catch{reply(error)}
    }
    func renameItem(_ item:FSItem,inDirectory source:FSItem,named old:FSFileName,to new:FSFileName,
                    inDirectory target:FSItem,overItem victim:FSItem?,
                    replyHandler reply:@escaping @Sendable (FSFileName?,Error?)->Void){
        do{
            try perform(editing:true) {m in
                let from=try m.reference(source),to=try m.reference(target)
                let replacement=try victim.map{try m.reference($0)} ?? 0
                try checked(db_rename(m.handle,from,component(old),m.reference(item),to,component(new),replacement))
                changed(from)
                if from != to {changed(to)}
                if replacement != 0 {versions[replacement]=nil}
            }
            reply(new,nil)
        }catch{reply(nil,error)}
    }
    func readSymbolicLink(_ item:FSItem,replyHandler reply:@escaping @Sendable (FSFileName?,Error?)->Void){
        reply(nil,posix(EINVAL))
    }
    func createSymbolicLink(named name:FSFileName,inDirectory directory:FSItem,attributes:FSItem.SetAttributesRequest,
                            linkContents:FSFileName,replyHandler reply:@escaping @Sendable (FSItem?,FSFileName?,Error?)->Void) {
        reply(nil,nil,posix(ENOTSUP))
    }
    func createLink(to item:FSItem,named name:FSFileName,inDirectory directory:FSItem,
                    replyHandler reply:@escaping @Sendable (FSFileName?,Error?)->Void) {
        reply(nil,posix(ENOTSUP))
    }

    func transfer(_ item:FSItem,at offset:off_t,length:Int,into data:UnsafeMutableRawBufferPointer)throws ->Int{
        try perform {m in
            try requireValid(offset>=0 && length>=0 && length<=data.count)
            let ref=try m.reference(item)
            var count=0
            try checked(db_read(m.handle,ref,UInt64(offset),data.bindMemory(to:UInt8.self).baseAddress,length,&count))
            return count
        }
    }
    func read(from item:FSItem,at offset:off_t,length:Int,into buffer:FSMutableFileDataBuffer,
              replyHandler reply:@escaping @Sendable (Int,Error?)->Void) {
        do{
            try requireValid(length>=0 && length<=buffer.length)
            let count=try buffer.withUnsafeMutableBytes {try transfer(item,at:offset,length:length,into:$0)}
            reply(count,nil)
        }catch{reply(0,error)}
    }
    func write(contents:Data,to item:FSItem,at offset:off_t,replyHandler reply:@escaping @Sendable (Int,Error?)->Void){
        do {
            try perform(editing:true) {m in
                try requireValid(offset>=0)
                let ref=try m.reference(item)
                try contents.withUnsafeBytes { (source:UnsafeRawBufferPointer) in
                    try checked(db_write(m.handle,ref,UInt64(offset),source.bindMemory(to:UInt8.self).baseAddress,source.count))
                }
            }
            reply(contents.count,nil)
        }catch{reply(0,error)}
    }
    func getXattr(named name:FSFileName,of item:FSItem,replyHandler reply:@escaping @Sendable (Data?,Error?)->Void){
        do{
            let value=try perform {m in
                let ref=try m.reference(item),key=try component(name)
                if key==nativeStatusName && ref==m.root {return try JSONEncoder().encode(m.status(readOnly:readOnly))}
                if key==nativeCountersName && ref==m.root {return try m.metrics()}
                let data=Values()
                try data.read(m,ref,key)
                guard let bytes=data.bytes else {throw posix(ENOATTR)}
                return bytes
            }
            reply(value,nil)
        }catch{reply(nil,error)}
    }
    func setXattr(named name:FSFileName,to value:Data?,on item:FSItem,policy:FSVolume.SetXattrPolicy,
                  replyHandler reply:@escaping @Sendable (Error?)->Void){
        do{
            try perform(editing:true) {m in
                let ref=try m.reference(item),key=try component(name)
                try requireValid(key != nativeStatusName && key != nativeCountersName,EPERM)
                let mode:UInt32
                switch policy {
                case .alwaysSet:mode=0
                case .mustCreate:mode=1
                case .mustReplace:mode=2
                case .delete:mode=3
                @unknown default:throw posix(ENOTSUP)
                }
                try requireValid(value != nil || mode==3)
                try (value ?? Data()).withUnsafeBytes { (data:UnsafeRawBufferPointer) in
                    try checked(db_set_property(m.handle,ref,key,data.bindMemory(to:UInt8.self).baseAddress,data.count,mode))
                }
            }
            reply(nil)
        }catch{reply(error)}
    }
    func listXattrs(of item:FSItem,replyHandler reply:@escaping @Sendable ([FSFileName]?,Error?)->Void){
        do{
            let result=try perform {m in
                let data=Values()
                try data.read(m,m.reference(item),nil)
                return data.names
            }
            reply(result,nil)
        }catch{reply(nil,error)}
    }
}

func protectedMount(_ opts:FSTaskOptions) -> Bool {
    let flags=opts.taskOptions.flatMap { $0.lowercased().split(separator:",") }
    return flags.contains { ["ro","rdonly","read-only","readonly","-r","-oro","-ordonly"].contains(String($0)) }
}
