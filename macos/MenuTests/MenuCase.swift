// SPDX-License-Identifier: MIT
import Foundation

@main
struct MenuCase {
    @MainActor static func main()throws{
        if CommandLine.arguments.dropFirst()==["--inventory"]{
            let rows=try Catalog.snapshots()
            for v in rows{print(v.child.device,v.child.apfs,v.format,v.mode,v.session != nil)}
            return
        }
        let physical:[[String:Any]]=[
            ["DeviceIdentifier":"disk5","Partitions":[
                ["DeviceIdentifier":"disk5s1","Content":"EFI"],
                ["DeviceIdentifier":"disk5s2","Content":"Microsoft Reserved"],
                ["DeviceIdentifier":"disk5s3","Content":"Microsoft Basic Data"],
                ["DeviceIdentifier":"disk5s4","Content":"Apple_APFS"],
                ["DeviceIdentifier":"disk5s5","Content":"Windows Recovery"],
                ["DeviceIdentifier":"disk15s1","Content":"Microsoft Basic Data"]]],
            ["DeviceIdentifier":"disk42; open","Content":"Windows_NTFS"]]
        let all:[[String:Any]]=[
            ["DeviceIdentifier":"disk6","APFSPhysicalStores":[["DeviceIdentifier":"disk5s4"]],
             "APFSVolumes":[["DeviceIdentifier":"disk6s1"],["DeviceIdentifier":"disk6s8"]]],
            ["DeviceIdentifier":"disk8","APFSPhysicalStores":[["DeviceIdentifier":"disk0s2"]],
             "APFSVolumes":[["DeviceIdentifier":"disk8s1"]]]]
        let records=Catalog.children(physical,all)
        precondition(records.map(\.device)==["disk5s3","disk6s1","disk6s8"] && records.allSatisfy{$0.whole=="disk5"})
        precondition(!Catalog.validMount("/Volumes/../secret"))
        precondition(!Catalog.validMount("/Volumes/.."))
        precondition(!Catalog.validMount("/Volumes/abc\n"))
        precondition(Catalog.validMount("/Volumes/相册 🤖"))
        precondition(!Catalog.validMount("file:///etc"))
        let module=ModuleReport(installed:true,enabled:true,locationMatches:true,groupAvailable:true,otherNTFS:false)
        func session(_ reason:String="preference",_ permission:Bool=false)->AccessState{
            AccessState(bsd:"disk5s3",token:UUID().uuidString,identity:String(repeating:"a",count:64),
                mode:"read-only",reason:reason,recovery:nil,canGrant:true,nextWrite:permission,writing:false)
        }
        let grant=session()
        var volume=TrayVolume(child:records[0],connection:54,media:84,name:"旅行",mount:"/Volumes/旅行",
            format:"NTFS",readOnly:true,blocked:false,session:grant)
        precondition(volume.grantAllowed(module))
        var changed=volume
        changed.connection=55
        precondition(!volume.sameMount(as:changed))
        changed=volume
        changed.session=session()
        precondition(!volume.sameMount(as:changed))
        changed=volume
        changed.blocked=true
        precondition(!changed.grantAllowed(module))
        changed=volume
        changed.readOnly=false
        precondition(!changed.grantAllowed(module))
        volume.session=session("check:dirty")
        precondition(!volume.grantAllowed(module))
        volume.session=grant
        precondition(!volume.grantAllowed(nil))
        precondition(!volume.grantAllowed(ModuleReport(installed:true,enabled:true,locationMatches:true,groupAvailable:true,otherNTFS:true)))
        precondition(Catalog.cleanLabel("A\nB\u{202e}.jpg") == "A B .jpg")
        try noticeCase()
        try testMenu(module:module,volume:volume,apfs:records[1])
        print("Menu policy, physical children, stale connection, drive status and conflict checks OK")
    }

    @MainActor static func testMenu(module:ModuleReport, volume:TrayVolume, apfs:Partition) throws {
        let other=TrayVolume(child:apfs,connection:54,media:85,name:"Video",mount:"/Volumes/Video",format:"APFS",readOnly:false,blocked:false,session:nil)
        var rw=volume
        rw.readOnly=false
        let active=volume.session!
        rw.session=AccessState(bsd:active.bsd,token:active.token,identity:active.identity,mode:"read-write",reason:nil,
            recovery:nil,canGrant:false,nextWrite:true,writing:false)
        let summary=MenuModel.summary([rw,other],module:module,failed:false)
        precondition(summary.contains("旅行") && summary.contains("可读写") && !summary.contains("Video"))
        precondition(MenuModel.summary([volume],module:module,failed:false).contains("已设为只读"))
        precondition(MenuModel.summary([],module:module,failed:false).contains("无需选盘"))
        precondition(MenuModel.summary([],module:nil,failed:false).contains("文件系统扩展"))
        precondition(MenuModel.summary([],module:module,failed:true).contains("无法读取设备列表"))
        let automaticRows=MenuModel.rows([rw],module:module,checking:false,failed:false,working:false)
        precondition(automaticRows.contains{$0.title=="设为只读…" && $0.action == .permit(rw,false)})
        precondition(!automaticRows.contains{$0.title.contains("授权") || $0.title.contains("允许写入")})
        precondition(rw.canProtectEvents(module) && !volume.canProtectEvents(module) && !other.canProtectEvents(module))
        precondition(MenuModel.rows([rw],module:module,checking:false,failed:false,working:false)
            .contains {if case .protectEvents=$0.action{return true};return false})
        rw.blocked=true
        precondition(!rw.canProtectEvents(module))
        let both=[volume,other]
        let valid=try Catalog.validateEject(both,now:both.reversed())
        precondition(valid=="disk5")
        func rejects(_ now:[TrayVolume]) { precondition((try? Catalog.validateEject(both,now:now))==nil) }
        rejects([volume])
        rejects([volume,other,other])
        var old=other
        old.media += 1
        rejects([volume,old])
        old=other
        old.connection += 1
        rejects([volume,old])
        var busy=volume
        let s=volume.session!
        busy.session=AccessState(bsd:s.bsd,token:s.token,identity:s.identity,mode:s.mode,reason:s.reason,recovery:s.recovery,canGrant:true,nextWrite:false,writing:true)
        rejects([busy,other])
        let rows=MenuModel.rows(both,module:module,checking:false,failed:false,working:false)
        let open=rows.compactMap{ line in
            if case .open(let v)=line.action{return v.mount}
            return nil
        }
        precondition(rows.contains{$0.title=="恢复自动写入…" && $0.action == .permit(volume,true)})
        precondition(open==["/Volumes/旅行","/Volumes/Video"])
        precondition(rows.filter{ if case .permit(_ ,true)=$0.action{return true};return false }.count==1)
        precondition(rows.filter{ if case .eject(let batch)=$0.action{return batch.count==2};return false }.count==1)
        precondition(rows.filter{ if case .tools=$0.action{return true};return false }.count==1)
        let blocked=MenuModel.rows(both,module:nil,checking:false,failed:false,working:false)
        precondition(!blocked.contains{if case .permit(_ ,true)=$0.action{return true};return false})
        let refreshed=MenuModel.rows([other],module:module,checking:false,failed:false,working:false)
        precondition(!refreshed.contains{ if case .open(let v)=$0.action{return v.child==volume.child};return false })
        let removed=MenuModel.rows([],module:module,checking:false,failed:false,working:false)
        let checking=MenuModel.rows([],module:nil,checking:true,failed:false,working:false)
        let failed=MenuModel.rows([],module:nil,checking:false,failed:true,working:false)
        for items in [rows,blocked,refreshed,removed,checking,failed] {
            precondition(items.first?.title=="打开菜单" && items.first?.action == .tools)
            precondition(items.filter{$0.action == .tools}.count==1)
            precondition(items.first?.shortcut=="o" && items[1].separator)
        }
        let inFlight=MenuModel.rows(both,module:module,checking:false,failed:false,working:true)
        precondition(inFlight.allSatisfy{$0.action==nil})
        print("Open main window is the first, unique command with and without disks OK")
        precondition(removed.contains{$0.title=="暂无外接硬盘"})
        precondition(!removed.contains{ if case .eject=$0.action{return true};return false })
        let url=URL(fileURLWithPath:"/Applications/DiskBridge.app",isDirectory:true)
        precondition(Companion.location(host:url).path=="/Applications/DiskBridgeTools.app")
        precondition((try? Companion.verified(host:url,info:[:]))==nil)
        print("Menu actions, optional helper, hot swap and whole-disk guards OK")
    }
}
