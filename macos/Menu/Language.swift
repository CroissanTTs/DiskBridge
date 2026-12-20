// SPDX-License-Identifier: MIT
import Foundation

/// Keep language selection independent of login, write consent and disk state.
/// A system-language change takes effect on the next launch. Manual switches
/// only re-render views and never change AppleLanguages or launch a new app.
enum AppLanguage: String, Sendable, CaseIterable {
    case system
    case simplified = "zh-Hans"
    case traditional = "zh-Hant"
    case english = "en"

    static let key = "interfaceLanguage.v1"
    private static let preferred = match(Locale.preferredLanguages)

    static func match(_ preferences: [String]) -> Self {
        for tag in preferences {
            let language = Locale.Language(identifier: tag.replacingOccurrences(of: "_", with: "-"))
            switch language.languageCode?.identifier {
            case "en": return .english
            case "zh", "yue": return language.script?.identifier == "Hant" ? .traditional : .simplified
            default: continue
            }
        }
        return .english
    }

    static func read(from defaults: UserDefaults) -> Self {
        defaults.string(forKey: key).flatMap(Self.init(rawValue:)) ?? .system
    }

    func save(in defaults: UserDefaults) {
        if self == .system { defaults.removeObject(forKey: Self.key) }
        else { defaults.set(rawValue, forKey: Self.key) }
    }

    var resolved: Self { self == .system ? Self.preferred : self }

    func callAsFunction(_ message: Phrase) -> String {
        switch resolved {
        case .simplified: message.simplified
        case .traditional: message.traditional
        case .english, .system: message.english
        }
    }
}

/// Carry all variants until display. Language changes must not change a
/// volume's identity, discard a pending error or translate a user filename.
struct Phrase: Equatable, Sendable {
    let simplified: String
    let traditional: String
    let english: String

    init(_ simplified: String, _ traditional: String, _ english: String) {
        self.simplified = simplified
        self.traditional = traditional
        self.english = english
    }

    func naming(_ name: String) -> Self {
        let suffix = " · " + name
        return Self(simplified + suffix, traditional + suffix, english + suffix)
    }

    static let readWrite = Self("可读写", "可讀寫", "Read & Write")
    static let readOnly = Self("只读", "唯讀", "Read Only")
    static let unmounted = Self("未挂载", "未裝載", "Not Mounted")
    static let protected = Self("受保护", "受保護", "Protected")
    static let uncertain = Self("状态待核实", "狀態待確認", "Status Unknown")
    static let menu = Self("打开菜单", "打開選單", "Open Menu")
    static let refresh = Self("刷新设备", "重新整理裝置", "Refresh Drives")
    static let empty = Self("暂无外接硬盘", "沒有外接磁碟", "No external drives")
    static let checkingDrives = Self("正在检查硬盘…", "正在檢查磁碟⋯", "Checking drives…")
    static let listingFailed = Self("无法读取设备列表", "無法讀取裝置列表", "Can’t list drives")
    static let ejectAll = Self("安全推出整盘…", "安全退出整顆磁碟⋯", "Eject Entire Drive…")
    static let quit = Self("退出 Disk Bridge", "結束 Disk Bridge", "Quit Disk Bridge")
    static let settings = Self("设置…", "設定⋯", "Settings…")
    static let anotherDriver = Self("检测到其他 NTFS 驱动", "偵測到其他 NTFS 驅動程式", "Another NTFS driver is present")
    static let hideEvents = Self("在 Windows 隐藏 .fseventsd…", "在 Windows 隱藏 .fseventsd⋯", "Hide .fseventsd on Windows…")
    static let resumeWriting = Self("恢复自动写入…", "恢復自動寫入⋯", "Resume Automatic Writes…")
    static let makeReadOnly = Self("设为只读…", "設為唯讀⋯", "Make Read Only…")

    static func diskEjected(_ name: String) -> Self {
        Self("\(name) 已安全推出", "已安全退出「\(name)」", "“\(name)” was safely ejected")
    }

    static func volumeCount(_ n: Int) -> Self {
        Self("已连接 \(n) 个外接卷", "已連接 \(n) 個外接卷宗",
             n == 1 ? "1 external volume connected" : "\(n) external volumes connected")
    }
}

extension Phrase {
    static let stoppedLog = Self("写入已停止，请保留本机日志", "寫入已停止，請保留這部 Mac 上的記錄", "Writes stopped. Keep the local logs.")
    static let recovered = Self("已恢复中断的事务，请核对近期文件", "已復原中斷的作業，請檢查最近使用的檔案", "An interrupted write was recovered. Check recent files.")
    static let writing = Self("正在写入，请勿断开硬盘", "正在寫入，請勿拔除磁碟", "Writing. Keep the drive connected.")
    static let reconnectReadOnly = Self("重连后恢复只读", "重新連接後將回到唯讀模式", "The drive will be read-only when reconnected.")
    static let reconnectApply = Self("安全推出并重连后生效", "安全退出並重新連接後生效", "Eject safely and reconnect to apply.")
    static let setReadOnly = Self("已设为只读", "已設為唯讀", "Set to read only.")
    static let scopeUncertain = Self("未确认是外接数据卷，保持只读", "無法確認是否為外接資料卷宗，維持唯讀", "Couldn’t verify an external data volume. Keeping it read-only.")
    static let unconfirmed = Self("无法核实读写设置，保持只读", "無法確認讀寫設定，維持唯讀", "Couldn’t verify write settings. Keeping the volume read-only.")
    static let dirty = Self("上次未安全关闭，请先备份", "上次未安全退出，請先備份", "The drive wasn’t shut down safely. Back up your files first.")
    static let hibernated = Self("发现 Windows 休眠文件", "偵測到 Windows 休眠檔案", "A Windows hibernation file was found.")
    static let bootMismatch = Self("主备引导扇区不一致", "主要與備份的開機磁區不一致", "The primary and backup boot sectors differ.")
    static let mirrorMismatch = Self("文件记录表镜像不一致", "主檔案表與鏡像不一致", "The master file table and its mirror differ.")
    static let unknownLog = Self("NTFS 日志状态不明", "無法確認 NTFS 日誌狀態", "The state of the NTFS log is unknown.")
    static let unsupportedLayout = Self("卷布局暂不支持写入", "此卷宗格式尚不支援寫入", "Writes aren’t supported for this volume layout.")
    static let systemReadOnly = Self("系统要求只读", "系統要求唯讀", "macOS requires read-only access.")
    static let noAccessDirectory = Self("授权目录不可用", "無法使用授權目錄", "The permissions folder is unavailable.")
    static let retainJournal = Self("请保留本机恢复日志", "請保留這部 Mac 上的復原日誌", "Keep the recovery log on this Mac.")
    static let checkFailed = Self("未通过写入检查", "未通過寫入檢查", "The drive failed a write safety check.")
}
