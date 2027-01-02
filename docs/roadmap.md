# What’s next · 后续计划 · 後續計畫

See the [native Windows APFS handoff](../windows/README.md) and [current test evidence](bench/apfs-read.md). The notes below describe the earlier Mac release.

[Build 52](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-52) · [Verification checklist](bench/direct-52-verification-20261220.csv) · [简体中文](#简体中文) · [繁體中文](#繁體中文)

## Field verification

Build 52 adds [eject diagnostics](guide.en.md#when-eject-fails) in English, Simplified Chinese and Traditional Chinese. The [setup guide](guide.en.md) covers startup at login, hiding and restoring the menu bar icon and automatic writes. The [Japanese overview](../README.ja.md) remains available. Japanese app localization is deferred.

The following checks remain open after the [build 52 checks](bench/README.en.md#build-52).

1. Use a second Mac to test the downloaded installer, upgrade and removal. Check permission retries, login and recovery of the hidden icon in each language.
2. Edit disposable Word, Excel and PDF documents through Finder in real applications. Open and edit the files on Windows, then verify them again on the Mac. Check real notification delivery, click routing and app detection with a file held open on the private NTFS mount. Include interrupted saves and safe ejection.
3. Compare sustained 64 GiB writes and overwrites with APFS on the same SSD. Measure project creation, save and eject times, CPU, memory and energy use with recovery and synchronization enabled.

## 简体中文

第 52 版新增三语[推出失败通知和占用应用提示](NTFS-DIRECT.md#推出失败时怎么办)。[安装指南](NTFS-DIRECT.md#界面语言与后台运行)介绍了登录自启、隐藏和恢复菜单栏图标、NTFS 自动写入。保留[日文项目介绍](../README.ja.md)，日文界面暂缓。

[第 52 版验证](NTFS-DIRECT.md#第-52-版验证)完成后，还需补充以下实机检查。

1. 在另一台 Mac 下载安装、升级和卸载，分三种语言核对授权重试、登录自启和恢复图标。
2. 在访达中用办公应用编辑 Word、Excel 和 PDF 测试副本，接入 Windows 打开并修改，接回 Mac 复核。针对 NTFS 挂载入口实测文件占用、系统通知、点击定位、中断保存和安全推出。
3. 同一块 SSD 对照 APFS 与 NTFS 持续写入和覆写 64 GiB 的表现。保留同步和恢复校验，记录工程创建、保存和推出耗时，以及 CPU、内存和能耗。

## 繁體中文

組建 52 新增三語退出失敗通知與使用中 App 提示。[使用說明](../README.zh-TW.md)介紹登入時啟動、隱藏和恢復選單列圖像，以及 NTFS 自動寫入。保留[日文專案介紹](../README.ja.md)，日文介面暫緩。

[組建 52 驗證](bench/direct-52-verification-20261220.csv)後，還需補充下列實機測試。

1. 在另一台 Mac 下載、安裝、升級及移除，以三種語言檢查授權重試、登入時啟動和恢復圖像。
2. 從 Finder 開啟 Word、Excel 和 PDF 測試副本，在辦公軟體中編輯，接到 Windows 開啟和修改，再接回 Mac 核對。實測 NTFS 掛載後的檔案占用、系統通知、點按定位、儲存中斷和安全退出。
3. 在同一顆 SSD 比較 APFS 和 NTFS 持續寫入與覆寫 64 GiB 的表現。保留同步與復原檢查，記錄建立專案、儲存和退出所需的時間，以及 CPU、記憶體和耗電量。
