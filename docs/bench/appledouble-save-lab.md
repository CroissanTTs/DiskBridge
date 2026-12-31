# Disk Bridge · PDF 保存和配套数据读写复测

**本页记录合入前的实验。** [第 63 版预览](direct-63-save.md)已采用单独保护来源的方案。配套文件合并仍限实验。

2026-12-30 至 2026-12-31，macOS 26.5.1，Apple 芯片，arm64 Release。本文延续[第一轮命名数据流实验](appledouble-stream-lab.md)。所有实验都使用本机临时镜像。按分发配置重新构建的 `DiskBridgeVolume` 与第 62 版逐字节相同。

**现阶段保留第 62 版的隐藏策略。** 文稿旁的 `._` 文件可能存有标签、来源记录或应用自己的数据。这里没有自动删除功能。测试没有操作外接 SSD，也没有安装或发布应用。

## 应用直接在挂载卷保存

**建议先单独验证 Windows 来源保护，继续隐藏 Mac 配套文件。** 本轮三组测试最后都留下 6 个 4,096 字节的隐藏文件，每个都含 `com.apple.provenance`。即使没有手动添加标签的 PDF 也有这个属性。自动合并在这些文件上没有节省空间。不能从前缀、长度或 PDF 能打开推断配套数据可以删除。

用同一个临时 Mac 应用访问本机私有套接字挂载的 NTFS 镜像。应用直接在挂载点调用 AppKit 的 [NSDocument 安全保存接口](https://developer.apple.com/documentation/appkit/nsdocument/writesafely(to:oftype:for:)) 和 Foundation 的原子写入接口。对照使用第 62 版引擎，两个实验服务均只在测试构建中启用。每一步都重新挂载，结束后正常卸载并用独立 NTFS 工具核对。以下是**每组各自的结果**。

| 检查项 | 第 62 版 | 单独保护来源 | 来源保护和配套文件合并 |
| --- | ---: | ---: | ---: |
| 标准流程中正文、批注、标签与预期一致 | 13/13 步 | 13/13 步 | 13/13 步 |
| 4 份文稿保存后保留 Windows 来源标记 | 0/4 | 4/4 | 4/4 |
| 最后仍隐藏且含 Mac 来源信息的配套文件 | 6/6 | 6/6 | 6/6 |
| 另有旧版 Disk Bridge 属性，保存后两份数据均完整 | 0/3 | 3/3 | 3/3 |
| 另有未知应用数据，拒绝覆盖并保住原件及两份数据 | 0/3 | 3/3 | 3/3 |
| 卸载后残留的临时文件 | 0 | 0 | 0 |

标准流程先创建中文文件、更新标签、改名、覆盖、重开，再对 4 份预置文稿做 6 次文档保存和 1 次原子写入，最后重开核对。第 62 版每份文稿首次替换时都丢失了 `Zone.Identifier`。两套实验服务在 7 次写入后逐次核对了来源流的完整字节。普通副本没有继承 Windows 来源流。复制保留了 4 个测试属性，文档保存保留了其中 2 个。检查结果与后文的本地对照一致。

三种配置各有 13 个标准步骤、3 次旧版属性保存和 3 次未知流冲突，共 57 次挂载与卸载。标准流程另存了 159 份读回样本，包含同一文件在不同步骤的快照。每份 PDF 都与相应版本逐字节相同。独立解析器核对文字和批注类型，渲染器按长边 720 像素逐像素比对。141 份配套快照都通过了隐藏位、属性和标签检查。没有使用「预览」、WPS、Windows 真机或外接 SSD。

**冲突时不要关闭未保存的文档。** 额外的未知流是 11,500 字节的合成 `Application.Data`。第 62 版返回保存成功，新正文写入，原来的两个流都消失。两套实验服务拒绝替换，独立读回确认原正文和两个流都完整。应用收到 `NSCocoaErrorDomain 512` 和底层 `NSPOSIXErrorDomain 5`，未直接说明冲突原因。新编辑没有写回，需另存到新文件并确认可重开。这组错误来自模拟冲突，不能据此判断硬盘损坏。

[逐步结果 CSV](appledouble-mounted-save.csv)中，`build62`、`origin`、`metadata` 对应上表三列。`standard` 统计每次卸载后的整组文件，`initiallyMarked` 为初始带标记的文稿数。`legacy` 和 `unknown` 各只统计当次目标文件，`otherStreamKept` 指另一份数据是否仍完整。空白表示未单独计数或没有错误。表中不含来源网址、属性值和本机路径。

## 分步重放保存路径

另外在 Mac 临时目录用 AppKit 连续保存合成 PDF。PDFKit 先加圆形批注，再加矩形批注。使用 macOS 的 `COPYFILE_PACK` 取得各版本的配套数据，在独立 NTFS 镜像上重放下列操作。每条路径保存两轮，每次关闭服务后用独立 NTFS 工具读回，再开只读会话核对。

| 路径 | PDF、批注、标签和应用属性 | Windows 的 `Zone.Identifier` |
| --- | --- | --- |
| 直接写回原文件 | 两次一致 | 保留完整字节 |
| 临时文件直接改名覆盖原件 | 两次一致 | 保留完整字节 |
| 移走旧文件，再建无关同名文件 | 两次一致 | 随旧文件保留，新文件不继承 |
| 先把原件移作备份，再写入新版并删除备份 | 两次一致 | 随备份删除，未在新版恢复 |

独立 PDF 解析器和渲染器核对了 8 份结果。第一轮能读到一条批注，第二轮有两条。每一份与对应的输入 PDF 文件字节相同，逐像素比较一致。Mac 配套文件均保留为隐藏文件，两个 NTFS 属性位置都已核对。macOS 解包后能读回原中文标签和合成的应用属性。

实际挂载时，本次文档保存使用了直接改名覆盖。主文件和配套文件的改名分成两次请求。分步重放还覆盖了先备份再删除原件的路径。两次分步保存都丢失了来源标记。不能据此宣称所有应用的写回都受保护，也没有跨两次请求的断电原子性保证。

## 来源标记的边界

单次覆盖明确指向原文件时，实验服务检查 NTFS 记录、目录项、权限和命名流。兼容 Windows 长文件名及经核对的 DOS 短名。若临时副本已有来源流，只有名称、布局受支持且原始内容逐字节相同，才允许沿用副本自己的数据。64 KiB 的相同标记可以保存。只改最后一个字节、超过 64 KiB、大小写冲突或出现额外未知流时，拒绝该替换。主动用另一份无标记文稿覆盖已有目标，也可能继承目标原来的来源信息。

旧版属性流 `DiskBridge.Mac.v1` 必须通过完整的 DBXA 格式检查，每条受支持的流上限为 64 KiB。测试包含普通应用属性、全零的 32 字节 FinderInfo、内容冲突、非空 FinderInfo、资源分支及损坏的属性记录。未知流、资源分支和无法判断是否能迁移的系统属性会阻止覆盖。普通 `._` 文件不会因此获得 Windows 来源流。

分步保存的难点是 [NFSv3 的改名请求](https://www.rfc-editor.org/rfc/rfc1813.html#section-3.3.14)不标明它是否属于某次文档保存。我们还试过 [macOS 的扩展属性标志](https://github.com/apple-oss-distributions/copyfile/blob/main/xattr_flags.c#L95-L142)。测试程序给合成文稿添加四个无敏感内容的属性。以下记录以 `1` 表示该属性值完整保留。

| 在本机 APFS 上执行的操作 | 无后缀 | `#PX` | `#C` | `#B` |
| --- | ---: | ---: | ---: | ---: |
| 用 FileManager 复制初始文稿 | 1 | 1 | 1 | 1 |
| 文档框架保存或原位自动保存 | 1 | 1 | 0 | 0 |
| 再用 FileManager 复制已保存文稿 | 1 | 1 | 0 | 0 |
| 文档框架另存或保存副本，查看目标 | 0 | 0 | 0 | 0 |

同一组标志既可能来自保存，也可能来自普通复制。本轮没有据此向文件写入辨识标记，亦不按文件名或时间推测继承关系，避免把原文件可能含有的来源网址误附到另一份文档。这些结果只代表本次操作与系统环境。

## 性能

### 单独保护来源

按相同的分发编译参数单独链接测试用卷进程，原版为 447,152 字节，单独保护来源后为 448,704 字节，增加 1,552 字节，链接库列表相同。只比较了卷进程文件，没有安装或运行这份二进制。

[替换耗时测试](../../lab/ntfs_local/origin_bench.py)使用两个普通文件测试服务。对照服务与第 62 版测试服务逐字节相同。每次使用本机 APFS 克隆出同一起始 NTFS 镜像，预置 16 对文稿和草稿，每份 12 KiB，各带一个 4 KiB 配套文件。只计时 16 次主文件和 16 次配套文件的改名覆盖。系统挂载、生成草稿、退出与事后校验不计入耗时。CPU 时间覆盖测试服务的整个会话。

两批各 10 轮，两版交替先后运行。下表为每组 20 对结果的中位数。配对变化先算同轮相对差，再取中位数，与两列中位数相除的结果可能不同。详见[全部 80 次记录](appledouble-origin-lab.csv)。

| 文档 | 第 62 版耗时 | 单独保护后耗时 | 配对变化 | 服务 CPU 时间，第 62 版 → 单独保护后 |
| --- | ---: | ---: | ---: | ---: |
| 无 Windows 来源标记 | 714.169 毫秒 | 715.752 毫秒 | −0.19% | 101.903 → 101.391 毫秒 |
| 带 Windows 来源标记 | 720.581 毫秒 | 720.170 毫秒 | +0.24% | 101.723 → 102.770 毫秒 |

带标记组中，独立读回确认原版保留 0/320 份，单独保护后保留 320/320 份。该组有 11 对耗时增加、9 对减少，变化范围为 −5.75% 到 +8.92%。本次未看到明显的持续变慢。这个结论限于镜像中的改名覆盖，不能外推到整份文档保存、外接 SSD 传输或系统常驻负载。

### 合并实验的测量条件

同机测试，使用 10 GiB 稀疏镜像、512 字节逻辑扇区、4 KiB 簇。关闭测试对照上一轮实验代码，重复读取测试对照加入单份缓存前的代码。每组交替执行两版测试，表格为各版本中位数。[逐轮数据](appledouble-save-lab.csv)只记录数值与测试组名。

### 含来源记录的真实配套样本

写入时利用已经成功提交的属性表片段，发现多属性、非零标志或其他键名就跳过收纳。仅记判断结果，允许分段和倒序写入。不能预先排除的文件仍在关闭前完整检查。测试不扫描旧文件。

一轮包含 128 份 12 KiB 合成文档，每份带一个由 macOS 打包的配套文件。276 字节样本含 Finder 标签和来源记录。4 KiB 样本另含 3,820 字节测试资源分支。

| 样本 | 轮数 | 创建和写入，旧版 → 新版 | 关闭服务，旧版 → 新版 | 关闭时底层读取次数 |
| --- | ---: | ---: | ---: | ---: |
| 276 字节 | 5 | 14.254 → 14.211 秒 | 120.42 → 119.00 毫秒 | 110 → 20 |
| 4 KiB 首测 | 5 | 13.395 → 14.477 秒 | 127.46 → 118.30 毫秒 | 238 → 20 |
| 4 KiB 复测 | 6 | 14.423 → 14.414 秒 | 126.84 → 118.34 毫秒 | 238 → 20 |

首测的创建和写入中位数慢了约 8.1%，同轮配对耗时变化的中位数为 +0.4%。追加 6 轮后两版写入接近。可重复观察到的改善在关闭时的读请求数量。4 KiB 样本关闭时读取的字节数由 3,478,016 降至 2,592,256。两版都保留 256 个目录项。两类样本的分配空间均无变化。

### 创建配套文件时复用目录检查

下一轮单独比较创建逻辑。两版都已经包含上面的关闭优化。开始写入后，实验服务在同一次文件创建事务中检查重名、主文件和配套文件，复用刚读出的目录。不会跨事务缓存目录。首次操作如果遇到已收纳的同名文件，仍在卷被标成写入状态之前拒绝冲突。文件、目录和大小写不同的名称均有测试。

在每轮 128 份文稿、每份另带一个 4 KiB 配套文件的测试中，14 轮全都保持了 256 个目录项和 2,396,160 字节的分配空间。每轮底层读取从 7,766 次降至 6,971 次，读取字节数从 31,248,896 降至 28,779,008。关闭阶段均为 20 次读取。

| 测试组 | 轮数 | 创建和写入，改动前 → 改动后 | 关闭服务，改动前 → 改动后 |
| --- | ---: | ---: | ---: |
| 首测 | 6 | 12.811 → 13.776 秒 | 85.79 → 115.53 毫秒 |
| 复测 | 8 | 13.961 → 13.591 秒 | 118.44 → 105.79 毫秒 |

复测将两个程序复制到同一目录，前后各 4 轮交换起始顺序。CSV 始终把改动前记为 `reference`，改动后记为 `prototype`。复测的服务进程 CPU 时间中位数为 1,493 → 1,182 毫秒，受系统调度影响。合并 14 轮，按各轮配对计算，创建和写入耗时变化中位数约 +0.13%，关闭耗时约 −0.67%。读取次数减少 10.2%，实际等待时间没有稳定缩短。

### 已收纳的合成样本

按 NTFS 记录编号和序列号复用最近一份经过完整校验的配套数据，单卷最多缓存一个有效载荷，上限 64 KiB，另有标准信息和对象开销。写入、改名、删除等编辑前和关闭时清空。切换不同文件、改写后再读、移除旧文件句柄均有独立断言。

每次只读重开，查找配套文件后计时。每轮连续执行 256 次属性查询，各跟一次 514 字节读取，交替测试 9 轮。计时不含启动和首次查找，底层读取次数包括完整只读会话。

| 配套数据大小 | 增加缓存前 | 增加缓存后 | 全会话底层读取次数 |
| --- | ---: | ---: | ---: |
| 4,096 字节 | 62.714 毫秒 | 6.098 毫秒 | 1,552 → 15 |
| 35,810 字节 | 187.135 毫秒 | 5.562 毫秒 | 1,552 → 15 |

两组只读镜像的修改时间均未改变。另用上一轮原始实验代码交叉复测 9 轮，底层请求数与表格一致。计数来自文件系统与镜像间的调用，硬件可能合并或缓存请求。这组数据不表示普通文档或大文件传输提速。

## 回归与复现

- 4 种扇区和簇组合，分别测试来源流驻留在文件记录内和使用独立分配空间的情形。对只有原件有标记及两份标记一致，分别覆盖普通文件与带 8.3 短名的文件。单独来源流和带旧版 Mac 属性流各测试 240 个替换中断点，另测 148 个收纳和 188 个还原中断点，共 816 个。还验证了 8 个无空闲簇场景。
- 将 64 个配套文件拆成 818 段，打乱顺序后逐段写入。32 个符合限制的样本收进数据流，32 个带来源、隔离或未知键名的样本保留隐藏文件。重开后两种目录分页都得到 131 个条目，含 `.`、`..` 和一个预置文件。正文与配套内容逐字节一致。
- 测试工具遇到卸载超时时，重新核对当前挂载的私有套接字及挂载位置。只有同一测试卷仍在线才再次请求普通卸载。锁屏期间渐次降低检查频率，最长间隔 15 秒。如果系统卸载请求超时，当前用户解锁后最多补一次普通卸载。延迟退出、超时后已卸载、用户返回和挂载被替换的路径均有回归测试。3 次无界面临时挂载、卸载与独立读回全部通过。
- Release 的 35 项 CTest 和 AddressSanitizer、UndefinedBehaviorSanitizer 下的 6 项专项测试均通过。普通引擎及单独保护来源的引擎各自完成了 8 组独立工程校验。每组 320 个文件，覆盖 4 种几何布局及空白和预置文件两种状态。两套实验引擎还分别重放并核对了表中的 8 份 PDF。

要重现下列合入前的命令，请使用[第 62 版测试基准](https://github.com/CroissanTTs/DiskBridge/tree/77132adf08726e370b3ca6ab761b3a4eee96e5ab)。从第 63 版起，普通服务已保护来源，复测请用新版的 `ntfs_local_service` 作为首个服务参数、基准的 `ntfs_local_service` 作为第二个服务参数。

按[实验构建说明](appledouble-stream-lab.md)准备测试服务，以下命令仅对新建的普通镜像文件生效，不会自动执行另行授权的 57 次挂载。单独保护来源的测速需要临时目录支持 APFS 克隆，执行两次得出表中的两批记录。合并实验使用 `reference` 和 `prototype` 分别指定前后两个合并实验服务。使用相同的指标输出代码才能比较底层计数。

```sh
lab=lab/ntfs_local
origin="$out/$lab/ntfs_origin_service"
ctest --test-dir "$out" -R '^local_(appledouble.*|origin.*|cleanup_case)$' --output-on-failure
/usr/bin/python3 -Bu "$lab/appledouble_document.py" "$origin"
/usr/bin/python3 -Bu "$lab/origin_bench.py" "$origin" "$out/$lab/ntfs_local_service"
/usr/bin/python3 -Bu "$lab/appledouble_document.py" "$prototype"
/usr/bin/python3 -Bu "$lab/appledouble_bench.py" "$prototype" "$reference" \
  --repeat-reads --count 256 --rounds 9
/usr/bin/python3 -Bu "$lab/appledouble_bench.py" "$prototype" "$reference" \
  --template "$synthetic_companion" --portable --count 128 --rounds 6
```

可选的 [PDF 回归脚本](../../lab/ntfs_local/appledouble_document.py)用 [Swift 测试程序](../../lab/ntfs_local/DocumentFixture.swift)生成一页 PDF，依次添加圆形和矩形批注。程序核对正文和批注种类，Python 脚本再重放四条保存路径，独立核对 PDF 字节、两个隐藏位、标签、测试属性和来源流。脚本只在本机临时目录运行，不需要挂载或授权。输出 `LIMIT` 表示备份删除后来源标记缺失，不能把它计为来源保护通过。

将 `--require-origin` 附在 PDF 脚本的服务路径之后，可把来源丢失设为测试失败。当前实验版在上述两次分步保存中报告 `LIMIT`，清理完成后返回状态码 2。最后一条测速命令需要用合成文件生成的 AppleDouble 样本，大小为 120 到 65,536 字节，含不应收纳的属性。不要使用包含个人元数据的文件。

## English summary

This page records the pre-integration comparison. [Build 63](direct-63-save.md#english) ships the standalone protection. Companion packing remains experimental.

**Keep the hidden companion files.** All six PDFs at the end of the mounted test had a 4 KiB companion with macOS provenance. Packing saved no space on these files. The separate origin-preservation prototype leaves these files intact. The distribution worker remains byte-identical to build 62.

In [57 mount and unmount cycles](appledouble-mounted-save.csv), an AppKit test app wrote directly to local NTFS images. Each profile ran 13 standard steps, three saves with legacy Disk Bridge attributes and three conflicts with an unknown application stream. Build 62 lost all four Windows origin markers during direct replacement. Both experimental profiles preserved all four, saved all three legacy documents with both streams intact and rejected all three conflicts. The rejected edits were not saved. The app returned Cocoa error 512 with POSIX error 5. The original PDF and both streams remained intact. Save the revision under a new name in that situation.

In separate request replay, a staged backup followed by deletion still lost the original stream twice. Run the optional document test with `--require-origin` to fail on either loss. Preview, WPS, a physical SSD and a Windows round trip remain unverified for these prototypes.

Across [20 paired trials with marked documents](appledouble-origin-lab.csv), the standalone policy preserved 320 of 320 origin streams. Build 62 retained none. The median paired change in elapsed time was +0.24% for replacing 16 documents and their companions. These timings cover rename requests on images only. They exclude draft creation and physical SSD transfers.

The packing prototype also skips redundant directory reads and caches one verified companion per volume. Across 14 paired runs with 128 documents, reusing a directory check reduced read requests by 10.2%. Elapsed save times showed no consistent improvement. These figures describe the packing experiment only.
