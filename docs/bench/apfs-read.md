# Windows APFS 只读预览验证记录

2027-01-02 · [Windows 构建和复测](../../windows/README.md) · [依赖范围](../DEPENDENCIES.md) · [Mac 第 64 版改动](direct-64-finder.md)

## 本轮能证明什么

共享 C++20 核心在 Apple 芯片 Mac 上能读取 macOS 原生生成的 APFS 镜像，并把下表范围内的文件导出为逐字节一致的普通副本。Windows x64 和 ARM64 均完成了交叉编译。**Windows 本机、物理 USB 访问和实际界面操作仍待验收。** 此处没有 Windows 速度数据、Windows 写入结果或长期可靠性结论。

| 镜像 | 内容 | 成功核对的文件 | 子目录 | 结果 |
| --- | --- | ---: | ---: | --- |
| standard | 普通 APFS，含 52 个多格式样本和 750 项目录 | 809 | 15 | 通过 |
| sensitive | 区分大小写，另有两个仅大小写不同的名字 | 757 | 3 | 通过，冲突目录被拒绝 |
| wide | 8,192 项目录、多格式样本、额外的稀疏大文件 | 8,251 | 15 | 通过，大文件单独抽样 |

三份镜像各为 512 MiB。由 [Mac 生成器](../../windows/tests/make_native_fixture.py) 调用系统格式化工具创建，不读取用户硬盘。每组在原生卷上记录相对路径、文件长度、SHA-256 和空目录。正常卸载后核对整个镜像摘要。使用[命令行](../../windows/cli.cpp)导出 `/Bridge`，再由[独立脚本](../../windows/tests/verify_native.py)对照清单和源镜像摘要。

- 三组共 9,817 次文件校验，包含相同内容的重复测试。文件名、大小、SHA-256 和目录清单相符，导出前后原始镜像 SHA-256 一致。
- 包含中文、组合字符、空格、表情、零字节文件、替换保存、分段覆写、硬链接、稀疏文件及空目录。硬链接只验证每个文件名对应的内容。Mac 元数据不在导出范围内。
- 第三组另有一个逻辑大小为 68,719,476,736 字节的稀疏文件，独立检查开头、4 GiB 边界和最后 8 KiB，未全量导出。不能由此推算持续传输速度。
- 负面样本包括不安全的文件名、符号链接、重复目标、损坏的 GPT、截断镜像和损坏的 APFS 元数据。内存测试另覆盖 512 和 4096 字节扇区、双分区、重叠分区、检查点异常、加密标志、越界区段、取消和写入中断。损坏时拒绝读取或导出，不自动修复。
- 第一、二组另用 AddressSanitizer 和 UndefinedBehaviorSanitizer 运行，未见相应诊断。合并的 CTest 测试共 37 项通过，其中包含 NTFS 独立验证和 APFS 测试。系统测试、合成镜像和真实外接介质应分别记录。

## Windows 构建检查

在 macOS 26.5.1 上使用独立的 LLVM-MinGW 工具链交叉编译 x64 和 ARM64 的图形程序、命令行及测试程序。查看 PE 导入表，观察到 Windows 系统 DLL 和 C 运行时接口。该工具链及生成程序均未提交。Windows 开发机仍需使用 Visual Studio、MSVC 和 Windows SDK 重新构建，执行[验收步骤](../../windows/README.md)。

## Mac 封装检查

`python3 -B -S` 禁止自动加载第三方 site 包。移除原布局依赖后，重新构建第 64 版 DMG。新旧布局的七条记录相符，macOS 能将背景图别名解析到挂载镜像内的目标。使用与 GitHub 发布记录 SHA-256 匹配的[第 63 版原始 DMG](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-63)做模拟升级，校验摘要匹配。安装逻辑和 156 种界面状态的模拟通过。对本机当前安装执行的只读预检返回 `conflict`，没有安装、更新或接管磁盘。本轮只提交源码。

## English summary

The shared parser and copy path passed 9,817 file comparisons across three synthetic macOS APFS images, with repeated samples. Source image hashes remained unchanged. A separate 64 GiB sparse file was sampled at boundaries only. Both Windows architectures cross-compiled. Physical USB access, Windows Explorer behavior, MSVC runtime tests and throughput remain unverified. No APFS writes are implemented.
