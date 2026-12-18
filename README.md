# 盘桥 · DiskBridge

盘桥帮你在 Mac 和 Windows 之间搬运、核对和恢复移动硬盘上的照片、视频与文档。项目还提供用 Swift 和 C++20 编写的 macOS NTFS 文件系统扩展源码。

[下载 0.3.0 预览版](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.3.0) · [构建与测试](docs/BUILD.md) · [实盘测试](docs/TESTS.md) · [MIT 许可](LICENSE)

> **先看这里**
>
> GitHub 提供的两个 ZIP 都是文件工具。它们使用操作系统已有的卷访问权限。Mac 版不含可直接启用的 NTFS 写入扩展，Windows 版不含 APFS 驱动。首次使用建议先点“开始本机演练”，整个流程无需外接硬盘。

## 外置 SSD 实测

**1 GiB 新建和整文件覆盖均达到本次目标，32 MiB 覆盖仍有差距。** 以下为 macOS 上盘桥 NTFS 开发驱动与原生 APFS 的同盘、同线对照。速度取每组中位数，单位为 MB/s，每轮读回均通过 SHA-256 核对。

| 链路与负载 | 每种格式轮数 | NTFS 写入 | APFS 写入 | NTFS 读取 | APFS 读取 | 达标 |
|---|---:|---:|---:|---:|---:|:---:|
| USB 10 Gb/s · 新建 1 GiB | 4 | 904.5 | 940.6 | 930.5 | 925.0 | 是 |
| 40 Gb/s · 连续覆盖 1 GiB | 4 | 1,244.7 | 1,243.7 | 3,162.1 | 2,955.7 | 是 |
| 40 Gb/s · 覆盖 1 GiB 后重挂 | 4 | 1,269.9 | 1,120.6 | 3,067.9 | 2,946.5 | 是 |
| 40 Gb/s · 连续覆盖 32 MiB | 6 | 534.3 | 996.5 | 1,573.1 | 2,693.8 | 否 |
| 40 Gb/s · 覆盖 32 MiB 后重挂 | 3 | 601.7 | 1,106.1 | 1,614.3 | 2,694.2 | 否 |

- **测试主机**为 M5（10 核）Mac，16 GiB 内存，macOS 26.5.1。测试日期为 2026 年 12 月 17–18 日。
- **10 Gb/s** 使用 512 GB 外置 SSD，NTFS 和 APFS 位于同一块盘的两个分区。盘桥为 0.3.0 开发版，未记录构建号。
- **40 Gb/s** 使用 256 GB NVMe SSD、PCIe 8.0 GT/s ×4 和同一硬盘盒。系统报告 Thunderbolt 3 模式。表内使用同一根线，依次格式化测试，NTFS 驱动为第 36 版。
- **达标条件**为读、写两项中位数各自超过 800 MB/s，且各自超过同项 APFS 的 80%。每次提交 4 MiB，写入计时含同步和关闭。重挂耗时另计。第 37 版驱动仅有镜像结果。

### 持续写入、小文件和直接保存

同一块 256 GB NVMe SSD，40 Gb/s 链路，线 B。下表为第 36 版实测。新建、长写和小文件缺少同线 APFS 对照。

| 操作 | 写入 | 读取 | 校验 |
|---|---:|---:|---|
| 新建 4 个 1 GiB 文件，取中位数 | 1,259.3 MB/s | 3,052.3 MB/s | 重挂后 4/4 通过 |
| 单文件持续传输 8 GiB + 4 MiB | 853.2 MB/s | 3,157.5 MB/s | 129/129 段通过 |
| 每轮 256 个 4 KiB 文件，逐个同步，3 轮 | 48.6 文件/秒 | 20,008.5 文件/秒 | 768/768 个通过 |

同一根线、同一文件大小下，32 MiB 覆盖后重挂的写入中位数从第 34 版 **42.3 MB/s**，经第 35 版 **117.0 MB/s**，提升至第 36 版 **601.7 MB/s**。短文件和频繁保存仍需要优化。

### 文档写回与恢复

- Windows 编辑 Word、Excel 和 PDF 后接回 Mac，核对了文本、图片尺寸、单元格和批注。第 36 版再对独立副本测试截断重写、临时替换和追加批注，3 轮重挂后均可读。尚未完成第 36 版写回后的 Windows 人工复核。
- 52 个多格式样本中模拟 4 个文件被修改、1 个缺失。检出 **5/5**，从已有备份选择恢复 **5/5**，另一次完整恢复 **52/52**。错误密钥被拒绝。

[查看完整规格、持续写入、小文件与恢复结果](docs/TESTS.md) · [查看 100 条逐轮数据](docs/bench/measurements-0.3.0.csv) · [下载 CSV](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.3.0/measurements-0.3.0.csv)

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

**开发版 38 支持首次接入直接写入。** 启用一次“盘桥 NTFS”扩展后，通过安全检查的外接 NTFS 数据卷会自动以读写方式挂载。直接在 Finder 里打开、编辑和保存，无需选盘或逐卷授权。可单独构建[轻量版](docs/BUILD.md#本机开发扩展)，日常读写由系统扩展处理，退出菜单栏后仍可接入新盘。文件工具按需安装。[开发版使用指引](docs/开始使用.txt)

本机开发包 ZIP 为 **903 KiB**，解压后文件合计约 **1.58 MiB**。未打开文件工具时，菜单栏进程空闲物理内存约 **10.6 MiB**。GPT 和 MBR 双分区虚拟盘都已验证同时自动写入，5 种异常镜像保持只读。[查看开发版验证范围](docs/TESTS.md#第-38-版自动挂载)

菜单栏可为个别卷选择“设为只读…”或“恢复自动写入…”，安全推出并重连后生效。旧版撤销授权没有留下只读偏好，升级后需重新设置。如需保证首次接入也只读，请提前关闭扩展或使用硬件写保护。系统要求只读、来源不明、检测到休眠或文件系统异常时，盘桥不会开放写入。

**启用前先为测试盘保留独立备份。** 当前针对常见 NTFS 3.1 普通文件布局。加密、压缩、重解析点、复杂权限、异常日志或不支持的元数据可能导致拒绝写入。驱动日志保护单个事务，跨多笔写入的文档保存仍需独立备份。

Windows 原生处理 NTFS。Windows 上访问 APFS 仍依赖用户自行安装的第三方驱动，物理盘写入属于实验功能。

## 源码与依赖

盘桥原创代码采用 [MIT](LICENSE) 许可。桌面端使用 Electron、React 和其他开源组件。文件工具通过独立进程调用 [restic](https://github.com/restic/restic/tree/v0.20.0)。可选的 [winapfs](https://github.com/christofilojohn/winapfs/releases/tag/v0.8.0) 不随包分发。第三方组件保留各自的许可。详见[依赖与发布范围](docs/BUILD.md#依赖与发布范围)。
