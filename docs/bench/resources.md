# Disk Bridge resource use · 资源占用

[English overview](../../README.md) · [简体中文](#简体中文) · [Benchmark methodology](README.en.md) · [Aggregated samples](direct-47-resources.csv)

## Download and installed files

The [build 52 installer and updater](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-52) install identical copies of all 18 files. The update requires the original public build 51. These are logical sizes before filesystem allocation, receipts and recovery logs.

| Build 52 | Bytes | MiB |
|---|---:|---:|
| Installer download | 3,506,247 | 3.34 |
| Update from public build 51 | 3,507,649 | 3.35 |
| Uninstaller download | 6,871 | <0.01 |
| Disk Bridge.app, including the volume worker | 2,938,748 | 2.80 |
| DiskBridge Access.app | 1,565,122 | 1.49 |
| Launch configuration | 697 | <0.01 |
| Total installed files | 4,504,567 | 4.30 |

The app checks which processes hold files open only after an eligible eject failure. No background polling was added. CPU and memory use have not been remeasured for build 52.

We expanded the [build 51 packages](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-51). The new installer and updater deliver the same 18 files. Download only the package that matches your current installation.

| Build 51 | Bytes | MiB |
|---|---:|---:|
| Installer download | 3,444,934 | 3.29 |
| Update from public build 49 | 3,446,124 | 3.29 |
| Uninstaller download | 6,869 | <0.01 |
| Disk Bridge.app, including the volume worker | 2,743,500 | 2.62 |
| DiskBridge Access.app | 1,565,122 | 1.49 |
| Launch configuration | 697 | <0.01 |
| Total installed files | 4,309,319 | 4.11 |

We expanded the [build 49 installer](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0) and checked all 13 files. File lengths are logical bytes. Filesystem allocation, package receipts and any later recovery logs are outside these totals.

| Build 49 | Bytes | MiB |
|---|---:|---:|
| Installer download | 3,373,112 | 3.22 |
| Disk Bridge.app, including the volume worker | 2,517,568 | 2.40 |
| DiskBridge Access.app | 1,562,998 | 1.49 |
| Two launch configuration files | 1,315 | <0.01 |
| Total installed files | 4,081,881 | 3.89 |

The installer and installed files are separate measurements. Disk Bridge checks for at least **5 GiB of available space** on local APFS storage for recovery logs.

## Memory and CPU

**These measurements cover earlier restricted builds.** The host was an M5 Mac with 16 GiB of memory on macOS 26.5.1. Builds 49 and 51 still need matching runtime tests.

| Observation | Memory | CPU |
|---|---:|---:|
| Build 48 menu bar app, idle | 29.97 MiB physical footprint | 1.36 ms of CPU time over 60 s |
| Build 48 access service, idle | About 2.5 MiB in `top` | 0.0% at the displayed precision |
| Build 47 volume worker during the SSD run | Median RSS 39.3 MiB, 95th percentile 65.4 MiB, highest sample 74.1 MiB | Median 39.6%, 95th percentile 78.0%, highest sample 102.1% |

The one-minute idle check on December 20, 2026 used 61 `proc_pid_rusage` samples for the menu app and 13 `top` snapshots for the helper. No volume worker was active. The menu app recorded seven package idle wakeups during that minute. A single minute cannot establish long-term battery impact.

The December 19 SSD run collected 592 samples over roughly 15 minutes. The monitor used `ps` to observe the **volume worker alone**, excluding the benchmark client, menu app, disk service and kernel work. CPU is expressed on a per-core scale, where 100% corresponds to one logical core. RSS is resident memory. The idle and active columns cover different processes, builds and accounting methods, so adding them would misstate application memory.

The [CSV](direct-47-resources.csv) groups samples by the latest complete application event available at sampling time. Short phases can fall between samples. The `test,all` row covers the whole run, including control cases and transitions. Percentiles use the nearest-rank method. A sampled maximum can miss brief peaks. This test did not measure slowdown in another foreground app.

## 简体中文

**第 52 版**首次安装包 3.34 MiB，从公开第 51 版升级的包为 3.35 MiB。两种方式安装的 18 个文件完全相同，合计 4.30 MiB。主程序含卷进程约 2.80 MiB，磁盘服务约 1.49 MiB。仅推出失败后按需查询占用应用，没有新增常驻轮询。

**第 51 版**首次安装包和升级包均约 3.29 MiB，解包后 18 个文件合计 4.11 MiB。主程序含卷进程约 2.62 MiB，磁盘服务约 1.49 MiB。第 51 版尚未重测运行内存和 CPU 占用。

**第 49 版**安装包 3.22 MiB，解包后 13 个文件合计 3.89 MiB。主程序含读写进程约 2.40 MiB，磁盘服务约 1.49 MiB。按文件长度统计，未计入安装收据、文件系统分配差异和后续恢复日志。5 GiB 是本机 APFS 可用空间要求。

**第 48 版空闲实测**使用 M5 Mac、16 GiB 内存、macOS 26.5.1。2026 年 12 月 20 日未启用读写进程时，菜单栏程序 60 秒内的物理内存占用约 29.97 MiB，消耗约 1.36 毫秒 CPU 时间。磁盘服务在 13 次 `top` 采样中约为 2.5 MiB。短时采样无法推断长期续航。

**第 47 版实盘测试**于 12 月 19 日采集了 592 个样本，约 15 分钟。读写进程的常驻内存中位数为 39.3 MiB，95 分位为 65.4 MiB，最高采样为 74.1 MiB。CPU 中位数为 39.6%，95 分位为 78.0%，最高采样为 102.1%。此处 100% 约为一个逻辑核心。未包含测试客户端、菜单栏、磁盘服务或内核开销。[按操作分组的数据](direct-47-resources.csv)依据采样时的应用事件归类，短操作可能未采到。

上述指标来自不同版本、进程和计量方式，不能相加推断整机负载。第 49、51、52 版的实盘内存和 CPU 占用，以及其他前台应用同时运行时的响应速度，都需要另外测试。
