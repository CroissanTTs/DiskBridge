# PDF 批注保存与访达元数据验证

2026-12-23，Apple 芯片 Mac，macOS 26.5.1。以下是第 61 版本机验证记录，修正已纳入[第 63 版预览](direct-63-save.md)。

## 「预览」保存 PDF

在第 60 版接管的 NTFS 外接盘上，新建的测试 PDF 可以打开。添加椭圆批注后，「预览」提示未能保存。临时 NTFS 镜像能复现，原文件字节保持不变。

「预览」在替换原稿前，会向临时 PDF 及配套文件回传包含普通文件类型的模式 `0100600`。旧实现只接受基本权限位，因而在 `SETATTR` 返回 `EPERM`。修正后，带类型的值必须与当前对象对外报告的类型和权限完全相同。创建文件、修改属主或组、特殊权限位、只读保护和过期条件检查沿用原规则。

用临时挂载的 NTFS 镜像和系统「预览」执行两轮保存。每轮关闭文稿、正常卸载，使用 `ntfscat` 读回并解析 PDF。

| 操作 | 文件字节数 | 读回的批注 |
| --- | ---: | --- |
| 新建测试文档 | 71,588 | 无 |
| 加椭圆并保存 | 87,478 | 椭圆 |
| 重新挂载，再加矩形并保存 | 103,264 | 椭圆、矩形 |

macOS 仍可能提示宗卷不支持永久性的版本储存。此处验证的是当前文件与批注能否保存，未提供 macOS 历史版本恢复。

## Windows 下隐藏两个访达文件

根目录和子目录中，只有长文件名精确匹配 `.DS_Store` 或 `._.DS_Store` 的普通文件适用此规则。创建、写入内容或改名到目标名称时设置 NTFS 的 `HIDDEN` 位，保留其他属性，不添加 `SYSTEM`。已有文件只读打开或仅更新扩展属性时不补标。挂载时不扫描整盘。

独立工具 `ntfsinfo` 确认标准信息和文件名属性中的隐藏位一致，底层测试另行核对目录索引。真实访达样本重写后内容不变。普通配套文件 `._DB-Lab-One.pdf`、`._report.docx`、同名目录和相似名称均未被自动隐藏。Windows 开启「隐藏的项目」时仍可显示隐藏文件。尚未在 Windows 资源管理器实测。

## 回归范围

按[镜像实验的构建与自动测试](../../lab/ntfs_local/README.md#构建与自动测试)运行。用独立 APFS 稀疏镜像存放需要额外空间的测试文件。

- 30 项 CTest 全部通过。`local_direct_whole` 在 512 和 4096 字节扇区上检查文件模式、跨目录替换、重新打开和独立读回。`hidden_case` 覆盖旧文件改写、相似名称、扩展属性与目录索引。
- `tools/images.py --matrix` 的四种扇区及簇组合各验证空白和预填充镜像，共 8 组。独立逐字节核对及 `ntfsfix -n` 均通过。
- 合入两项修改后，在本机测试服务重放临时目录、PDF 和配套文件的保存顺序。两轮均保留原稿直至替换，读回与「预览」生成的文件逐字节相同，临时文件无残留。
- 另以带短文件名的样本验证两种名称排列。对 `hidden_case` 和 `local_direct_whole` 启用 AddressSanitizer 和 UndefinedBehaviorSanitizer 后均通过。卷程序在关闭实验选项的 arm64 配置下编译、链接通过。

## 第 61 版本机升级

使用原版第 60 版 DMG 作为升级基准。镜像校验、服务升级演练、156 个界面状态和本机旧服务识别均通过。关闭占用测试 PDF 的访达窗口后，第 60 版正常退出，外接 NTFS 分区交回系统只读挂载。

用户确认服务更新与宗卷访问后，已核对安装目录中的 13 个文件、服务程序、启动配置、授权配对和 `0.4.0.61` 安装收据。第 61 版的卷进程接管了同一外接分区，新的访达挂载可浏览、可读写。

本次升级检查未在实体 SSD 上写入测试数据。实盘批注和 Windows 隐藏效果仍需复测。建议先用测试 PDF 批注保存、推出并重新连接，再到 Windows 上核对两条批注和「隐藏的项目」开关前后的目录内容。

## English summary

This local change accepts an exact replay of the exported file mode during Preview’s safe save. Two saves on a temporary NTFS image preserved both PDF annotations across remounts. macOS document version history is still unavailable. The writer sets the Windows hidden attribute on the exact regular file names `.DS_Store` and `._.DS_Store` when creating, writing or renaming them. Mounting a drive leaves existing files alone. All 30 CTest cases and eight image configurations passed. The local upgrade from build 60 to 61 restored the read-write mount on the same external SSD. Saving an annotated PDF on the physical drive and checking visibility in Windows File Explorer remain untested on build 61.
