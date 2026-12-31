# Disk Bridge 0.4.0（63）拖拽安装、升级与卸载

[简体中文](#从访达安装) · [繁體中文](#從-finder-安裝) · [English](#install-from-finder) · [构建与验证](#构建与验证)

[第 63 版预览下载和校验文件](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-63)适用于 Apple 芯片 Mac 和 macOS 26.4 或更高版本。仅支持全新安装或从匹配的第 60 版直接升级。第 52 版请先使用[原版卸载包](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-52)。首次试用前请独立备份重要文件。

## 从访达安装

**只拖一个应用。** 第 63 版把卷读写程序放进 `Disk Bridge.app`。需要写入时，再单独确认安装小型磁盘服务。系统设置可能仍列出 **DiskBridge Access**。点「在访达中显示」可定位 `/Library/PrivilegedHelperTools/DiskBridge Access`，它是服务文件。若另见带 `.app` 后缀的旧版本，请先核对安装状态。

**提示未能保存时**，先不要关闭原文件。请另存为新文件，重新打开确认修改仍在，再处理旧文件。未知的 NTFS 数据流可能导致覆盖被拒绝。请勿批量删除以 `._` 开头的文件。[第 63 版测试与限制](bench/direct-63-save.md)

**如果已经用 Pearcleaner 移走应用**，可直接从 DMG 打开 Disk Bridge，选择「清理残留…」。不必先重新安装。请阅读[卸载说明](#卸载与残留清理)。

**在边栏打开和推出。** 从第 57 版起，Disk Bridge 默认把已接管的 NTFS 卷放进访达「位置」。即使桌面不显示硬盘，也可以单击卷名打开。重名时使用实际挂载名，例如 `Data` 和 `Data 1`。点卷名右侧的推出按钮后，等待 Disk Bridge 完成核验并确认可拔盘。多分区硬盘还需确认其他分区都已推出。

**重命名 NTFS 卷。** 保存并关闭该卷里的文件。右键点菜单栏图标，或打开「设置 → 硬盘菜单」。找到显示「可读写」的目标卷，选下方的「重命名卷…」。核对标题中的访达名称，再输入新名并点「重命名」。输入框显示实际卷标，两个盘重名时，访达添加的数字后缀不会写入卷标。最多 32 个 UTF-16 代码单元。空名、首尾空格、开头的点或短横线、结尾的点以及部分特殊字符不接受。

Disk Bridge 会尝试正常卸载所选卷，核验已有写入，修改并读回卷标，再尝试自动挂载。被占用时会保留原挂载。若已保存但系统仍显示旧名，请安全推出后重新连接。若重新挂载失败，请在「磁盘工具」检查该卷。看到未能核验的提示时请保留恢复日志，先检查磁盘。第 58 版的改名功能已通过镜像验证，尚待实盘和 Windows 往返验证。首次试用请使用有备份的测试盘。

**拔线前再看一眼访达。** 如果硬盘一直插着，解锁 Mac 后系统可能重新以只读方式挂载。第 58 版重新扫描到该盘已挂载，或无法读取设备清单时，会撤下旧的「已安全推出」提示。若卷又出现在访达，请重新推出并等本次核验完成。

- 在 Disk Bridge 设置中关闭「在访达边栏显示」，只会移除应用自动添加的入口。手动固定的入口保留。若自动添加失败，可从菜单栏打开卷，再选访达「文件 → 添加到边栏」。
- 如果额外看到 `<`，这是访达对本机私有连接显示的合并入口。请按卷名操作。可在「访达 → 设置 → 边栏」关闭「已连接的服务器」，这也会隐藏其他服务器。Disk Bridge 不改动此开关，不会把硬盘共享给局域网。
- 访达默认隐藏 NTFS 根目录下带 Windows 隐藏属性的 `System Volume Information`、`$RECYCLE.BIN`、`RECYCLER` 和 `RECYCLED`。原目录、文件内容和 Windows 属性保持不变。用「前往 → 前往文件夹」输入完整路径仍可访问。普通同名目录和子目录不受影响。已有真实的同名 AppleDouble 文件时，使用原文件。

镜像右侧的系统设置示意图和[源码地址](https://github.com/CroissanTTs/DiskBridge)仅供参考。

1. **拖拽安装。** 打开 DMG，将 Disk Bridge 拖到「应用程序」。如果已有同名应用，请先看下方的升级说明。
2. **从「应用程序」打开 Disk Bridge。** 保留访达窗口。macOS 需要先收到启动请求，才可能在「隐私与安全性」中显示拦截记录。正常打开后即可推出 DMG，跳过第三步。
3. **仅当提示「无法验证」时**，先点「完成」。核对下载来源与 SHA-256。确认可信后，双击右侧的绿色快捷方式，或手动打开「系统设置 → 隐私与安全性」。核对被拦截的文件名，再按需选择「仍要打开」。按钮只打开设置页面，所有授权由你本人决定。若系统报告恶意软件、文件损坏或管理策略限制，请停止。[Apple 安全提示](https://support.apple.com/zh-cn/102445)

### 打开后设置 NTFS 写入

- **没有可用的外接 NTFS 盘，到这里就装好了。** Disk Bridge 在菜单栏等待，不自动配置服务或要求验证硬盘。macOS 可能单独显示下载安全或登录项提示。

- 连接一块由 macOS 以只读方式挂载的外接 NTFS 数据盘。若还没完成设置，应用会先说明用途。只看文件，可以点「稍后设置」。本次运行期间，同一次接入只提示一次。刷新、唤醒和同盘多个分区都不会反复弹窗。启动前已经接好的盘也会检查。

- 需要保存修改时，点「配置磁盘服务」，在系统弹窗确认管理员授权。只为 **DiskBridge Access** 开启「完全磁盘访问权限」。保持 NTFS 盘连接，点「验证权限」。通过只读检查后点「完成并启用」。以后符合条件的外接 NTFS 数据盘会自动进入读写流程。已暂停自动写入的用户可在设置中重新打开。

**想提前设置**　右键点菜单栏图标，选「管理磁盘服务…」。配置服务本身不需要硬盘。验证权限需要一块符合条件的 NTFS 盘，接好后可选「继续设置磁盘权限…」。APFS、exFAT、其他驱动接管的卷和未通过初筛的盘不触发引导。无需格式化、使用终端或另外打开安装器。

**从第 60 版升级**　先保存文件、安全推出由 Disk Bridge 管理的硬盘，退出旧版并保留原版 DMG。将新版拖入「应用程序」替换旧版，再从「应用程序」打开。右键点菜单栏图标，选「管理磁盘服务… → 更新服务」，也可等下次接入 NTFS 盘时再更新。更新服务并重新挂载后，新版保存保护才会生效。这份预览只支持与构建样本完全匹配的第 60 版服务。其他版本应先使用原版工具卸载。遇到不明文件或残留服务时停止覆盖。

### 卸载与残留清理

| 从设置卸载 | 主程序移走后从 DMG 清理 |
| --- | --- |
| ![从设置卸载](direct/uninstall-60.png) | ![主程序移走后从 DMG 清理](direct/rescue-60.png) |

1. 保存文件，正常推出 Disk Bridge 接管的所有卷，退出其他正在运行的副本。卸载不会强制推出或删除外接盘文件。
2. 右键点菜单栏图标，选择「设置」，在底部点 **「彻底卸载 Disk Bridge…」**。若隐藏了图标，从「应用程序」再次打开 Disk Bridge 即可。如果主程序已经移走，直接打开第 63 版 DMG 中的 Disk Bridge，选择 **「清理残留…」**。
3. 核对说明，决定是否同时将已完成的恢复记录移到废纸篓。默认保留。目录中只要有未完成、被占用或无法识别的记录，就会保留整个目录。确认卸载后，如 macOS 请求管理员授权，请确认移除已核对的服务。未配置过服务时可跳过这次授权。
4. 查看结果。程序检查服务、配对记录、收据和当前账户的登录项，移除自己添加的失效边栏条目，清除本账户偏好设置，将专用缓存和已核对的主程序移到废纸篓。其他账户的偏好和手动添加的收藏保留。遇到无法确认的项目时，请先看提示，勿手动删除同名文件。
5. 点击「查看完全磁盘访问权限」。若仍列有 DiskBridge Access，请手动关闭或移除它。用 DMG 补救后也可核对「通用 → 登录项与扩展」。系统权限记录可能在软件移除后仍然显示。Disk Bridge 不会替你修改隐私设置。

「管理磁盘服务… → 卸载服务…」会保留应用和个人设置。DMG 可清理本版和匹配的第 60 版服务，也可识别一部分只剩服务程序的历史安装。服务文件、收据或配对信息不匹配时会停止，保留原件和恢复日志。

## 從 Finder 安裝

**只需拖曳一個 App。** 第 63 版將卷宗讀寫程式放進 `Disk Bridge.app`。需要寫入時，再確認安裝小型磁碟服務。系統設定仍可能列出 **DiskBridge Access**。按「在 Finder 中顯示」可找到服務檔案 `/Library/PrivilegedHelperTools/DiskBridge Access`。若另見帶 `.app` 副檔名的舊版，請先核對安裝狀態。

**若無法儲存**，請先保留開啟中的文件，另存新檔並重新開啟，確認修改仍在。未知的 NTFS 資料流可能會導致覆寫遭拒。請勿批次刪除以 `._` 開頭的檔案。[第 63 版測試與限制](bench/direct-63-save.md)

**若已用 Pearcleaner 移走 App**，可直接從 DMG 打開 Disk Bridge，選「清理殘留⋯」。不用先重新安裝。請參閱[移除說明](#移除與清理殘留)。

**在側邊欄打開與退出。** 從第 57 版起，Disk Bridge 預設將已接管的 NTFS 卷宗加入 Finder「位置」。即使桌面不顯示磁碟，也能按卷宗名稱打開。按旁邊的退出按鈕後，請等候 Disk Bridge 確認可以拔除磁碟。若還有其他分割區，也要先安全退出。

**重新命名 NTFS 卷宗。** 儲存並關閉該卷宗上的檔案。在選單列圖像按右鍵，或打開「設定 → 磁碟選單」。找到標為「可讀寫」的卷宗，選擇下方的「重新命名卷宗⋯」。核對標題中的 Finder 名稱，輸入新名稱後按「重新命名」。欄位顯示實際卷標，Finder 為重名卷宗附加的數字不會寫入。上限為 32 個 UTF-16 單位，無法使用空白名稱、開頭或結尾的空格、開頭的句點或連字號、結尾的句點及部分特殊字元。

Disk Bridge 會嘗試正常卸載所選卷宗、驗證先前寫入的資料、修改並讀回卷標，再嘗試自動裝載。檔案被佔用時，原裝載會保留。若名稱已儲存但仍顯示舊名稱，請安全退出後重新連接。若無法重新裝載，請從「磁碟工具程式」檢查卷宗。若無法驗證，請保留復原日誌並先檢查磁碟。第 58 版已通過映像檔驗證，尚待實碟和 Windows 往返驗證。首次試用請選擇有備份的測試磁碟。

**拔線前再檢查 Finder。** 若磁碟仍接著，解鎖 Mac 後系統可能以唯讀方式重新裝載。第 58 版重新掃描到該磁碟已裝載，或無法讀取裝置清單時，會清除先前的「已安全退出」提示。若卷宗再次出現在 Finder，請重新退出並等候這次驗證完成。

- 在 Disk Bridge 設定中關閉「在 Finder 側邊欄顯示」只會移除自動加入的項目。手動加入的項目會保留。若無法自動加入，可從選單列打開卷宗，再選 Finder「檔案 → 加入側邊欄」。
- 若另見 `<`，這是 Finder 將本機私人連線合併顯示的項目。請依卷宗名稱操作。可在 Finder 設定的「側邊欄」關閉「已連接的伺服器」，這也會隱藏其他伺服器。Disk Bridge 不會更改此設定或在區域網路分享磁碟。
- Finder 預設隱藏 NTFS 根目錄中具有 Windows 隱藏屬性的 `System Volume Information`、`$RECYCLE.BIN`、`RECYCLER` 和 `RECYCLED`。原始資料與 Windows 屬性保持不變，仍可透過完整路徑存取。一般同名目錄、子目錄和既有的 AppleDouble 檔案不受影響。

映像檔右側的示意圖和[原始碼網址](https://github.com/CroissanTTs/DiskBridge)僅供參考。

升級前請儲存檔案、安全退出受管理的磁碟並結束舊版。保留原版 DMG。此映像檔只支援更新相符的第 60 版服務，其他版本請先使用對應工具移除。替換並開啟新版後，在選單列圖示按右鍵，選「管理磁碟服務⋯ → 更新服務」，也可等下次接上 NTFS 磁碟時再更新。更新服務並重新掛載後，新版儲存保護才會生效。第 52 版請先使用[原版移除工具](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-52)。

1. **拖曳安裝。** 打開 DMG，將 Disk Bridge 拖到「應用程式」。
2. **從「應用程式」打開 Disk Bridge。** 保留 Finder 視窗。嘗試開啟後，「隱私權與安全性」才可能顯示阻擋記錄。正常開啟即可退出映像檔，略過第三步。
3. **只有在 Apple 無法驗證時**，先按「完成」。核對來源和 SHA-256，確認可信後，可按兩下 DMG 右側的綠色按鈕，或手動開啟「系統設定 → 隱私權與安全性」。核對檔名後再決定是否按「強制打開」。捷徑只會開啟設定頁面，所有權限仍由你親自確認。若系統提示惡意軟體、檔案損壞或管理限制，請停止。[Apple 安全說明](https://support.apple.com/zh-tw/102445)

### 開啟後設定 NTFS 寫入

- **沒有符合條件的 NTFS 磁碟，安裝到此完成。** App 會留在選單列。macOS 仍可能顯示下載安全性或登入項目提示。

- 當 macOS 以唯讀方式掛載外接 NTFS 資料磁碟，尚未完成設定時會出現引導。按「稍後設定」後，本次執行期間同一次接入不再提示。APFS 和 exFAT 不會觸發引導。

- 若要寫入，按「設定磁碟服務」並在系統視窗確認管理者授權。只為 **DiskBridge Access** 開啟「完全取用磁碟」。按「驗證權限」，通過唯讀檢查後按「完成並啟用」。也可在選單列圖示上按右鍵，選「管理磁碟服務⋯」提前設定服務。權限驗證時才需要接上 NTFS 磁碟，可從「繼續設定磁碟權限⋯」恢復。

### 移除與清理殘留

| 從設定移除 | 移走 App 後從 DMG 清理 |
| --- | --- |
| ![從設定移除](direct/zh-Hant/uninstall-60.png) | ![移走 App 後從 DMG 清理](direct/zh-Hant/rescue-60.png) |

1. 儲存檔案，安全退出所有由 Disk Bridge 接管的卷宗，結束其他執行中的副本。不會強制退出或刪除外接磁碟檔案。
2. 在選單列圖像按右鍵，選「設定 → 完整移除 Disk Bridge⋯」。若已隱藏圖像，可從「應用程式」再次打開 App。若已移走 App，直接打開第 63 版 DMG 內的 Disk Bridge，選「清理殘留⋯」。
3. 復原記錄預設保留。勾選清理後，若有未完成、使用中或無法識別的記錄，仍會保留整個目錄。確認後，依 macOS 提示授權移除服務。未設定服務時無須管理者授權。
4. 查看結果。系統服務會對此 Mac 的所有使用者停用。程式檢查服務、配對記錄、收據及目前帳號的登入項目，清除自己加入的失效側邊欄項目與個人設定，將專用快取與已核對的 App 移到垃圾桶。其他帳號的偏好設定與手動收藏保留。遇到無法核對的項目，請保留原件。
5. 按「查看完全取用磁碟」，若仍列出 DiskBridge Access，請自行關閉或移除。從 DMG 清理後也可檢查「一般 → 登入項目與延伸功能」。系統可能保留權限記錄。

「管理磁碟服務⋯ → 移除服務⋯」會保留 App 和個人設定。DMG 支援清理本版與相符的第 60 版服務，以及只剩已知服務程式的部分舊版。檔案、收據或配對記錄不符就會停止。

## Install from Finder

**Drag one app.** Build 63 includes the volume worker inside `Disk Bridge.app`. Writing requires a separate, administrator-approved system service. System Settings may still list **DiskBridge Access**. Use **Show in Finder** to locate the service file at `/Library/PrivilegedHelperTools/DiskBridge Access`. If you see an older copy ending in `.app`, check the service status first.

**If saving fails**, keep the document open, save under a new name and reopen the copy to confirm your edits. An unknown NTFS stream can prevent replacement. Keep the `._` files alongside the originals. [Build 63 tests and limits](bench/direct-63-save.md#english)

**Already moved the app to the Trash?** Open Disk Bridge directly from the DMG and choose **Clean Up…**. You can [remove known leftovers](#uninstall-or-clean-up) without reinstalling.

**Open and eject from the sidebar.** Since build 57, Disk Bridge adds managed NTFS volumes to **Locations** in Finder by default, even if desktop disk icons are off. Click the mount name to open it. Drives with the same label use distinct names such as `Data` and `Data 1`. After clicking Eject, wait for Disk Bridge to finish verification and confirm it is safe to disconnect. Eject any other partitions on the same device too.

**Rename an NTFS volume.** Save and close its files. Right-click the menu bar icon or use **Settings → Drive Menu**. Under the target **Read & Write** volume, choose **Rename Volume…**. Check the Finder name in the title, enter a new name and click **Rename**. The field shows the actual NTFS label. Finder’s extra number for duplicate names stays local. The limit is 32 UTF-16 units. Empty names, leading or trailing spaces or dots, a leading hyphen and certain special characters are blocked.

Disk Bridge requests a normal unmount of the selected volume, verifies previous writes, changes and reads back the label, then tries to remount it. A busy volume stays mounted. If the name was saved but macOS still shows the old one, safely eject and reconnect. If remounting fails, check the volume in Disk Utility. If verification fails, keep the recovery log and check the drive. Build 58 has passed image tests. Physical drive and Windows round trips are pending. Use a backed-up test drive for your first trial.

**Check Finder again before unplugging.** If you leave the drive connected, macOS may remount it read-only when you unlock your Mac. Build 58 clears the previous ejection message when a scan detects a remount or fails to obtain the drive list. If the volume reappears, eject it again and wait for verification.

- Turning off **Show in Finder Sidebar** in Disk Bridge removes only the app’s entries. User pins stay in place. If automatic insertion fails, open the volume from Disk Bridge and choose **File > Add to Sidebar** in Finder.
- A separate `<` entry can group local socket mounts together. Use the named row for each drive. To hide the group, turn off **Connected servers** under **Finder Settings > Sidebar**. This hides other servers too. Disk Bridge leaves that preference alone and does not share the disk on your network.
- Finder hides `System Volume Information`, `$RECYCLE.BIN`, `RECYCLER` and `RECYCLED` only at the root of NTFS volumes and only when Windows marks the folder hidden. The original folders stay accessible by path. Windows attributes, ordinary namesakes, nested folders and existing AppleDouble files stay intact.

The settings illustration and [source address](https://github.com/CroissanTTs/DiskBridge) on the right are for reference.

Before upgrading, save your work, safely eject managed drives and quit Disk Bridge. Keep the original DMG. This image can update the matching build 60 service. Use the original removal tool for other versions before copying. After replacing and opening the app, right-click the menu bar icon and choose **Manage Disk Service… → Update Service**, or wait for the prompt when you next connect an NTFS drive. The new save protection takes effect after the service update and remount. For build 52, use its [original removal package](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-52) first.

1. **Drag to install.** Open the DMG and drag Disk Bridge to Applications.
2. **Open Disk Bridge from Applications.** Keep the Finder window open. macOS can show a blocked app in Privacy & Security only after a launch attempt. If the app opens normally, eject the DMG and skip step 3.
3. **Only if Apple cannot verify the app**, click **Done**. Check the source and SHA-256. For a trusted copy, double-click the green **Privacy & Security** shortcut on the right, or open **System Settings → Privacy & Security** manually. Check the blocked filename before choosing **Open Anyway** if available. The shortcut only opens the settings pane. All approvals are yours. Stop for malware, damage or management-policy warnings. [Apple’s guidance](https://support.apple.com/en-us/102445)

### Set up NTFS writes after launch

- **No NTFS drive connected? You’re done for now.** Disk Bridge waits in the menu bar. macOS may still show its own download or login item notices.

- When macOS mounts an eligible external NTFS data drive read-only, Disk Bridge checks whether you need setup. Drives connected before launch also count. Choose **Set Up Later** to keep reading. During this app session, the same connection won’t trigger another prompt. APFS and exFAT drives never trigger NTFS setup.

- To save changes, click **Set Up Service** and confirm the macOS administrator prompt. Grant Full Disk Access only to **DiskBridge Access**. Keep the drive connected, click **Verify Access**, then **Finish & Enable** after the read-only check. To install the service in advance, right-click the menu bar icon and choose **Manage Disk Service…**. Verification needs a live NTFS drive. Resume with **Continue Disk Access Setup…**.

### Uninstall or clean up

| Uninstall from Settings | Clean up from the DMG after removing the app |
| --- | --- |
| ![Uninstall from Settings](direct/en/uninstall-60.png) | ![Clean up from the DMG after removing the app](direct/en/rescue-60.png) |

1. Save your work, eject all volumes managed by Disk Bridge and quit any other copies. Removal never forces an eject or deletes files from your external drives.
2. Right-click the menu bar icon and choose **Settings → Uninstall Disk Bridge…** at the bottom. If the icon is hidden, reopen the app from Applications. If you already removed the app, open Disk Bridge directly from the build 63 DMG and choose **Clean Up…**.
3. Review the changes. Recovery records stay by default. If you choose to move completed records to the Trash, any pending, locked or unknown entry protects the entire folder. Confirm removal and approve the macOS administrator prompt if a service is installed.
4. Review the result. The service is removed for all accounts. Disk Bridge checks the service, pairing, receipt and your login item, removes its own stale sidebar entries, clears your preferences and moves the app and its cache to the Trash. Other users’ preferences and manual pins stay intact. Keep any unrecognized files for review.
5. Choose **Review Full Disk Access**. If DiskBridge Access is still listed, turn it off or remove it. After cleanup from the DMG, also check **General → Login Items & Extensions**. macOS can retain permission records. [Apple’s privacy settings guide](https://support.apple.com/guide/mac-help/change-privacy-security-settings-on-mac-mchl211c911f/mac)

**Manage Disk Service… → Remove Service…** keeps the app and preferences. The DMG recognizes the matching build 63 and 60 services and some older installations where only the known service executable or bundle remains. Mismatched files, receipts and pairing data stop cleanup.

## 构建与验证

主程序和系统组件使用 ad hoc 签名。镜像和内置 PKG 没有 Developer ID 签名或 Apple 公证。摘要用于比对文件内容，无法证明发布者身份。浏览器下载的镜像或应用可能会被 Gatekeeper 拦截。

第 58 版沿用每次挂载独立的会话标识，在本机 NFS 导出路径末尾加上已核对的挂载名称。服务仍只接受当前会话完整的导出路径。[同名卷测试](../lab/ntfs_local/README.md#构建与自动测试)验证名称、挂载隔离和文件读写。

[第 56 版验证记录](bench/direct-56-verification-20261221.csv)涵盖 13 次访达桌面挂载。名称均符合预期。其中两次测试进程直接卸载时收到 `EPERM`，改用系统工具正常卸载。未强制推出，未使用真实外接盘。

[第 57 版验证记录](bench/direct-57-finder.md)列出边栏、隐藏目录和磁盘完整性的验证范围。边栏使用 macOS 已弃用的 `LSSharedFileList` 接口。系统版本变化可能使自动添加失效，菜单栏的打开、推出和写入核验独立运行。

[第 58 版验证记录](bench/direct-58-rename.md)介绍卷标改名、断写恢复、重新挂载和旧推出提示的测试范围。

[第 59 版验证记录](bench/direct-59-single-app.md)列出单应用安装、旧服务清理、权限隔离和空闲退出测试。权限面板中可能保留先前的系统记录。移除服务不会重置其他程序的隐私权限。

[第 60 版验证记录](bench/direct-60-uninstall.md)列出卸载与 DMG 清理测试、旧版样本和还需实机复核的项目。

[第 63 版验证记录](bench/direct-63-save.md)涵盖文稿替换、来源标记、合成镜像测试和从公开第 60 版升级的模拟验证。图中卸载流程沿用第 60 版。

在仓库根目录执行以下命令。布局工具只在构建时使用。下载[第 60 版原始 DMG](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-60) 放到 `dist/` 下，核对 SHA-256 为 `e3e1c07a965474758c7fa3de209ed71aaadda645874ea83c98d7a4174fbb41d1`。全新安装专用包可在构建和验证命令中都去掉 `--upgrade-from` 和对应路径。

```sh
python3 -m venv .work/dmg-env
.work/dmg-env/bin/python -m pip install --require-hashes -r tools/requirements-dmg.txt
.work/dmg-env/bin/python -B tools/direct.py --dmg --upgrade-from dist/DiskBridge-0.4.0-60-mac-arm64-ThreeStep.dmg
.work/dmg-env/bin/python -B tools/test_dmg_setup.py --image dist/DiskBridge-0.4.0-63-mac-arm64-ThreeStep.dmg --upgrade-from dist/DiskBridge-0.4.0-60-mac-arm64-ThreeStep.dmg
python3 -B tools/test_direct_setup.py
.work/dmg-env/bin/python -B tools/test_uninstall_trash.py
(cd dist && shasum -a 256 -c DiskBridge-0.4.0-63-mac-arm64-ThreeStep.dmg.sha256)
```

每份 DMG 最多直接升级一个旧版本。可重复传入 `--orphan-from`，在临时目录检测已核对的历史服务样本。若要为 GitHub 第 52 版单独构建升级镜像，应在两条命令中都指定原版 `DiskBridge-0.4.0-52-mac-arm64.pkg`，并先核对其 SHA-256 为 `ef012fa77875e5fc0371336eb7f5b3fe87cf09e009f24bdbb02a20309d1eb77a`。各构建使用相同输出文件名，保存好已经分发的原始镜像和清单。`--verify-only` 在临时目录构建和核对，不输出镜像。上述测试只挂载本地测试镜像、读取本机安装状态，并在临时目录模拟授权、文件替换和服务注册。测试不会请求管理员权限、注册真实服务或接管外接盘。

- 安装说明与拖拽区共用一个访达窗口。用 AppKit 离屏渲染唯一一张操作示意图，生成 1× 和 2× 两种分辨率的 TIFF 背景，不读取用户屏幕。右侧「双击此快捷键打开隐私与安全性」是使用自定义图标的原生 Internet Location，名称为 `Privacy & Security`。链接只包含指向本机系统设置的 `x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension`，不含脚本或安装器。源码地址是背景文字。
- 在访达打开镜像验收。默认窗口为 912 × 488 点。三步共用浅青色背景和青色编号圆标。检查左下方的 44 点圆标和 23 点首次打开标题，确认中英文提示、右侧示意图和源码地址完整可见。访达在同一窗口共用 128 点图标尺寸。「双击此快捷键打开隐私与安全性」按钮为 128 × 44 点，上下留白与面板同色。方形选框由访达绘制。双击右侧按钮，核对系统窗口标题为「隐私与安全性」，无需点击「仍要打开」。
- DMG 提供真正的菜单栏主程序，标识为 `app.diskbridge.direct`。配置、升级、卸载按钮都在同一个应用内。服务包不含 `/Applications`，不修改用户拖入的应用。
- 主程序使用系统挂载通知和外接物理卷信息。无盘时不启动服务检查和权限向导。只读 NTFS 分区通过初筛后，按物理连接标识合并提示。主动重试不受「稍后设置」限制。即使保留了旧的写入授权，服务核验完成前也不会启动卷进程。
- 每次配置先核对运行中程序和磁盘副本的代码标识。应用只接受编译时固定摘要的服务包，在管理员确认后经系统 Installer 安装。应用不会删除下载隔离属性、修改 Gatekeeper 或自动授予隐私权限。
- 卷进程位于 `Disk Bridge.app/Contents/Helpers/DiskBridgeVolume`，以登录用户身份运行。系统服务位于 `/Library/PrivilegedHelperTools/DiskBridge Access`，仅向指定卷程序交付通过检查的分区描述符。服务会检查签名、当前用户、父进程和配对记录。移走应用后拒绝新的分区交接。已挂载的卷尝试正常卸载，被占用时等待重试。没有连接后，服务约 15 秒退出，系统仍保留按需启动登记。
- 已配置的服务须完整匹配。仅剩服务文件时，须同时缺少配对记录、启动配置和两种安装收据，所有文件的摘要和目录结构符合[已知清单](../tools/known-service-orphans.json)或当前构建。遇到未知服务、符号链接、额外副本、已有挂载或占用时会停止。
- 作为稳定版发布前仍需在干净 Mac 上用浏览器下载，测试首次放行、取消授权、拖拽、升级、正常卸载、重装、NTFS 权限和真盘读写。离屏测试和本地复制无法覆盖全部系统交互。
