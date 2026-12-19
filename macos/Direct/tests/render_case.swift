// SPDX-License-Identifier: MIT
// Render only synthetic volume states in an unshown window. No catalog,
// launch agent, volume operation or status item is constructed.
import AppKit

@MainActor private final class Backdrop: NSView {
    override func draw(_ dirtyRect: NSRect) {
        NSColor.windowBackgroundColor.setFill()
        bounds.fill()
    }
}

@main struct PanelRenderCases {
    @MainActor static func main() throws {
        _ = NSApplication.shared
        NSApp.setActivationPolicy(.prohibited)
        let args = CommandLine.arguments
        precondition(args.count == 3 || args.count == 4)
        let version = args.count == 4 ? args[3] : "Disk Bridge"
        let output = URL(fileURLWithPath: args[2], isDirectory: true)
        let logo = NSImage(contentsOfFile: args[1])!
        var ready = TrayVolume(child: Partition(whole:"disk5",device:"disk5s1",apfs:false),
            connection:101,media:102,name:"Data",mount:"/Volumes/Data",format:"NTFS",
            readOnly:false,blocked:false,session:nil,mountedBy:"nfs")
        ready.partitionBytes=512109121536
        let long = TrayVolume(child: Partition(whole:"disk5",device:"disk5s2",apfs:false),
            connection:101, media:103,name:"外景素材・十二月精剪版本备份与文档 Archive 2026", mount:"/Volumes/Test",
            format:"exFAT", readOnly:false, blocked:false,session:nil,mountedBy:"exfat",
            partitionBytes:240000000000)
        var readOnly = ready
        readOnly.readOnly=true
        readOnly.directTip="请在完全磁盘访问权限中开启 DiskBridge Access"
        var progress = ProgressView(readOnly)
        for update in ["checking\t","acquiring\t","ready\t/Volumes/Data","verifying\t","verifiedGiB\t128"] {
            precondition(progress.apply(update))
        }
        let busy = progress.volume
        var access = EntryAccess()
        var response = ProgressView(readOnly)
        for update in ["checking\t","acquiring\t","endpoint\t456","ready\t/Volumes/Data"] {
            precondition(response.apply(update))
        }
        precondition(access.begin(response))
        access.finish(.denied)
        guard let denied = access.warning else { preconditionFailure("network hint") }
        let states:[(String,[TrayVolume])] = [("ready",[ready]), ("empty",[]), ("multiple",[ready,long]),
            ("stale",[ready]), ("privacy",[readOnly]), ("verifying",[busy]), ("scroll",Array(repeating:long,count:7)), ("trial",[ready]), ("network",[ready])]
        for style: NSAppearance.Name in [.aqua, .darkAqua] {
            let tone = style == .aqua ? "light" : "dark"
            NSApp.appearance=NSAppearance(named:style)
            for (name, volumes) in states {
                let checking = name == "verifying"
                var actions: [MenuAction] = [.quit,.automatic,.refresh,.tools]
                actions += volumes.map { .open($0) }
                if !volumes.isEmpty { actions.append(.eject(volumes)) }
                if name == "privacy" { actions.append(.privacy) }
                if checking { actions=[] }
                let state = QuickState(volumes:volumes, actions:actions, enabled:name != "empty",
                                       checking:false, failed:name=="stale", message:name=="network" ? denied : "")
                let panel = QuickPanel(trial:name == "trial",icon:logo, version:version)
                panel.present(state)
                let frame = panel.view.bounds
                precondition(frame.width==334 && frame.height<550)
                let window = NSWindow(contentRect:frame,styleMask:.borderless,backing:.buffered,defer:false)
                window.isReleasedWhenClosed=false
                window.appearance=NSApp.appearance
                let bg = Backdrop(frame:frame)
                window.contentView=bg
                bg.addSubview(panel.view)
                bg.layoutSubtreeIfNeeded()
                let rep=bg.bitmapImageRepForCachingDisplay(in:frame)!
                bg.cacheDisplay(in: frame, to:rep)
                let png = rep.representation(using:.png,properties:[:])!
                try png.write(to:output.appendingPathComponent("\(name)-\(tone).png"))
                var events=[QuickPanel.Event]()
                var foundNetworkHint=false
                panel.send = { events.append($0) }
                func visit(_ v:NSView) {
                    if let label=v as? NSTextField, label.stringValue==denied {
                        foundNetworkHint=true
                        precondition(label.bounds.height>20)
                    }
                    if let b=v as? NSButton, b.isEnabled && b.toolTip != nil { b.performClick(nil) }
                    if let t=v as? NSSwitch {
                        precondition(t.isEnabled == !checking && (t.state == .on) == state.automatic)
                    }
                    for sub in v.subviews { visit(sub) }
                }
                visit(panel.view)
                precondition(foundNetworkHint == (name=="network"))
                precondition(events.contains(.menu))
                guard events.filter({ $0 == .command(.tools) }).count == (checking ? 0 : 1)
                else {
                    print("FAIL Expected one settings entry in the idle panel and none while verifying")
                    exit(1)
                }
                if checking { precondition(events == [.menu]) }
                if name == "ready" {
                    for a in [MenuAction.quit,.refresh,.open(ready),.eject(volumes)] {
                        precondition(events.filter { $0 == .command(a) }.count == 1)
                    }
                }
                if name == "multiple" {
                    precondition(events.filter { $0 == .command(.eject(volumes)) }.count == 1)
                }
                if name == "stale" {
                    precondition(events.contains(.command(.refresh)) && !events.contains(.command(.open(ready))))
                    precondition(!events.contains(.command(.eject(volumes))))
                }
                if name == "privacy" { precondition(events.contains(.command(.privacy))) }
                panel.view.removeFromSuperview()
                window.close()
            }
        }
        print("PASS 18 light/dark native render cases and active, multi-volume, permission, quit and busy controls")
    }
}
