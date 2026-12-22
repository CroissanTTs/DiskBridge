// SPDX-License-Identifier: MIT
import Foundation

extension Phrase {
    static let reviewRemoval = Self("卸载 Disk Bridge？", "移除 Disk Bridge？", "Uninstall Disk Bridge?")
    static let reviewRescue = Self("清理 Disk Bridge 残留？", "清理 Disk Bridge 殘留？", "Remove leftover files?")
    static let rescueButton = Self("清理残留…", "清理殘留⋯", "Clean Up…")
    static let rescueConfirm = Self("确认清理", "確認清理", "Clean Up")
    static let removalScope = Self("这会为本机所有用户停用服务，保留硬盘文件。", "這會為本機所有使用者停用服務，保留磁碟檔案。", "The service stops for everyone on this Mac. Files on external drives stay intact.")
    static let removalTasks = Self("移除磁盘服务和当前用户的登录项", "移除磁碟服務與目前使用者的登入項目", "Remove the service and your login item")
    static let removalFiles = Self("清除个人设置，将应用和缓存移到废纸篓。", "清除個人設定，將 App 和快取移到垃圾桶。", "Clear your settings and move the app and cache to the Trash.")
    static let rescueFiles = Self("主程序已移走。清除个人设置，将缓存移到废纸篓。", "App 已移走。清除個人設定，將快取移到垃圾桶。", "The app is gone. Clear your settings and trash the cache.")
    static let includeLogs = Self("同时将已完成的恢复记录移到废纸篓", "一併將已完成的復原記錄移到垃圾桶", "Also move completed recovery records to the Trash")
    static let logsProtected = Self("如有未完成、被占用或无法识别的记录，将保留整个恢复目录。", "如有未完成、使用中或無法識別的記錄，將保留整個復原目錄。", "The folder stays if any record is pending, in use or unrecognized.")
    static let removingApp = Self("正在卸载并检查残留…", "正在移除並檢查殘留⋯", "Checking removal…")
    static let removalWait = Self("如系统提示，请确认移除磁盘服务。", "如系統提示，請確認移除磁碟服務。", "If prompted, confirm removal of the disk service.")
    static let removalPrompt = Self("Disk Bridge 将移除已核对的磁盘服务，然后清理当前用户的安装。", "Disk Bridge 將移除已核對的磁碟服務，再清理目前使用者的安裝。", "Remove the verified disk service, then finish uninstalling Disk Bridge for this account.")
    static let removedApp = Self("Disk Bridge 已卸载", "Disk Bridge 已移除", "Disk Bridge uninstalled")
    static let removalPartial = Self("部分项目需要检查", "部分項目需要檢查", "Review remaining items")
    static let removalChecked = Self("已核对系统服务、登录项和应用位置", "已核對系統服務、登入項目與 App 位置", "Service, login item and app location checked")
    static let removalReview = Self("未能清理或核实以下项目", "未能清理或核實下列項目", "Could not remove or verify")
    static let removalComplete = Self("已完成当前账户的清理。", "已完成目前帳號的清理。", "Cleanup finished for this account.")
    static let logsRetained = Self("为保护未完成的数据，已保留整个恢复目录。", "為保護未完成的資料，已保留整個復原目錄。", "The recovery folder was kept to protect pending data.")
    static let reviewPrivacy = Self("若「完全磁盘访问权限」中仍有 DiskBridge Access，请手动将它关闭或移除。其他权限由 macOS 管理。", "若「完全取用磁碟」仍列出 DiskBridge Access，請手動關閉或移除。其他權限由 macOS 管理。", "If DiskBridge Access is still listed under Full Disk Access, turn it off or remove it. macOS manages permission records.")
    static let openPrivacy = Self("查看完全磁盘访问权限", "查看完全取用磁碟", "Review Full Disk Access")
    static let residualService = Self("服务", "服務", "Service")
    static let residualLogin = Self("登录项", "登入項目", "Login item")
    static let residualSidebar = Self("访达边栏", "Finder 側邊欄", "Sidebar")
    static let residualPrefs = Self("偏好设置", "偏好設定", "Settings")
    static let residualCache = Self("缓存", "快取", "Cache")
    static let residualApp = Self("应用", "App", "App")
    static let residualLogs = Self("恢复目录已保留", "復原目錄已保留", "Recovery folder kept")
    static let setupDetected = Self("已检测到外接 NTFS 硬盘，目前以只读方式挂载。", "已偵測到外接 NTFS 磁碟，目前以唯讀方式掛載。", "External NTFS drive detected. It’s mounted read-only.")
    static let setupOnDemand = Self("要在访达中保存修改，请点「配置磁盘服务」并按提示授权。\n只想查看文件，可以点「稍后设置」。", "若要在 Finder 儲存變更，請按「設定磁碟服務」並依提示授權。\n只想查看檔案，可以按「稍後設定」。", "To save changes in Finder, set up the service and review disk access.\nJust viewing files? Choose Set Up Later.")
    static let setupTitle = Self("设置磁盘服务", "設定磁碟服務", "Set up disk access")
    static let setupUpdate = Self("更新磁盘服务", "更新磁碟服務", "Update disk access")
    static let setupOrphan = Self("发现未卸载的磁盘服务", "發現未移除的磁碟服務", "Leftover disk service")
    static let setupOrphanInfo = Self("已核对残留的服务文件。清理会停止并移除此服务，保留硬盘数据和恢复日志。清理后可重新配置。", "已核對殘留的服務檔案。清理會停止並移除此服務，保留磁碟資料與復原記錄。清理後可重新設定。", "The leftover service files match a known build. Remove them before setup. Your disk data and recovery logs will stay intact.")
    static let setupClean = Self("清理残留服务…", "清理殘留服務⋯", "Remove Leftover Service…")
    static let setupCleaning = Self("正在清理残留服务…", "正在清理殘留服務⋯", "Removing leftover service…")
    static let setupCleanPrompt = Self("Disk Bridge 将停止并移除已核对的残留服务。不会安装新服务。", "Disk Bridge 將停止並移除已核對的殘留服務。不會安裝新服務。", "Stop and remove the verified leftover Disk Bridge service. No new service will be installed.")
    static let setupInstalled = Self("磁盘服务已就绪", "磁碟服務已就緒", "Disk service is ready")
    static let setupRemoved = Self("磁盘服务已卸载", "磁碟服務已移除", "Disk service removed")
    static let setupRemoveInfo = Self("退出后可把「应用程序」中的 Disk Bridge 移到废纸篓。偏好设置和恢复日志会保留。", "結束後可將「應用程式」中的 Disk Bridge 移到垃圾桶。偏好設定與復原記錄會保留。", "Quit and move Disk Bridge from Applications to the Trash. Your preferences and recovery logs are preserved.")
    static let setupCheck = Self("正在检查磁盘服务…", "正在檢查磁碟服務⋯", "Checking disk service…")
    static let setupTagline = Self("在访达中直接读写外接 NTFS 硬盘。", "在 Finder 直接讀寫外接 NTFS 磁碟。", "Read and write external NTFS drives in Finder.")
    static let setupCurrentInfo = Self("下方可单独卸载磁盘服务。要同时移除应用和个人设置，请在「设置」底部选择「彻底卸载 Disk Bridge」。", "下方可單獨移除磁碟服務。若要一併移除 App 和個人設定，請在「設定」下方選擇「完整移除 Disk Bridge」。", "Remove just the service here. To remove the app and preferences too, choose Uninstall Disk Bridge in Settings.")
    static let setupDoneInfo = Self("接入外接 NTFS 数据盘时，Disk Bridge 会提示你继续设置磁盘权限。现在可以关闭窗口。", "接上外接 NTFS 資料磁碟時，Disk Bridge 會提示你繼續設定磁碟權限。現在可以關閉視窗。", "Disk Bridge will guide you through disk access when you connect an external NTFS drive. You can close this window now.")
    static let setupFilesChecked = Self("已核对服务文件和应用身份", "已核對服務檔案與 App 身分", "App identity and service files verified")
    static let setupFilesRemoved = Self("已移除磁盘服务", "已移除磁碟服務", "Disk service removed")
    static let setupNoChange = Self("请先检查下方提示", "請先查看下方提示", "Review the message below")
    static let setupPreserved = Self("你的硬盘数据不会被清除。", "磁碟上的資料不會被清除。", "Files on your drives are preserved.")
    static let setupAdmin = Self("让 Disk Bridge 访问外接 NTFS 分区，需管理员确认。", "讓 Disk Bridge 取用外接 NTFS 分割區，需管理者確認。", "Allows access to external NTFS partitions with admin approval.")
    static let setupLater = Self("点「配置磁盘服务」后，macOS 会请你确认。无需连接硬盘。下一步可选择稍后设置磁盘权限。", "按一下「設定磁碟服務」後，macOS 會請你確認。不必接上磁碟。下一步可選擇稍後設定磁碟權限。", "Click Set Up Service to see the macOS administrator prompt. No drive needed. You can set up disk permissions later.")
    static let setupUpdateInfo = Self("检测到旧版磁盘服务。更新后才能写入 NTFS 硬盘。偏好设置和恢复日志会保留，也可以稍后再更新。", "偵測到舊版磁碟服務。更新後才能寫入 NTFS 磁碟。偏好設定與復原記錄會保留，也可以稍後再更新。", "Update the previous disk service to write to NTFS drives. Your settings and recovery logs are preserved. You can also update later.")
    static let setupContinue = Self("配置磁盘服务", "設定磁碟服務", "Set Up Service")
    static let setupUpgrade = Self("更新服务", "更新服務", "Update Service")
    static let setupUninstall = Self("卸载服务…", "移除服務⋯", "Remove Service…")
    static let setupRemove = Self("卸载", "移除", "Uninstall")
    static let setupOpen = Self("完成", "完成", "Done")
    static let setupClose = Self("关闭", "關閉", "Close")
    static let setupCancel = Self("取消", "取消", "Cancel")
    static let setupRetry = Self("重新检查", "重新檢查", "Check Again")
    static let setupRemoveTitle = Self("卸载 DiskBridge Access？", "移除 DiskBridge Access？", "Remove DiskBridge Access?")
    static let setupRemoveBody = Self("这会停止 NTFS 写入并移除系统磁盘服务。硬盘文件和偏好设置会保留。之后可把 Disk Bridge 移到废纸篓。", "這會停止 NTFS 寫入並移除系統磁碟服務。磁碟檔案和偏好設定會保留。之後可將 Disk Bridge 移到垃圾桶。", "This stops NTFS writing and removes the disk service. Drive data and preferences are preserved. You can then move Disk Bridge to the Trash.")
    static let setupInstalling = Self("正在配置磁盘服务…", "正在設定磁碟服務⋯", "Setting up disk service…")
    static let setupUpdating = Self("正在更新磁盘服务…", "正在更新磁碟服務⋯", "Updating disk service…")
    static let setupRemoving = Self("正在卸载磁盘服务…", "正在移除磁碟服務⋯", "Removing disk service…")
    static let setupWait = Self("请在 macOS 的系统窗口中确认。完成后将自动核对服务状态。", "請在 macOS 系統視窗中確認。完成後會自動核對服務狀態。", "Confirm in the macOS dialog. Disk Bridge will check the service when the operation finishes.")
    static let setupConflict = Self("检测到不匹配或残留的旧服务。请使用原版本的卸载工具清理后重试。不会覆盖未识别的文件。", "偵測到不相符或殘留的舊服務。請使用原版本的移除工具清理後再試。未辨識的檔案會保留。", "Some service files are missing or belong to another version. Use that version’s removal tool, then check again.")
    static let setupInUse = Self("请先安全推出所有由 Disk Bridge 管理的硬盘，退出其他正在运行的版本，再重新检查。", "請先安全退出所有由 Disk Bridge 管理的磁碟，結束其他執行中的版本，再重新檢查。", "Safely eject drives managed by Disk Bridge and quit any other copies of the app, then check again.")
    static let setupInvalid = Self("安装文件校验未通过。请停止安装，从官方发布页重新下载并核对 SHA-256。", "安裝檔案驗證失敗。請停止安裝，從官方發行頁重新下載並核對 SHA-256。", "Installation files failed verification. Stop and get a fresh copy from the official release page. Verify its SHA-256.")
    static let setupCancelled = Self("已取消管理员授权。准备好后，可以重新检查。", "已取消管理者授權。準備好後，可以重新檢查。", "Administrator approval was canceled. Check again when you’re ready.")
    static let setupFailed = Self("macOS 未完成操作。请检查系统提示及安装记录，保留安全设置，再重新检查。", "macOS 未完成操作。請檢查系統提示與安裝記錄，保留安全設定，再重新檢查。", "macOS did not complete the operation. Review any alerts and the installation log. Keep system protections enabled.")
    static let setupIncomplete = Self("系统操作已结束，但文件或服务状态未通过复核。请勿启用写入，先重新检查。", "系統操作已結束，但檔案或服務狀態未通過複核。請勿啟用寫入，先重新檢查。", "The final file or service checks failed. Leave writing disabled and check again.")
    static let setupAttention = Self("需要检查", "需要檢查", "Check setup")
    static let setupInstallPrompt = Self("Disk Bridge 将配置 DiskBridge Access 磁盘服务，保留你拖入的应用。", "Disk Bridge 將設定 DiskBridge Access 磁碟服務，保留你拖入的 App。", "Set up DiskBridge Access for this copy of Disk Bridge.")
    static let setupUpdatePrompt = Self("Disk Bridge 将更新已核对的磁盘服务。", "Disk Bridge 將更新已核對的磁碟服務。", "Update the verified disk service for Disk Bridge.")
    static let setupRemovePrompt = Self("卸载 DiskBridge Access 磁盘服务。你的应用和硬盘文件会保留。", "移除 DiskBridge Access 磁碟服務。你的 App 與磁碟檔案會保留。", "Remove DiskBridge Access. Keep the app and all files on your drives.")
    static let setupManage = Self("管理磁盘服务…", "管理磁碟服務⋯", "Manage Disk Service…")
    static let setupCopyTitle = Self("先拖到「应用程序」", "先拖到「應用程式」", "Drag to Applications")
    static let setupCopyDetail = Self("将 Disk Bridge 拖到右侧的「应用程序」文件夹。复制完成后，打开「应用程序」中的 Disk Bridge。", "將 Disk Bridge 拖到右側的「應用程式」檔案夾。拷貝完成後，打開「應用程式」中的 Disk Bridge。", "Drag Disk Bridge to the Applications folder in the disk image. After copying, open Disk Bridge from Applications.")
    static let setupCopyCard = Self("首次从「应用程序」打开后再配置", "第一次從「應用程式」打開後再設定", "Set up the service after opening from Applications")
    static let setupCopyButton = Self("打开应用程序文件夹", "打開應用程式檔案夾", "Show Applications")
    static let setupOffline = Self("磁盘服务未运行", "磁碟服務未執行", "Disk service unavailable")
    static let setupOfflineInfo = Self("请在「系统设置 → 通用 → 登录项与扩展」检查后台服务，再重新检查。也可以先卸载服务。", "請在「系統設定 → 一般 → 登入項目與延伸功能」檢查背景服務，再重新檢查。也可以先移除服務。", "Check background activity under System Settings > General > Login Items & Extensions, then check again. You can also remove the service.")
}

extension SetupOperation {
    var prompt: Phrase {
        switch self {
        case .install: .setupInstallPrompt
        case .update: .setupUpdatePrompt
        case .remove: .setupRemovePrompt
        case .clean: .setupCleanPrompt
        }
    }
    var progress: Phrase {
        switch self {
        case .install: .setupInstalling
        case .update: .setupUpdating
        case .remove: .setupRemoving
        case .clean: .setupCleaning
        }
    }
}

extension SetupIssue {
    var message: Phrase {
        switch self {
        case .invalid: .setupInvalid
        case .inUse: .setupInUse
        case .conflict: .setupConflict
        case .cancelled: .setupCancelled
        case .failed: .setupFailed
        case .incomplete: .setupIncomplete
        }
    }
}
