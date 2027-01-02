# Disk Bridge for Windows · APFS 只读预览

[English](#windows-quick-start) · [测试记录](../docs/bench/apfs-read.md) · [源码与依赖](../docs/DEPENDENCIES.md) · [MIT](../LICENSE)

**当前可在应用内浏览普通、未加密的 APFS 数据卷，导出文件或目录到新文件夹。** 已在 Mac 上使用原生 APFS 镜像验证共享核心。两个 Windows 目标通过交叉编译，还没有经过 Windows 真机验收。此分支只提供源码。

- `DiskBridge.exe` 是 Win32 浏览器。`db-apfs.exe` 是可单独使用的命令行工具。`apfs_test.exe` 只用于开发测试。三者不需要常驻后台或一起运行。
- 不安装额外驱动或服务，不挂载盘符。没有写回、修改卷标、文件修复和解密功能。系统卷、备份卷和不支持的布局会被拒绝。
- 只复制普通文件的数据和目录结构。时间、ACL、标签、扩展属性等 Mac 元数据不随导出迁移。硬链接、克隆和稀疏文件会展开为普通副本。资源分叉、压缩文件、特殊文件和不安全的名称可能阻止整批导出。遇到这种情况，单独导出其他可读项目。
- Mac 的 NTFS 产品代码仍在 [native](../native) 和 [macos](../macos)。两个方向分别测试，不共用写入引擎。

## Windows Agent 从这里接手

使用 Windows 10 22H2 或 Windows 11 开发机。建议先用 Windows 11 x64，使用带 C++ 桌面开发、Windows SDK 和 CMake 的 Visual Studio 2022 或更新版本。在开发者 PowerShell 中执行。已有仓库时，在新的目录检出这个分支即可。

```powershell
git clone --branch handoff/windows-apfs --single-branch https://github.com/CroissanTTs/DiskBridge.git DiskBridge-APFS
cd DiskBridge-APFS
cmake -S windows -B build/windows -A x64
cmake --build build/windows --config Release --parallel
ctest --test-dir build/windows -C Release --output-on-failure
.\build\windows\Release\DiskBridge.exe
```

ARM64 原生开发机把 `-A x64` 换成 `-A ARM64`，使用不同的生成目录。Windows 构建无需 Python、第三方包管理器或 Mac 硬盘。默认的两个 CTest 测试使用进程内模拟数据和临时目录。不要以管理员身份运行构建或镜像测试。

### 第一次验收

1. 记录 Git 提交、Windows 版本、CPU 架构、MSVC、SDK 和 CMake 版本。先跑上述测试。
2. 如果已拿到本地合成测试包，把它解压到一个短路径，例如 `C:\DBTest`。镜像和清单不随仓库分发。如果没有镜像，先跑自带测试，再按下方步骤用 Mac 生成。
3. 在浏览器点「打开镜像」，选择 `standard\native.img`。进入 `Bridge`，打开 `项目 notes 📷`，选中 `File.txt` 后点「导出所选项」。选择已有的上级文件夹。应用会建立带有时间的独立目录。文件应包含 `new content after rename · 你好`。这一步验证替换保存后的内容。
4. 返回根目录，导出 `Bridge`。在第二份镜像检查大小写冲突。`Unsupported` 目录刻意包含设备保留名、符号链接、反斜杠和冒号。验收拒绝或停用操作，不能静默重命名或覆盖已有文件。
5. 测试取消、窗口关闭、拒绝访问、空间不足和断开来源的提示。复制先写到同级 `.DiskBridge-*.partial` 目录，刷盘后重新读取两端逐字节比较，成功后用禁止替换的重命名提交。失败可能留下未发布的临时副本。确认内容后再自行清理。不要把该目录视为成功结果。
6. 验收中英及简繁系统界面、键盘导航、缩放、多卷切换和关闭来源。系统和底层报错可能仍显示英文。记录失败时的操作和错误，避免上传个人路径、卷标、序列号或文件内容。

可选的批量核对只需 Python 3 标准库。脚本以只读方式访问合成镜像，导出到临时目录并核对 SHA-256。`wide` 镜像里的 `Wide.bin` 逻辑长度为 64 GiB。以下命令仅读取其边界，不会导出整个大文件。

```powershell
$bin = ".\build\windows\Release"
python -B -S windows/tests/verify_native.py "$bin\db-apfs.exe" C:\DBTest\standard
python -B -S windows/tests/verify_native.py "$bin\db-apfs.exe" C:\DBTest\sensitive
python -B -S windows/tests/verify_native.py "$bin\db-apfs.exe" C:\DBTest\wide
& "$bin\apfs_test.exe" --wide C:\DBTest\wide\native.img
```

### 通过镜像测试后再试外接盘

使用有独立副本的普通未加密 APFS 测试盘。Windows 如要求初始化或格式化，请取消。不要用唯一备份盘。不要并行使用可能写入源卷的程序。

- 选择「USB 硬盘」，按磁盘编号核对来源。程序会检查系统卷、总线、设备编号、扇区和容量。仅对符合要求的 USB 设备请求 `GENERIC_READ`。不绕过访问控制，不修改系统设置。Windows 对物理盘可能要求管理员权限，程序不会自行提权。若被拒绝，继续使用镜像。
- 当前仅支持以 USB 存储设备呈现且有完整 GPT 的物理盘。通过雷电直通、被系统识别为 NVMe 的设备会被拒绝。镜像可用裸 APFS 容器或 GPT 整盘镜像。压缩 DMG、加密镜像和 Fusion 不支持。
- 导出到另一块物理磁盘。关闭来源，正常安全移除，再接回 Mac 核对原文件摘要和卷状态。校验通过仅说明读取的字节和副本一致，无法凭空恢复事先损坏的数据。
- 请在下一次提交补上 Windows 实测记录，区分文件枚举、受验证导出、物理盘性能。禁止把 Mac 上的 NTFS 速度或稀疏寻址测试当成 Windows APFS 传输速度。

## Windows quick start

Build the `handoff/windows-apfs` branch using the PowerShell commands above. The Win32 app, the JSON CLI and the test executable are independent. Start with an image as a standard user. Physical USB reads may require elevated permissions. Decline Windows prompts to initialize or format an APFS disk. Only use a disposable drive with a verified backup. Do not run a separate writer at the same time.

```powershell
$cli = ".\build\windows\Release\db-apfs.exe"
& $cli volumes C:\DBTest\standard\native.img
& $cli list C:\DBTest\standard\native.img /Bridge
& $cli export C:\DBTest\standard\native.img /Bridge C:\DBTest\NewCopy --volume 0
& $cli usb
```

Use the exact APFS path and a new output directory under an existing local folder. When there are multiple volumes, use the zero-based index from `volumes`. A physical USB disk is addressed as `usb:N` using the disk number from `usb`. The CLI rechecks device type on open. A directory export copies its contents. A single file export places the file in the new directory. File data is read twice for verification. A failed operation exits with code 1. Existing destinations are never replaced.

The preview reads the live unencrypted file tree. It does not expose a drive letter, edit files, unlock encrypted volumes, restore snapshots, preserve Mac-specific metadata or act as a backup tool. A folder export stops if it cannot safely represent an entry. The UI and USB device path await testing on Windows.

## Mac 生成测试数据

以下命令仅在新的本地目录创建合成镜像，不接受外接设备节点。准备约 2 GiB 的本地空间。生成多格式样本只需执行一次。已存在 `.runtime/fixtures` 时跳过第一条。

```sh
python3 -B -S lab/native/generate_media.py
mkdir -p .work/apfs
python3 -B -S windows/tests/make_native_fixture.py .work/apfs/standard --media
python3 -B -S windows/tests/make_native_fixture.py .work/apfs/sensitive --case-sensitive
python3 -B -S windows/tests/make_native_fixture.py .work/apfs/wide --media --stress
cmake -S windows -B build/apfs -DCMAKE_BUILD_TYPE=Release
cmake --build build/apfs --parallel
ctest --test-dir build/apfs --output-on-failure
python3 -B -S windows/tests/verify_native.py build/apfs/db-apfs .work/apfs/standard
python3 -B -S windows/tests/verify_native.py build/apfs/db-apfs .work/apfs/sensitive
python3 -B -S windows/tests/verify_native.py build/apfs/db-apfs .work/apfs/wide
build/apfs/apfs_test --wide .work/apfs/wide/native.img
```

保留每组 `native.img` 和 `expected.json` 的配对。重新创建镜像会改变卷标识和摘要。仅私下传递自己生成的测试数据，勿将任何实盘镜像或个人文件提交到仓库。

## 继续开发的边界

[格式解析](../apfs)只依赖只读输入接口。磁盘和镜像句柄归[平台层](input.cpp)管理。[导出](export.cpp)只接受新建的本地目标。当前会在内存中建立有上限的目录索引。超出限制、检查点不一致、未知结构或校验失败时保守停止。大小写匹配按实际名称精确查找。

优先完成 Windows 原生测试，再考虑大型目录的按需索引和只读资源管理器入口。完整可写挂载要另行设计事务、空间分配、异常断电恢复和跨系统回读。任何写入试验都应先在一次性镜像进行，重接后使用 Mac 的原生 APFS 栈和文件摘要独立核验。
