// SPDX-License-Identifier: MIT
import Foundation

enum MenuAction:Sendable,Equatable {
    case open(TrayVolume),permit(TrayVolume,Bool),eject([TrayVolume])
    case protectEvents(TrayVolume)
    case tools,settings,refresh,quit
    #if DISKBRIDGE_DIRECT
    case automatic,privacy,background
    case rename(TrayVolume, UInt64)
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
    static func rows(_ volumes:[TrayVolume],module:ModuleReport?,checking:Bool,failed:Bool,working:Bool,
                     language: AppLanguage = .simplified,
                     details: ((TrayVolume) -> [String])? = nil) -> [MenuRow] {
        var rows=[MenuRow]()
        func add(_ title:String,_ action:MenuAction?=nil,_ symbol:String?=nil,indent:Int=0,shortcut:String="") {
            rows.append(MenuRow(title:title,action:working ? nil:action,symbol:symbol,indent:indent,shortcut:shortcut))
        }
        func separate(){rows.append(MenuRow(title:"",separator:true))}
        add(language(.menu),.tools,"macwindow",shortcut:"o")
        separate()
        if failed {add(language(.listingFailed),nil,"exclamationmark.triangle")}
        else if volumes.isEmpty { add(language(checking ? .checkingDrives : .empty),nil,"externaldrive") }
        for disk in Set(volumes.map(\.child.whole)).sorted(){
            let all=volumes.filter{$0.child.whole==disk}
            for v in all {
                let name=v.name.count>28 ? String(v.name.prefix(26))+"…":v.name
                let title=[name,v.format,language(v.modeText)].filter{!$0.isEmpty}.joined(separator:"  ·  ")
                add(title,v.mounted ? .open(v):nil,v.readOnly && v.mounted ? "externaldrive.badge.lock":"externaldrive")
                if let details {
                    for line in details(v) { add(line,indent:1) }
                } else if let tip=v.tipText {add(language(tip),indent:1)}
                if v.canProtectEvents(module) {
                    add(language(.hideEvents),.protectEvents(v),"eye.slash",indent:1)
                }
                if v.grantAllowed(module){
                    add(language(.resumeWriting),.permit(v,true),"pencil",indent:1)
                }else if v.session?.nextWrite==true {
                    add(language(.makeReadOnly),.permit(v,false),"lock",indent:1)
                }
            }
            if all.contains(where:\.mounted) {
                add(language(.ejectAll),.eject(all),"eject")
            }
            separate()
        }
        if volumes.isEmpty{separate()}
        if let module, module.otherNTFS {
            add(language(.anotherDriver),nil,"exclamationmark.triangle")
        }
        #if DISKBRIDGE_DIRECT
        // The Direct app inserts its device and login actions at this row.
        add(language(.settings),.settings,"gearshape")
        #else
        let enabled=Self.enabled(module)
        add(enabled ? "盘桥 NTFS 已启用":"文件系统扩展…",.settings,enabled ? "checkmark.shield":"gearshape")
        #endif
        add(language(.refresh),.refresh,"arrow.clockwise",shortcut:"r")
        separate()
        #if DISKBRIDGE_DIRECT
        add(language(.quit),.quit,"power",shortcut:"q")
        #else
        add("退出盘桥",.quit,"power",shortcut:"q")
        #endif
        return rows
    }
}
