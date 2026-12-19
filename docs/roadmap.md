# What’s next · 下一版计划

[Current release](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0) · [简体中文](#简体中文)

## Planned for the next version

These changes are planned for a future build. The current v0.4.0 download remains unchanged.

- **Language.** Add English to the app and installer, including the access prompts, write failures and safe-eject messages. Keep Simplified Chinese available.
- **Login and menu bar.** Provide separate settings for starting at login and showing the menu bar icon. Hiding the icon should leave active drives available. Opening Disk Bridge from Applications or Spotlight should restore access to settings and safe eject.

## Verification priorities

1. Test a clean installation, two external volumes with the same name and reconnection. Check real document saves, file replacement, busy files and Windows readback with disposable copies.
2. Measure sustained writes and overwrites on the same 64 GiB workloads as APFS. Include project creation, individual save latency, time to eject and foreground responsiveness.
3. Profile CPU, memory and energy before tuning the write path. Preserve the existing sync, error reporting and recovery checks.

## 简体中文

以下是后续版本的开发计划。当前下载仍是 v0.4.0 第 49 版。

- **语言**　为应用和安装器增加英文界面，覆盖权限说明、写入失败和安全推出提示，保留简体中文。
- **登录与菜单栏**　分开控制登录时启动和图标显示。隐藏图标后保持已接管的卷可用，从「应用程序」或 Spotlight 再次打开盘桥，可以进入设置、恢复图标和安全推出。

优先复测新机安装、同名双盘、重新连接、真实文档保存、文件占用及 Windows 往返。性能测试将重点对照同盘 APFS 与 NTFS 的 64 GiB 工作量，同时记录工程首次创建、单次保存耗时、推出等待和前台响应。优化前先测量 CPU、内存和能耗，保留同步、失败报错与恢复校验。
