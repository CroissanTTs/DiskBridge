# Disk Bridge for Mac

[English overview](../README.md) · [简体中文](NTFS-DIRECT.md) · [繁體中文](../README.zh-TW.md) · [日本語](../README.ja.md)

This guide covers **v0.4.0, build 49**. The app and installer text is in Simplified Chinese. The exact labels below let you follow the setup without changing your Mac’s language.

[Installer](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0/DiskBridge-0.4.0-49-mac-arm64.pkg) · [Matching uninstaller](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0/DiskBridge-0.4.0-49-mac-arm64-Remove.pkg) · [Checksums](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0/SHA256SUMS.txt) · [All release files](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0)

## Before installing

- Use an Apple silicon Mac running macOS 26.4 or later. The recovery log needs at least 5 GiB free on local APFS storage. The installed files total 3.89 MiB.
- Make an independent backup of important files. Use a test copy first. The recovery log protects individual transactions. An interrupted multi-step save can still leave part of a large file updated.
- Use one NTFS driver at a time. The menu bar package includes the volume worker and the disk service. It needs no FSKit extension, personal development certificate or third-party NTFS driver.
- Choose the installer ending in **`mac-arm64.pkg`**. The file ending in **`-Remove.pkg`** uninstalls the app. The installer refuses to overwrite an existing menu bar installation.

> [!WARNING]
> The executables are ad hoc signed. The installer has no Developer ID signature or Apple notarization. The local Gatekeeper check returned `rejected` and `source=no usable signature`. A matching SHA-256 verifies file contents against the published checksum. It does not authenticate the publisher. Review [Apple’s guidance on opening apps](https://support.apple.com/en-us/102445). Stop if the package is reported damaged or malicious, your organization blocks it, or you cannot establish trust. Do not disable system protection.

## Set up access once

1. Open the installer and follow the macOS prompts. The app goes in `/Applications/Disk Bridge.app`. It includes a user login agent and an on-demand disk access service. The installer’s success screen means the files were copied. Automatic writes still require in-app approval.
2. Open **Disk Bridge**. Read the access notice and select **打开系统设置…** (Open System Settings). Open **Privacy & Security → Full Disk Access**. Grant access only to **DiskBridge Access**. The service needs direct access to the NTFS partition. This is a broad permission that also covers other protected files. [Apple’s privacy settings guide](https://support.apple.com/guide/mac-help/change-privacy-security-settings-mchl211c911f/mac)
3. Missing from the list? Click **在访达中显示** (Show in Finder) and add `/Library/PrivilegedHelperTools/DiskBridge Access.app`. You can click **重新打开设置…** to return to Settings.
4. Connect an eligible external NTFS data drive. Click **验证权限** (Verify Access) or **已开启，验证权限** (Already Enabled, Verify Access). This step checks access read-only. With no drive connected, choose **稍后设置** (Set Up Later). Resume from **打开菜单 → 继续设置磁盘权限…**.
5. After verification, click **完成并启用** (Finish and Enable). This enables automatic writes for **every eligible external NTFS data volume** that passes the checks. If the drive changed during setup, verify the new connection again.

<img src="direct/setup-intro-light.png" width="410" alt="Access setup. The lower right button opens System Settings."> <img src="direct/setup-verified-dark.png" width="410" alt="After verification, the lower right button finishes setup and enables automatic writes.">

## Open, save and eject

Click the menu bar icon. Wait for **可读写** (Read & Write), then click the volume name. Finder opens at the root of the original NTFS volume. The drive can also appear under Locations in Finder. Whether it appears on the desktop depends on Finder settings.

For a first check, copy a small document to a test folder. Open the copy, edit it, save, close it and reopen it. After ejecting safely, reopen it on Windows if that is part of your workflow. Use copies of the file types and apps you rely on.

Save and close files before clicking eject. If the disk has multiple partitions, close files on all of them. Wait for **已安全推出** before unplugging. Large transfers may need several minutes for verification. Quitting the app can restore the native read-only mount. Eject the physical drive before disconnecting it.

| App label | Meaning and action |
|---|---|
| 打开菜单 | Open the full menu. Right-clicking the icon also opens it. |
| NTFS 自动写入 | Automatic writes. Turn it off **before** connecting a drive you want to keep read-only. |
| 刷新设备 | Refresh the device list after closing busy files or fixing permissions. |
| 正在检查 NTFS / 正在挂载 | Checking or mounting. Wait before editing. |
| 可读写 | Ready for reads and writes. |
| 未启用写入 / 只读 | Writes are disabled. Check the reason in the menu. |
| 写入已停止 / 挂载意外中断，已切回只读 | A save may be incomplete. Stop editing the original. Preserve the recovery log and any separate copies. |
| 正在核验，请勿拔盘 | Verifying writes. Leave the drive connected. |
| 已卸载，未推出整盘 | Volume unmounted. Other partitions may still be in use. |
| 已安全推出 | The disk was ejected and can be disconnected. |

## Troubleshooting

**Why is this a network volume?** Disk Bridge serves files through the macOS NFS client over a private Unix socket on the same Mac. It does not run a TCP or UDP file server. Files stay on the external disk. macOS may ask individual editors or Disk Bridge for access to Network Volumes or Removable Volumes. Review those prompts under Privacy & Security → Files & Folders. Other apps do not need Full Disk Access for this setup.

**Why is a drive still read-only?** Check that the app is running, setup is complete and automatic writes are on. macOS must first mount the external data partition read-only with its native NTFS driver. The service inspects the volume, requests a normal unmount, then rechecks the same device before opening it exclusively. Close apps using the drive and refresh if the disk is busy. Do not force an unmount.

**Which disks are excluded?** The app targets regular files on GPT or MBR external NTFS 3.1 data partitions on USB, Thunderbolt or PCIe. Internal disks, Windows system volumes, hibernated or dirty volumes, hardware write protection, unsupported layouts, locked encryption and conflicting drivers can all prevent writes. Compressed attributes, complex links and reparse points may cause a file or an entire volume to be refused. Do not remove Windows system files to satisfy the checks.

**What if a save fails?** Save any unsaved changes to a separate location if possible. Keep independent copies and the local recovery records. A recovery log does not provide file version history. A successful 64 GiB throughput test does not establish that a specific application can safely replace a document. [What was tested](bench/README.en.md)

## Uninstall

Safely eject every managed drive. Select **打开菜单 → 退出 Disk Bridge** (Quit Disk Bridge). Run the [matching removal package](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0/DiskBridge-0.4.0-49-mac-arm64-Remove.pkg). It checks installed files before removal. Preferences and local recovery records are retained.

## Build from source

Build 49 uses Swift 6, AppKit and C++20. Use a normal user account with a graphical login, Xcode command-line tools, CMake and Python 3. Check out [v0.4.0](https://github.com/CroissanTTs/DiskBridge/tree/v0.4.0) to reproduce this release. The following commands run from the repository root. They do not install a service or need a physical drive.

```sh
python3 -B tools/test_direct_setup.py
python3 -B tools/direct.py --verify-only
python3 -B tools/check_direct_results.py
```

To create local packages, run `python3 -B tools/direct.py`. Look in `dist/` for the installer, its removal package and the SHA-256 list. The top-level `package.json` describes the separate file tools. For the menu bar app, start with [tools/direct.py](../tools/direct.py), [the app and service](../macos/Direct) and [the NTFS engine](../native). [Detailed build notes in Chinese](BUILD.md#disk-bridge-菜单栏版)

## Report a problem

[Open an issue](https://github.com/CroissanTTs/DiskBridge/issues/new) with the app build, macOS version, connection type, workload, approximate file size, exact status text and whether the issue repeats on a disposable copy. For failed saves, note whether you edited the original or saved a new file. Please redact names, file paths, device identifiers and document contents. Keep raw recovery logs, passwords, disk images and personal files private.
