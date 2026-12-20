# 盘桥 · Disk Bridge

[English](README.md) · **简体中文** · [繁體中文](README.zh-TW.md) · [日本語](README.ja.md)

**在 Mac 的访达中直接打开、编辑和保存外接 NTFS 硬盘上的文件。** 首次设置后，盘桥会自动检查新接入的硬盘。通过检查就能从卷的根目录使用原来的文件夹，无需逐盘选择或打开终端。

[**下载 Apple 芯片 Mac 版**](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0/DiskBridge-0.4.0-49-mac-arm64.pkg) · [图文安装指南](docs/NTFS-DIRECT.md#安装与授权) · [发行说明](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0) · [SHA-256](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0/SHA256SUMS.txt)

**v0.4.0 · 第 49 版** &nbsp; macOS 26.4 或更新版本 &nbsp; · &nbsp; 安装包 3.22 MiB &nbsp; · &nbsp; [MIT](LICENSE)

> [!IMPORTANT]
> 公开下载的第 49 版使用简体中文。[第 51 版开发构建](docs/roadmap.md#简体中文)已加入繁体中文和英文。安装包没有 Developer ID 签名或 Apple 公证，本机 Gatekeeper 评估拒绝了该包。请核对来源并阅读 [Apple 安全说明](https://support.apple.com/zh-cn/102445)。**先独立备份重要文件**，建议用可恢复的副本试用。

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/direct/ready-dark.png">
  <img src="docs/direct/ready-light.png" width="334" alt="盘桥菜单栏面板显示 Data 已可读写，可暂停 NTFS 自动写入或安全推出">
</picture>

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

**第 49 版**通过了 29 项自动测试和 8 组镜像检查。两张同名镜像验证了整卷编辑和卷间隔离，64 GiB 单文件和 380 文件工程通过模拟中断恢复及读回。系统拒绝测试进程访问网络宗卷，本轮未完成该入口的应用保存和占用复测。第 49 版尚未验证外接 SSD 持续速度、Windows 往返以及另一台 Mac 的全新安装。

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
