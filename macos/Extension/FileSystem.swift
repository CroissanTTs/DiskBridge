// SPDX-License-Identifier: MIT
import Foundation
import OSLog
import DiskBridgeCore
@preconcurrency import FSKit

@main
struct DiskBridgeExtension: UnaryFileSystemExtension {
    let fileSystem=BridgeFileSystem()
}

final class BridgeFileSystem:FSUnaryFileSystem,FSUnaryFileSystemOperations,
    FSManageableResourceMaintenanceOperations,@unchecked Sendable {
    private let lock=NSLock()
    private var volume:BridgeVolume?
    private var resource:BlockAccess?

    func probeResource(resource:FSResource,
                       replyHandler reply:@escaping @Sendable (FSProbeResult?,Error?)->Void) {
        guard let block=resource as? FSBlockDeviceResource else {reply(.notRecognized,nil);return}
        do {
            let disk=try BlockAccess(block).identify()
            reply(.usable(name:disk.label,containerID:FSContainerIdentifier(uuid:disk.uuid)),nil)
        }catch { reply(.notRecognized,nil) }
    }

    func loadResource(resource:FSResource,options:FSTaskOptions,
                      replyHandler reply:@escaping @Sendable (FSVolume?,Error?)->Void) {
        do{
            guard let block=resource as? FSBlockDeviceResource else {throw posix(ENODEV)}
            let source=BlockAccess(block)
            let id=try source.identify()
            let loaded=try lock.withLock {
                try requireValid(volume==nil,EBUSY)
                let result=BridgeVolume(source,id,readOnly:protectedMount(options))
                result.onActive = { [weak self] flag in self?.containerStatus=flag ? .active:.ready }
                self.resource=source
                volume=result
                return result
            }
            containerStatus = .ready
            reply(loaded,nil)
        }catch{reply(nil,error)}
    }

    func unloadResource(resource:FSResource,options:FSTaskOptions,
                        replyHandler reply:@escaping @Sendable (Error?)->Void) {
        do{
            try lock.withLock {
                try volume?.shutdown()
                volume=nil
                self.resource=nil
            }
            containerStatus = .notReady(status:posix(ENXIO))
            reply(nil)
        }catch{reply(error)}
    }

    func startCheck(task:FSTask,options:FSTaskOptions) throws -> Progress {
        guard let source=lock.withLock({resource}) else {throw posix(ENXIO)}
        // One read-only pass only. Never claim to have repaired a Windows log.
        // Disk Arbitration requests a quick probe before mounting. Report
        // readability there. An explicit check still runs the full audit.
        // Activation always repeats the complete write preflight.
        let flags=options.taskOptions
        let quick=flags.contains("-q") && !flags.contains("-n")
        let logger=Logger(subsystem:moduleID,category:"inspection")
        logger.info("Checking resource quick=\(quick,privacy:.public) explicit=\(flags.contains("-n"),privacy:.public) count=\(flags.count,privacy:.public)")
        let check=Inspection(source,task,quick:quick)
        DispatchQueue.global(qos:.utility).async {check.run()}
        return check.progress
    }
    func startFormat(task:FSTask,options:FSTaskOptions) throws -> Progress {throw posix(ENOTSUP)}
}

private final class Inspection:@unchecked Sendable {
    let progress=Progress(totalUnitCount:1)
    private let access:BlockAccess
    private let task:FSTask
    private let quick:Bool
    init(_ access:BlockAccess,_ task:FSTask,quick:Bool){self.access=access;self.task=task;self.quick=quick}
    func run(){
        do{
            let name=try access.identify()
            var device=try access.callbacks(writable:false)
            do{
                var ptr:OpaquePointer?
                try checked(db_mount(&device,name.key,nil,1,&ptr))
                defer{db_drop(ptr)}
                try checked(quick ? db_readable(ptr):db_preflight(ptr))
                try checked(db_finish(ptr))
            }catch{
                // An interruption can leave a partially written root or MFT.
                // Validate the authenticated before-images without publishing
                // changes. Restoration is deferred to a fresh writable mount.
                guard quick,access.resource.writeScope != .protected,
                      let store=try? AccessStore(),store.policy(name.key) == .automatic else{throw error}
                try checked(db_review(&device,name.key,store.directory.path))
                task.logMessage("A verified interrupted transaction requires recovery on activation.")
            }
            progress.completedUnitCount=1
            task.logMessage(quick ? "Root directory is readable. Write permission requires a separate audit.":"DiskBridge NTFS consistency checks completed without writing.")
            task.didComplete(error:nil)
        }catch{
            task.logMessage("DiskBridge could not confirm this volume is safe to write. No repairs attempted.")
            task.didComplete(error:error)
        }
    }
}
