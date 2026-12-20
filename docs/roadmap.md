# What’s next · 下一版计划 · 後續計畫

[Public release](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0) · [简体中文](#简体中文) · [繁體中文](#繁體中文)

## In development

**Build 51** adds Simplified Chinese, Traditional Chinese and English to the Mac app, installer and uninstaller. The public v0.4.0 download is still build 49 and uses Simplified Chinese. The [Japanese project overview](../README.ja.md) remains available. Japanese app localization is deferred.

Choose a language in the top-right corner of the first permission screen or open the menu bar panel and choose **Settings → Language**. With **System Default**, Disk Bridge uses the first supported language in the Mac’s preferred list at launch and falls back to English. Manual changes take effect immediately and persist across launches. They leave connected drives, write permissions and pending warnings intact. macOS controls the installer and system prompts separately.

Build 50 introduced three independent controls in Settings.

- **Open at Login** requests background startup by default. Turning it off leaves the current session running.
- **Show Menu Bar Icon** controls visibility. Command-dragging the icon out of the menu bar also hides it. Active volumes stay connected. Open Disk Bridge from Applications or Spotlight to restore the icon or use **Drive Menu** to eject a drive safely.
- **Automatic NTFS Writes** controls automatic access to eligible external NTFS data volumes. Initial permission checks and consent still apply. Save and close documents before pausing writes.

### Before release

1. Verify a clean install and an upgrade on a test Mac. Check the permission flow, login and hidden-icon recovery in each language, including canceled prompts.
2. Test in-place saves and replacement of disposable Word, Excel and PDF files in real apps. Reopen them in Windows, edit and check them again on the Mac. Check busy files, two drives with the same name, interrupted saves and safe ejection.
3. Compare sustained 64 GiB writes and overwrites with APFS on the same drive. Measure project creation, save latency, time to eject, CPU, memory and energy use. Keep synchronization, error reporting and recovery checks enabled.

## 简体中文

**第 51 版开发构建**为 Mac 应用、安装器和卸载器加入简体中文、繁體中文和 English。公开下载仍为 v0.4.0 第 49 版，使用简体中文。保留[日文项目介绍](../README.ja.md)，日文界面暂缓。

首次授权时可在右上角选择语言，以后点菜单栏面板的齿轮，进入「设置 → 界面语言」。默认「跟随系统」，启动时按 Mac 的首选语言顺序匹配，均不支持时使用英文。手动切换立即生效，下次启动仍保留。已连接的硬盘、写入授权和待处理的警告均保持原状。安装器和系统授权弹窗的语言由 macOS 决定。

第 50 版加入的三个开关仍可分别调整。

- **登录时自动启动** 默认申请在登录 Mac 后启动。关闭自启不影响本次使用。
- **显示菜单栏图标** 也可通过按住 ⌘ 将图标拖出菜单栏来关闭。应用继续运行，已接管的卷保持连接。从「应用程序」或 Spotlight 打开 Disk Bridge，可恢复图标，或通过「硬盘菜单」安全推出。
- **NTFS 自动写入** 控制是否接管通过安全检查的外接 NTFS 数据卷。首次使用仍需验证权限并确认启用。暂停写入前，请先保存并关闭文档。

### 发布前验证

1. 用测试 Mac 验证首次安装和升级。分三种语言核对授权、取消后重试、登录自启和隐藏图标后的恢复入口。
2. 用可丢弃的 Word、Excel 和 PDF 副本测试原位保存和替换。Windows 端打开并编辑后，接回 Mac 复核。另测文件占用、同名双盘、中断保存和安全推出。
3. 同一块盘对照 APFS 与 NTFS 持续写入和覆写 64 GiB 的表现。记录工程创建、单次保存、推出等待、CPU、内存及能耗，保留同步、错误报告和恢复校验。

## 繁體中文

**第 51 版開發版本**的 Mac App、安裝程式和移除程式支援簡體中文、繁體中文和英文。公開下載仍是 v0.4.0 第 49 版，使用簡體中文。保留[日文專案介紹](../README.ja.md)，日文介面暫緩。

首次設定權限時，可在右上角選擇語言。之後按選單列面板的齒輪，前往「設定 → 介面語言」。預設「跟隨系統」，啟動時依 Mac 的偏好語言順序選擇，找不到支援的語言時使用英文。手動切換會立即生效，下次啟動時仍會保留。已連接的磁碟、寫入授權與待處理的警告均維持原狀。安裝程式與系統權限提示的語言由 macOS 決定。

第 50 版加入的三個選項仍可分別設定。

- **登入時自動啟動** 預設會要求在登入 Mac 時啟動。關閉後，這次執行的 App 仍會繼續運作。
- **顯示選單列圖像** 也能按住 ⌘ 將圖像拖出選單列來關閉。磁碟會保持連線。從「應用程式」或 Spotlight 打開 Disk Bridge，即可恢復圖像，或透過「磁碟選單」安全退出磁碟。
- **NTFS 自動寫入** 控制是否自動接入通過安全檢查的外接 NTFS 資料卷宗。首次使用仍須驗證權限並確認啟用。暫停寫入前，請先儲存並關閉文件。

### 發布前驗證

1. 使用測試用 Mac 驗證首次安裝和升級。以三種語言檢查授權、取消後重試、登入時啟動，以及隱藏圖像後如何恢復顯示。
2. 使用可捨棄的 Word、Excel 和 PDF 副本測試原地儲存與取代。在 Windows 打開並編輯後，接回 Mac 核對。另測檔案使用中、兩顆同名磁碟、儲存中斷和安全退出。
3. 在同一顆磁碟比較 APFS 和 NTFS 持續寫入與覆寫 64 GiB 的表現。記錄建立專案、單次儲存和退出所需的時間，以及 CPU、記憶體和耗電量。保留同步、錯誤回報和復原檢查。
