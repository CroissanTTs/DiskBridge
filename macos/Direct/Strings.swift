// SPDX-License-Identifier: MIT
// Each message has three required variants. Keep dynamic values outside
// format strings so drive names, including percent signs, remain literal.

// Renaming a managed NTFS volume
extension Phrase {
    static let renameMenu = Self("重命名卷…", "重新命名卷宗⋯", "Rename Volume…")
    static let renameAction = Self("重命名", "重新命名", "Rename")
    static let namePlaceholder = Self("新卷名", "新卷宗名稱", "New volume name")
    static let renameDetails = Self("请先关闭此卷上的文件。Disk Bridge 会暂时卸载此卷，核验写入后修改 NTFS 卷标，再尝试重新挂载。", "請先關閉此卷宗上的檔案。Disk Bridge 會暫時卸載此卷宗，驗證寫入後修改 NTFS 卷標，再嘗試重新裝載。", "Close files on this volume first. Disk Bridge will unmount it, verify writes, change the NTFS label and try to mount it again.")
    static let labelLimit = Self("部分生僻字和表情符号占两格", "部分罕用字和表情符號佔兩格", "Some characters and emoji count as two.")
    static let labelEdges = Self("不能以空格、点或短横线开头，不能以空格或点结尾。", "開頭不可使用空格、句點或連字號，結尾不可使用空格或句點。", "Avoid a leading space, dot or hyphen and a trailing space or dot.")
    static let labelCharacters = Self("请移除不可见字符和以下符号", "請移除不可見字元與以下符號", "Remove invisible characters and these symbols")
    static let renaming = Self("正在更新卷标，请勿拔盘", "正在更新卷標，請勿拔除磁碟", "Renaming. Keep the drive connected.")
    static let labelSaved = Self("新卷名已写入并核验", "新卷宗名稱已寫入並驗證", "New volume name saved and verified.")
    static let labelOffline = Self("新卷名已保存，未能重新挂载。请在「磁盘工具」中检查此卷。", "新卷宗名稱已儲存，無法重新裝載。請在「磁碟工具程式」檢查此卷宗。", "Name saved. Remount failed. Check the volume in Disk Utility.")
    static let labelStale = Self("新卷名已保存，系统仍显示旧名。请安全推出后再连接。", "新卷宗名稱已儲存，系統仍顯示舊名稱。請安全退出後再連接。", "Name saved. macOS still shows the old name. Safely eject and reconnect.")
    static let labelBusy = Self("未改名。请关闭此卷上的文件后重试。", "未重新命名。請關閉此卷宗上的檔案後再試。", "Name unchanged. Close files on this volume and try again.")
    static let labelBlocked = Self("无法卸载此卷，未改名。请检查磁盘状态和访问权限。", "無法卸載此卷宗，未重新命名。請檢查磁碟狀態和取用權限。", "Couldn’t unmount the volume. Name unchanged. Check the drive and access permissions.")
    static let labelCancelled = Self("卷状态已变化，已取消改名", "卷宗狀態已變更，已取消重新命名", "Volume changed. Rename cancelled.")
    static let labelUnverified = Self("未能核验新卷名。请保留恢复日志，检查磁盘后再操作。", "無法驗證新卷宗名稱。請保留復原日誌，檢查磁碟後再操作。", "Couldn’t verify the new name. Keep the recovery log and check the disk.")
    static func renameTitle(_ name: String) -> Self {
        Self("重命名「\(name)」", "重新命名「\(name)」", "Rename “\(name)”")
    }
}

// Volume state and recovery
extension Phrase {
    static let networkAccess = Self("请在「隐私与安全性 → 文件与文件夹」中检查 Disk Bridge 的网络宗卷权限，再刷新设备", "請在「隱私權與安全性 → 檔案與檔案夾」中確認 Disk Bridge 可取用網路卷宗，再重新整理裝置", "In Privacy & Security > Files and Folders, allow Network Volumes for Disk Bridge, then refresh the drive list.")
    static let writeUnverified = Self("写入未通过核验，请保留原件和恢复日志", "寫入驗證失敗，請保留原始檔案和復原日誌", "Verification failed. Keep the original and recovery log.")
    static let checkNTFS = Self("正在检查 NTFS", "正在檢查 NTFS", "Checking NTFS")
    static let mounting = Self("正在挂载", "正在裝載", "Mounting")
    static let recovering = Self("正在恢复上次写入", "正在復原上次寫入的資料", "Recovering the last write")
    static let writesStopped = Self("写入已停止", "已停止寫入", "Writes stopped")
    static let verifying = Self("正在核验，请勿拔盘", "正在驗證，請勿拔除磁碟", "Verifying writes. Keep the drive connected.")
    static let interrupted = Self("挂载意外中断，已切回只读", "裝載意外中斷，已切回唯讀", "Mount interrupted. The volume is read-only again.")
    static let ejected = Self("已安全推出", "已安全退出", "Safely ejected")
    static let released = Self("已卸载", "已卸載", "Unmounted")
    static let otherPartitions = Self("已卸载，未推出整盘", "已卸載，尚未退出整顆磁碟", "Volume unmounted. The drive is still connected.")
    static let noWrite = Self("未启用写入", "未啟用寫入", "Writes disabled")
    static let lostConnection = Self("连接曾中断，保存可能不完整。请检查文件后再刷新", "連線曾中斷，檔案可能未完整儲存。請先檢查檔案再重新整理", "The connection was interrupted. Check for incomplete saves before refreshing.")
    static let filesBusy = Self("文件正被占用，关闭后可重试", "檔案使用中，請關閉檔案後再試一次", "Files are in use. Close them and try again.")
    static let saveFailed = Self("保存可能失败，请保留本机恢复日志", "儲存可能失敗，請保留這部 Mac 上的復原日誌", "A save may have failed. Keep the recovery log on this Mac.")
    static let checkOther = Self("请检查同一硬盘上的其他分区", "請檢查同一顆磁碟上的其他分割區", "Check the other partitions on this drive.")
    static let allowAccess = Self("请在完全磁盘访问权限中开启 DiskBridge Access", "請在「完全取用磁碟」中開啟 DiskBridge Access", "Enable DiskBridge Access in Full Disk Access.")
    static let checkService = Self("请检查 Disk Bridge 后台服务是否已获准运行", "請確認已允許 Disk Bridge 在背景執行", "Check that Disk Bridge is allowed to run in the background.")
    static let needSpace = Self("本机恢复日志需至少 5 GiB 可用空间", "這部 Mac 至少需要 5 GiB 可用空間以儲存復原日誌", "The recovery log needs at least 5 GiB of free space on this Mac.")
    static let windowsSleeping = Self("发现 Windows 休眠文件，保持只读", "偵測到 Windows 休眠檔案，維持唯讀", "Windows hibernation file found. Keeping the volume read-only.")
    static let windowsSystem = Self("Windows 系统卷保持只读", "Windows 系統卷宗維持唯讀", "Windows system volumes stay read-only.")
    static let closeApps = Self("请关闭占用文件的应用并刷新", "請關閉使用檔案的 App 並重新整理", "Close apps using these files, then refresh.")
    static let otherOwner = Self("卷已由其他驱动接管", "其他驅動程式正在管理此卷宗", "Another driver manages this volume.")
    static let ntfsRefused = Self("NTFS 未通过写入检查，保持只读", "NTFS 未通過寫入檢查，維持唯讀", "The NTFS volume failed a write safety check and remains read-only.")
    static let checkDisk = Self("请保留本机日志并核对硬盘状态", "請保留這部 Mac 上的日誌，並確認磁碟狀態", "Keep the local logs and check the drive.")
    static let stale = Self("待刷新", "待重新整理", "Refresh needed")
    static let rescan = Self("未能更新设备列表，请刷新后再操作", "無法更新裝置列表，請先重新整理", "Couldn’t update the drive list. Refresh before proceeding.")

    static func verified(_ amount: UInt64) -> Self {
        Self("核验已读 \(amount) GiB，请勿拔盘", "驗證已讀取 \(amount) GiB，請勿拔除磁碟",
             "Verifying writes (\(amount) GiB read). Keep the drive connected.")
    }
}

// Menu bar panel
extension Phrase {
    static let searching = Self("正在查找硬盘…", "正在尋找磁碟⋯", "Looking for drives…")
    static let checkServiceHint = Self("请刷新设备，或检查后台服务", "請重新整理裝置或檢查背景服務", "Refresh or check the background service")
    static let connectHint = Self("接入硬盘后，卷会显示在这里", "接上磁碟後，卷宗會顯示在這裡", "Connect a drive to see its volumes here")
    static let ejectPartitions = Self("安全推出整块硬盘及其所有分区", "安全退出整顆磁碟及所有分割區", "Safely eject the drive and all partitions")
    static let accessHelp = Self("在完全磁盘访问权限中开启 DiskBridge Access", "在「完全取用磁碟」中開啟 DiskBridge Access", "Enable DiskBridge Access in Full Disk Access")
    static let allowDisk = Self("允许磁盘访问…", "允許取用磁碟⋯", "Allow Disk Access…")
    static let automatic = Self("NTFS 自动写入", "NTFS 自動寫入", "Automatic NTFS Writes")
    static let showSidebar = Self("在访达边栏显示", "在 Finder 側邊欄顯示", "Show in Finder Sidebar")
    static let sidebarHint = Self("在「位置」中打开或推出已接管的 NTFS 卷。", "在「位置」中打開或退出已接管的 NTFS 卷宗。", "Open or eject mounted NTFS volumes in Locations.")
    static let guideSidebar = Self("从访达「位置」按卷名打开或推出。若另见「<」，可在访达设置的「边栏」关闭「已连接的服务器」。这也会隐藏其他服务器。", "在 Finder「位置」依卷宗名稱打開或退出。若另見「<」，可在 Finder 設定的「側邊欄」關閉「已連接的伺服器」。這也會隱藏其他伺服器。", "Use the volume name under Locations. If you also see “<”, you can turn off Connected servers in Finder Settings > Sidebar. This hides other servers too.")
    static let sidebarUnavailable = Self("未能添加到访达边栏。请从 Disk Bridge 打开卷，再选「文件 → 添加到边栏」。", "無法加入 Finder 側邊欄。請從 Disk Bridge 打開卷宗，再選「檔案 → 加入側邊欄」。", "Couldn’t add the volume to the sidebar. Open it from Disk Bridge, then choose File > Add to Sidebar in Finder.")
    static let volumeWriteHint = Self("通过检查后，可在访达整卷读写", "通過檢查後，可在 Finder 讀寫整個卷宗", "Write to eligible volumes in Finder")
    static let nativeHint = Self("新接入的 NTFS 卷保持系统原有状态", "新接上的 NTFS 卷宗維持系統原有狀態", "New NTFS volumes keep their defaults")

    static func openVolume(_ name: String) -> Self {
        Self("在访达中打开「\(name)」", "在 Finder 中打開「\(name)」", "Open “\(name)” in Finder")
    }

    static func ejectVolume(_ name: String) -> Self {
        Self("安全推出「\(name)」", "安全退出「\(name)」", "Safely eject “\(name)”")
    }

    #if DISKBRIDGE_DIRECT_TRIAL || DISKBRIDGE_SETUP_TESTS
    static let trialHint = Self("测试范围仅限 Data 的 Bench 目录", "測試範圍僅限 Data 的 Bench 目錄", "Test access only to Bench on Data")
    #endif
}

// First run and language selection
extension Phrase {
    static let systemLanguage = Self("跟随系统", "跟隨系統", "System Default")
    static let interfaceLanguage = Self("界面语言", "介面語言", "Language")
    static let languageHint = Self("只更改 Disk Bridge 的显示语言。", "只更改 Disk Bridge 的顯示語言。", "Applies only to Disk Bridge.")
    static let allVolumes = Self("启用后，所有通过检查的外接 NTFS 数据卷均可在访达整卷读写，无需逐盘选择。", "啟用後，所有通過檢查的外接 NTFS 資料卷宗都能在 Finder 中讀寫整個卷宗，無須逐一選取。", "Once enabled, Finder can write to the entire contents of every eligible external NTFS data volume. No drive selection is needed.")
    static let accessExplanation = Self("在访达写入 NTFS 硬盘时，磁盘服务需要直接访问外接分区。这项系统权限也允许访问其他受保护文件。", "若要在 Finder 寫入 NTFS 磁碟，磁碟服務需要直接取用外接分割區。此權限也允許取用其他受保護的檔案。", "To write to NTFS drives in Finder, the service needs direct access to external partitions. Full Disk Access also lets it read other protected files.")
    static let onlyService = Self("只为此服务开启权限", "只為此服務開啟權限", "Allow only this service")
    static let locate = Self("在访达中显示", "在 Finder 中顯示", "Show in Finder")
    static let accessSteps = Self("1. 打开「隐私与安全性 → 完全磁盘访问权限」。\n2. 开启 DiskBridge Access。找不到时，将上方定位的服务拖到列表。\n3. 接入外接 NTFS 数据盘，返回这里验证权限。", "1. 打開「隱私權與安全性 → 完全取用磁碟」。\n2. 開啟 DiskBridge Access。若未列出，將上方定位的服務拖入列表。\n3. 接上外接 NTFS 資料磁碟，再回到這裡驗證權限。", "1. Open Privacy & Security > Full Disk Access.\n2. Enable DiskBridge Access. If missing, drag the service from Finder to the list.\n3. Connect an external NTFS data drive, then return here to verify access.")
    static let later = Self("稍后设置", "稍後設定", "Set Up Later")
    static let verified = Self("磁盘访问已验证", "已驗證磁碟取用權", "Access Verified")
    static let accessTitle = Self("开启完全磁盘访问", "完全取用磁碟", "Full Disk Access")
    static let accessIntro = Self("点击下方按钮后才会打开系统设置。验证时只读检查，不会写入或格式化硬盘。", "按下方按鈕才會打開「系統設定」。驗證時只會讀取資料，不會寫入或格式化磁碟。", "System Settings opens when you click below. Verification is read-only. It won’t write to or format your drive.")
    static let accessSettings = Self("开启后请返回这里点击「验证权限」。如果没有打开设置，可以再次点击。", "開啟後請回到這裡按「驗證權限」。如果未打開「系統設定」，可以再按一次。", "After granting access, return here and click Verify Access. You can reopen System Settings if needed.")
    static let connectDrive = Self("接入 NTFS 数据盘", "接上 NTFS 資料磁碟", "NTFS Drive Setup")
    static let accessWaiting = Self("未找到可验证的外接 NTFS 数据盘。接入后会自动进行只读验证。\n现在没带硬盘？点「稍后设置」，以后从「硬盘菜单」继续。", "找不到可驗證的外接 NTFS 資料磁碟。接上後會自動進行唯讀驗證。\n手邊沒有磁碟？按「稍後設定」，之後從「磁碟選單」繼續。", "No eligible external NTFS drive found. Connect one to start a read-only check.\nNo drive handy? Click Set Up Later and resume from the Drive Menu.")
    static let accessChecking = Self("正在通过磁盘服务只读验证，请保持连接…", "磁碟服務正在進行唯讀驗證，請保持連線⋯", "Checking access in read-only mode. Keep the drive connected…")
    static let accessDenied = Self("尚未获得磁盘访问权限。请确认开启的是 DiskBridge Access，然后重新验证。", "尚未取得磁碟取用權。請確認已開啟 DiskBridge Access，然後再次驗證。", "Access hasn’t been granted yet. Check that DiskBridge Access is enabled, then verify again.")
    static let accessChanged = Self("硬盘已断开或挂载状态改变。请重新接入 NTFS 数据盘，再点「验证权限」。", "磁碟已拔除或裝載狀態已改變。請重新接上 NTFS 資料磁碟，再按「驗證權限」。", "The drive disconnected or its mount changed. Reconnect the NTFS data drive and click Verify Access.")
    static let accessUnavailable = Self("现在无法验证。请检查后台服务和硬盘状态，再试一次。", "目前無法驗證。請檢查背景服務與磁碟狀態，再試一次。", "Can’t verify access right now. Check the background service and the drive, then try again.")
    static let accessReady = Self("点击「完成并启用」后，通过安全检查的外接 NTFS 数据盘将自动接入。如系统询问，请允许访问可移动宗卷和网络宗卷。", "按「完成並啟用」後，通過安全檢查的外接 NTFS 資料磁碟會自動接入。若系統詢問，請允許取用可卸除式卷宗與網路卷宗。", "Click Finish & Enable to automatically mount eligible external NTFS data drives. If prompted, allow Removable Volumes and Network Volumes.")
    static let openSettings = Self("打开系统设置…", "打開系統設定⋯", "Open System Settings…")
    static let reopenSettings = Self("重新打开设置…", "重新打開設定⋯", "Reopen Settings…")
    static let finish = Self("完成并启用", "完成並啟用", "Finish & Enable")
    static let detectAgain = Self("重新检测", "重新偵測", "Rescan")
    static let detecting = Self("查找中…", "尋找中⋯", "Scanning…")
    static let checkingAccess = Self("验证中…", "驗證中⋯", "Verifying…")
    static let verify = Self("验证权限", "驗證權限", "Verify Access")
    static let alreadyEnabled = Self("已开启，验证权限", "已開啟，驗證權限", "Verify Access")

    #if DISKBRIDGE_DIRECT_TRIAL || DISKBRIDGE_SETUP_TESTS
    static let trialScope = Self("实测版只显示测试盘上的临时 Bench 文件夹。原盘其他文件不会出现在此入口。",
        "測試版只會顯示測試磁碟上的暫存 Bench 檔案夾，其他檔案不會出現在此入口。",
        "This test build only shows the temporary Bench folder on the test drive. Other files are not shown.")
    #endif
}

// Preferences and help
extension Phrase {
    static let settingsTitle = Self("Disk Bridge 设置", "Disk Bridge 設定", "Disk Bridge Settings")
    static let settingsLabel = Self("设置", "設定", "Settings")
    static let uninstallApp = Self("彻底卸载 Disk Bridge…", "完整移除 Disk Bridge⋯", "Uninstall Disk Bridge…")
    static let helpTip = Self("使用说明、磁盘权限和安全推出", "使用說明、磁碟權限與安全退出", "Help with disk access and safe ejection")
    static let helpLabel = Self("Disk Bridge 使用说明", "Disk Bridge 使用說明", "Disk Bridge Help")
    static let launch = Self("登录时自动启动", "登入時自動啟動", "Open at Login")
    static let launchEnabled = Self("登录 Mac 后在后台运行。", "登入 Mac 後在背景執行。", "Run in the background when you sign in.")
    static let launchDisabled = Self("下次登录后，需手动打开 Disk Bridge。", "下次登入後，請手動打開 Disk Bridge。", "Open Disk Bridge manually after your next login.")
    static let launchDenied = Self("请在系统设置中允许 Disk Bridge 登录时打开。", "請在「系統設定」允許 Disk Bridge 登入時開啟。", "Allow Disk Bridge in System Settings > Login Items.")
    static let launchUnknown = Self("无法确认启动状态，请检查系统登录项。", "無法確認啟動狀態，請檢查系統登入項目。", "Check Login Items in System Settings and try again.")
    static let showIcon = Self("显示菜单栏图标", "顯示選單列圖像", "Show Menu Bar Icon")
    static let iconHint = Self("按住 ⌘ 把图标拖出菜单栏，应用仍会运行。", "按住 ⌘ 將圖像拖出選單列，App 仍會執行。", "⌘-drag the icon out to hide it. The app keeps running.")
    static let hiddenHint = Self("从「应用程序」或 Spotlight 打开此设置。", "從「應用程式」或 Spotlight 打開此設定。", "Reopen settings from Applications or Spotlight.")
    static let activeHint = Self("通过检查的外接 NTFS 数据卷可在访达读写。", "通過檢查的外接 NTFS 資料卷宗可在 Finder 讀寫。", "Read and write eligible NTFS volumes in Finder.")
    static let verifyHint = Self("接入 NTFS 盘时提示，也可现在设置。", "接上 NTFS 磁碟時提示，也可現在設定。", "Set up now or when you connect an NTFS drive.")
    static let writeWarning = Self("写入警告", "寫入警告", "Write warning")
    static let systemLogin = Self("系统登录项…", "系統登入項目⋯", "Login Items…")
    static let openFinder = Self("打开访达", "打開 Finder", "Open Finder")
    static let driveMenu = Self("硬盘菜单", "磁碟選單", "Drive Menu")
    static let driveLabel = Self("硬盘菜单，可打开卷或安全推出", "磁碟選單，可打開卷宗或安全退出", "Drive menu to open or safely eject a volume")
    static let driveTip = Self("查看硬盘、打开卷、安全推出或退出 Disk Bridge", "查看磁碟、打開卷宗、安全退出或結束 Disk Bridge", "View drives, open volumes, eject safely or quit Disk Bridge")
    static let guideTitle = Self("使用 Disk Bridge", "使用 Disk Bridge", "Using Disk Bridge")
    static let guidePrivacy = Self("macOS 将本机的读写入口归为网络宗卷。若系统询问，请允许 Disk Bridge 访问网络宗卷。完全磁盘访问权限只需授予 DiskBridge Access。", "macOS 將本機的讀寫入口視為網路卷宗。若系統詢問，請允許 Disk Bridge 取用網路卷宗。只有 DiskBridge Access 需要「完全取用磁碟」權限。", "macOS treats the local mount as a network volume. Allow Disk Bridge to access Network Volumes if prompted. Only DiskBridge Access needs Full Disk Access.")
    static let guideEject = Self("隐藏图标后，可通过 Spotlight 打开 Disk Bridge。保存并关闭文件，在「硬盘菜单」中选择「安全推出整盘」，等到提示已安全推出后再拔盘。", "隱藏圖像後，可透過 Spotlight 打開 Disk Bridge。儲存並關閉檔案，在「磁碟選單」中選擇「安全退出整顆磁碟」，等到提示已安全退出後再拔除磁碟。", "If the icon is hidden, open Disk Bridge from Spotlight. Save and close your files. Choose Drive Menu > Eject Entire Drive and wait for confirmation before unplugging.")
    static let ok = Self("知道了", "好", "OK")
}

// Drive menu, verification and safe eject
extension Phrase {
    static let systemBusy = Self("系统正在使用该卷，稍后将再检查一次", "系統正在使用此卷宗，稍後會再檢查一次", "macOS is using this volume. Retrying shortly.")
    static let serviceExit = Self("挂载服务未正常退出，请核对硬盘状态", "裝載服務意外結束，請檢查磁碟狀態", "The mount service stopped unexpectedly. Check the drive.")
    static let verifiedOther = Self("已完成核验，请检查其他分区后推出整盘", "已完成驗證，請檢查其他分割區後再退出整顆磁碟", "Verification finished. Check the other partitions before ejecting the entire drive.")
    static let mountStopped = Self("挂载服务未正常退出", "裝載服務意外結束", "The mount service stopped unexpectedly")
    static let managed = Self("已由其他驱动挂载，Disk Bridge 未接管", "已由其他驅動程式裝載，Disk Bridge 未接管", "Another driver mounted this volume. Disk Bridge left it unchanged.")
    static let autoMenu = Self("自动写入外接 NTFS", "自動寫入外接 NTFS", "Write to External NTFS Drives Automatically")
    static let continueSetup = Self("继续设置磁盘权限…", "繼續設定磁碟權限⋯", "Continue Disk Access Setup…")
    static let systemServices = Self("登录项与后台服务…", "登入項目與背景服務⋯", "Login Items & Background Services…")
    static let unmountStopped = Self("尝试卸载已停止的卷…", "嘗試卸載已停止的卷宗⋯", "Try to Unmount Stopped Volume…")
    static let paused = Self("已暂停自动写入", "已暫停自動寫入", "Automatic writes paused")
    static let switching = Self("正在切回只读，请勿拔盘", "正在切回唯讀，請勿拔除磁碟", "Switching to read-only mode. Keep the drive connected.")
    static let incomplete = Self("设置尚未完成，可从菜单继续验证磁盘权限", "尚未完成設定，可從選單繼續驗證磁碟權限", "Setup is incomplete. Open the drive menu to verify access.")
    static let ejectQuestion = Self("安全推出硬盘？", "要安全退出磁碟嗎？", "Eject this drive safely?")
    static let ejectAction = Self("安全推出", "安全退出", "Eject Safely")
    static let cancel = Self("取消", "取消", "Cancel")
    static let unmounting = Self("正在卸载，请保持连接", "正在卸載，請保持連線", "Unmounting. Keep the drive connected.")
    static let notEjected = Self("推出失败", "退出失敗", "Eject failed")

    static func ejectExplanation(_ names: [String]) -> Self {
        let chinese = names.joined(separator: "、")
        let english = names.joined(separator: ", ")
        return Self("请先保存并关闭文件。将核验写入并推出 \(chinese)。",
                    "請先儲存並關閉檔案。系統將驗證寫入內容並退出 \(chinese)。",
                    "Save and close your files first. Disk Bridge will verify pending writes, then eject \(english).")
    }
}

// Eject diagnostics. Only display names are interpolated.
extension Phrase {
    static let ejectUnknownApp = Self("硬盘正在使用，未能识别占用应用。请关闭文件后重试。", "磁碟使用中，未能識別使用中的 App。請關閉檔案後再試。", "Drive in use. Couldn’t identify the app. Close your files and try again.")
    static let ejectChanged = Self("硬盘或分区已变化，请刷新设备后再试。", "磁碟或分割區已變更，請重新整理裝置後再試。", "The drive or its partitions changed. Refresh the drive list and try again.")
    static let ejectDenied = Self("macOS 拒绝卸载，请检查磁盘访问权限。", "macOS 拒絕卸載，請檢查磁碟取用權限。", "macOS denied the unmount. Check disk access permissions.")
    static let ejectUnknown = Self("未能确认原因，请保持连接并刷新设备。", "無法確認原因，請保持連線並重新整理裝置。", "The cause is unknown. Keep the drive connected and refresh the drive list.")
    static let ejectApps = Self("当时占用", "當時使用中", "In use by")

    static func ejectInUse(_ list: String) -> Self {
        Self("\(list) 正在使用此盘。请保存并关闭文件后重试。",
             "\(list) 正在使用此磁碟。請儲存並關閉檔案後再試。",
             "In use by \(list). Save and close your files, then try again.")
    }
}
