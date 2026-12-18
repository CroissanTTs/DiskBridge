# 盘桥 · DiskBridge

盘桥帮你在 Mac 和 Windows 之间搬运、核对和恢复移动硬盘上的照片、视频与文档。项目还提供用 Swift 和 C++20 编写的 macOS NTFS 文件系统扩展源码。

[下载 0.3.0 预览版](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.3.0) · [构建与测试](docs/BUILD.md) · [实盘测试](docs/TESTS.md) · [MIT 许可](LICENSE)

> **先看这里**
>
> GitHub 提供的两个 ZIP 都是文件工具。它们使用操作系统已有的卷访问权限。Mac 版不含可直接启用的 NTFS 写入扩展，Windows 版不含 APFS 驱动。首次使用建议先点“开始本机演练”，整个流程无需外接硬盘。

![盘桥文件工具的设备总览，包含安全复制、文件核对、版本备份和新盘验收](docs/overview.png)

## 选择下载包

| 设备 | 下载 | 完整解压后 |
|---|---|---|
| Apple 芯片 Mac | [Mac 文件工具](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.3.0/DiskBridge-0.3.0-mac-arm64-files.zip) | 双击 `启动盘桥.command`。保留同目录的隐藏文件夹。最小化、隐藏或关闭窗口后，点击菜单栏桥形图标，选择 **打开菜单**。选择“退出盘桥”可结束进程。 |
| Windows x64 | [Windows 文件工具](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.3.0/DiskBridge-0.3.0-win-x64.zip) | 双击 `DiskBridge.exe`。请将程序、资源和依赖放在同一目录。 |

本次发布没有使用盘桥的代码签名证书，Mac 包未经 Apple 公证。系统可能阻止打开。若受到安全策略限制，请保留系统保护设置，停止运行并核实来源。下载后可用 [SHA256SUMS.txt](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.3.0/SHA256SUMS.txt) 检查压缩包是否完整。散列本身不认证发布者身份。

## 从一次复制到一次恢复

1. 在“安全复制”中选择源目录和新位置。盘桥会在复制后读回，核对文件内容。
2. 在“文件核对”中导出 SHA-256 清单并另存，以后可以检查内容变化、新增项和缺失项。正常编辑也会产生差异。
3. 在另一块物理盘上创建加密版本备份，妥善保管密码。备份需要主动执行。在 Finder 或资源管理器中保存文件不会自动创建快照。
4. 发现异常时，选择损坏前的版本，恢复到新目录，核对结果后再处理原件。没有可用历史副本时，无法保证还原损坏内容。
5. 要验证新硬盘，可以用“新盘验收”生成独立样本目录。第一台电脑写入，第二台核对并回写，再回第一台复核。每次换机前关闭文件并安全推出。

支持范围是普通文件和目录。Windows 备用数据流、完整权限、特殊链接、操作系统启动分区及整盘结构都不属于普通文件备份范围。

## 在 Finder 中写入 NTFS

[原生菜单栏程序](macos/Menu)、[FSKit 扩展](macos/Extension)和[NTFS 引擎](native)可独立构建。驱动通过 [Apple 的 FSKit 权限](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.developer.fskit.fsmodule)访问文件系统。本机开发配置涉及[适用的描述文件](https://developer.apple.com/documentation/technotes/tn3125-inside-code-signing-provisioning-profiles)，没有随 ZIP 分发。

完成开发配置后，首次挂载默认只读。核对设备和独立备份，按卷授权下次写入，安全推出后重新接入。显示可读写后可在 Finder 操作。菜单栏主程序可以单独运行，配套文件工具按需打开。[开发版使用指引](docs/开始使用.txt)

**只对已有独立备份的测试卷启用写入。** 当前针对常见 NTFS 3.1 普通文件布局。加密、压缩、重解析点、复杂权限、异常日志或不支持的元数据可能导致拒绝写入。驱动日志保护单个事务，跨多笔写入的文档保存仍需独立备份。

Windows 原生处理 NTFS。Windows 上访问 APFS 仍依赖用户自行安装的第三方驱动，物理盘写入属于实验功能。

## 测试进度

在一块三星 256 GB 外置 SSD 上，第 36 版连续覆盖同一个 1 GiB 文件，盘桥 NTFS 与原生 APFS 的写入中位数分别为 **1,244.7 和 1,243.7 MB/s**。32 MiB 连续覆盖为 **534.3 和 996.5 MB/s**。第 37 版并行校验已经过镜像回归，尚无第 37 版同盘实测结果。详见[方法、逐轮数据与限制](docs/TESTS.md)。

## 源码与依赖

盘桥原创代码采用 [MIT](LICENSE) 许可。桌面端使用 Electron、React 和其他开源组件。文件工具通过独立进程调用 [restic](https://github.com/restic/restic/tree/v0.20.0)。可选的 [winapfs](https://github.com/christofilojohn/winapfs/releases/tag/v0.8.0) 不随包分发。第三方组件保留各自的许可。详见[依赖与发布范围](docs/BUILD.md#依赖与发布范围)。
