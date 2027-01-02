# Disk Bridge 0.4.0（64）在 Windows 隐藏 Mac 配套文件

2027-01-01 · Apple 芯片 Mac · macOS 26.5.1 · 本地开发构建

## 会看到什么

第 64 版在写入或改名时识别 Mac 配套文件。识别成功且文件记录有空间时，盘桥会同时写入 NTFS 的隐藏和系统属性。Windows 资源管理器开启「隐藏的项目」后，如果仍勾选「隐藏受保护的操作系统文件」，这些文件通常仍不显示。关闭后一项或用其他文件管理工具，仍可看到它们。此行为依据微软的 [Shell 枚举规则](https://learn.microsoft.com/zh-cn/windows/win32/api/shobjidl_core/ne-shobjidl_core-_shcontf)和[文件夹选项](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-gppref/a6ca3a17-1971-4b22-bf3b-e1a5d5c50fca)，本轮未在 Windows 桌面上验证。

| 文件 | 用途 | 识别条件 |
| --- | --- | --- |
| `.DS_Store` | [访达的文件夹显示设置](https://support.apple.com/en-us/102064) | 文件名完全匹配，且 Bud1 文件头的两个偏移一致、分配块在有效范围内 |
| `._.DS_Store`、`._文稿.pdf` 等 | [AppleDouble](https://www.rfc-editor.org/rfc/rfc1740.html) 保存标签、扩展属性或资源分支等信息 | 长文件名以 `._` 开头，且通过[文件头和条目检查](appledouble-62.md) |

普通文件仅有 `._` 前缀不会触发保护。两个保留名称 `.DS_Store` 和 `._.DS_Store` 在内容不完整或无法识别时沿用普通隐藏。普通文档、同名目录、原有 Windows 系统目录的规则不变。隐藏不会节省磁盘空间。删除配套文件可能丢失元数据。

**升级提醒**　挂载和读取不会扫描全盘或改写已有文件。旧配套文件在下次符合条件的写入或改名时才会升级。第 63 版能读、不能改已升级的配套文件。同一块盘在多台 Mac 之间使用时，应先让所有写入端支持这一规则。

## 写入边界

- 盘桥在文件记录内保存一个 24 字节的常驻命名流 `DiskBridge.Finder.v1`，包含版本、原隐藏位、卷序列号和带序号的文件引用。计入 NTFS 属性头、名称和对齐后占用记录内 88 字节。不会增加目录项，也不把配套文件内容移入主文档。
- 原文件带系统属性时，须同时满足原有文件类型与链接限制、隐藏位、标记内容、所在卷及记录匹配、文件名属性和实际文件格式检查。只读保护照常生效。标记只用于识别写入规则，不承担身份认证、加密或访问控制。
- 有未知命名流、标记名称冲突或记录空间不足时，普通候选文件沿用隐藏属性。已受保护的文件若丢失标记、复制到其他卷导致标记不匹配或格式损坏，盘桥拒绝修改。遇到保存失败时，请先另存副本并核对内容。
- 显式取消隐藏时一起撤销盘桥设置的系统位和标记。文件不再符合识别条件时撤销盘桥的保护，保留原有隐藏位和保留名称规则。临时文件替换时按新文件和最终名称重新判断，旧标记不跟随替换。

## 本地验证

使用一次性 NTFS 镜像和内存副本。外接 SSD、已装应用和 Windows 设置未改动。

| 测试 | 结果 |
| --- | --- |
| 第 63 版 → 第 64 版 → 第 63 版 → 第 64 版 | 同一镜像上的三类文件仅读时不变，局部写入后由普通隐藏升级。旧版拒写，新版仍能改写。正文和目录项数量不变 |
| [整卷](../../lab/ntfs_local/whole.py)及[配套文件](../../lab/ntfs_local/origin_case.py) | `ntfsinfo` 独立确认标准信息和文件名的两种属性，`ntfscat` 读回内容。另用生成的访达布局和 macOS 打包的配套文件验证标签、扩展属性、重开和移除 |
| [保护与恢复](../../native/tests/hidden_case.cpp) | 4 组扇区与簇大小，各测空盘和带文件镜像。8 组均通过，共 56 个模拟中断点。另测长短文件名的 8 组排列和操作，共 34 个中断点。未模拟设备物理断电 |
| [PDF 保存回放](../../lab/ntfs_local/appledouble_document.py) | AppKit 和 PDFKit 制作批注样本。8 次保存后正文、批注和属性一致。直接覆盖保留下载来源。先改名备份、再替换并删除备份的两次操作未继承 `Zone.Identifier`，与[第 63 版](direct-63-save.md)一致 |
| 项目回放和回归 | 320 个文件的创建、覆写、恢复和替换计数与第 63 版一致。35 项 CTest 通过。AddressSanitizer 和 UndefinedBehaviorSanitizer 下隐藏测试、整卷及来源保护检查均通过。没有测量实盘吞吐量 |
| 本机升级包 | 15 项打包测试、156 个设置视图、简繁中文和英文菜单、升级和卸载演练、本机只读匹配、ad hoc 封装与篡改拒绝检查通过。未安装或发布 |

## English

Build 64 sets both NTFS Hidden and System on supported Mac metadata files when written or renamed. They should stay out of File Explorer with **Hidden items** on while **Hide protected operating system files** remains enabled. This is a display preference. The files and their contents remain on disk. Existing files are left alone on mount. Build 63 can read the newly protected files but refuses to edit them. Use compatible writers on every Mac sharing a drive.

Local tests covered NTFS images, PDF save replays, recovery, and a simulated upgrade. Windows Explorer and physical SSD performance still need on-device verification.
