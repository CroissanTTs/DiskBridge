// SPDX-License-Identifier: MIT
import AppKit

@MainActor final class Tray:NSObject,NSApplicationDelegate,NSMenuDelegate {
    private let status=NSStatusBar.system.statusItem(withLength:NSStatusItem.squareLength)
    private let menu=NSMenu()
    private var volumes:[TrayVolume]=[]
    private var module:ModuleReport?
    private var checking=true
    private var failed=false
    private var working=false
    private var generation=0
    private var rendered=[MenuRow]()
    private var renderedBusy=false

    func applicationDidFinishLaunching(_ notification:Notification) {
        let icon=NSImage(size:NSSize(width:19,height:18),flipped:true){_ in
            let path=NSBezierPath()
            path.lineWidth=2.1
            path.lineCapStyle = .round
            path.move(to:.init(x:2.5,y:10.6))
            path.curve(to:.init(x:16.5,y:10.6),controlPoint1:.init(x:2.5,y:0),controlPoint2:.init(x:16.5,y:0))
            path.move(to:.init(x:6.5,y:10.6))
            path.curve(to:.init(x:12.5,y:10.6),controlPoint1:.init(x:6.5,y:5.6),controlPoint2:.init(x:12.5,y:5.6))
            for x in [2.0,11.8]{
                path.move(to:.init(x:x,y:14.4))
                path.line(to:.init(x:x+5.2,y:14.4))
            }
            NSColor.black.setStroke()
            path.stroke()
            return true
        }
        icon.isTemplate=true
        status.button?.image=icon
        status.button?.toolTip="盘桥"
        status.button?.setAccessibilityLabel("盘桥")
        status.menu=menu
        menu.autoenablesItems=false
        menu.delegate=self
        let center=NSWorkspace.shared.notificationCenter
        for name in [NSWorkspace.didMountNotification,NSWorkspace.didUnmountNotification,NSWorkspace.didRenameVolumeNotification,NSWorkspace.didWakeNotification]{
            center.addObserver(self,selector:#selector(changed(_:)),name:name,object:nil)
        }
        render()
        refresh()
    }

    @objc private func changed(_ notification:Notification){refresh(delay:400)}
    private func refresh(delay:Int=0){
        generation &+= 1
        let ticket=generation
        checking=true
        Task {
            if delay>0{ try? await Task.sleep(for:.milliseconds(delay)) }
            guard ticket==generation else{return}
            let report=try? await ModuleReport.inspect()
            let records=await Task.detached(priority:.utility){try? Catalog.snapshots()}.value
            guard ticket==generation else{return}
            volumes=records ?? []
            module=report
            failed=records==nil
            checking=false
            let active=volumes.filter(\.mounted).count
            status.button?.toolTip=active>0 ? "盘桥 · 已挂载 \(active) 个卷":"盘桥"
            render()
        }
    }

    func menuWillOpen(_ menu:NSMenu){
        // Extension approvals and unmounted devices do not always send volume events.
        if !working && !checking {refresh()}
    }

    func menuNeedsUpdate(_ menu:NSMenu){
        render()
    }
    private func add(_ title:String,_ action:MenuAction?=nil,_ symbol:String?=nil,indent:Int=0,shortcut:String="") {
        let item=NSMenuItem(title:title,action:action==nil ? nil:#selector(performAction(_:)),keyEquivalent:shortcut)
        item.target=self
        item.representedObject=action
        item.isEnabled=action != nil && !working
        item.indentationLevel=indent
        if let symbol {
            let image=NSImage(systemSymbolName:symbol,accessibilityDescription:nil)
            image?.size=NSSize(width:16,height:16)
            item.image=image
        }
        menu.addItem(item)
    }
    private func render(){
        let rows=MenuModel.rows(volumes,module:module,checking:checking,failed:failed,working:working)
        guard rows != rendered || renderedBusy != working else{return}
        rendered=rows
        renderedBusy=working
        menu.removeAllItems()
        menu.addItem(.sectionHeader(title:working ? "盘桥 · 正在处理":"盘桥"))
        for row in rows {
            if row.separator {menu.addItem(.separator());continue}
            add(row.title,row.action,row.symbol,indent:row.indent,shortcut:row.shortcut)
        }
    }

    @discardableResult private func dialog(_ title:String,_ message:String,confirm:String?=nil)->Bool{
        let box=NSAlert()
        box.messageText=title
        box.informativeText=message
        if let confirm {
            box.alertStyle = .warning
            box.addButton(withTitle:"取消")
            box.addButton(withTitle:confirm)
        }else {box.addButton(withTitle:"好")}
        NSApp.activate()
        return box.runModal() == .alertSecondButtonReturn
    }
    private func run(_ operation:@escaping @Sendable () async throws ->String?) {
        guard !working else{return}
        working=true
        Task{
            do{
                if let message=try await operation(){dialog("盘桥",message)}
            }catch Companion.Failure.missing {
                dialog("未找到主界面","请将同一构建版本的 DiskBridgeTools.app 放到 DiskBridge.app 旁，再点击“打开菜单”。Finder 读写功能仍可独立使用。")
            }catch Companion.Failure.untrusted {
                dialog("未打开主界面","请确认两个应用的构建版本和签名相符，且文件完整。")
            }catch{
                let detail=(error as NSError).code==Int(ESTALE)
                    ? "硬盘或挂载状态已变化，请重新选择。"
                    : "请保持硬盘连接，关闭正在使用的文件后再试。\n\(error.localizedDescription)"
                dialog("操作未完成",detail)
            }
            working=false
            refresh()
        }
    }
    func applicationShouldHandleReopen(_ sender:NSApplication,hasVisibleWindows flag:Bool)->Bool{
        openMainWindow()
        return false
    }
    private func openMainWindow(){
        run{
            let app=try Companion.verified()
            try await MainActor.run{
                try requireValid(FileManager.default.fileExists(atPath:app.path),ENOENT)
            }
            try await Self.showTools(at:app)
            return nil
        }
    }
    private static func showTools(at url:URL) async throws {
        let options=NSWorkspace.OpenConfiguration()
        options.activates=true
        options.createsNewApplicationInstance=false
        let running=try await NSWorkspace.shared.openApplication(at:url,configuration:options)
        if running.isHidden {running.unhide()}
        running.activate(options:[.activateAllWindows])
    }
    @objc private func performAction(_ sender:NSMenuItem){
        guard !working,let action=sender.representedObject as? MenuAction else{return}
        switch action{
        case .refresh:refresh()
        case .quit:NSApp.terminate(nil)
        case .settings:
            if let url=URL(string:"x-apple.systempreferences:com.apple.ExtensionsPreferences?extensionPointIdentifier=com.apple.fskit.fsmodule"){
                NSWorkspace.shared.open(url)
            }
        case .tools:openMainWindow()
        case let .open(v):
            run {
                let current=try Catalog.refresh(v)
                try await MainActor.run{
                    try requireValid(current.mounted && NSWorkspace.shared.open(URL(fileURLWithPath:current.mount,isDirectory:true)),EIO)
                }
                return nil
            }
        case let .protectEvents(v):
            guard dialog("在「\(v.name)」隐藏系统事件目录？",
                "为根目录下的 .fseventsd 设置 Windows 隐藏属性，并在里面新增一份防误删说明。已有文件会保留。开启“显示隐藏的项目”时仍可见。",
                confirm:"隐藏并写入说明") else{return}
            run {
                let report=try await ModuleReport.inspect()
                let now=try Catalog.refresh(v)
                guard let s=now.session,now.canProtectEvents(report) else{throw posix(ESTALE)}
                do{
                    let added=try Selection(now.child.device,now.mount).protectEvents(s.token)
                    return added ? "已隐藏 .fseventsd，并写入防误删说明。":"已确认隐藏属性和防误删说明。"
                } catch let e as NSError where e.domain==NSPOSIXErrorDomain && e.code==Int(ENOENT){
                    return "未找到可确认的 .fseventsd 系统目录。盘桥不会代替 macOS 创建它。"
                } catch let e as NSError where e.domain==NSPOSIXErrorDomain && e.code==Int(EEXIST){
                    return "目录内已有一份内容不同的同名文件，已保留原件并停止操作。"
                }
            }
        case let .permit(v,enable):
            let title=enable ? "允许下次写入「\(v.name)」？":"撤销「\(v.name)」的写入授权？"
            let body=enable ? "仅限已有完整备份的测试卷。授权会保留到主动撤销。请先关闭文件，安全推出整块盘再重新连接。":"当前挂载的权限保持不变。安全推出整块盘并重新连接后，盘桥将按只读方式挂载。"
            guard dialog(title,body,confirm:enable ? "已备份，允许写入":"撤销授权") else{return}
            run{
                let report=try await ModuleReport.inspect()
                let current=try Catalog.refresh(v)
                guard let s=current.session, enable ? current.grantAllowed(report):s.nextWrite else{throw posix(ESTALE)}
                _=try Selection(current.child.device,current.mount).update(s.token,allow:enable)
                return "授权已更新。请安全推出整盘并重新连接。"
            }
        case let .eject(v):
            let names=v.filter(\.mounted).map(\.name).joined(separator:"、")
            guard dialog("安全推出整块硬盘？","将推出 \(names)。请先关闭相关文件，等待校验和推出完成后再拔线。",confirm:"安全推出") else {return}
            run{
                try Catalog.eject(v)
                return "整盘已安全推出，可以断开连接。"
            }
        }
    }
}

