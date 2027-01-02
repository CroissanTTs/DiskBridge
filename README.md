# Disk Bridge · 盘桥

**English** · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · [日本語](README.ja.md)

**Native development branch** · [Windows APFS browser and export](windows/README.md#windows-quick-start) · [Mac build 64](docs/bench/direct-64-finder.md#english) · [Verification](docs/bench/apfs-read.md#english-summary) · [MIT and dependency scope](docs/DEPENDENCIES.md#scope-in-english)

This branch contains native source for both platforms. The Windows preview reads unencrypted APFS and copies regular file contents. No drive letter or write support yet. Windows hardware validation is pending. The Mac downloads below are previously published builds.

**Open, edit and save files on external NTFS drives in Finder.** After setup, Disk Bridge checks each drive when you plug it in. Eligible data volumes open from the root, so you can work in existing folders without copying files to your Mac first.

[**Build 63 preview · DMG**](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-63) · [Install and uninstall](https://github.com/CroissanTTs/DiskBridge/blob/v0.4.0-63/docs/DMG-SETUP.md#install-from-finder) · [Save tests](https://github.com/CroissanTTs/DiskBridge/blob/v0.4.0-63/docs/bench/direct-63-save.md#english)

Build 63 fixes a PDF save failure in Preview and keeps recognized Mac companion files hidden in Windows. Direct replacements retain supported Windows origin data. If a save is refused, keep the document open and save a copy under a new name.

Drag Disk Bridge to Applications. Use a fresh installation or upgrade a matching build 60, then update the disk service. Remove build 52 with its original uninstaller first. This preview is not notarized by Apple.

### Stable release · Build 52

[**New installation**](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/DiskBridge-0.4.0-52-mac-arm64.pkg) · [**Update from build 51**](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/DiskBridge-0.4.0-52-mac-arm64-UPDATE.pkg) · [Uninstall](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/DiskBridge-0.4.0-52-mac-arm64-Remove.pkg) · [Setup guide](docs/guide.en.md) · [Release notes](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-52) · [SHA-256](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/SHA256SUMS.txt)

**v0.4.0 · build 52** &nbsp; Mac with Apple silicon · macOS 26.4+ &nbsp; · &nbsp; 3.34 MiB installer &nbsp; · &nbsp; [MIT](LICENSE)

> [!IMPORTANT]
> The app, installer and uninstaller support **English, Simplified Chinese and Traditional Chinese**. The installer has no Developer ID signature or Apple notarization. Gatekeeper rejected it in our test. Review [Apple’s guidance](https://support.apple.com/en-us/102445) before installing. **Back up important files separately** and try a disposable copy first.

Before updating, save your files, safely eject all drives and quit Disk Bridge. The update checks for the original public build 51. Keep the matching uninstaller. For build 49, first use the [build 51 updater](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-51).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/direct/en/ready-dark.png">
  <img src="docs/direct/en/ready-light.png" width="334" alt="Disk Bridge menu bar panel showing a writable NTFS volume named Data, the automatic write switch and the eject button">
</picture>

Open **Settings → Language** to switch languages. **Open at Login**, **Show Menu Bar Icon** and **Automatic NTFS Writes** work independently. You can also ⌘-drag the icon out of the menu bar. Reopen Disk Bridge from Applications or Spotlight to restore it or eject a drive.

<details>
<summary>Settings for startup, menu bar visibility, automatic writes and language</summary>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/direct/en/settings-normal-dark.png">
  <img src="docs/direct/en/settings-normal-light.png" width="478" alt="Settings for startup, menu bar visibility, automatic writes and language">
</picture>

</details>

**If a drive won’t eject**, Disk Bridge can show which app is using it. A local notification suggests what to do, and the drive panel shows the time of the failed attempt. [How it works](docs/guide.en.md#when-eject-fails)

<details>
<summary>Preview the failed eject panel</summary>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/direct/en/eject-in-use-dark.png">
  <img src="docs/direct/en/eject-in-use-light.png" width="334" alt="Example showing Data still mounted at 14:32:08 with WPS Office using it">
</picture>

</details>

## From plug-in to eject

1. **Set up once.** Keep at least 5 GiB free on the local APFS volume for recovery logs. Give Full Disk Access only to **DiskBridge Access**. Connect an external NTFS data drive. Click **Verify Access**, then **Finish & Enable**.
2. **Work in Finder.** Keep the menu bar app running. When **Read & Write** appears, click the volume name. You can open an existing document and save to the same folder. No per-drive selection or Terminal commands are required.
3. **Eject from Disk Bridge.** Close open files, click the eject icon, and wait for **Safely ejected**. Verification can take several minutes after a large transfer.

The mount runs over a private socket on your Mac. macOS treats it as a network volume, so individual apps may ask for Network Volumes or Removable Volumes access. [Permissions and troubleshooting](docs/guide.en.md#troubleshooting)

## Which drives work?

| Drive | What to expect |
|---|---|
| External NTFS 3.1 data partition on USB, Thunderbolt or PCIe | Disk Bridge checks the native read-only mount before enabling writes. GPT and MBR partitions are supported. |
| Internal disks, Windows system or hibernated volumes, dirty or write-protected volumes | Disk Bridge skips them or declines writes. A competing driver, unsupported layout or special file attributes can also block writes. |
| APFS or exFAT | macOS handles these volumes as usual. This download is for Mac only. |

## Performance and test coverage

**Build 52** passed 29 core and volume tests, 15 packaging tests and 174 offscreen UI cases. A separate process held a file open on a temporary HFS+ image. Disk Bridge identified the process, and the image ejected after the file closed. Notification delivery was simulated. Live banners and busy files through the NTFS mount still need verification. SSD speeds were not remeasured. [Test checklist](docs/bench/direct-52-verification-20261220.csv)

**Earlier SSD results from restricted build 47** on a 512.1 GB external SSD over USB 10 Gb/s. One run per workload. Rates are decimal MB/s and include sync and close for writes.

| 64 GiB workload | Read | New write | Overwrite | Read after overwrite |
|---|---:|---:|---:|---:|
| One file | 948.3 | 869.1 | 782.3 | 963.3 |
| 380-file project | 940.0 | 522.6 | 704.9 | 943.3 |

There is no matching 64 GiB APFS run. [Compare 8, 16 and 32 GiB workloads](docs/bench/README.en.md#same-drive-apfs-comparison) · [Memory and CPU measurements](docs/bench/resources.md) · [Test data](docs/bench/README.en.md)

## Explore the project

- [Install, pause writes or uninstall](docs/guide.en.md) · [Build from source](docs/guide.en.md#build-from-source)
- [Menu bar app and disk service](macos/Direct) · [NTFS engine](native) · [License](LICENSE)
- [Planned changes](docs/roadmap.md) · [Report a problem](docs/guide.en.md#report-a-problem) · [Project history](docs/history.md)
