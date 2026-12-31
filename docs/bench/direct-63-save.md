# Disk Bridge 0.4.0（63）文稿保存验证

[下载预览版和 SHA-256](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-63) · [安装与升级](../DMG-SETUP.md) · [English](#english)

2026-12-31，Apple 芯片 Mac，macOS 26.5.1。第 63 版把 Windows 来源保护接入常规读写核心。Mac 生成的配套文件继续独立保存。实验性的合并功能未进入 DMG。

## 你可能注意到的变化

- 修复了「预览」回传文件模式时可能导致的 PDF 保存失败。[两轮批注保存记录](preview-save-finder-metadata.md)来自合入前的镜像验证。卷不支持永久版本储存的提示仍可能出现。
- Windows 资源管理器默认隐藏写入或替换时识别出的 [Mac 配套文件](appledouble-62.md)。原有文件不会被整盘扫描或自动删除。打开「隐藏的项目」仍可看到它们。
- Mac 应用用临时文件直接覆盖目标时，程序核对 NTFS 记录、目录项、权限、命名流和文件名。符合条件的 `Zone.Identifier` 会在同一笔文件替换事务中保留。非空来源流可能包含下载网址。用另一份文件覆盖同名目标也可能沿用原有来源信息。
- 若来源冲突、存在无法保留的命名流，或单条受支持的流超过 64 KiB，程序可能拒绝替换。**若应用提示未能保存，先不要关闭文稿。请用新文件名另存副本，重新打开核对修改，再决定如何处理原文件。** 该保护限于直接替换。若应用先移走原文件、写入新版本再删除备份，来源标记可能随备份消失。

## 发布前复测

| 检查项 | 结果 |
| --- | --- |
| 第 62 版普通引擎对照 | 冲突替换测试复现了错误返回成功 |
| 第 63 版普通引擎 | 35 项 CTest 通过，含来源冲突、权限、目录和恢复检查 |
| 独立 NTFS 工具复核 | 4 种扇区与簇组合，各测空白和已有文件两种状态，每组 320 份工程文件 |
| AddressSanitizer 和 UndefinedBehaviorSanitizer | 6 项通过。单独来源流和带旧版属性流各覆盖 240 个中断点。另有 336 个中断点属于未分发的合并实验 |
| 合成 PDF 保存请求重放 | 8 份正文、批注和属性一致。两次直接替换保留来源，两次先备份再删除均丢失来源，严格模式按预期返回 2 |
| 安装与升级 | 15 项打包测试、156 个 DMG 界面状态、三语菜单和设置、从第 60 版升级与卸载模拟通过。合成应用在一次性 APFS 卷内成功移入废纸篓 |
| 分发内容 | 检查只读挂载的最终 DMG，核对单个 App、内置卷进程和磁盘服务的 ad hoc 封装、安装与升级载荷、配对关系和卸载脚本 |

### 文稿替换耗时

用同一个 10 GiB 稀疏 NTFS 镜像的 APFS 克隆进行对照，512 字节逻辑扇区，4 KiB 簇。每轮准备 16 份 12 KiB 文稿及其草稿，各带 4 KiB 的配套文件。计时范围为 32 次改名覆盖，排除创建、启动服务、退出和校验。每组交替先后顺序测 10 对，使用独立工具逐份读回。两个版本均使用普通引擎。

| 场景 | 第 62 版中位耗时 | 第 63 版中位耗时 | 同轮耗时变化中位数 | 来源标记保留数，第 62 版 → 第 63 版 |
| --- | ---: | ---: | ---: | ---: |
| 无来源标记 | 726.274 毫秒 | 725.302 毫秒 | +0.07% | 不适用 |
| 带来源标记 | 726.649 毫秒 | 732.263 毫秒 | +0.30% | 0/160 → 160/160 |

变化比例先按每对结果计算，再取中位数。带标记组的配对变化范围为 −5.08% 至 +5.27%。[40 次记录](direct-63-replacements.csv)中的 `reference` 为第 62 版，`origin` 为第 63 版，CPU 时间统计整个服务会话。这项测试不衡量外接 SSD 吞吐量。

### 证据范围

本轮分发构建、普通测试服务和[此前通过 57 次挂载对照的独立保护方案](appledouble-save-lab.md)中，读写核心的 13 个目标文件逐个比对一致。此前的 57 次分属三个方案，包含实际 AppKit 写入，不能算作本轮新增测试。第 63 版没有在物理 SSD、新 Mac 或 Windows 上复测，没有执行真实管理员安装。重要文件请先保留独立备份。

## English

Build 63 carries the Preview save fix and preserves recognized Mac companion files as hidden files. The shipping engine retains supported Windows origin streams on direct replacement. It does not pack companions into NTFS streams.

**If a document fails to save, keep it open, save a copy under a new name and reopen it to verify the edits.** Conflicting or unsupported streams can prevent a replacement. An app that moves the original to a backup and later deletes it can still lose the origin stream. Overwriting an unrelated file can inherit that target's origin information.

The release check preserved 160 of 160 marked files' origin streams, compared with 0 of 160 on the build 62 baseline. Across ten matched runs with 16 marked documents each, the median paired time change was +0.30%. This measures renames on local images only. All 35 core tests and six sanitizer checks passed. The public DMG supports a fresh install or the matching build 60. [Update the disk service](../DMG-SETUP.md#install-from-finder) after replacing the app.

This preview uses ad hoc signing without Apple notarization. Installation and upgrade were simulated. No physical SSD, Windows round trip or new Mac was used for this release check. Back up important data first.
