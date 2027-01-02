# Project history · 项目历史

[Current Mac app](../README.md) · [当前 Mac 版](../README.zh-CN.md) · [歷代版本](https://github.com/CroissanTTs/DiskBridge/releases) · [日本語](../README.ja.md)

For new installations, use the [latest Mac menu bar release](https://github.com/CroissanTTs/DiskBridge/releases/latest). The [v0.3.0 preview](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.3.0) remains available for users of the standalone backup and verification tools on Mac and Windows. It relies on the operating system’s existing file access. The earlier FSKit extension used a separate development setup. Keep other NTFS drivers from managing the same volume at the same time.

[Benchmark guide in English](bench/README.en.md) · [Standalone file tools](#独立文件工具) · [Previous FSKit implementation](#旧版-fskit-开发方案)

本页保留历次测试、旧文件工具及 FSKit 开发方案。首次使用请前往[当前菜单栏版](../README.zh-CN.md)。历史成绩仅适用于对应版本、硬件和工作量。

## Disk Bridge 0.4.0

- [Build 52](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-52) adds eject diagnostics with local notifications and a timestamp in the drive panel. [Update from build 51](guide.en.md#update-from-build-51).
- [Build 51](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-51) adds three interface languages, login controls and a hideable menu bar icon. Its updater accepts public build 49.
- [Build 49](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0) is the first public menu bar release. Use its own remover if uninstalling build 49. Its package archive metadata includes a local build account name. Build 51 removes this metadata. Previously released files remain unchanged.

[第 52 版](NTFS-DIRECT.md#推出失败时怎么办)新增推出失败通知和占用应用提示，可从[第 51 版升级](NTFS-DIRECT.md#从第-51-版升级)。

[第 51 版](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-51)新增三语界面、登录自启和隐藏菜单栏图标。使用公开第 49 版时，可按[升级说明](https://github.com/CroissanTTs/DiskBridge/blob/v0.4.0-51/docs/NTFS-DIRECT.md#从第-49-版升级)更新。如需直接卸载旧版，请使用[第 49 版发布页](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0)的配套卸载包。第 49 版安装归档含构建账号短名，第 51 版已移除此字段。历史发布文件保持原样。

## 外置 SSD 实测

### Disk Bridge 菜单栏版 · 64 GiB 实盘测试

**第 47 版的单文件覆写为 782.3 MB/s，380 文件混合工程覆写为 704.9 MB/s。** 两项在本轮均超过 700 MB/s，均未超过 800 MB/s。工程首次创建仍为 522.6 MB/s。

2026 年 12 月 19 日，M5 Mac、16 GiB 内存、macOS 26.5.1。同一块 512.1 GB 外置 NTFS SSD，USB 10 Gb/s，GPT 数据分区，512 字节逻辑扇区。每个受限版本各测一轮。表中速度单位为 MB/s，按应用完成操作的总时长计算，写入包括同步和关闭文件。

| 版本 | 工作量 | 新写 | 读取 | 整体覆写 | 覆写后读回 |
|---|---|---:|---:|---:|---:|
| 47 | 64 GiB 单文件 | 869.1 | 948.3 | 782.3 | 963.3 |
| 47 | 64 GiB 混合工程，380 个文件 | 522.6 | 940.0 | 704.9 | 943.3 |
| 44 | 64 GiB 单文件 | 719.2 | 966.8 | 716.5 | 967.0 |
| 44 | 64 GiB 混合工程，380 个文件 | 466.0 | 943.6 | 644.3 | 952.1 |
| 43 | 64 GiB 单文件 | 699.2 | 947.2 | 700.6 | 961.2 |
| 43 | 64 GiB 混合工程，380 个文件 | 472.2 | 935.0 | 628.3 | 953.8 |
| 42 | 64 GiB 单文件 | 752.7 | 959.6 | 740.6 | 962.1 |
| 42 | 64 GiB 混合工程，380 个文件 | 487.6 | 943.7 | 661.7 | 951.8 |

第 47 版相较第 44 版的两项覆写分别快 9.2% 和 9.4%。首次读回分别慢 1.9% 和 0.4%。第 47 版在重新格式化和冷却后测试，卷布局、温度和 SSD 缓存都会影响单轮结果。没有同盘 64 GiB 的 APFS 数据，无法据此认定达到 APFS 的八成。

第 47 版还完成 98 次临时文件替换、282 次工程文件局部写回和 1 次大文件局部写回。切回 macOS 原生只读驱动后，381 个文件的长度、文件记录和内容校验全部通过。[安装、原始计时与限制](NTFS-DIRECT.md) · [第 47 版 38 项实测](bench/direct-47-20261219.csv) · [逐段速度图](bench/direct-44-47-20261219.svg) · [第 47 版队列对照](bench/direct-47-queue-20261219.csv)

第 44 版另有 [8、16、32 GiB 同盘 APFS 对照](bench/direct-44-apfs-20261219.csv) 和 [8 GiB APFS 复测](bench/direct-44-apfs-repeat-20261219.csv)。这些档位尚未用第 47 版重测。[第 44 版 64 GiB 数据](bench/direct-44-20261219.csv) · [第 43 版数据](bench/direct-43-20261219.csv) · [第 42 版数据](bench/direct-42-20261219.csv)

### 同盘 APFS 对照

第 44 版与原生 APFS 在同一块 SSD 上分两次格式化，单位为 MB/s。每格按 **NTFS / APFS** 排列。8 GiB 单文件列出两次 APFS 结果，NTFS 数据只测了一次。64 GiB 缺少同盘 APFS 测量。

| 文件与容量 | 首次读回 | 新写 | 整体覆写 | 覆写占 APFS |
|---|---:|---:|---:|---:|
| 8 GiB 单文件 | 967.3 / 935.7 | 803.9 / 433.8 | 714.4 / 439.8 | 162.4% |
| 8 GiB 单文件，APFS 复测 | 967.3 / 929.5 | 803.9 / 902.2 | 714.4 / 902.5 | 79.2% |
| 16 GiB 单文件 | 973.6 / 921.8 | 699.7 / 729.1 | 720.7 / 961.2 | 75.0% |
| 32 GiB 单文件 | 969.2 / 911.9 | 719.9 / 933.6 | 717.4 / 940.1 | 76.3% |
| 8 GiB 工程 | 793.2 / 910.6 | 138.6 / 792.4 | 390.3 / 738.6 | 52.8% |
| 16 GiB 工程 | 884.8 / 923.5 | 235.1 / 813.7 | 497.4 / 855.2 | 58.2% |
| 32 GiB 工程 | 929.4 / 911.2 | 353.6 / 847.0 | 598.2 / 831.2 | 72.0% |

### 早期的免个人证书实验

在 USB 10 Gb/s、512.1 GB 外接 NTFS SSD 上，实验程序对 1 GiB、2 GiB 和 3,800 MiB 文件各覆写三次。**9 次全部超过 800 MB/s，最低 841.9 MB/s，中位数 871.5 MB/s。** 1 GiB 首次新写为 795.1 MB/s。这组测试使用早期的本机 ad hoc 实验程序，单次文件较小，测试流程与第 49 版不同。[测试方法与限制](NTFS-LOCAL.md) · [两轮逐次数据](bench/local-ntfs-20261219.csv)

### 第 39 版大文件覆盖

在同一块 512 GB 外置 SSD、USB 10 Gb/s 连接上，第 39 版的 **2 GiB 和 3,800 MiB 原文件覆盖速度均达到 APFS 的 99.9%**。测试先使用原生 APFS，再转为单分区 NTFS。每轮重新打开已存在的文件并原位覆盖，文件编号和长度不变。计时包含同步和关闭，读回逐一核对 SHA-256。

| 文件 | 第 39 版读取 | 第 39 版新写 | 第 38 版覆盖 | 第 39 版覆盖 | APFS 覆盖 |
|---|---:|---:|---:|---:|---:|
| 1 GiB | 927.3 | 963.2 | 938.2 | 971.3 | 954.3 |
| 2 GiB | 929.8 | 972.3 | 448.2 | 963.3 | 964.7 |
| 3,800 MiB | 921.2 | 934.9 | 456.2 | 969.1 | 969.9 |

单位为 MB/s。每档 3 次新写、3 次覆盖和 6 次读取，取各项中位数。13 个已测档位中，4 MiB 至 3,800 MiB 的 10 档整文件覆盖均达到 APFS 的 80%。1 MiB 及以下的三个档位仍有差距。工程中频繁局部保存的耗时需单独评估。[完整对照与局部编辑](USB-39.md) · [450 条测试明细](bench/paired-39.csv)

### 早期版本和其他链路

以下为此前的同盘、同线对照，速度取每组中位数，单位为 MB/s，每轮读回均通过 SHA-256 核对。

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

[查看完整规格、持续写入、小文件与恢复结果](TESTS.md) · [查看 100 条逐轮数据](bench/measurements-0.3.0.csv) · [下载 CSV](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.3.0/measurements-0.3.0.csv)

## 独立文件工具

[0.3.0 文件工具预览版](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.3.0) 支持复制、核对和加密备份，按操作系统现有权限工作。需要在访达写 NTFS 时，请使用[当前菜单栏版](../README.zh-CN.md)。

![盘桥文件工具的设备总览，包含安全复制、文件核对、版本备份和新盘验收](overview.png)

### 文件工具下载

| 设备 | 下载 | 完整解压后 |
|---|---|---|
| Apple 芯片 Mac | [Mac 文件工具](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.3.0/DiskBridge-0.3.0-mac-arm64-files.zip) | 双击 `启动盘桥.command`。保留同目录的隐藏文件夹。最小化、隐藏或关闭窗口后，点击菜单栏桥形图标，选择 **打开菜单**。选择“退出盘桥”可结束进程。 |
| Windows x64 | [Windows 文件工具](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.3.0/DiskBridge-0.3.0-win-x64.zip) | 双击 `DiskBridge.exe`。请将程序、资源和依赖放在同一目录。 |

0.3.0 文件工具没有使用盘桥的代码签名证书，Mac 包未经 Apple 公证。系统可能阻止打开。若受到安全策略限制，请保留系统保护设置，停止运行并核实来源。下载后可用 [SHA256SUMS.txt](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.3.0/SHA256SUMS.txt) 检查压缩包是否完整。散列本身不认证发布者身份。

### 从一次复制到一次恢复

1. 在“安全复制”中选择源目录和新位置。盘桥会在复制后读回，核对文件内容。
2. 在“文件核对”中导出 SHA-256 清单并另存，以后可以检查内容变化、新增项和缺失项。正常编辑也会产生差异。
3. 在另一块物理盘上创建加密版本备份，妥善保管密码。备份需要主动执行。在 Finder 或资源管理器中保存文件不会自动创建快照。
4. 发现异常时，选择损坏前的版本，恢复到新目录，核对结果后再处理原件。没有可用历史副本时，无法保证还原损坏内容。
5. 要验证新硬盘，可以用“新盘验收”生成独立样本目录。第一台电脑写入，第二台核对并回写，再回第一台复核。每次换机前关闭文件并安全推出。

支持范围是普通文件和目录。Windows 备用数据流、完整权限、特殊链接、操作系统启动分区及整盘结构都不属于普通文件备份范围。

## 旧版 FSKit 开发方案

以下仅适用于 0.3.0 开发分支的系统扩展。0.4.0 菜单栏版无需启用 FSKit 扩展或自行申请开发证书。两种实现不要同时接管同一个卷。

[原生菜单栏程序](../macos/Menu)、[FSKit 扩展](../macos/Extension)和[NTFS 引擎](../native)可独立构建。驱动通过 [Apple 的 FSKit 权限](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.developer.fskit.fsmodule)访问文件系统。本机开发配置涉及[适用的描述文件](https://developer.apple.com/documentation/technotes/tn3125-inside-code-signing-provisioning-profiles)，没有随 ZIP 分发。

**第 38 版起支持首次接入直接写入。** 启用一次“盘桥 NTFS”扩展后，通过安全检查的外接 NTFS 数据卷会自动以读写方式挂载。直接在 Finder 里打开、编辑和保存，无需选盘或逐卷授权。可单独构建[轻量版](BUILD.md#本机开发扩展)，日常读写由系统扩展处理，退出菜单栏后仍可接入新盘。文件工具按需安装。[开发版使用指引](开始使用.txt)

第 39 版的本机开发包 ZIP 约 **909 KiB**，解压后文件合计约 **1.60 MiB**。未打开文件工具时，菜单栏进程空闲物理内存约 **10.7 MiB**。GPT 和 MBR 双分区虚拟盘都已验证同时自动写入，5 种异常镜像保持只读。[查看开发版验证范围](TESTS.md#第-38-版自动挂载)

菜单栏可为个别卷选择“设为只读…”或“恢复自动写入…”，安全推出并重连后生效。旧版撤销授权没有留下只读偏好，升级后需重新设置。如需保证首次接入也只读，请提前关闭扩展或使用硬件写保护。系统要求只读、来源不明、检测到休眠或文件系统异常时，盘桥不会开放写入。

**启用前先为测试盘保留独立备份。** 当前针对常见 NTFS 3.1 普通文件布局。加密、压缩、重解析点、复杂权限、异常日志或不支持的元数据可能导致拒绝写入。驱动日志保护单个事务，跨多笔写入的文档保存仍需独立备份。

Windows 原生处理 NTFS。历史版文件工具依赖用户自行安装的第三方 APFS 驱动。本分支提供[独立的 APFS 只读浏览和导出](../windows/README.md)。

## 源码与依赖

盘桥原创代码采用 [MIT](../LICENSE) 许可。旧版桌面端使用 Electron、React 和其他开源组件。文件工具通过独立进程调用 [restic](https://github.com/restic/restic/tree/v0.20.0)。可选的 [winapfs](https://github.com/christofilojohn/winapfs/releases/tag/v0.8.0) 不随包分发。第三方组件保留各自的许可。详见[依赖与发布范围](DEPENDENCIES.md)。
