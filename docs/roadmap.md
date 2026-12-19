# What’s next · 下一版计划

[Current release](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0) · [简体中文](#简体中文)

## In development

The public v0.4.0 download is still build 49. The settings below are available in the build 50 source.

Open the gear in the menu bar panel to change three settings independently.

- **登录时自动启动** starts Disk Bridge when you sign in to your Mac. It defaults to on. Turning it off leaves the current session running.
- **显示菜单栏图标** controls the menu bar icon. You can also hold Command and drag the icon out of the menu bar. Active volumes stay connected. Open Disk Bridge from Applications or Spotlight to restore the icon or use **硬盘菜单** to eject a drive safely.
- **NTFS 自动写入** controls automatic access to eligible NTFS volumes. Initial permission checks and consent still apply. Save and close documents before pausing writes.

English for the app and installer is planned, including permission prompts, write failures and safe-eject messages. Simplified Chinese will remain available.

## Verification priorities

1. Test a clean installation, two external volumes with the same name and reconnection. Check real document saves, file replacement, busy files and Windows readback with disposable copies.
2. Measure sustained writes and overwrites on the same 64 GiB workloads as APFS. Include project creation, individual save latency, time to eject and foreground responsiveness.
3. Profile CPU, memory and energy before tuning the write path. Preserve the existing sync, error reporting and recovery checks.

## 简体中文

当前公开下载仍是 v0.4.0 第 49 版。以下设置已加入第 50 版开发源码。

点击菜单栏面板里的齿轮，可以分别调整三项设置。

- **登录时自动启动** 默认开启，登录 Mac 后在后台运行。关闭自启不影响本次使用。
- **显示菜单栏图标** 可以关闭，也可以按住 ⌘ 把图标拖出菜单栏。已接管的卷保持连接。从「应用程序」或 Spotlight 打开 Disk Bridge，可恢复图标，或通过「硬盘菜单」安全推出。
- **NTFS 自动写入** 控制是否接管通过安全检查的外接 NTFS 数据卷。首次使用仍需验证权限并确认启用。暂停写入前，请先保存并关闭文档。

下一步计划为应用和安装器增加英文界面，覆盖权限说明、写入失败和安全推出提示，保留简体中文。

优先复测新机安装、同名双盘、重新连接、真实文档保存、文件占用及 Windows 往返。性能测试将重点对照同盘 APFS 与 NTFS 的 64 GiB 工作量，同时记录工程首次创建、单次保存耗时、推出等待和前台响应。优化前先测量 CPU、内存和能耗，保留同步、失败报错与恢复校验。
