# 盤橋 · Disk Bridge

[English](README.md) · [简体中文](README.zh-CN.md) · **繁體中文** · [日本語](README.ja.md)

**直接在 Mac 的 Finder 開啟、編輯及儲存外接 NTFS 硬碟上的檔案。** 完成首次設定後，Disk Bridge 會自動檢查新接上的硬碟。通過檢查後，就能從卷宗的根目錄存取原有資料夾，無須每次指定硬碟或開啟「終端機」。

[**下載 Apple 晶片 Mac 版**](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0/DiskBridge-0.4.0-49-mac-arm64.pkg) · [版本說明](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0) · [SHA-256](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0/SHA256SUMS.txt) · [解除安裝程式](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0/DiskBridge-0.4.0-49-mac-arm64-Remove.pkg)

**v0.4.0 · 組建 49** &nbsp; macOS 26.4 或以上版本 &nbsp; · &nbsp; 安裝檔 3.22 MiB &nbsp; · &nbsp; [MIT](LICENSE)

> [!IMPORTANT]
> 公開下載的第 49 版使用簡體中文。[第 51 版開發版本](docs/roadmap.md#繁體中文)已加入繁體中文和英文。安裝套件沒有 Developer ID 簽章，也未經 Apple 公證。在本機測試時，Gatekeeper 拒絕了這個套件。請確認來源並參閱 [Apple 的安全說明](https://support.apple.com/zh-tw/102445)。請先將重要檔案備份至另一個裝置，再用可還原的副本測試。

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/direct/ready-dark.png">
  <img src="docs/direct/ready-light.png" width="334" alt="Disk Bridge 選單列面板顯示 Data 卷宗可讀寫，右側有退出按鈕">
</picture>

## 首次設定

1. 確認 Mac 用於復原記錄的 APFS 卷宗至少有 5 GiB 可用空間。請勿讓兩個 NTFS 驅動程式同時接管同一個卷宗。
2. 安裝後開啟 Disk Bridge。按「打开系统设置…」，前往「系統設定 → 隱私權與安全性 → 完整磁碟取用權」。只為 **DiskBridge Access** 開啟權限。這項權限也能讓服務讀取受保護的本機檔案。
3. 如果清單中沒有該服務，按「在访达中显示」，將 `/Library/PrivilegedHelperTools/DiskBridge Access.app` 加入清單。
4. 接上外接 NTFS 資料碟，回到 App 按「验证权限」，通過後再按「完成并启用」。驗證階段只會讀取資料。手邊沒有合適的硬碟時，可按「稍后设置」。
5. 看到「可读写」後，點選卷宗名稱即可在 Finder 開啟。macOS 會把本機掛載點視為網路卷宗，個別 App 初次存取時可能另外要求權限。

## 日常使用與疑難排解

| 畫面顯示 | 建議操作 |
|---|---|
| 「未启用写入」或「只读」 | 查看原因，檢查可用空間、權限與其他 NTFS 驅動程式。Windows 系統碟、休眠中或狀態異常的卷宗會維持保護。 |
| 「写入已停止」 | 停止覆寫，保留原始檔、可用副本與復原記錄。復原記錄無法取代版本備份。 |
| 「正在核验，请勿拔盘」 | 關閉檔案並等待。大量寫入後可能需要幾分鐘。看到「已安全推出」才可拔除。 |

保留選單列程式執行即可自動接管。若需暫停，請在接上硬碟前關閉「NTFS 自动写入」。若要移除，請先安全退出所有硬碟，選「打开菜单」及「退出 Disk Bridge」，再執行同版本的 `Remove.pkg`。

支援 macOS 已唯讀掛載的外接 NTFS 3.1 資料分割區，使用 GPT 或 MBR，透過 USB、Thunderbolt 或 PCIe 連接。內建磁碟、寫入保護、無法驗證的配置及部分特殊檔案屬性不支援寫入。APFS 和 exFAT 由 macOS 處理。

## 效能與測試範圍

組建 49 通過 29 項自動化測試與 8 組映像檔驗證，涵蓋同名卷宗隔離、整個卷宗的檔案操作及模擬中斷復原。macOS 拒絕測試程序存取網路卷宗，因此未完成該入口的 App 儲存測試。實體 SSD 持續速度、與 Windows 來回編輯及在另一台 Mac 全新安裝仍待驗證。

下表來自**較早的受限組建 47**。使用 512.1 GB 外接 SSD 及 USB 10 Gb/s，每項測試一次，寫入含同步及關閉，單位為 MB/s。

| 64 GiB 工作量 | 讀取 | 新增寫入 | 原地覆寫 | 覆寫後讀取 |
|---|---:|---:|---:|---:|
| 單一檔案 | 948.3 | 869.1 | 782.3 | 963.3 |
| 380 個檔案的專案 | 940.0 | 522.6 | 704.9 | 943.3 |

尚無同一顆硬碟的 64 GiB APFS 對照數據。[測試資料](docs/bench/README.md) · [原始碼建置](docs/BUILD.md#disk-bridge-菜单栏版) · [後續計畫](docs/roadmap.md#繁體中文) · [問題回報](docs/NTFS-DIRECT.md#反馈问题) · [專案沿革](docs/history.md)
