# 第 62 版 · Windows 中的 Mac 配套文件

2026-12-23，在 Apple 芯片 Mac 上使用 macOS 26.5.1 测试本地构建。下述隐藏规则已纳入[第 63 版预览](direct-63-save.md)。

## 用户可见行为

Mac 在保存 PDF 等文稿时，可能另外生成 `._文稿.pdf`，用于保存 Finder 信息、扩展属性或资源分支。保留它可以让 Mac 下次打开时继续使用这些信息。主文稿仍在 `文稿.pdf` 中。

第 62 版写入或替换符合条件的配套文件时，会在 NTFS 上添加[Windows 隐藏属性](https://learn.microsoft.com/en-us/windows/win32/fileio/file-attribute-constants) `HIDDEN`，保留数据和其他属性。Windows 资源管理器按默认设置会隐藏这类文件。打开「隐藏的项目」后仍可查看。仅安装、连接或读取文件不会触发整盘整理。旧版已生成的文件通常要等到配套文件本身被重新写入或替换才会获得隐藏属性。

## 判断与保护

- 保留[第 61 版的两条精确文件名规则](preview-save-finder-metadata.md)，用于 `.DS_Store` 和 `._.DS_Store`。
- 其他文件须为普通文件，长文件名以 `._` 开头且后面有名称。只根据文件名、扩展名或 4 KiB 的大小都不足以判断。
- 根据 [AppleDouble v2 文件格式](https://www.rfc-editor.org/rfc/rfc1740.html)，检查标识、版本、条目表、范围与交叠。要求有效长度的 Finder 信息或非空的资源分支。含数据分支、重复条目、未知条目或表格不完整的文件不自动加隐藏位。
- 最多检查 194 字节。优先使用正在写入的前缀，分段写入或改名时可读取事务中的文件头。普通文稿无需为此读取内容。
- 不增设 `SYSTEM`，不清除已有属性。只读打开、只改扩展属性、目录及 DOS 短名均不触发新规则。

## 验证记录

在临时 NTFS 镜像上重放两轮 PDF 保存。每轮都先生成临时文件，再替换目标。配套文件采用 macOS 实际生成的 4,096 字节样本，第二轮分段写入。独立使用 `ntfsinfo` 读取标准信息和文件名属性，使用 `ntfscat` 读回文件内容。

| 检查项 | 第 61 版 | 第 62 版 |
| --- | --- | --- |
| 两轮保存后的主 PDF | `0x20`，可见 | `0x20`，可见 |
| 两轮保存后的配套文件 | `0x20`，可见 | `0x22`，隐藏和存档 |
| 两份文件与各自的输入逐字节对比 | 一致 | 一致 |
| 保存完成后遗留的临时草稿 | 0 | 0 |

读回的 PDF 共保留椭圆和矩形两条批注。macOS 可以从配套样本中还原测试扩展属性。另测 8 份由 macOS 生成的配套文件，长度从 163 到 8,391 字节，全部获得隐藏位。将相同内容写入不带 `._` 前缀的 8 份对照文件，均保持可见。

另测 5 份符合筛选规则的边界样本和 19 份不符合规则的对照样本。仅前 5 份获得隐藏属性。对照样本包含 AppleSingle、空条目表、重复编号、越界或重叠条目和无法识别的版本。

运行[镜像自动测试](../../lab/ntfs_local/README.md#构建与自动测试)的 30 项 CTest 和 8 组镜像配置，均通过。两种扇区大小的整卷测试覆盖旧配套文件的局部改写和重新打开。底层测试还核对目录索引、错误文件头和分段写入。AddressSanitizer 和 UndefinedBehaviorSanitizer 下的两项重点测试也通过。320 文件工程的两版读写调用与同步次数相同，未测实体盘吞吐量。

另在只读测试镜像上以内存模拟改写，交叉测试两种长短文件名排列、两种目录大小，以及原位改写和跨目录替换。对这 8 组操作逐个打断物理写入，在 34 个中断点均能恢复到原内容和原属性。正常提交时，两个文件名的记录和目录索引均与新属性一致。此项未模拟设备物理断电。

第 62 版 DMG 通过 SHA-256 校验、从第 61 版升级的演练、156 个设置界面状态及篡改拒绝测试。已核对外接盘上反馈样本的文件头，布局与 4,096 字节样本一致。上述隐藏属性结果来自测试镜像，Windows 资源管理器的实际显示仍待真机验证。

## English summary

Build 62 sets the NTFS hidden attribute when a regular file with a `._` prefix is written or renamed and its header matches a supported AppleDouble v2 layout. The original document and the sidecar retain their contents. Existing files are left alone on mount. All eight macOS samples gained the hidden attribute and all eight controls remained visible. Independent NTFS reads verified the attributes on test images. Windows File Explorer still needs a visual check.
