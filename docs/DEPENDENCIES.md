# 源码、许可和依赖范围

[English](#scope-in-english) · [MIT 许可](../LICENSE) · [Windows 交接](../windows/README.md) · [Mac 构建](BUILD.md)

当前分支采用一条规则。Disk Bridge 自行实现产品功能，仓库内的项目源码按 MIT 分发。构建只使用系统接口、语言标准库和开发工具。项目不引入第三方文件系统实现或桌面运行时。

## 交付的代码

| 部分 | 实现 | 运行环境 |
| --- | --- | --- |
| Mac NTFS 读写 | [C++ 引擎](../native)、[菜单与卷服务](../macos/Direct)、[设置](../macos/Setup) | Swift、C++ 标准库、AppKit、Disk Arbitration、IOKit、XPC、系统本机挂载等 macOS 接口 |
| Windows APFS 只读 | [磁盘格式解析](../apfs)、[浏览与导出](../windows) | C++20 标准库、Win32、系统文件对话框和通用控件 |
| Mac 安装镜像 | [Finder 布局和背景引用](../tools/finder_layout.py)、[打包](../tools/drag.py) | Python 标准库、Xcode 命令行工具与 macOS 镜像工具。Python 不装入用户应用 |
| 测试与资源 | [测试样本](../lab/native/generate_media.py)、[媒体编码](../lab/native/Media.swift)、[图标原稿](../assets/icon.svg) | 系统媒体编码器和标准库。Windows 图标由[项目脚本](../tools/windows_icon.py)封装原稿生成的 PNG |

Windows 不需要 WinFsp、winapfs、Dokan 或另装内核驱动。目前提供文件浏览和导出，不分配盘符，不对 APFS 写入。Mac 的正式构建不包含盘屿或 NTFS-3G 源码。实验性 FSKit 目标与当前菜单栏版独立。

## 历史版本保留了什么

[迁移前的完整快照](https://github.com/CroissanTTs/DiskBridge/tree/3f94cafed7e82b9e5c3d5a98ce9e8bfa2f388bd9)保留了第 64 版的原始工作、[旧版依赖锁文件](https://github.com/CroissanTTs/DiskBridge/blob/3f94cafed7e82b9e5c3d5a98ce9e8bfa2f388bd9/package-lock.json)和当时的许可说明。现有发布包未更换。

| 先前使用的组件 | 用途 | 本分支的处理 |
| --- | --- | --- |
| Electron、React、Lucide、Node 工具链 | 旧桌面文件工具 | 原生 Mac 和 Windows 界面独立构建。旧工具留在历史版本 |
| restic | 旧文件工具的独立版本备份 | 旧版仍可按[当时的说明](https://github.com/CroissanTTs/DiskBridge/blob/3f94cafed7e82b9e5c3d5a98ce9e8bfa2f388bd9/docs/BUILD.md)使用。本分支没有替代 restic 的历史备份库读写能力。导出不等同于版本备份或加密 |
| winapfs 和 WinFsp | 旧 Windows 路线可选的外部程序与挂载层 | 不调用、不链接、不分发。新读取器依据 [Apple File System Reference](https://developer.apple.com/support/downloads/Apple-File-System-Reference.pdf) 独立实现 |
| ds-store、mac-alias | 旧 DMG 构建时的窗口布局 | 由窄范围的自研布局读写器替代，只支持项目使用的单窗口格式 |
| Pillow、python-docx、python-pptx、openpyxl、FFmpeg | 旧的测试数据生成 | 新的 52 文件集使用 macOS 系统编码器及标准库，部分媒体与办公文档格式有调整。历史结果仍对应原样本 |

## 规则如何复核

在 Git 工作区的根目录运行以下命令。脚本离线检查 Git 跟踪的文件、已审阅的导入、许可标头、第三方依赖清单和可执行产物。新文件需先加入 Git 索引。检查无法证明代码的全部著作权归属，也无法代替人工审查来源、动态加载或发布物。

```sh
python3 -B -S tools/check_native_sources.py
```

- 原生应用、APFS 测试和 DMG 构建不下载包。Windows 使用 Visual Studio 及 Windows SDK，macOS 使用 Xcode 命令行工具。CMake 和 Python 用于构建或测试。
- 可选的 NTFS 交叉验证用独立命令行工具生成和复核测试镜像。它们不作为产品依赖分发。可选元数据实验链接 macOS SDK 提供的系统 libz。交接前的 Windows 交叉编译使用单独的 LLVM-MinGW 工具链，仅用于检查，未提交编译器、运行库或生成的程序。
- MIT 覆盖本项目有权许可的代码，分发时应保留[版权及许可声明](../LICENSE)。Apple、Microsoft 的系统组件、工具链和独立测试软件适用各自条款。历史第三方许可仍有效。参考 [OSI 的 MIT 许可原文](https://opensource.org/license/mit)。

## Scope in English

The active native source tree uses the [MIT license](../LICENSE). Disk Bridge implements its Mac NTFS engine, Windows APFS reader, UI and installer layout in this repository. Builds use operating system SDKs, language standard libraries and development tools. The Windows preview reads and exports regular file contents. It provides no drive letter, write support or replacement for the old backup application.

The [pre-migration snapshot](https://github.com/CroissanTTs/DiskBridge/tree/3f94cafed7e82b9e5c3d5a98ce9e8bfa2f388bd9) retains the old Electron/React tools, dependency records and third-party notices. Platform components, compilers, independent interoperability tools and earlier distributions retain their own terms. Run `python3 -B -S tools/check_native_sources.py` to review tracked source inputs. This static check does not certify ownership or binary licensing.
