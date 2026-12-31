# Disk Bridge · 配套文件与 NTFS 命名数据流实验

后续的 [PDF 保存与性能复测](appledouble-save-lab.md)补充了直接挂载后用 AppKit 保存的结果。独立来源保护与合并实验都保住了 4 份 Windows 来源标记。6 个含 Mac 来源信息的配套文件仍须保留。[第 63 版预览](direct-63-save.md)仅启用独立来源保护和隐藏策略。下文保留首轮实验数据。

2026-12-30，在 Apple 芯片 Mac 上使用 macOS 26.5.1 验证。**建议保留[第 62 版的隐藏策略](appledouble-62.md)。** 实验只操作临时镜像。正式构建没有新增按钮、授权、登录项或后台进程。

## 用户会看到什么

在 Mac 中给 PDF 加批注，保存后旁边可能出现 `._文稿.pdf`。PDF 正文和本次测试的两条批注都在主文件中。配套文件可以另存 Finder 标签、扩展属性和资源分支。文件大小为 4 KiB 或名称以 `._` 开头，都不足以判定可以删除。

现行版为识别出的配套文件设置 NTFS 隐藏属性。实验版尝试在正常关闭测试卷时，把符合条件的配套文件收进主文件的[命名数据流](https://learn.microsoft.com/en-us/windows/win32/fileio/file-streams)。下次由该实验服务打开时，Mac 仍能按原名读取配套文件。普通 NTFS 客户端能看见正文，但未必能读到这些 Mac 属性。

实际采集的 11 份 macOS 样本都含 `com.apple.provenance`。初版原型验证了它们能逐字节收回和还原。考虑到 [macOS 会跟踪文件来源](https://support.apple.com/guide/security/gatekeeper-and-runtime-protection-sec5599b66df/web)，最终实验规则将这 11 份全部保留为隐藏文件。这组样本没有节省磁盘空间，也不能据此推断所有 Mac 生成的配套文件都带有相同属性。

## 做了哪些保护

- 存盘期间仍使用真实的配套文件。先同步已确认的写入，再按目录分批处理。每批最多 64 个，每次会话最多跟踪 4,096 个候选。不扫描全盘，不迁移旧文件。
- 只考虑本次创建或从本实验格式还原的文件。记录主文件的 NTFS 编号和序列号，核对父目录、长文件名、大小写、单链接、权限和隐藏属性。同名新文件不能继承旧文件的标签。
- 仅接受不超过 65,536 字节的窄范围 [AppleDouble v2](https://www.rfc-editor.org/rfc/rfc1740.html) 布局。要求 Finder 信息和资源分支两项，扩展属性表为空或只有一个带二进制属性列表头的 Finder 标签项。隔离、来源、权限、未知属性及不支持的布局保留原文件。`.DS_Store` 和 `._.DS_Store` 沿用既有规则。
- 只对配套文件和它的标准信息使用系统 zlib，正文不压缩。写入后重新读取并逐字节比较，确认一致才在同一事务中移除原配套目录项。空间不足时保留现有表示。已经收进数据流的标签如果无法展开，修改可能返回空间不足。
- 会话重开时根据命名流提供虚拟配套文件。遇到同名真实文件，优先使用真实文件。只读查询和重复提交原有文件模式不会改写镜像。编辑、改名或删除前先把数据还原到普通配套文件，支持 [macOS 分开改名主文件和配套文件](https://github.com/apple-oss-distributions/xnu/blob/main/bsd/vfs/kpi_vfs.c#L4254-L4455)。
- 通用文件系统支持有差异。[微软的文件系统对照表](https://learn.microsoft.com/en-us/windows/win32/fileio/filesystem-functionality-comparison)列出了 NTFS 与 exFAT 的数据流能力。从 Windows 复制到不支持数据流的介质或经不保留数据流的工具中转时，属性可能丢失。只复制正文不能验证这些属性。

## Windows 来源标记与覆盖保存

在独立构建的第 62 版测试服务中复现了一个问题。客户端用临时文件直接改名覆盖目标时，目标原有的命名流可能随旧记录一起释放。该观察针对这一条操作路径。

实验版对有明确覆盖目标的单次改名保留完整的 `Zone.Identifier`。要求普通文件、相同安全描述符、没有冲突数据流且来源流符合大小和布局限制。短标记和跨簇标记均检查原始字节。标记冲突、目标含未知数据流时拒绝替换，保留两份文件。该策略与 [Windows ReplaceFileW](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-replacefilew) 关于数据流继承的行为有相似之处，支持范围更窄。

**分步保存仍有例外。** 先把旧文档移成备份，再把新文档放到原位置，最后删除备份，原始来源标记会随备份删除。[NFSv3 的改名请求](https://www.rfc-editor.org/rfc/rfc1813.html#section-3.3.14)只提供源与目标，无法判断多次操作是否属于同一次保存。实测移走原文档再新建无关同名文档也会产生相同的请求。为避免把下载网址泄露到无关文件，实验版不根据文件名猜测继承关系。

## 验证范围

| 项目 | 实测结果 |
| --- | --- |
| 两轮 PDF 保存重放 | 用 PDFKit 生成圆形、矩形批注，分别重放合并与保留两条路径。4 份读回文件与输入逐字节一致，解析得到预期批注，第二轮渲染图逐像素一致。 |
| 11 份 macOS 配套样本 | 取自原生文件系统操作和 `COPYFILE_PACK`。最终版本均保留原名，NTFS 标准信息与文件名中的隐藏位一致。5 份样本另经临时 exFAT 镜像重新挂载，复核标签、扩展属性或资源分支。 |
| 独立读写与重开 | 独立 NTFS 工具覆盖正文，未启用实验功能的客户端改名，实验客户端重开，macOS `COPYFILE_UNPACK` 验证合成样本的中英文标签及 286、32,000 字节资源分支。 |
| 中断恢复 | 四种扇区和簇组合下，模拟 336 个合并或还原中断点、60 个来源标记替换中断点。检查新旧文件、时间、分配位图和恢复日志。另测 8 个无空闲簇场景。 |
| 异常输入 | 非法长度、损坏摘要、超限解压、尾随数据、同名真实文件、旧配套文件、来源流冲突和目录分页都有回归覆盖。 |
| 构建隔离 | 发布参数下重建的 `DiskBridgeVolume` 与第 62 版基线逐字节一致。单独的实验库只供一次性镜像服务和中断测试使用。 |

常规测试共 33 项。另在 AddressSanitizer 和 UndefinedBehaviorSanitizer 下复测 3 项配套文件测试及整卷测试。使用 512/4,096、4,096/4,096、512/16,384、512/65,536 字节四种逻辑扇区与簇组合分别验证空白镜像及带 45 个已有文件的镜像，8 组独立工程读回均通过。

本次没有在 Windows 真机、真实 SSD、现场断电或正在运行的「预览」中验收该原型。临时 NFS 挂载成功，后台测试进程访问时收到 `EPERM`，已正常卸载。重放文件系统请求不等同于访达或应用界面实测。

## 小文件开销

macOS 26.5.1，arm64 Release。两组都使用新的 10 GiB 稀疏 NTFS 镜像、512 字节逻辑扇区、4,096 字节簇和同步写入。每轮创建 128 份 12 KiB 测试文档，各带一个 4 KiB 配套文件。两个版本轮换先后次序，取各自中位数。[逐轮记录](appledouble-stream-lab.csv)不含路径或文件内容。

| 配套文件 | 版本 | 新增目录项 | 新增分配空间 | 创建并写入 | 服务关闭 |
| --- | --- | ---: | ---: | ---: | ---: |
| 合成标签 | 第 62 版 | 256 | 2340 KiB | 13.599 秒 | 118.41 毫秒 |
| 合成标签 | 实验服务 | 128 | 1812 KiB | 13.432 秒 | 156.97 毫秒 |
| 含来源记录 | 第 62 版 | 256 | 2340 KiB | 13.548 秒 | 112.76 毫秒 |
| 含来源记录 | 实验服务 | 256 | 2340 KiB | 13.178 秒 | 116.16 毫秒 |

第一组使用合成的 Finder 标签和测试资源分支，重复 5 轮。本组新增分配空间减少 528 KiB（22.6%）。第二组使用一份 macOS 生成的带来源记录的样本，重复 3 轮，没有合并或节省空间。

分配空间按独立工具读出的 NTFS `$Bitmap` 相对初值计算，包含正文、目录和元数据。关闭时间从通知服务结束到进程退出，包含同步、整理和关闭开销。测试未计入 Finder 操作、系统卸载和 USB 硬件延迟。这些数字不能推算实际 SSD 的传输速度。

## 复现

按[本地镜像测试说明](../../lab/ntfs_local/README.md)准备独立 NTFS 工具。下列命令只构建测试目标和使用临时普通文件，不需管理员权限或外接盘。

```sh
out=.scratch/ntfs-local
lab=lab/ntfs_local
cmake -S . -B "$out" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=26.4 \
  -DBUILD_TESTING=ON -DDISKBRIDGE_NTFS_LOCAL_LAB=ON \
  -DDISKBRIDGE_DIRECT_IO=ON -DDISKBRIDGE_QUEUE_TRIAL=OFF
cmake --build "$out" --parallel 4
ctest --test-dir "$out" -R '^local_(appledouble|origin)' --output-on-failure
/usr/bin/python3 -Bu "$lab/appledouble_bench.py" "$out/$lab/ntfs_metadata_service" \
  "$out/$lab/ntfs_local_service" --count 128 --rounds 5
```

默认使用合成标签样本。测试回退时，可在最后一行追加 `--template`、自制的 4,096 字节含额外属性的 AppleDouble 样本路径和 `--portable`。脚本逐个核对正文与配套字节。此处用同一源码构建的普通服务作对照，记录中的对照使用第 62 版归档源码。

## 上线前还需验证

1. 在 Mac 上通过临时挂载，用「预览」添加批注并保存两次。每次正常推出并重新接入，核对批注、标签、原文件和临时文件。另测访达改名、移动和重名覆盖。
2. 只用测试副本在 Windows 资源管理器打开「隐藏的项目」，比较目录项、文件内容及来源标记。用 Windows 应用原位保存和另存替换后，再回到 Mac 核对。
3. 在未安装实验服务的 Mac 和不支持数据流的中转介质上做副本测试，明确哪些属性能随副本保留。无法保障可移植性前，继续使用第 62 版策略。

开发人员可在 Windows 只读查看测试文件的数据流名称和长度，参见 [Get-Item 的 Stream 参数](https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.management/get-item?view=powershell-7.5#-stream)。下面的命令只在测试目录运行，不读取来源网址。正常安装无需运行。

```powershell
Get-Item -LiteralPath '.\DiskBridge-PDF-Test.pdf' -Stream * |
    Select-Object Stream, Length
```

## 实验格式

`DiskBridge.AD.v1` 是本实验的 NTFS 命名数据流。前 8 字节为 `DBADv001`，随后是 4 字节小端原始长度、32 字节 SHA-256 摘要和 zlib 数据。计算摘要时将摘要字段置零。解压结果必须恰好包含 48 字节的配套文件标准信息与指定长度的原始 AppleDouble 字节。校验用于发现损坏，不能证明来源可信。这一格式尚未发布。

## English summary

The disposable-image prototype can keep a supported AppleDouble companion in a named NTFS stream and project it back to macOS. It leaves provenance, quarantine, unknown attributes and existing files in place. All 11 native samples contained provenance, so the conservative policy kept every companion hidden and separate. The build 62 policy remains the recommended default.

The [mounted AppKit follow-up](appledouble-save-lab.md) confirmed that a direct replacement can preserve an unambiguous Windows origin stream without packing companions. A separate backup, rename and delete sequence can still discard that stream. The local NFS service cannot infer a relationship from a reused name alone. Tests on Windows, a physical SSD, and the actual Finder and Preview interfaces remain outstanding.
