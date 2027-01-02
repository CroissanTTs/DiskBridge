# 盤橋 · Disk Bridge

[English](README.md) · [简体中文](README.zh-CN.md) · **繁體中文** · [日本語](README.ja.md)

**原生開發分支** · [Windows APFS 瀏覽與匯出](windows/README.md) · [Mac 第 64 版](docs/bench/direct-64-finder.md) · [測試結果](docs/bench/apfs-read.md) · [MIT 與相依性說明](docs/DEPENDENCIES.md)

這個分支提供兩個平台的原生原始碼。Windows 預覽版可唯讀瀏覽一般未加密的 APFS 資料卷並匯出檔案，尚不支援磁碟機代號與寫回。Windows 實機測試仍待完成。下方 Mac 下載連結對應先前發布的版本。

**直接在 Mac 的 Finder 開啟、編輯及儲存外接 NTFS 硬碟上的檔案。** 完成首次設定後，Disk Bridge 會自動檢查新接上的硬碟。通過檢查後，就能從卷宗的根目錄存取原有資料夾，無須每次指定硬碟或開啟「終端機」。

[**第 63 版預覽 · 下載 DMG**](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-63) · [安裝與移除圖解](https://github.com/CroissanTTs/DiskBridge/blob/v0.4.0-63/docs/DMG-SETUP.md#從-finder-安裝) · [儲存測試](https://github.com/CroissanTTs/DiskBridge/blob/v0.4.0-63/docs/bench/direct-63-save.md)

第 63 版修正了「預覽程式」標註 PDF 後可能無法儲存的問題。Windows 預設隱藏已辨識的 Mac 配套檔案。直接覆寫會保留支援的 Windows 來源標記。若無法儲存，請保持文件開啟並另存新檔。

將 Disk Bridge 拖到「應用程式」。支援全新安裝或從相符的第 60 版升級，取代 App 後請更新磁碟服務。第 52 版請先使用原版移除工具。此預覽版未經 Apple 公證。

### 穩定版 · 第 52 版

[**首次安裝**](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/DiskBridge-0.4.0-52-mac-arm64.pkg) · [**從組建 51 更新**](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/DiskBridge-0.4.0-52-mac-arm64-UPDATE.pkg) · [移除程式](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/DiskBridge-0.4.0-52-mac-arm64-Remove.pkg) · [設定指南](#首次設定) · [版本說明](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-52) · [SHA-256](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/SHA256SUMS.txt)

**v0.4.0 · 組建 52** &nbsp; Apple 晶片 Mac · macOS 26.4 或以上版本 &nbsp; · &nbsp; 安裝檔 3.34 MiB &nbsp; · &nbsp; [MIT](LICENSE)

> [!IMPORTANT]
> App、安裝程式和移除程式皆支援**繁體中文、簡體中文與英文**。安裝套件沒有 Developer ID 簽章，也未經 Apple 公證。在本機測試時，Gatekeeper 拒絕了這個套件。請確認來源並參閱 [Apple 的安全說明](https://support.apple.com/zh-tw/102445)。請先將重要檔案備份至另一個裝置，再用可還原的副本測試。

更新前先儲存檔案、安全退出磁碟並結束 Disk Bridge。更新套件僅適用於未經修改的公開組建 51。請保留相符版本的移除程式。 使用組建 49 時，請先透過[組建 51 的更新套件](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-51)更新。

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/direct/zh-Hant/ready-dark.png">
  <img src="docs/direct/zh-Hant/ready-light.png" width="334" alt="Disk Bridge 選單列面板顯示 Data 卷宗可讀寫，右側有退出按鈕">
</picture>

按齒輪打開「設定 → 介面語言」，可隨時切換。「登入時自動啟動」「顯示選單列圖像」「NTFS 自動寫入」可分別調整。按住 ⌘ 將圖像拖出選單列，App 仍會在背景執行。從「應用程式」或 Spotlight 重新打開 Disk Bridge，即可恢復圖像或安全退出磁碟。

<details>
<summary>設定畫面提供登入時啟動、選單列圖像、NTFS 自動寫入和介面語言</summary>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/direct/zh-Hant/settings-normal-dark.png">
  <img src="docs/direct/zh-Hant/settings-normal-light.png" width="478" alt="設定畫面提供登入時啟動、選單列圖像、NTFS 自動寫入和介面語言">
</picture>

</details>

**無法退出磁碟時**，本機通知會說明原因和下一步。若能辨識使用中的 App，通知與面板都會顯示 App 名稱。面板另列出失敗時間。通知不含檔名或路徑。按一下通知可查看詳情。若未允許通知，仍可從面板查看。

<details>
<summary>查看退出失敗的面板範例</summary>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/direct/zh-Hant/eject-in-use-dark.png">
  <img src="docs/direct/zh-Hant/eject-in-use-light.png" width="334" alt="Data 在 14:32:08 退出失敗，WPS Office 當時正在使用磁碟">
</picture>

</details>

## 首次設定

1. 確認 Mac 用於復原記錄的 APFS 卷宗至少有 5 GiB 可用空間。請勿讓兩個 NTFS 驅動程式同時接管同一個卷宗。
2. 安裝後開啟 Disk Bridge。按「打開系統設定⋯」，前往「系統設定 → 隱私權與安全性 → 完全取用磁碟」。只為 **DiskBridge Access** 開啟權限。這項權限也能讓服務讀取受保護的本機檔案。
3. 如果清單中沒有該服務，按「在 Finder 中顯示」，將 `/Library/PrivilegedHelperTools/DiskBridge Access.app` 加入清單。
4. 接上外接 NTFS 資料碟，回到 App 按「驗證權限」，通過後再按「完成並啟用」。驗證階段只會讀取資料。手邊沒有合適的硬碟時，可按「稍後設定」。
5. 看到「可讀寫」後，點選卷宗名稱即可在 Finder 開啟。macOS 會把本機掛載點視為網路卷宗，個別 App 初次存取時可能另外要求權限。

<details>
<summary>查看權限設定與驗證成功的畫面</summary>

<img src="docs/direct/zh-Hant/setup-intro-light.png" width="410" alt="設定磁碟存取權限，右下角可打開系統設定"> <img src="docs/direct/zh-Hant/setup-verified-dark.png" width="410" alt="驗證權限後按「完成並啟用」">

</details>

## 日常使用與疑難排解

| 畫面顯示 | 建議操作 |
|---|---|
| 「退出失敗」 | 儲存並關閉正在使用此磁碟的檔案，再從盤橋重試。若無法辨識 App，請檢查所有分割區。請勿直接拔除。 |
| 「未啟用寫入」或「唯讀」 | 查看原因，檢查可用空間、權限與其他 NTFS 驅動程式。Windows 系統碟、休眠中或狀態異常的卷宗會維持保護。 |
| 「已停止寫入」 | 停止覆寫，保留原始檔、可用副本與復原記錄。復原記錄無法取代版本備份。 |
| 「正在驗證，請勿拔除磁碟」 | 關閉檔案並等待。大量寫入後可能需要幾分鐘。看到「已安全退出」才可拔除。 |

保留選單列程式執行即可自動接管。若需暫停，請在接上硬碟前關閉「NTFS 自動寫入」。若要移除，請先安全退出所有硬碟，選「打開選單」及「結束 Disk Bridge」，再執行同版本的 `Remove.pkg`。

支援 macOS 已唯讀掛載的外接 NTFS 3.1 資料分割區，使用 GPT 或 MBR，透過 USB、Thunderbolt 或 PCIe 連接。內建磁碟、寫入保護、無法驗證的配置及部分特殊檔案屬性不支援寫入。APFS 和 exFAT 由 macOS 處理。

## 效能與測試範圍

**組建 52** 通過 29 項核心與卷宗測試、15 項封裝測試及 174 個離屏介面測試。在暫存 HFS+ 映像檔上，盤橋辨識出開啟檔案的程序，關閉檔案後即可正常退出。通知傳送採用模擬介面。實際系統橫幅及 NTFS 掛載後的檔案占用仍待驗證。本版未重新測量外接 SSD 速度。[逐項驗證](docs/bench/direct-52-verification-20261220.csv)

下表來自**較早的受限組建 47**。使用 512.1 GB 外接 SSD 及 USB 10 Gb/s，每項測試一次，寫入含同步及關閉，單位為 MB/s。

| 64 GiB 工作量 | 讀取 | 新增寫入 | 原地覆寫 | 覆寫後讀取 |
|---|---:|---:|---:|---:|
| 單一檔案 | 948.3 | 869.1 | 782.3 | 963.3 |
| 380 個檔案的專案 | 940.0 | 522.6 | 704.9 | 943.3 |

尚無同一顆硬碟的 64 GiB APFS 對照數據。[測試資料](docs/bench/README.md) · [原始碼建置](docs/BUILD.md#disk-bridge-菜单栏版) · [後續計畫](docs/roadmap.md#繁體中文) · [問題回報](docs/NTFS-DIRECT.md#反馈问题) · [專案沿革](docs/history.md)
