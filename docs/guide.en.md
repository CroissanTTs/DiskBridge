# Disk Bridge for Mac

[English overview](../README.md) · [简体中文](NTFS-DIRECT.md) · [繁體中文](../README.zh-TW.md) · [日本語](../README.ja.md)

This guide covers **0.4.0 (51)** on Apple silicon. The app, installer and uninstaller support English, Simplified Chinese and Traditional Chinese. [Earlier setup guide for build 49](https://github.com/CroissanTTs/DiskBridge/blob/eb383329ccc47c803e8fe7d7611f153d0b882088/docs/guide.en.md)

[New installation](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-51/DiskBridge-0.4.0-51-mac-arm64.pkg) · [Update from build 49](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-51/DiskBridge-0.4.0-51-mac-arm64-UPDATE.pkg) · [Uninstall build 51](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-51/DiskBridge-0.4.0-51-mac-arm64-Remove.pkg) · [Checksums](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-51/SHA256SUMS.txt) · [All release files](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-51)

## Before installing

- Use an Apple silicon Mac running macOS 26.4 or later. The recovery log needs at least 5 GiB free on local APFS storage. The installed files total 4.11 MiB.
- Make an independent backup of important files. Use a test copy first. The recovery log protects individual transactions. An interrupted multi-step save can still leave part of a large file updated.
- Use one NTFS driver at a time. The menu bar package includes the volume worker and the disk service. It needs no FSKit extension, personal development certificate or third-party NTFS driver.
- For a **new installation**, use `DiskBridge-0.4.0-51-mac-arm64.pkg`. If the public build 49 is already installed, follow the update steps below. Keep the matching `-Remove.pkg` for later.

> [!WARNING]
> The executables are ad hoc signed. The installer has no Developer ID signature or Apple notarization. The local Gatekeeper check returned `rejected` and `source=no usable signature`. A matching SHA-256 verifies file contents against the published checksum. It does not authenticate the publisher. Review [Apple’s guidance on opening apps](https://support.apple.com/en-us/102445). Stop if the package is reported damaged or malicious, your organization blocks it, or you cannot establish trust. Do not disable system protection.

## Update from build 49

1. Confirm **0.4.0 (49)** in the menu bar panel. Save and close all open files, safely eject your drives and quit Disk Bridge.
2. Run the [build 49 update package](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-51/DiskBridge-0.4.0-51-mac-arm64-UPDATE.pkg). It checks the earlier install receipt, files and ownership. It retires the old login agent only if it still matches. If the update refuses to proceed, keep the existing installation and check its version and origin. Do not delete system files by hand.
3. Open Disk Bridge, review **Open at Login** and confirm the status of **Automatic NTFS Writes** before connecting important drives. Previously enabled whole-volume writes can resume on eligible drives. macOS may ask you to confirm DiskBridge Access again. If you see the setup window, follow the permission steps below.

## Set up access once

1. Follow the macOS installer prompts. The app goes in `/Applications/Disk Bridge.app`. Disk Bridge requests login startup for the current user and includes an on-demand disk service. Finishing a new installation copies files. Automatic writing still needs your approval.
2. Open **Disk Bridge**. Choose a language in the upper-right corner. Read the access notice and select **Open System Settings…**. Open **Privacy & Security → Full Disk Access**. Grant access only to **DiskBridge Access**. The service needs direct access to the NTFS partition. This is a broad permission that also covers other protected files. [Apple’s privacy settings guide](https://support.apple.com/guide/mac-help/change-privacy-security-settings-mchl211c911f/mac)
3. Missing from the list? Click **Show in Finder** and add `/Library/PrivilegedHelperTools/DiskBridge Access.app`. You can click **Reopen Settings…** to return to Settings.
4. Connect an eligible external NTFS data drive. Click **Verify Access**. This step checks access read-only. With no drive connected, choose **Set Up Later**. Resume from **Open Menu → Continue Disk Access Setup…**.
5. After verification, click **Finish & Enable**. This enables automatic writes for **every eligible external NTFS data volume** that passes the checks. If the drive changed during setup, verify the new connection again.

<img src="direct/en/setup-intro-light.png" width="410" alt="Access setup. The lower right button opens System Settings."> <img src="direct/en/setup-verified-dark.png" width="410" alt="After verification, the lower right button finishes setup and enables automatic writes.">

## Language and background settings

Select the gear in the menu bar panel. **Language** takes effect immediately and preserves active volumes and warnings. **System Default** uses the first supported macOS preference at launch, with English as the fallback. macOS chooses the language of the installer and system permission prompts separately.

**Open at Login**, **Show Menu Bar Icon** and **Automatic NTFS Writes** are independent. Turning off login startup leaves the current session active. Command-dragging the icon out of the menu bar hides it and keeps Disk Bridge running. To restore the icon or safely eject a drive, open Disk Bridge from Applications or Spotlight and use **Show Menu Bar Icon** or **Drive Menu**.

<img src="direct/en/settings-normal-light.png" width="478" alt="The three independent switches and the language selector in Disk Bridge Settings">

## Open, save and eject

Click the menu bar icon. Wait for **Read & Write**, then click the volume name. Finder opens at the root of the original NTFS volume. The drive can also appear under Locations in Finder. Whether it appears on the desktop depends on Finder settings.

For a first check, copy a small document to a test folder. Open the copy, edit it, save, close it and reopen it. After ejecting safely, reopen it on Windows if that is part of your workflow. Use copies of the file types and apps you rely on.

Save and close files before clicking eject. If the disk has multiple partitions, close files on all of them. Wait for **Safely ejected** before unplugging. Large transfers may need several minutes for verification. Quitting the app can restore the native read-only mount. Eject the physical drive before disconnecting it.

| App label | Meaning and action |
|---|---|
| Open Menu | Open the full menu. Right-clicking the icon also opens it. |
| Automatic NTFS Writes | Automatic writes. Turn it off **before** connecting a drive you want to keep read-only. |
| Refresh Drives | Refresh the device list after closing busy files or fixing permissions. |
| Checking NTFS / Mounting | Checking or mounting. Wait before editing. |
| Read & Write | Ready for reads and writes. |
| Writes disabled / Read Only | Writes are disabled. Check the reason in the menu. |
| Writes stopped / Mount interrupted | A save may be incomplete. Stop editing the original. Preserve the recovery log and any separate copies. |
| Verifying writes. Keep the drive connected. | Verifying writes. Leave the drive connected. |
| Volume unmounted. The drive is still connected. | Volume unmounted. Other partitions may still be in use. |
| Safely ejected | The disk was ejected and can be disconnected. |

## Troubleshooting

**Why is this a network volume?** Disk Bridge serves files through the macOS NFS client over a private Unix socket on the same Mac. It does not run a TCP or UDP file server. Files stay on the external disk. macOS may ask individual editors or Disk Bridge for access to Network Volumes or Removable Volumes. Review those prompts under Privacy & Security → Files & Folders. Other apps do not need Full Disk Access for this setup.

**Why is a drive still read-only?** Check that the app is running, setup is complete and automatic writes are on. macOS must first mount the external data partition read-only with its native NTFS driver. The service inspects the volume, requests a normal unmount, then rechecks the same device before opening it exclusively. Close apps using the drive and refresh if the disk is busy. Do not force an unmount.

**Which disks are excluded?** The app targets regular files on GPT or MBR external NTFS 3.1 data partitions on USB, Thunderbolt or PCIe. Internal disks, Windows system volumes, hibernated or dirty volumes, hardware write protection, unsupported layouts, locked encryption and conflicting drivers can all prevent writes. Compressed attributes, complex links and reparse points may cause a file or an entire volume to be refused. Do not remove Windows system files to satisfy the checks.

**What if a save fails?** Save any unsaved changes to a separate location if possible. Keep independent copies and the local recovery records. A recovery log does not provide file version history. A successful 64 GiB throughput test does not establish that a specific application can safely replace a document. [What was tested](bench/README.en.md)

## Uninstall

Safely eject every managed drive. Select **Open Menu → Quit Disk Bridge**. Run the [matching removal package](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-51/DiskBridge-0.4.0-51-mac-arm64-Remove.pkg). The same removal package covers both install routes for build 51. It checks installed files before removal and requests login item removal for the signed-in user. If the icon is hidden, reopen the app and choose **Drive Menu**. Preferences and local recovery records are retained.

## Build from source

Build 51 uses Swift 6, AppKit and C++20. Use a normal user account with a graphical login, Xcode command-line tools, CMake and Python 3. Check out [v0.4.0-51](https://github.com/CroissanTTs/DiskBridge/tree/v0.4.0-51) to reproduce this release. The following commands run from the repository root. They do not install a service or need a physical drive.

```sh
python3 -B tools/test_direct_setup.py
python3 -B tools/direct.py --verify-only
python3 -B tools/check_direct_results.py
```

To create local packages, run `python3 -B tools/direct.py`. Look in `dist/` for the installer, its removal package and the SHA-256 list. The top-level `package.json` describes the separate file tools. For the menu bar app, start with [tools/direct.py](../tools/direct.py), [the app and service](../macos/Direct) and [the NTFS engine](../native). [Detailed build notes in Chinese](BUILD.md#disk-bridge-菜单栏版)

## Report a problem

[Open an issue](https://github.com/CroissanTTs/DiskBridge/issues/new) with the app build, macOS version, connection type, workload, approximate file size, exact status text and whether the issue repeats on a disposable copy. For failed saves, note whether you edited the original or saved a new file. Please redact names, file paths, device identifiers and document contents. Keep raw recovery logs, passwords, disk images and personal files private.
