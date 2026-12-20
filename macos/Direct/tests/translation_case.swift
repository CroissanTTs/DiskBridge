// SPDX-License-Identifier: MIT
import Foundation

/// Real names may look like UI labels or format specifiers. Switching a
/// display language must never change a command target, mount or safety state.
@main struct TranslationCases {
    static func main() {
        let volume = TrayVolume(child: Partition(whole: "disk25", device: "disk25s2", apfs: false),
            connection: 234, media: 235, name: "只读 %@ %s 100%", mount: "/Volumes/只读 %@ %s 100%",
            format: "NTFS", readOnly: true, blocked: false, session: nil, mountedBy: "ntfs")
        var progress = ProgressView(volume)
        for event in ["checking\t", "acquiring\t", "ready\t/Volumes/Sample"] {
            precondition(progress.apply(event))
        }
        let ready = progress.volume
        let choices = [MenuAction.open(ready), .eject([ready])]
        let labels: [(AppLanguage, String, String, String, String)] = [
            (.simplified, "可读写", "安全推出整盘…", "请勿拔盘", "保持只读"),
            (.traditional, "可讀寫", "安全退出整顆磁碟⋯", "請勿拔除", "維持唯讀"),
            (.english, "Read & Write", "Eject Entire Drive…", "Keep the drive connected", "read-only"),
        ]
        for (language, writable, eject, warning, protected) in labels {
            let state = QuickState(volumes: [ready], actions: choices, enabled: true,
                                   checking: false, failed: false, message: "", language: language)
            let entry = state.entries[0]
            precondition(entry.status == writable && entry.name == volume.name && entry.writable)
            precondition(entry.open == choices[0] && entry.eject == choices[1])
            let rows = MenuModel.rows([ready], module: nil, checking: false, failed: false, working: false,
                                      language: language)
            precondition(rows.contains { $0.title == eject && $0.action == choices[1] })
            precondition(rows.contains { $0.title.contains(volume.name) && $0.title.contains(writable) })
            var checking = progress
            precondition(checking.apply("verifying\t") && checking.apply("verifiedGiB\t128"))
            precondition(language(checking.status).contains(warning))
            precondition(language(checking.status).contains("128 GiB"))
            precondition(checking.apply("failed\t5 verification") && !checking.mayUnplug)
            precondition(language(checking.backgroundWarning()!) == language(.writeUnverified))
            var refused = ProgressView(volume)
            precondition(refused.apply("failed\t5 hibernation"))
            precondition(language(refused.hint!).contains(protected))
            precondition(refused.volume.readOnly && !refused.canOpen)
            let stale = QuickState(volumes: [ready], actions: choices, enabled: true,
                                   checking: false, failed: true, message: "", language: language)
            precondition(stale.entries[0].open == nil && stale.entries[0].eject == nil)
            precondition(!stale.entries[0].writable && stale.entries[0].status == language(.stale))
            precondition(!stale.message.isEmpty)
        }
        print("PASS trilingual volume states, literal names, identical actions, read-only refusal and verification failures")
    }
}
