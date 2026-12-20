// SPDX-License-Identifier: MIT
import Foundation

@main struct PanelChecks {
    static func main() throws {
        var a = TrayVolume(child: Partition(whole: "disk7", device: "disk7s1", apfs: false),
            connection: 10, media: 11, name: "外接 Data", mount: "/Volumes/Data", format: "NTFS",
            readOnly: true, blocked: false, session: nil, mountedBy: "ntfs")
        a.partitionBytes = 512109121536
        let b = TrayVolume(child: Partition(whole: "disk7", device: "disk7s2", apfs: false),
            connection: 10, media: 12, name: "存档", mount: "/Volumes/存档", format: "exFAT",
            readOnly: false, blocked: false, session: nil, mountedBy: "exfat")
        var view = ProgressView(a)
        precondition(view.apply("checking\t") && view.apply("acquiring\t") && view.apply("ready\t/Volumes/Data"))
        let v = view.volume
        let actions: [MenuAction] = [.automatic, .open(v), .eject([v]), .refresh, .quit]
        func panel(_ volumes: [TrayVolume], _ actions: [MenuAction]) -> QuickState {
            QuickState(volumes: volumes, actions: actions, enabled: true, checking: false, failed: false, message:"")
        }
        let active = panel([v],actions)
        precondition(active.entries[0].subtitle == "NTFS · 512 GB")
        precondition(active.entries[0].name == "外接 Data" && active.entries[0].status == "可读写")
        precondition(active.entries[0].open == .open(v) && active.entries[0].eject == .eject([v]))
        precondition(active.automatic && active.can(.automatic) && !active.can(.open(a)))
        let report = EjectReport(v, reason: .inUse, apps: ["WPS Office"])
        func withReport(_ devices: [TrayVolume]) -> QuickState {
            QuickState(volumes: devices, actions: actions, enabled: true, checking: false, failed: false,
                       message: "", reports: [v.connection: report])
        }
        precondition(withReport([v,b]).entries.map(\.report) == [report, nil])
        precondition(active.entries[0].report == nil)
        var other = v
        other.media += 1
        precondition(withReport([other]).entries[0].report == nil)
        other = v
        other.connection += 1
        precondition(withReport([other]).entries[0].report == nil)
        var inUse = v
        inUse.directTip = .filesBusy
        precondition(withReport([inUse]).entries[0].tip == nil)
        guard withReport([inUse]).entries[0].writable else {
            print("FAIL a busy file alone does not change the read-write state")
            exit(1)
        }
        inUse.directTip = .saveFailed
        precondition(!withReport([inUse]).entries[0].writable)
        precondition(withReport([inUse]).entries[0].tip == Phrase.saveFailed.simplified)
        print("PASS failure time and apps are scoped to one attachment and preserve critical warnings")
        let mixed = panel([v,b],[.eject([v,b]),.open(b)])
        precondition(mixed.entries[0].eject == nil && mixed.entries[1].eject == .eject([v,b]))
        precondition(mixed.entries.last?.multiple == true && !mixed.can(.automatic))
        precondition(mixed.entries[0].open == nil && mixed.entries[1].open == .open(b))
        precondition(mixed.entries[1].subtitle == "exFAT")
        precondition(panel([v,b],actions).entries.allSatisfy {$0.eject == nil})
        precondition(panel([a],actions).entries.first?.open == nil)
        precondition(panel([a],actions).entries.first?.eject == nil)
        precondition(panel([a],[.open(a)]).entries.first?.status == "只读")
        precondition(view.apply("verifying\t") && view.apply("verifiedGiB\t128"))
        let verify = panel([view.volume],[])
        precondition(!verify.can(.quit) && verify.entries[0].eject == nil && verify.entries[0].open == nil)
        precondition(verify.entries[0].status.contains("128 GiB") && verify.entries[0].status.contains("请勿拔盘"))
        precondition(panel([],[]).entries.isEmpty)
        let stale = QuickState(volumes:[v], actions:actions, enabled:true, checking:false,
                               failed:true, message:"")
        precondition(stale.entries[0].status == "待刷新" && !stale.entries[0].writable)
        precondition(stale.entries[0].open == nil && stale.entries[0].eject == nil)
        precondition(!stale.can(.open(v)) && !stale.can(.eject([v])) && stale.can(.refresh))
        precondition(stale.message.contains("刷新") && !stale.message.contains("可读写"))
        let stalled = QuickState(volumes:[view.volume], actions:[], enabled:false, checking:false,
                                 failed:true, message:"请保持连接")
        precondition(stalled.entries[0].status.contains("请勿拔盘") && stalled.message.contains("请保持连接"))
        print("PASS compact drive status, volume size, stale actions, shared eject, busy and verification states")
    }
}
