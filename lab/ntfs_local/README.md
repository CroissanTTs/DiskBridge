# macOS 本机 NTFS 覆写实验

实验使用盘桥的 C++ NTFS 核心和 macOS 自带的 NFS 客户端。服务只监听私有目录里的 Unix 域套接字，不打开 TCP 或 UDP 端口。系统会把挂载归为网络卷。程序只接受实验目录内的 10 GiB 普通文件，拒绝物理设备、符号链接、多重硬链接、并发写入及不符合要求的属主和权限。镜像服务使用链接器生成的 ad hoc 签名，临时应用在写入 Info.plist 后用 `codesign --sign -` 在本机封装整个应用包。启动前检查两者的完整性及签名类型。无需个人证书、描述文件和 FSKit 扩展。该检查只验证本地构建，不能证明下载来源或替代公证。

这是可选的镜像实验，不会安装到菜单栏应用，也不能用来直接接管外接盘。不要把真实数据交给实验程序。这里的吞吐量只代表该 Mac 上的测试路径，不能推算外接 SSD 的持续速度。

[外接 SSD 实盘记录](../../docs/NTFS-LOCAL.md)使用单独的本机测试程序。只想核对两轮速度时，可在仓库根目录执行 `python3 -B lab/ntfs_local/scorecard.py`，无需构建或生成镜像。

第 57 版扩展了 `local_direct_whole`，覆盖 Windows 系统目录的显示、只读 FinderInfo、目录分页和现有同名文件。实际在访达按卷名打开、单独推出和检查隐藏效果的过程见[第 57 版验证记录](../../docs/bench/direct-57-finder.md)。自动化回归不需要修改访达边栏。

本地开发版还覆盖「预览」保存时回传的文件模式，以及 `.DS_Store` 和 `._.DS_Store` 的 NTFS 隐藏属性。参见[PDF 批注保存与访达元数据验证](../../docs/bench/preview-save-finder-metadata.md)。

第 62 版增加了 [AppleDouble 配套文件验证](../../docs/bench/appledouble-62.md)。同样以 `._` 开头的普通文件和目录应保持原来的可见性。测试同时核对 PDF 内容、配套文件内容和 NTFS 隐藏属性。

[配套文件与 NTFS 命名数据流实验](../../docs/bench/appledouble-stream-lab.md)另建测试引擎，比较隐藏和合并两种方式。测试覆盖 Finder 标签、Windows 来源标记、文件替换、空间不足与中断恢复。仅 `ntfs_metadata_service` 在一次性镜像内启用合并，这个实验继续使用普通隐藏属性。

[第 64 版验证](../../docs/bench/direct-64-finder.md)覆盖常规引擎对 Mac 配套文件的 Windows 隐藏和系统属性。用 `ntfs_local_service` 运行下方 PDF 测试时加上 `--production`，同时核对这两个属性。用实验引擎时省略该参数。

[PDF 保存与性能复测](../../docs/bench/appledouble-save-lab.md)区分了直接挂载后的应用操作和不挂载的请求重放。[第 63 版](../../docs/bench/direct-63-save.md)起，`ntfs_local_service` 使用与分发版相同的普通引擎，直接替换时核对 Windows 来源流。配套文件保持独立，不启用合并。`local_origin` 检查旧版 Mac 属性、来源冲突与未知流，`local_origin_mixed` 检查两份数据同时存在时中断恢复的结果。

可选的 [PDF 测试](appledouble_document.py)通过 AppKit 和 PDFKit 制作两次批注，随后在一次性镜像中重放保存请求。它不接收用户文档，不挂载磁盘，不打开窗口。测试结束时请单独检查 `LIMIT` 行。加上 `--require-origin` 后，已知的分步保存丢失来源标记会导致退出码 2。常规 CTest 不会自动申请网络宗卷授权。

## 运行条件

在 Apple 芯片 Mac 上使用普通用户、Xcode 命令行工具、CMake 和系统 Python 3。验证环境为 macOS 26.5.1。内置盘临时目录至少需 16 GiB 可用空间。按[构建说明](../../docs/BUILD.md)在仓库的 `.runtime/driver/` 下准备 `mkntfs`、`ntfscp`、`ntfscat`、`ntfsls`、`ntfsinfo` 和 `ntfsfix`，只用于独立制作和核验样本。不要以 root 运行或关闭 Python 断言。

## 构建与自动测试

在仓库根目录执行以下命令。

```sh
lab=lab/ntfs_local
out=.scratch/ntfs-local
cmake -S . -B "$out" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=26.4 \
  -DBUILD_TESTING=ON -DDISKBRIDGE_NTFS_LOCAL_LAB=ON -DDISKBRIDGE_DIRECT_IO=ON -DDISKBRIDGE_QUEUE_TRIAL=OFF
cmake --build "$out" --parallel 4
ctest --test-dir "$out" --output-on-failure
service="$out/$lab/ntfs_local_service"
/usr/bin/python3 -B tools/images.py --bin "$out/native" --tools .runtime/driver --matrix
```

可以将环境变量 `DBPROOF_TOOLS` 指向已核实来源的独立 NTFS 测试工具目录，默认使用 `.runtime/driver`。此时也将 `tools/images.py` 的 `--tools` 参数指向同一目录。普通版不依赖这些外部工具。

`local_direct_whole` 使用与安装包相同的导出入口，生成两张同名 NTFS 镜像。两者的逻辑扇区分别为 512 和 4096 字节，共用一个本地日志父目录。测试检查导出路径末尾保留 `DB-整卷` 和 `DB-整卷 1`，在内存中验证只有本次挂载的完整路径能返回对应卷的根目录。测试还会修改原文件、将根目录的临时文件替换到已有子目录、拒绝跨卷和过期文件句柄。重新打开后通过独立程序逐字节核对，同时检查 NTFS 状态。模拟文档使用二进制样本。该测试不挂载系统卷，不运行办公软件。桌面图标名称与推出后是否消失需要另在访达中核对。

`local_direct_label` 以普通文件生成三份 64 MiB 镜像，原始输入只读。它通过内存覆盖层测试独占会话结束后的 NTFS 卷标修改、旧名和镜像校验、无卷标卷、先前文件保存、断写与同步失败。输出副本交给独立工具核验，再逐字节对照主文件表和镜像中第 3 条记录以外的区域。完整范围见[第 58 版验证记录](../../docs/bench/direct-58-rename.md)。

CTest 不会创建系统挂载。`tools/images.py` 还会验证不同扇区和簇大小的 NTFS 镜像。`retention.cpp` 在只读稀疏镜像上验证较大日志整理前后的校验值和损坏检测，不用于测速。`durable.py` 还会在原文件局部修改和连续覆写 48 MiB 收到确认后，立即中断本次临时服务，重开后用独立工具核验。进程中断与真实设备掉电的故障模式不同。

## 大文件与工程模拟

`ntfs_wide_engine_check` 对只读的 160 GiB 空白 NTFS 普通文件镜像运行写入器。使用普通版配置时，固定采用 6 路队列，支持 `--recovery`、`--small-project-recovery` 和 `--project-recovery`。启用 `DISKBRIDGE_QUEUE_TRIAL` 才会轮换测试参数。短测试使用 `--small`，单文件与 380 个文件的混合工程分别使用 `--large`、`--engineering`。参数顺序为镜像文件路径、测试类型。测试只在内存中保存变更，无需挂载。每个完整数据页在逐字节核对后存为生成编号。新建和覆写后分别从新的解析器重读全部文件，检查文件编号、长度、内容、目录索引和空间分配。

模拟统计的是写入器向底层发起的调用，按每个编辑操作计算重复读取的 4 KiB 页。它没有物理介质延迟或实际的同步操作。独立的 `large_case` 验证大规模日志重启和中断路径。实际传输速度、应用层保存和原生重挂校验请看 [Direct 实盘验收](../../docs/NTFS-DIRECT.md)。

## 第 45 版工程测试

[第 45 版记录](../../docs/NTFS-DIRECT.md#第-45-版工程模拟)区分了两种计数。`project_index_case` 统计内存设备的全部读写调用。`ntfs_wide_engine_check` 的 `protected writes` 仅统计第一轮同步之后发布的页面，包含元数据及原位改动的数据页，流式写入另计字节数。旧日志把这一列称为 `metadata writes`。两个计数都不代表实盘速度。

- `native/project_index_case 镜像路径` 只读打开普通 NTFS 镜像，变更只进入内存。使用 10 GiB、512 字节扇区、4 KiB 簇的空白镜像可复现本轮 160 个文件及其配套文件的计数。逐个检查内容、文件编号、可用空间和目录项。第 44 版对照使用相同的负载，去掉了第 45 版才满足的跳过未变更页面和精确修改页数断言，保留内容检查及中断恢复流程。
- `tools/images.py --matrix` 使用 4 组扇区和簇大小的空白及预填充镜像，独立检查写回结果。`overwrite_case` 模拟合并写入在 10 处中断，`project_index_case` 在替换时依次中断每次设备写入。`batch_test` 检查 1 MiB 合并上限、非对齐边缘、已经读取或改动的页面、撤销、尾页不足及读写错误。
- 下面两项仅在启用 `DISKBRIDGE_QUEUE_TRIAL` 的实验目标中提供。使用前文的 160 GiB 只读空白镜像，依次执行 `ntfs_wide_engine_check 镜像路径 --small-project-recovery` 和 `ntfs_wide_engine_check 镜像路径 --project-recovery`。第一个工作量为 94 个文件共 64 MiB，第二个为 380 个文件共 64 GiB。分别在临时目录至少预留 128 MiB 和 1,300 MiB。实测的 `TMPDIR` 位于独立内存盘。
- 在真实恢复日志和并发写入队列下，先完整新建、覆写、回读工程，再单独保存一份 40,971 字节的草稿。模拟替换第一份文档时仅部分元数据写入。保存必须返回 `EIO`。恢复后核对原文档和草稿，逐字节核对全工程，重试替换并检查旧文件编号失效、临时名消失、其余编号不变，最后重新回读全部文件。

## 第 47 版和第 48 版

- 常规菜单栏构建启用 `-DDISKBRIDGE_DIRECT_IO=ON`，默认不包含私有队列实验。集成测试可在单独构建目录同时启用 `-DDISKBRIDGE_NTFS_LOCAL_LAB=ON`。其他宿主默认关闭并发元数据写出。
- 第 47 版的受限队列实验使用 `python3 -B lab/ntfs_local/queue_score.py --study alignment trial-groups.log`。旧记录不带版本字段，复核第 44 版时省略 `--study alignment`。
- 完整实测门槛可以使用 `python3 -B lab/ntfs_local/wide_score.py full result.jsonl --native native-check.json --gate-700` 或独立运行 `--gate-800`。两者都要求整套工作量及独立只读校验。两项 64 GiB 覆写各自超过门槛才算通过。
- `Acceptance.mm` 是独立的实验室客户端，使用后台辅助应用模式。仅当系统未授予本机测试挂载入口访问权，程序才打开目录选择框。等待授权与执行测试时均需处理 AppKit 事件。该程序不得放入分发包。

## 第 44 版受限实验

可在单独的构建目录打开 `-DDISKBRIDGE_QUEUE_TRIAL=ON` 和 `-DDISKBRIDGE_NTFS_LOCAL_LAB=ON`。前者默认关闭，普通安装包构建会显式关闭。镜像实验无需访问物理分区。

- `edit_read_test` 检查同一次编辑内重复读取、原始页内容、短读、撤销及新分配后的失效。最多保留八个 4 KiB 页，任何页都不会跨编辑复用。
- `guarded_io_test` 验证首轮设备同步和持久化回滚记录都已完成，才允许并发提交互不重叠的少量元数据页。返回或报错之前必须收齐所有已提交任务的结果。第二次设备同步失败时不能报告保存成功。
- `protected_recovery_case` 接受只读 NTFS 测试镜像路径。在本次 10 GiB、512 字节逻辑扇区、4 KiB 簇的空白镜像中，一次覆写涉及三个元数据页。分别模拟整页保留、部分扇区生效和整页生效的 27 种组合，每次都在第二次设备同步时报错，重新打开后检查上一份已提交内容和分配位图。它不能模拟全部物理故障。
- `queue_trial_test` 检查设备队列切换条件、候选参数上限和计数器连续性。在这个配置下，`ntfs_wide_engine_check` 会把真实的并发队列接到内存模型。用预设延迟强制走完 29 次切换，每次只能在已提交、无在途 I/O 的状态下切换。预设延迟不作为速度指标。
- `ntfs_wide_engine_check 镜像路径 --recovery` 将写入器、并发队列、真实恢复日志和内存设备一起测试。只读镜像为 160 GiB，临时目录至少需要 1,300 MiB 可用空间。实验把 `TMPDIR` 设在独立内存盘。写完 64 GiB 后按 72 MiB 一批覆写，在最后 16 MiB 发布元数据时让一个 4 KiB 页仅写入一个改变过的 512 字节扇区。程序必须返回错误，随后拒绝结束写入。再模拟已确认范围内 4 GiB 之后的一页损坏，验证恢复程序在写回元数据前停下。撤销这处模拟损坏后，回滚最后一批，逐字节核对前 65,520 MiB 新内容和末尾 16 MiB 旧内容。最后由新的写入器补写末尾，正常关闭，再次完全读回并检查空间分配。这个测试不连接实盘，也不会自动修复用户文件。

受限实盘版在已有写入中采样，不为校准额外生成样本文件。每批上限保持 72 个请求，只有完整的 72 MiB 批次进入统计。略过最初 192 个完整批次后，分三轮按不同顺序测试 10 组参数。1 MiB 写入块测试 1、2、4、6、8 和 12 个工作线程，512 KiB 测试 4 和 8 个，256 KiB 测试 6 和 12 个。每组每轮略过切换后的第一批，取随后 7 批的耗时中位数。候选相对默认设置须在至少两轮将该轮中位耗时降低超过 3%，且三轮中位耗时之和也要降低超过 3%。候选最慢批次超过对照的 1.25 倍时不选用。没有明确收益时保留 6 个线程、1 MiB 写入块。选择只在本次挂载生效。完整应用计时包含校准、同步和关闭。

实验结束，关闭挂载服务并归档本轮日志后，可使用 `python3 -B lab/ntfs_local/queue_score.py trial-groups.log` 复算三轮选择。输出的 CSV 只含线程数、块大小、各轮耗时中位数、样本最大耗时和是否选用。每个窗口测量的是服务收到请求到完成同步的时长，单位为纳秒。它不计程序打开、关闭文件及批次间的停顿，不能代替应用端的 64 GiB 成绩。缺少完整采样、设备计数器倒退、提交报错或切换记录不一致时，程序会拒绝输出。

## 安全写入与日志整理

默认每批最多 72 个写请求。单个请求达到 64 KiB 时，服务可以等待下一条请求。每次最多请求等待 1 毫秒，一批累计等待约 10 毫秒，按实际经过的时间计。新到的非写入请求会先触发提交。小于 64 KiB 的请求不会主动等待凑批。系统调度和设备延迟可能使实际耗时超过设定值。

引擎保留原来的设备同步与日志发布顺序。新分配的数据在同步前不会被已提交的文件引用。覆盖原位置的元数据在写入前必须具备可用的恢复记录。只有成功完成提交，服务才会向客户端确认写入。整个文件跨越多个提交批次，应用若需要整份文件一起更新，应使用临时文件和原子替换，并检查写入、同步和关闭的返回值。

连续写入会产生校验摘要。整理日志时，最多同时写入 4 个尚未启用的候选文件。各文件完整同步后再同步目录，依次读取候选文件并检查校验链、摘要和卷标记，验证通过后原子切换目录。整理阈值随有效记录大小在 64–112 MiB 间变化，最后一个事务可能超过该阈值。候选目录与原目录会短暂共存。原始日志与数据卷分开保存时，恢复可能依赖原主机，应先正常卸载再换机。

`local_retention` 会检查整理后的余量与数据损坏，还会临时修改测试进程自己的文件大小软限制，模拟候选日志写入中断。重新打开后应恢复到上一份有效日志。已有的故障测试继续覆盖两次设备同步失败、应用保存错误和未完成事务的回滚。

## 经系统挂载的应用测试

```sh
/usr/bin/python3 -Bu "$lab/run.py" "$service" build
tag="proof-$(date +%Y%m%d-%H%M%S)"
base="$out/$lab/$tag"
DBPROOF_TIMINGS=1 /usr/bin/python3 -Bu "$lab/run.py" "$service" "$tag" >"$base.log" 2>&1
/usr/bin/python3 -B "$lab/measure.py" "$base" >"$base-times.jsonl"
```

程序会显示文件夹选取框。只选择已定位的 `Test` 目录，路径形如 `/private/tmp/db-ntproof-xxxxxxxx/Test`。取消或 15 分钟内未选择会结束本次测试。在服务运行期间不要手工移除临时目录。程序正常结束时先卸载该临时挂载，再执行独立读回与清理。若卸载失败，保留挂载点，避免误删。退出码 2 表示测试未完整执行，3 表示通过内容和故障检查但至少一轮未超过目标值。保留相应日志排查。

- 每个大小新建一次，在同一文件上从偏移 0 开始覆写三次。每次使用不同的确定性数据，保留文件身份与长度，不截断，不替换文件。
- 应用以 4 MiB 为一个 `pwrite`，写入和读取都申请 `F_NOCACHE`。吞吐量按实际字节数除以秒数再除以 1,000,000 计算。写入计时自首次 `pwrite` 前开始，包含 `fsync`、`F_FULLFSYNC` 和 `close`。生成数据、重开、完整读回和 SHA-256 校验单独执行。系统、设备和并发负载仍可能影响结果。
- 1 GiB、2 GiB 和 3,800 MiB 共九次覆写必须每次严格超过 800 MB/s。记录所有读写结果，不能把直接协议测试、首写、预选参数或最快一次当作验收数据。
- 服务等引擎完成持久化才返回 [NFSv3 FILE_SYNC](https://www.rfc-editor.org/rfc/rfc1813.html#section-3.3.7)。读取、改名、显式提交和跨连接操作都不能越过前一批未完成的写入。同步报错时整批返回 I/O 错误，并停用后续写操作。
- 最后只在测试镜像里模拟一次设备同步失败。必须由应用 `pwrite` 或普通 `fsync` 收到 `EIO`。模拟失败后重新打开镜像，核对上次成功保存的原文件、原子替换的文稿和每种大小的最终版本。运行 `ntfsfix -n` 作额外只读检查。它不能代替 Windows 真机读写和断电测试。
