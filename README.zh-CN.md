# 盘桥 · Disk Bridge

[English](README.md) · **简体中文** · [繁體中文](README.zh-TW.md) · [日本語](README.ja.md)

**原生开发分支** · [Windows APFS 浏览与导出](windows/README.md) · [Mac 第 64 版](docs/bench/direct-64-finder.md) · [测试结果](docs/bench/apfs-read.md) · [MIT 与依赖说明](docs/DEPENDENCIES.md)

本分支提供两个平台的原生源码。Windows 预览版可只读浏览普通未加密 APFS 卷并导出文件，尚不支持盘符与写回。Windows 真机测试待完成。下方 Mac 下载链接对应已发布的历史构建。

**在 Mac 的访达中直接打开、编辑和保存外接 NTFS 硬盘上的文件。** 首次设置后，盘桥会自动检查新接入的硬盘。通过检查就能从卷的根目录使用原来的文件夹，无需逐盘选择或打开终端。

[**第 63 版预览 · 下载 DMG**](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-63) · [安装和卸载图解](https://github.com/CroissanTTs/DiskBridge/blob/v0.4.0-63/docs/DMG-SETUP.md#从访达安装) · [保存测试](https://github.com/CroissanTTs/DiskBridge/blob/v0.4.0-63/docs/bench/direct-63-save.md)

第 63 版修复了「预览」批注 PDF 后可能无法保存的问题。Windows 默认隐藏已识别的 Mac 配套文件。直接覆盖会保留受支持的 Windows 来源标记。若提示未能保存，请保持文档打开，换个名字另存。

把 Disk Bridge 拖到「应用程序」。支持全新安装或从匹配的第 60 版直接升级，替换应用后需更新磁盘服务。第 52 版请先使用原版卸载包。此预览版未经 Apple 公证。

### 稳定版 · 第 52 版

[**首次安装**](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/DiskBridge-0.4.0-52-mac-arm64.pkg) · [**从第 51 版升级**](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/DiskBridge-0.4.0-52-mac-arm64-UPDATE.pkg) · [卸载](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/DiskBridge-0.4.0-52-mac-arm64-Remove.pkg) · [安装指南](docs/NTFS-DIRECT.md#安装与授权) · [发行说明](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-52) · [SHA-256](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/SHA256SUMS.txt)

**v0.4.0 · 第 52 版** &nbsp; Apple 芯片 Mac · macOS 26.4 或更新版本 &nbsp; · &nbsp; 安装包 3.34 MiB &nbsp; · &nbsp; [MIT](LICENSE)

> [!IMPORTANT]
> 应用、安装器和卸载器均支持**简体中文、繁體中文和 English**。安装包没有 Developer ID 签名或 Apple 公证，本机 Gatekeeper 评估拒绝了该包。请核对来源并阅读 [Apple 安全说明](https://support.apple.com/zh-cn/102445)。**先独立备份重要文件**，建议用可恢复的副本试用。

升级前先保存文件、安全推出硬盘并退出 Disk Bridge。升级包只接受原版公开第 51 版。请保留对应版本的卸载包。 仍在使用第 49 版时，请先用[第 51 版升级包](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-51)更新。

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/direct/ready-dark.png">
  <img src="docs/direct/ready-light.png" width="334" alt="盘桥菜单栏面板显示 Data 已可读写，可暂停 NTFS 自动写入或安全推出">
</picture>

点击齿轮打开「设置 → 界面语言」，可随时切换。「登录时自动启动」「显示菜单栏图标」「NTFS 自动写入」可分别控制。按住 ⌘ 将图标拖出菜单栏后，应用仍在后台运行。从「应用程序」或 Spotlight 重新打开 Disk Bridge，可恢复图标或安全推出硬盘。

<details>
<summary>设置中可分别调整登录自启、菜单栏图标、NTFS 自动写入和界面语言</summary>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/direct/settings-normal-dark.png">
  <img src="docs/direct/settings-normal-light.png" width="478" alt="设置中可分别调整登录自启、菜单栏图标、NTFS 自动写入和界面语言">
</picture>

</details>

**推出失败时**，盘桥会在本机通知里提示原因和下一步。能识别占用应用时，通知和面板都显示应用名。面板还会记录失败时间。提示不含文件名或路径。[查看使用说明](docs/NTFS-DIRECT.md#推出失败时怎么办)

<details>
<summary>查看推出失败的面板示例</summary>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/direct/eject-in-use-dark.png">
  <img src="docs/direct/eject-in-use-light.png" width="334" alt="Data 在 14:32:08 推出失败，WPS Office 当时正在使用该盘">
</picture>

</details>

## 从安装到安全推出

1. **首次设置**　为本机 APFS 恢复日志预留至少 5 GiB 可用空间。打开 Disk Bridge，仅为 **DiskBridge Access** 开启「完全磁盘访问权限」。接入一块外接 NTFS 数据盘，依次点「验证权限」「完成并启用」。没有合适的盘可以稍后设置。
2. **日常使用**　保持菜单栏程序运行。看到「可读写」后，点击卷名即可在访达中使用整卷。可以直接修改原文件，保存到原来的文件夹。
3. **安全推出**　保存并关闭文件，点卷名旁的推出按钮。看到「已安全推出」后再拔盘。大批量写入后的核验可能需要几分钟。

文件仍在外接盘上。盘桥通过本机私有套接字挂载，macOS 将该入口视为网络宗卷。应用首次访问时可能单独请求「网络宗卷」或「可移动宗卷」权限。[权限、只读模式与卸载](docs/NTFS-DIRECT.md#使用方式)

## 支持哪些盘

| 硬盘类型 | 使用方式 |
|---|---|
| USB、雷电或 PCIe 外接 NTFS 3.1 数据分区 | 支持 GPT 和 MBR 分区。盘桥先检查 macOS 原生只读挂载的卷，再决定是否启用写入。 |
| 内置盘、Windows 系统或休眠卷、脏卷、写保护卷 | 盘桥跳过或拒绝写入。其他驱动已接管、特殊文件属性或不支持的布局也可能导致拒写。 |
| APFS、exFAT | 由 macOS 照常处理。本版只提供 Mac 应用。 |

## 性能与验证范围

**第 52 版**通过 29 项核心与卷访问测试、15 项打包测试和 174 个离屏界面用例。在临时 HFS+ 镜像上，盘桥识别出持有文件的进程，关闭文件后正常推出。通知使用模拟发送接口。真实系统横幅和 NTFS 挂载入口的文件占用仍待验证，本版未复测外接 SSD 速度。[逐项验证记录](docs/bench/direct-52-verification-20261220.csv)

**下表来自早期的受限测试版第 47 版。** 同一块 512.1 GB 外置 SSD，USB 10 Gb/s，每项一轮。单位为 MB/s，写入含同步和关闭。

| 64 GiB 工作量 | 读取 | 新写 | 原位覆写 | 覆写后读回 |
|---|---:|---:|---:|---:|
| 单文件 | 948.3 | 869.1 | 782.3 | 963.3 |
| 380 文件混合工程 | 940.0 | 522.6 | 704.9 | 943.3 |

64 GiB 缺少同盘 APFS 对照。[查看 8、16、32 GiB 同盘对照](docs/NTFS-DIRECT.md#第-44-版与-apfs-的同盘对照) · [内存和 CPU 实测](docs/bench/resources.md#简体中文) · [测试数据与复算方法](docs/bench/README.md)

## 深入了解

- [安装、暂停写入和卸载](docs/NTFS-DIRECT.md) · [从源码构建](docs/BUILD.md#disk-bridge-菜单栏版)
- [菜单栏与磁盘服务](macos/Direct) · [NTFS 引擎](native) · [许可](LICENSE)
- [下一版计划](docs/roadmap.md#简体中文) · [反馈问题](docs/NTFS-DIRECT.md#反馈问题) · [项目历史](docs/history.md)
