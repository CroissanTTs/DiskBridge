// SPDX-License-Identifier: MIT
import Foundation

@main
struct DirectCheck {
    static func ejectMessages() {
        func drive(_ name: String, _ whole: UInt64, _ media: UInt64, _ disk: String,
                   mounted: Bool = true, partition: String = "s1") -> TrayVolume {
            TrayVolume(child: .init(whole: disk, device: disk + partition, apfs: false),
                       connection: whole, media: media, name: name, mount: mounted ? "/Volumes/" + name : "",
                       format: "NTFS", readOnly: true, blocked: false, session: nil, mountedBy: mounted ? "ntfs" : nil)
        }
        let target = drive("Example", 111, 112, "disk91")
        let sibling = drive("Sibling", 111, 113, "disk91", partition: "s2")
        let cases: [([TrayVolume]?, Bool)] = [
            ([], true), ([drive("Other", 211, 212, "disk92")], true),
            ([drive("Example", 111, 112, "disk91", mounted: false)], true),
            ([target], false), ([drive("New Name", 111, 112, "disk91")], false),
            ([sibling], false), ([drive("EXAMPLE", 311, 312, "disk93")], false),
            ([drive("Other", 411, 412, "disk91")], false), (nil, false)
        ]
        for group in [[target], [target, sibling]] {
            let text: Phrase = group.count > 1 ? .ejected : .diskEjected(target.name)
            for (snapshot, keep) in cases {
                var notice = DriveNotice(text, ejected: group)
                notice.reconcile(snapshot)
                precondition(notice.text == (keep ? text : nil))
                notice.reconcile([])
                precondition(notice.text == (keep ? text : nil))
            }
            for warning: Phrase in [.lostConnection, .interrupted, .labelUnverified] {
                var notice = DriveNotice(text, ejected: group)
                notice = DriveNotice(warning)
                notice.reconcile([target])
                notice.reconcile(nil)
                precondition(notice.text == warning)
            }
        }
        print("PASS 24 single and multi-volume eject notices, remounts, unavailable inventory and unrelated warnings")
    }
    static func main() throws {
        ejectMessages()
        guard !Phrase.notEjected.simplified.contains("占用") else {
            print("FAIL an unknown eject failure must not blame an open file")
            exit(1)
        }
        func sample(_ id: UInt64 = 41, _ drive: UInt64 = 31, driver: String = "ntfs",
                    readOnly: Bool = true, blocked: Bool = false) -> TrayVolume {
            TrayVolume(child: Partition(whole: "disk7", device: "disk7s1", apfs: false),
                connection: drive, media: id, name: "测试", mount: "/Volumes/测试", format: "NTFS",
                readOnly: readOnly, blocked: blocked, session: nil, mountedBy: driver)
        }
        var schedule = Connections()
        let d = sample()
        var setup = SetupDrives()
        setup.observe([])
        precondition(!setup.available && !setup.shouldOffer)
        setup.observe([sample(blocked: true), sample(driver: "nfs"), sample(driver: "volisle"),
                       sample(readOnly: false), sample(0), sample(14, 14)])
        precondition(!setup.available && !setup.shouldOffer)
        setup.observe([d, d, sample(43)])
        precondition(setup.available && setup.shouldOffer)
        setup.acknowledge()
        precondition(setup.available && !setup.shouldOffer)
        setup.invalidate()
        precondition(!setup.available && !setup.shouldOffer)
        // A temporary gap, rename or another partition on the same physical
        // connection must not re-prompt. A new IOKit connection can.
        setup.observe([sample(60, d.connection)])
        precondition(setup.available && !setup.shouldOffer)
        setup.observe([sample(60, 73)])
        precondition(setup.shouldOffer)
        setup.observe([d, sample(60, 73), sample(74, 80)])
        setup.acknowledge()
        setup.observe([sample(74, 80)])
        precondition(!setup.shouldOffer)
        print("PASS eligible physical connections, blocked/foreign volumes, duplicate mounts, multiple partitions and replug")
        precondition(schedule.admit([d], enabled: false).isEmpty)
        for v in [sample(0), sample(41, 0), sample(driver: "diskbridgentfs"), sample(driver: "volisle"),
                  sample(driver: "nfs"), sample(readOnly: false), sample(blocked: true)] {
            precondition(schedule.admit([v], enabled: true).isEmpty)
        }
        precondition(schedule.admit([d, d], enabled: true) == [d])
        precondition(schedule.admit([d], enabled: true).isEmpty)
        precondition(schedule.admit([sample(43)], enabled: true) == [sample(43)])
        precondition(schedule.admit([sample(43, 42)], enabled: true) == [sample(43, 42)])
        schedule.retry()
        precondition(schedule.admit([d], enabled: true) == [d])

        let other=sample(50, 49)
        precondition(schedule.admit([other], enabled: true) == [other])
        schedule.retry([Attachment(d)])
        precondition(schedule.admit([other,d], enabled: true) == [d])
        var next = Connections()
        var twin = TrayVolume(child: Partition(whole: "disk30", device: "disk30s12", apfs: false),
            connection: 55, media: 56, name: "测试", mount: "/Volumes/测试 1", format: "NTFS",
            readOnly: true, blocked: false, session: nil, mountedBy: "ntfs")
        // A replacement may reuse a BSD number while the old worker is still exiting.
        let pending = Connections.waiting([other, twin], serving: [d])
        precondition(pending == [twin])
        precondition(next.admit(pending, enabled: true) == [twin])
        precondition(next.admit(Connections.waiting([other, twin], serving: []), enabled: true) == [other])
        precondition(next.admit([other, twin], enabled: true).isEmpty)
        let candidates = Catalog.children([["DeviceIdentifier": "disk30", "Partitions": [
            ["DeviceIdentifier": "disk30s12", "Content": "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7"],
            ["DeviceIdentifier": "disk30s13", "Content": "Windows_NTFS"],
            ["DeviceIdentifier": "disk30s14", "Content": "EFI"]]]], [])
        precondition(candidates.map(\.device) == ["disk30s12", "disk30s13"])
        next.retry()
        twin = TrayVolume(child: candidates[1], connection: 55, media: 57, name: "资料",
            mount: "/Volumes/资料", format: "NTFS", readOnly: true, blocked: false, session: nil, mountedBy: "ntfs")
        precondition(next.admit([pending[0], twin], enabled: true) == [pending[0], twin])
        precondition(Connections.waiting([pending[0], twin], serving: [twin]) == [pending[0]])
        // One transient native unmount refusal can be retried. A failed
        // safety check or a post-write failure must never cause a retry.
        next.retry()
        precondition(next.admit([d], enabled: true) == [d])
        var occupied = ProgressView(d)
        precondition(occupied.apply("checking\t") && occupied.apply("acquiring\t"))
        precondition(occupied.apply("failed\t16 busy: Resource busy"))
        precondition(next.retryNativeBusy(occupied))
        precondition(next.admit([d], enabled: true) == [d])
        precondition(!next.retryNativeBusy(occupied))
        precondition(next.admit([d], enabled: true).isEmpty)
        for message in ["30 preflight: read only", "16 journal review: busy", "5 final flush", "13 access: denied"] {
            next.retry()
            precondition(next.admit([d], enabled: true) == [d])
            var blocked = ProgressView(d)
            precondition(blocked.apply("checking\t") && blocked.apply("failed\t" + message))
            precondition(!next.retryNativeBusy(blocked))
            precondition(next.admit([d], enabled: true).isEmpty)
        }
        var view = ProgressView(d)
        precondition(!view.canOpen && !view.canEject)
        precondition(!view.apply("ready\t/Volumes/../System") && !view.canOpen)
        precondition(view.apply("checking\t") && view.apply("acquiring\t"))
        precondition(view.apply("ready\t/Volumes/测试 1") && view.canOpen && view.canEject)
        precondition(view.volume.mount == "/Volumes/测试 1" && !view.volume.readOnly)
        guard view.backgroundWarning(workerFailed: true) != nil else {
            print("FAIL a hidden app must signal an unexpected worker exit after mount")
            exit(1)
        }
        for (value, hint) in [("changed", Phrase.ejectChanged), ("unknown", .ejectUnknown),
                              ("denied", .ejectDenied), ("unexpected detail", .ejectUnknown)] {
            var blocked = view
            guard blocked.apply("busy\t" + value), blocked.hint == hint, blocked.canOpen else {
                print("FAIL an unmount refusal is not always a file in use")
                exit(1)
            }
        }
        precondition(view.apply("busy\tin-use") && view.canOpen && view.hint == .filesBusy)
        precondition(view.backgroundWarning() == nil)
        precondition(view.apply("verifying\t") && !view.canOpen && !view.canEject && !view.mayUnplug)
        precondition(!view.apply("ready\t/Volumes/a"))
        precondition(view.apply("verifiedGiB\t1") && view.verifiedGiB == 1)
        precondition(!view.apply("verifiedGiB\t-1") && !view.apply("verifiedGiB\t0"))
        precondition(view.apply("verifiedGiB\t128") && view.status.simplified.contains("128 GiB"))
        precondition(!view.apply("verifiedGiB\t129 /Volumes/Data"))
        var interrupted = view
        precondition(interrupted.apply("interrupted\t") && !interrupted.mayUnplug)
        precondition(interrupted.backgroundWarning()?.simplified.contains("保存") == true)
        precondition(interrupted.terminal && interrupted.hint?.simplified.contains("保存") == true)
        precondition(!interrupted.apply("ejected\t"))
        precondition(view.apply("ejected\t") && view.mayUnplug)
        precondition(view.backgroundWarning() == nil)
        precondition(!view.apply("failed\t5 disk"))
        var check = ProgressView(d)
        precondition(!check.apply("endpoint\t1"))
        precondition(check.apply("checking\t") && check.apply("acquiring\t"))
        for value in ["", "0", "-1", "01", "1\n", "18446744073709551616"] {
            precondition(!check.apply("endpoint\t" + value))
        }
        precondition(check.apply("endpoint\t456") && check.endpoint == 456)
        precondition(!check.apply("endpoint\t457"))
        let full = String(repeating: "备", count: 32)
        precondition(VolumeLabel.valid(full) && VolumeLabel.valid(String(repeating: "🌉", count: 16)))
        for bad in ["", " ", full + "1", "abc.", "-a", ".a", " a", "a ", "a/b", "a:b", "a,b",
                    "?", "x\nx", "A\0B", "a\u{202e}b", "\u{200b}", "A\\B", "A<B", "*", "a|b", "\""] {
            precondition(!VolumeLabel.valid(bad))
            precondition(VolumeLabel.command(from: "A", to: bad) == nil)
        }
        precondition(VolumeLabel.command(from: "A", to: "A") == nil)
        let frame = VolumeLabel.command(from: "Old", to: "资料备份 2026")!
        let head = [UInt8(110), 3, 17] + Array("Old资料备份 2026".utf8)
        precondition(frame.count == 195 && frame.starts(with: head) && frame.dropFirst(head.count).allSatisfy { $0 == 0 })
        precondition(VolumeLabel.command(from: "", to: full)?.count == 195)
        precondition(VolumeLabel.command(from: full, to: String(repeating: "名", count: 32))?.count == 195)
        precondition(VolumeLabel.matches("新盘", mount: "/Volumes/新盘 2"))
        precondition(VolumeLabel.matches("é", mount: "/Volumes/e\u{301}"))
        for path in ["/Volumes/旧盘", "/Volumes/新盘 0", "/Volumes/新盘 01", "/Volumes/新盘/", "/tmp/新盘"] {
            precondition(!VolumeLabel.matches("新盘", mount: path))
        }
        var renamed = check
        precondition(!renamed.apply("label\tUnsafe:Name") && renamed.apply("label\t"))
        precondition(renamed.label == "" && !renamed.apply("label\tOld"))
        precondition(renamed.apply("ready\t/Volumes/Untitled 1") && renamed.canRename)
        precondition(!renamed.apply("renaming\t") && !renamed.apply("renamed\t/Volumes/New"))
        precondition(renamed.apply("busy\tin-use") && renamed.canRename)
        precondition(renamed.apply("verifying\t") && !renamed.canRename && renamed.apply("renaming\t"))
        precondition(!renamed.apply("ejected\t") && !renamed.apply("renamed\t/tmp/New"))
        var offline = renamed
        precondition(offline.apply("renameOffline\t") && offline.terminal && !offline.mayUnplug)
        precondition(renamed.apply("renamed\t/Volumes/New") && renamed.terminal && !renamed.mayUnplug)
        precondition(renamed.restoredPath == "/Volumes/New" && !renamed.apply("ready\t/Volumes/New"))
        print("PASS label policy, pipe frame, unlabelled media, collision suffix and distinct restore outcomes")
        precondition(check.apply("ready\t/Volumes/测试") && !check.apply("endpoint\t458"))
        precondition(!check.canRename && !check.apply("label\tOld"))
        var gate = EntryAccess()
        precondition(gate.begin(check) && !gate.begin(check))
        gate.finish(.changed)
        precondition(!gate.begin(view) && gate.begin(check))
        gate.finish(.denied)
        precondition(!gate.begin(check) && gate.warning != nil)
        gate.retry()
        precondition(gate.begin(check))
        gate.finish(.checked)
        gate.retry()
        precondition(!gate.begin(check) && gate.warning == nil)
        let valid = EntryAccess.Location(stamp: 456, path: "/Volumes/测试", kind: "nfs",
                                         owner: getuid(), flags: UInt32(MNT_NODEV|MNT_NOSUID|MNT_NOEXEC))
        var wrong = valid
        wrong.kind = "ntfs"
        precondition(!wrong.matches(check.path, check.endpoint))
        wrong = valid; wrong.owner = 0
        precondition(!wrong.matches(check.path, check.endpoint))
        wrong = valid; wrong.flags |= UInt32(MNT_RDONLY)
        precondition(!wrong.matches(check.path, check.endpoint))
        wrong = valid; wrong.flags &= ~UInt32(MNT_NOSUID)
        precondition(!wrong.matches(check.path, check.endpoint))
        precondition(valid.matches(check.path, 456) && !valid.matches("/Volumes/测试", 457))
        precondition(!valid.matches("/Volumes/测试/..", 456))
        precondition(EntryAccess.result(EPERM) == .denied && EntryAccess.result(EACCES) == .denied)
        precondition(EntryAccess.result(ENOENT) == .changed)
        print("PASS one root check per launch, rejected stale identity, denied network volume and retry")
        var lost = ProgressView(d)
        precondition(lost.apply("failed\t1 access: Operation not permitted"))
        precondition(lost.backgroundWarning(workerFailed: true) == nil)
        precondition(lost.needsPrivacy && !lost.mayUnplug && !lost.canOpen)
        var f = ProgressView(d)
        precondition(!f.apply("ejected\t") && f.apply("checking\t") && f.apply("acquiring\t"))
        precondition(f.apply("ready\t/Volumes/测试") && f.apply("stopped\t"))
        precondition(f.backgroundWarning() != nil)
        precondition(!f.canOpen && f.canEject && !f.mayUnplug)
        precondition(f.apply("verifying\t") && f.apply("failed\t5 flush"))
        precondition(!f.mayUnplug && !f.needsPrivacy)
        precondition(f.backgroundWarning()?.simplified.contains("核验") == true)
        print("PASS background warnings for write failure, interrupted mount, worker exit and final verification")
        print("PASS auto eligibility, duplicate events, same-BSD replacement, busy, permission denial, late flush, safe eject")
    }
}
