# NTFS 上已有文档的跨系统保存验收

这份验收单用于复测 Windows 原建文档在 Mac 上编辑后再回 Windows 打开的完整流程。已完成的 Windows 回盘核对、三轮文档写回和恢复测试见[实测记录](TESTS.md#文档与恢复)。只使用有独立副本的测试文档。无需重新分区、格式化或启用 Windows 的修复功能。记录保存在两台电脑的内置盘。每次交换 SSD 前，关闭文件和应用，等待系统明确确认安全推出。

## 已有依据

| 证据 | 能说明什么 | 仍需验证什么 |
| --- | --- | --- |
| 自研驱动挂载的 NTFS 镜像中，52 个文件完成复制和重挂校验，包含 DOCX、PDF | 能取回相同的文件内容 | 编辑器能否正常保存、显示和继续编辑 |
| 重新打开已有二进制文件，六处局部覆盖，核对相邻字节，缩短、同步并重新挂载，独立读取核对 | 已有文件的局部改写与截断路径通过 | Windows 原建文档的实际属性和写入模式 |
| 在镜像中用 Mac 原生接口原子写入文本，再以临时文件替换原路径，卸载后独立回读 | 该文本样本的替换保存路径通过 | WPS 的临时文件、锁文件和失败处理 |
| Windows 长名与 DOS 短名同属一个父目录、两条索引一致的测试镜像 | 直接改写、截断后重写、原子替换、改名与删除都通过。已拒绝错误索引和真实多硬链接 | 仍需在 Windows 核对真实盘上的短名、属性和应用保存效果 |
| 同一外置 SSD 的 10 Gb/s 对照测试 | 验证了新建大文件的顺序吞吐与回读 | 无法据此推断编辑保存的成功率或速度 |

镜像测试脚本见 [局部改写](../lab/native/stream_io.py)、[原子保存](../lab/native/FileManagerLab.swift) 和 [替换与重挂](../lab/native/finder.py)。[已有文件写入限制](../native/src/writer.cpp) 与 [重命名和替换](../native/src/changes.cpp) 也要单独核对。先明确 Windows 原建文件能否按预期改写，再决定能否把这一场景列为支持项。

## 开始前

- [ ] 记录 SSD、硬盘盒、线材、实际协商链路、双方系统、盘桥构建号、两端 WPS 版本及 Windows 复核工具。接口标注雷电 4 不能直接证明硬盘盒也按雷电协议传输。本次 Mac 上查到 WPS 12.1.28496，测试当天再次核对。
- [ ] 只在专用 NTFS 测试盘的新目录中操作。确认 Mac 菜单显示目标卷可读写，WPS 获准访问外置卷。若卷只读，先核对原因，禁止强制写入。记录文件来源、原名、相对路径和实际盘符。
- [ ] Windows 在 SSD 上原生创建一份包含中文、表格和图片的 DOCX，另备一份允许批注的多页 PDF。各准备简短英文名、带中文空格的长名和一份不改动的对照副本。用 Windows 的 `dir /x` 记录有没有实际的 8.3 短名称。没有短名称时，该分支仍未覆盖，不能算通过。不要改动系统策略。
- [ ] 将以上文件及散列清单另存到电脑内置盘。所有操作都选 SSD 上的明确路径，避免从最近使用、云端、自动备份或内置盘副本打开。

## 在两台电脑间交接

| 步骤 | 操作 | 通过条件 |
| --- | --- | --- |
| Windows 初始版本 W0 | 关闭应用，记录每份文件的 SHA-256、大小、文件属性、可用的备用数据流及权限。安全推出 | 内置盘副本可打开，W0 与 SSD 同名文件的内容散列一致 |
| Mac 读入 W0 | 启动 WPS 前先计算散列。打开 SSD 原路径，核对可见内容 | 每一项与 Windows 的 W0 匹配，未要求修复 |
| Mac 保存 M1 | 直接编辑 W0，DOCX 输入唯一文字标记、修改表格并加一张图，PDF 在指定页增加唯一批注。使用 ⌘S 保存，关闭整个 WPS，重新从 SSD 原路径打开 | 修改可见，文件名和路径不变，未另存或上传。记录 M1 散列 |
| Mac 再保存 M2 | 删除刚插入的大图、保留用于核对的文字标记并修改批注，再保存两次。关闭 WPS，记录 M2。另在 Mac 侧新建一份 DOCX 作为反向来源样本，单独记录其散列 | 关闭后重开能看到最后一次修改。无异常锁文件、零字节文件或未替换成功的临时文件。记录文件实际大小 |
| Windows 读入 M2 | 在打开文档之前从 SSD 直接取散列，并复核 Windows 属性、权限和备用数据流。用 Windows WPS 或 Word 打开 DOCX，用另一款 PDF 阅读器查看批注，再检查 Mac 新建文件 | 与 Mac 发出的各份文件逐一匹配，文件无需修复。检查正文、表格、图片、批注内容及所在页。单独记录字体替换引起的排版差异 |
| Windows 回写 W1 | 直接编辑同一路径，加入新标记，保存、退出、重开，再记录 W1 散列并安全推出 | W1 保留先前应保留的编辑，Windows 本机可读回 |
| Mac 复核 W1 | 先从 SSD 核对 W1，再用 WPS 打开。复核全程没有编辑的对照文件 | W1 跨机散列一致，标记正确，对照文件始终与 W0 一致。权限或额外数据流未检查时，不宣称完整元数据保真 |

记录 M1 后若要单独验收第一次保存，也要把 M1 对应的 SSD 原件交给 Windows 读回，再继续 M2。PDF 的批注和正文编辑单独记录。若 WPS 不允许编辑某种 PDF，或强制另存副本，应记为该工作流未通过或未覆盖。不得用导出 PDF 代替对原 PDF 的保存。

## Windows 隐藏属性核对

只在指定测试卷上操作。在盘桥菜单栏的可写 NTFS 卷下选择“在 Windows 隐藏 .fseventsd…”，确认卷名后继续。若系统目录缺失、已有不同内容的同名说明或挂载身份发生变化，先核对原因。不要手工改动系统事件记录。

安全推出后接入 Windows，核对盘符。关闭资源管理器的“隐藏的项目”时，根目录下不应显示 .fseventsd。开启该选项后可以看到目录和里面的 README-请勿删除.txt。也可在 PowerShell 中用下列只读命令核对，示例盘符为 E。

```powershell
$folder = Get-Item -Force -LiteralPath 'E:\.fseventsd' -ErrorAction Stop
$folder.Attributes -band [System.IO.FileAttributes]::Hidden
Get-Content -LiteralPath (Join-Path $folder.FullName 'README-请勿删除.txt') -Encoding UTF8
```

第一项应包含 `Hidden`。隐藏属性不提供删除保护。若 macOS 重新创建了目录，请先复查目录身份和说明。不要全盘修改点号文件的属性。

## 核对方法

同一版本在两台电脑上得到的 SHA-256 应一致。正常修改文档后重新生成该版本的散列，不能要求修改前后相同。比较时忽略十六进制字母大小写。下列命令只读取指定文件，请按实际路径调整。

Windows PowerShell

```powershell
Get-FileHash -Algorithm SHA256 -LiteralPath 'E:\BridgeCheck\合同 样本.docx'
Get-Item -LiteralPath 'E:\BridgeCheck\合同 样本.docx' -Stream *
Get-Acl -LiteralPath 'E:\BridgeCheck\合同 样本.docx' | Select-Object -ExpandProperty Sddl
```

macOS 终端

```sh
/usr/bin/shasum -a 256 '/Volumes/Data/BridgeCheck/合同 样本.docx'
```

单独检查文件系统结构时，在 Windows 关闭相关应用、确认卷空闲并核实盘符后，可用管理员终端运行 `chkdsk E:`，不加修复选项。保留结果。它检查卷结构，不能替代打开文档。若卷仍被占用，任何异常应在静止状态复核。

## 失败与中断

- [ ] 在专用虚拟盘另测写入过程中空间不足、临时文件替换失败和进程意外结束。只在可丢弃的副本上制造故障，不通过拔出真实 SSD 来模拟。核对报错是否明确，旧版本能否保留或通过独立备份恢复。
- [ ] 若出现字节不一致、旧版重现、只写入副本、静默丢失修改、文件系统错误或需修复提示，停止继续保存，保留出错文件、临时文件、独立副本和本机事务日志。不得在原件上尝试修复。
- [ ] 每种应用与文件类型独立记录结果。任何一项未执行都标为“待验证”。一次通过仅覆盖测试用的系统、应用版本、盘桥构建与文件属性。

## 判定依据

微软说明了 [NTFS 主文件表](https://learn.microsoft.com/en-us/windows/win32/devnotes/master-file-table)、[文件数据流](https://learn.microsoft.com/en-us/windows/win32/fileio/file-streams) 和 [长短文件名](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file)。[Get-FileHash](https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.utility/get-filehash) 与 [chkdsk](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/chkdsk) 分别提供内容校验和卷结构检查。WPS 官方说明了[本地和云端保存位置的区别](https://www.wps.cn/learning/room/d/329431)。实际保存方式以对应版本的实测为准。
