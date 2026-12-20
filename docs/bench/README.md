# 盘桥测试数据

[English benchmark guide](README.en.md) · [安装体积、内存与 CPU 实测](resources.md#简体中文) · [简体中文首页](../../README.zh-CN.md)

[第 52 版测试资料包](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/DiskBridge-0.4.0-52-tests.zip)包含[本版逐项验证结果](direct-52-verification-20261220.csv)、[第 51 版 64 GiB 模拟计数](direct-51-simulation-20261220.csv)、历史实测及离线复算脚本。请区分镜像验证、模拟计数与实盘速度。

先看[完整对比表](direct-comparison-20261219.csv)和[菜单栏版验证说明](../NTFS-DIRECT.md)。对比表包含 14 行，供 Excel、Numbers 和其他表格工具打开。空白表示该轮没有配对项。下载的测试数据包保留相同的目录结构。

## 如何解读

- 速度使用十进制 MB/s，1 MB 等于 1,000,000 字节。1 GiB 等于 1,073,741,824 字节。`wall_MB_s` 使用应用从开始到完成的耗时，含写后同步及关闭。`io_MB_s` 只统计 I/O 调用。
- 第 42、43、44、47 版实测使用同一块 512.1 GB 外置 SSD，USB 10 Gb/s。第 47 版 64 GiB 覆写单文件为 782.3 MB/s，工程为 704.9 MB/s。每版各一次完整测量。第 49、51、52 版支持整卷读写，均未重测实盘速度。
- 第 44 版有 8、16、32 GiB 同盘 APFS 对照。8 GiB 单文件 APFS 有首轮和复测，两个比值使用同一笔 NTFS 测量。没有 64 GiB APFS 实测。请勿将跨版本、跨链路、不同工作量的极值拼在一起。
- 第 36、38、39 版使用 FSKit 开发实现。早期 ad hoc 试验使用单次授权。有关实盘、模拟、重挂读回、备份与恢复的证据边界，请分别查阅对应报告。
- 发布数据去掉了硬盘厂商、序列号、磁盘标识、设备绑定、真实文件内容、原始路径和本机授权记录。原始本机日志不随包分发。

## 数据索引

| 内容 | 数据与口径 |
|---|---|
| 第 52 版复核 | [逐项结果](direct-52-verification-20261220.csv)，包含进程占用、通知模拟、三语界面、安装包核对和未测范围。详见[验证说明](../NTFS-DIRECT.md#第-52-版验证) |
| 第 51 版复核 | [逐项结果](direct-51-verification-20261220.csv)，包含三语界面、安装与卸载脚本演练、镜像文档回写和未测项目。详见[验证说明](../NTFS-DIRECT.md#第-51-版验证) |
| 第 49 版复核 | [逐项结果](direct-49-verification-20261219.csv)，含未执行项目、系统拒绝和跳过项。有些记录展开同一组测试，不累加为通过率 |
| 菜单栏版本对比 | [第 42 版](direct-42-20261219.csv)、[第 43 版](direct-43-20261219.csv)、[第 44 版](direct-44-20261219.csv)、[第 47 版](direct-47-20261219.csv)，每版 38 条应用计时 |
| 同盘对照 | [24 条 NTFS 与 APFS 配对结果](direct-44-apfs-20261219.csv)、[4 条 APFS 补测](direct-44-apfs-repeat-20261219.csv) |
| 64 GiB 分段 | [64 条分段记录](direct-44-47-slices-20261219.csv)、[速度图](direct-44-47-20261219.svg)。每组 16 段，合计字节数与总耗时按各自整文件核对 |
| 写入队列 | [第 44 版](direct-44-queue-20261219.csv)、[第 47 版](direct-47-queue-20261219.csv)。服务端计时，不含应用端开关文件等耗时 |
| 模拟设备 | [工程保存](direct-project-simulation-20261219.csv)、[第 44、45 版](direct-wide-simulation-20261219.csv)、[第 48、49 版](direct-48-49-simulation-20261219.csv)、[第 51 版](direct-51-simulation-20261220.csv)。这里记录的是调用次数与逻辑字节，不代表吞吐速度 |
| 早期 ad hoc 实盘 | [24 条短文件测试](local-ntfs-20261219.csv) · [测试方法](../NTFS-LOCAL.md) |
| 0.3.0 开发版 | [450 条同盘数据](paired-39.csv) · [测试报告](../USB-39.md) |
| 历史基线 | [100 条逐轮结果](measurements-0.3.0.csv)、[第 36 版覆写计时](overwrite-36.json)、[低速连接记录](usb2-summary.json)、[保存延迟图](save-latency.svg) · [测试规格及恢复结果](../TESTS.md) |

## 离线复算

在源码或测试数据压缩包的根目录执行以下命令，只用 Python 3 标准库，不读取外接盘。

```sh
python3 -B tools/check_direct_results.py
```

脚本验证 152 条应用计时、64 个覆写分段、24 组同盘配对、4 条 APFS 补测、14 行对比表、第 47 版选中的队列和第 48、49、51 版的模拟计数。它按字节数、纳秒与公开结果交叉检查。它无法代替物理介质复测，也不会重新验证未公开的原始文件内容。
