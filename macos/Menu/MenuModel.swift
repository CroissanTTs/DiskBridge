// SPDX-License-Identifier: MIT
import Foundation

enum MenuAction:Sendable,Equatable {
    case open(TrayVolume),permit(TrayVolume,Bool),eject([TrayVolume])
    case protectEvents(TrayVolume)
    case tools,settings,refresh,quit
    #if DISKBRIDGE_DIRECT
    case automatic,privacy,background
    #endif
}


struct MenuRow:Sendable,Equatable {
    var title:String
    var action:MenuAction?
    var symbol:String?
    var indent:Int=0
    var shortcut:String=""
    var separator:Bool=false
}

enum MenuModel {
    private static func enabled(_ module:ModuleReport?)->Bool{
        guard let module else{return false}
        return module.enabled && module.installed && module.locationMatches && module.groupAvailable && !module.otherNTFS
    }
    static func summary(_ volumes:[TrayVolume],module:ModuleReport?,failed:Bool)->String{
        let intro:String
        if module?.otherNTFS==true {intro="检测到其他 NTFS 驱动。请先检查文件系统扩展，避免重复接管。"}
        else if !enabled(module) {intro="请在“文件系统扩展”中确认已启用“盘桥 NTFS”。"}
        else {intro="盘桥 NTFS 已启用。外接 NTFS 数据卷通过检查后可在 Finder 直接保存，无需选盘。"}
        if failed{return intro+"\n\n无法读取设备列表，请在菜单栏刷新设备。"}
        let ntfs=volumes.filter{$0.format=="NTFS"}
        if ntfs.isEmpty{return intro+"\n\n暂无外接 NTFS 卷。"}
        var lines=ntfs.prefix(6).map {v in
            [String(v.name.prefix(28)),v.mode,v.tip].compactMap{$0}.joined(separator:"  ·  ")
        }
        if ntfs.count>6 {lines.append("其余 \(ntfs.count-6) 个卷请在菜单栏查看。")}
        return intro+"\n\n"+lines.joined(separator:"\n")
    }
    static func rows(_ volumes:[TrayVolume],module:ModuleReport?,checking:Bool,failed:Bool,working:Bool) -> [MenuRow] {
        var rows=[MenuRow]()
        func add(_ title:String,_ action:MenuAction?=nil,_ symbol:String?=nil,indent:Int=0,shortcut:String="") {
            rows.append(MenuRow(title:title,action:working ? nil:action,symbol:symbol,indent:indent,shortcut:shortcut))
        }
        func separate(){rows.append(MenuRow(title:"",separator:true))}
        add("打开菜单",.tools,"macwindow",shortcut:"o")
        separate()
        if failed {add("无法读取设备列表",nil,"exclamationmark.triangle")}
        else if volumes.isEmpty { add(checking ? "正在检查硬盘…":"暂无外接硬盘",nil,"externaldrive") }
        for disk in Set(volumes.map(\.child.whole)).sorted(){
            let all=volumes.filter{$0.child.whole==disk}
            for v in all {
                let name=v.name.count>28 ? String(v.name.prefix(26))+"…":v.name
                let title=[name,v.format,v.mode].filter{!$0.isEmpty}.joined(separator:"  ·  ")
                add(title,v.mounted ? .open(v):nil,v.readOnly && v.mounted ? "externaldrive.badge.lock":"externaldrive")
                if let tip=v.tip {add(tip,indent:1)}
                if v.canProtectEvents(module) {
                    add("在 Windows 隐藏 .fseventsd…",.protectEvents(v),"eye.slash",indent:1)
                }
                if v.grantAllowed(module){
                    add("恢复自动写入…",.permit(v,true),"pencil",indent:1)
                }else if v.session?.nextWrite==true {
                    add("设为只读…",.permit(v,false),"lock",indent:1)
                }
            }
            if all.contains(where:\.mounted) {
                add("安全推出整盘…",.eject(all),"eject")
            }
            separate()
        }
        if volumes.isEmpty{separate()}
        if let module, module.otherNTFS {
            add("检测到其他 NTFS 驱动",nil,"exclamationmark.triangle")
        }
        let enabled=Self.enabled(module)
        add(enabled ? "盘桥 NTFS 已启用":"文件系统扩展…",.settings,enabled ? "checkmark.shield":"gearshape")
        add("刷新设备",.refresh,"arrow.clockwise",shortcut:"r")
        separate()
        add("退出盘桥",.quit,"power",shortcut:"q")
        return rows
    }
}
