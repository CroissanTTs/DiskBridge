# Disk Bridge 0.4.0（55）拖拽安装与按需设置

[简体中文](#从访达安装) · [繁體中文](#從-finder-安裝) · [English](#install-from-finder) · [构建与验证](#构建与验证)

本页描述本地测试版，适用于 Apple 芯片和 macOS 26.4 或更高版本。GitHub 第 52 版仍使用 PKG，见[原版安装指南](NTFS-DIRECT.md)。

## 从访达安装

1. 双击 DMG，把 **Disk Bridge** 拖到右侧的「应用程序」。如果 Mac 上已有同名应用，请先看下方的升级说明。
2. 从「应用程序」打开 **Disk Bridge**。复制完成后可以推出 DMG。直接打开镜像中的应用只会显示拖拽说明或已有服务的管理页面。
3. **没有可用的外接 NTFS 盘，到这里就装好了。** Disk Bridge 在菜单栏等待，不自动配置服务或要求验证硬盘。macOS 可能单独显示下载安全或登录项提示。
4. 连接一块由 macOS 以只读方式挂载的外接 NTFS 数据盘。若还没完成设置，应用会先说明用途。只看文件，可以点「稍后设置」。本次运行期间，同一次接入只提示一次。刷新、唤醒和同盘多个分区都不会反复弹窗。启动前已经接好的盘也会检查。
5. 需要保存修改时，点「配置磁盘服务」，在系统弹窗确认管理员授权。只为 **DiskBridge Access** 开启「完全磁盘访问权限」。保持 NTFS 盘连接，点「验证权限」。通过只读检查后点「完成并启用」。以后符合条件的外接 NTFS 数据盘会自动进入读写流程。已暂停自动写入的用户可在设置中重新打开。

**想提前设置**　右键点菜单栏图标，选「管理磁盘服务…」。配置服务本身不需要硬盘。验证权限需要一块符合条件的 NTFS 盘，接好后可选「继续设置磁盘权限…」。APFS、exFAT、其他驱动接管的卷和未通过初筛的盘不触发引导。无需格式化、使用终端或另外打开安装器。

**升级**　先保存文件、安全推出由 Disk Bridge 管理的硬盘，退出旧版。保留原版 DMG。这份本地镜像可更新与构建时完全相符的第 54 版服务。替换主程序后，接入 NTFS 盘或主动管理服务时才会提示更新。更新完成前，旧服务无法为新版应用写盘。其他版本应先用原版本的配套工具卸载。遇到不明文件或残留服务时停止覆盖。

**卸载**　从未配置服务时，关闭「登录时自动启动」，退出应用并将它移到废纸篓即可。已配置时先安全推出受管理的硬盘，右键点菜单栏图标，选「管理磁盘服务… → 卸载服务…」。确认后退出，再将 Disk Bridge 移到废纸篓。若已先移走应用，请打开与已安装服务完全匹配的原版 DMG，从里面打开 Disk Bridge 卸载服务。偏好设置和恢复日志会保留。

**若提示 Apple 无法验证**，先点「完成」。核对来源和 SHA-256。只有在确认可信且系统提供选项时，才到「系统设置 → 隐私与安全性」底部核对被拦截的文件并选择「仍要打开」。如果系统报告恶意软件、文件损坏或管理策略限制，请停止。请保留系统安全保护。[Apple 安全提示](https://support.apple.com/zh-cn/102445)

## 從 Finder 安裝

1. 打開 DMG，將 **Disk Bridge** 拖到「應用程式」，再從那裡打開。複製後即可退出映像檔。升級前請儲存檔案、安全退出受管理的磁碟並結束舊版。保留原版 DMG。這份測試映像檔只支援更新相符的第 54 版服務，其他版本請先使用對應工具移除。
2. **沒有符合條件的 NTFS 磁碟，安裝到此完成。** App 會留在選單列。macOS 仍可能顯示下載安全性或登入項目提示。
3. 當 macOS 以唯讀方式掛載外接 NTFS 資料磁碟，尚未完成設定時會出現引導。按「稍後設定」後，本次執行期間同一次接入不再提示。APFS 和 exFAT 不會觸發引導。
4. 若要寫入，按「設定磁碟服務」並在系統視窗確認管理者授權。只為 **DiskBridge Access** 開啟「完全取用磁碟」。按「驗證權限」，通過唯讀檢查後按「完成並啟用」。也可在選單列圖示上按右鍵，選「管理磁碟服務⋯」提前設定服務。權限驗證時才需要接上 NTFS 磁碟，可從「繼續設定磁碟權限⋯」恢復。
5. 尚未安裝過服務時，關閉登入時啟動，結束 App 後移到垃圾桶即可。如已安裝服務，先安全退出受管理的磁碟，選「管理磁碟服務⋯ → 移除服務⋯」，確認後結束 App，再將 Disk Bridge 移到垃圾桶。若已先移走 App，可從原 DMG 打開完全相符的版本，移除殘留服務。偏好設定與復原記錄會保留。

若 Apple 無法驗證，請先關閉提示，核對來源和 SHA-256。只有確定可信且系統允許時，才在「系統設定 → 隱私權與安全性」確認開啟。若系統提示惡意軟體、檔案損壞或管理限制，請停止。[Apple 安全說明](https://support.apple.com/zh-tw/102445)

## Install from Finder

1. Open the DMG. Drag **Disk Bridge** to **Applications**, then open it from Applications. You can eject the image after copying. Before upgrading, save your work, safely eject managed drives and quit Disk Bridge. Keep the original DMG. This test image can update one matching build 54 service. Use the original removal tool for other versions before copying.
2. **No NTFS drive connected? You’re done for now.** Disk Bridge waits in the menu bar. macOS may still show its own download or login item notices.
3. When macOS mounts an eligible external NTFS data drive read-only, Disk Bridge checks whether you need setup. Drives connected before launch also count. Choose **Set Up Later** to keep reading. During this app session, the same connection won’t trigger another prompt. APFS and exFAT drives never trigger NTFS setup.
4. To save changes, click **Set Up Service** and confirm the macOS administrator prompt. Grant Full Disk Access only to **DiskBridge Access**. Keep the drive connected, click **Verify Access**, then **Finish & Enable** after the read-only check. To install the service in advance, right-click the menu bar icon and choose **Manage Disk Service…**. Verification needs a live NTFS drive. Resume with **Continue Disk Access Setup…**.
5. If you never installed the service, disable Open at Login, quit and move the app to the Trash. Otherwise, first eject managed drives, right-click the menu bar icon and choose **Manage Disk Service… → Remove Service…**. Confirm, quit, then move Disk Bridge to the Trash. If you already removed the app, open Disk Bridge from the exact DMG that installed the service to remove it. Preferences and recovery logs are preserved.

If Apple cannot verify the download, click **Done**. Check the source and SHA-256. Only for a trusted copy, review **System Settings → Privacy & Security → Open Anyway** if available. Stop for malware, damage or management-policy warnings. Keep system protections enabled. [Apple’s guidance](https://support.apple.com/en-us/102445)

## 构建与验证

主程序和系统组件使用 ad hoc 签名。镜像和内置 PKG 没有 Developer ID 签名或 Apple 公证。摘要用于比对文件内容，无法证明发布者身份。浏览器下载的镜像或应用可能会被 Gatekeeper 拦截。

在仓库根目录执行以下命令。布局工具只在构建时使用。本地第 55 版使用已核对的第 54 版 DMG 作为升级来源，其 SHA-256 为 `4c00cf4076661c3372449555a5467bcacd836692d854ecb8ca4926a3b7b8a1e6`。仅需全新安装时，可在构建和验证命令中都去掉 `--upgrade-from` 和对应路径。

```sh
python3 -m venv .work/dmg-env
.work/dmg-env/bin/python -m pip install --require-hashes -r tools/requirements-dmg.txt
.work/dmg-env/bin/python -B tools/direct.py --dmg --upgrade-from dist/DiskBridge-0.4.0-54-mac-arm64.dmg
.work/dmg-env/bin/python -B tools/test_dmg_setup.py --image dist/DiskBridge-0.4.0-55-mac-arm64.dmg --upgrade-from dist/DiskBridge-0.4.0-54-mac-arm64.dmg
python3 -B tools/test_direct_setup.py
(cd dist && shasum -a 256 -c DiskBridge-0.4.0-55-mac-arm64.dmg.sha256)
```

每份 DMG 最多匹配一个旧版本。若要为 GitHub 第 52 版单独构建升级镜像，应在两条命令中都指定原版 `DiskBridge-0.4.0-52-mac-arm64.pkg`，并先核对其 SHA-256 为 `ef012fa77875e5fc0371336eb7f5b3fe87cf09e009f24bdbb02a20309d1eb77a`。各构建使用相同输出文件名，保存好已经分发的原始镜像和清单。`--verify-only` 在临时目录构建和核对，不输出镜像。上述测试只挂载本地测试镜像、读取本机安装状态，并在临时目录模拟授权、文件替换和服务注册。测试不会请求管理员权限、注册真实服务或接管外接盘。

- DMG 提供真正的菜单栏主程序，标识为 `app.diskbridge.direct`。配置、升级、卸载按钮都在同一个应用内。服务包不含 `/Applications`，不修改用户拖入的应用。
- 主程序使用系统挂载通知和外接物理卷信息。无盘时不启动服务检查和权限向导。只读 NTFS 分区通过初筛后，按物理连接标识合并提示。主动重试不受「稍后设置」限制。即使保留了旧的写入授权，服务核验完成前也不会启动卷进程。
- 每次配置先核对运行中程序和磁盘副本的代码标识。应用只接受编译时固定摘要的服务包，在管理员确认后经系统 Installer 安装。应用不会删除下载隔离属性、修改 Gatekeeper 或自动授予隐私权限。
- 系统服务和卷进程位于 `/Library/PrivilegedHelperTools/DiskBridge Access.app`。卷进程仍以登录用户身份运行。系统服务限定卷进程的路径、所有权和签名，卷进程用系统保管的授权记录核对正在运行的主程序。识别出活动挂载、异常文件或不匹配的服务时停止操作。
- 公开分发前仍需在干净 Mac 上用浏览器下载，测试首次放行、取消授权、拖拽、升级、正常卸载、重装、NTFS 权限和真盘读写。离屏测试和本地复制无法覆盖全部系统交互。
