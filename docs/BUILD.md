# 构建与验证

[Build the menu bar app in English](guide.en.md#build-from-source) · [直接构建当前菜单栏版](#disk-bridge-菜单栏版)

建议使用 Apple 芯片 Mac 的内置盘，在新检出的目录里运行。0.3.0 使用 macOS 26.5.1、Xcode 26.6、CMake 4.4、Node.js 26.5、npm 11 和 Python 3 验证。原生目标为 arm64，最低系统版本为 macOS 26.4。请使用普通用户，不需要外接盘。

## 文件工具

```sh
npm ci --ignore-scripts
npm run fetch
npm run types
npm run check:format
npm run package
npm run inspect
```

`fetch` 按 [运行时清单](../scripts/runtime.mjs) 下载适用于 Mac 和 Windows 的 Electron 与 restic 并检查 SHA-256。打包使用锁定的依赖。首次下载需要网络。请使用未修改的官方压缩包。

`npm run package` 生成 `.work/public`，其中有两个可分发的文件工具 ZIP 和 `SHA256SUMS.txt`。命令不会调用开发证书。若输出目录已存在，请另存旧结果或换新目录构建。不要把本机开发目录 `dist` 用作公开发布源。

Mac 包通过 `启动盘桥.command` 将应用存档交给原版 Electron 运行。启动入口先检查存档、运行时主程序与 restic 的完整性。不要把工具包内隐藏的 `.runtime` 目录移走。Windows 包包含 x64 主程序和资源文件。以下命令可分别在下载目录中检查文件摘要，输出应与发布页的清单逐字相同。

```sh
shasum -a 256 DiskBridge-0.3.0-mac-arm64-files.zip
```

```powershell
Get-FileHash .\DiskBridge-0.3.0-win-x64.zip -Algorithm SHA256
```

## 本机测试

```sh
npm run test:images
npm run test:links
npm run smoke:menu
npm run smoke
python3 -B lab/links/overwrite_summary.py
```

- `test:images` 在系统临时目录创建并挂载自己的 APFS 镜像，测试结束后卸载。只运行 `npm test` 会跳过两项需要挂载的检查。
- `test:links` 测试测量工具和保护条件。`overwrite_summary.py` 从公开计时记录复算，不探测真实设备。
- `smoke:menu` 和 `smoke` 需要 Mac 图形会话和构建好的 `build/app`。它们用隔离配置打开窗口，检查菜单、复制、核对、恢复和模拟设备。
- 若已安装 PowerShell 7，可用 `node scripts/windows-contract.ts` 核对 Windows 设备查询与模拟结果。可选参数为 `pwsh` 的绝对路径。

## 原生 NTFS 引擎

```sh
python3 -B tools/macos.py test
python3 -B tools/macos.py full
```

`test` 编译 [C++20 核心](../native)、[Swift FSKit 扩展](../macos/Extension)、菜单栏程序和控制工具，并运行核心单元测试。`full` 增加原生菜单、Swift 回调、故障恢复和独立 NTFS 读回验证。它需要在 `PATH` 或 `.runtime/driver` 中提供 `mkntfs`、`ntfsls`、`ntfscp`、`ntfscat` 与 `ntfsfix`。还可以提供 `ntfsinfo` 检查隐藏属性。测试只在新建的本地镜像里写入。

自行生成多格式样本需要 FFmpeg 和 [Python 测试依赖](../lab/native/requirements-fixtures.txt)。在单独的虚拟环境安装依赖后运行 `python3 -B lab/native/generate_media.py`。真实磁盘与原始 Windows 交接文件不在仓库中。

## Disk Bridge 菜单栏版

0.4.0 的菜单栏程序使用原生 AppKit、Swift 6 和 C++20。版本号和构建号见 `tools/direct.py`。`package.json` 仍描述独立的 0.3.0 文件工具。当前构建目标为 macOS 26.4 及以上，按构建机器的架构生成。需要 Xcode 命令行工具、CMake、Python 3 和已登录的图形会话。普通构建和界面测试都不需要个人 Apple 开发证书。

在仓库根目录执行以下命令，仅构建、解包核对并测试，不安装服务、不挂载外接盘，也不保存分发包。

```sh
python3 -B tools/test_direct_setup.py
python3 -B tools/direct.py --verify-only
```

第一条先运行 `tools/direct_name_test.py` 检查升级范围、语言资源和安装包元数据，再测试授权状态、浅色与深色界面、按钮、后台事件处理和设备状态。登录项使用模拟实现和独立偏好设置。模拟卷进程只收发测试事件，检查隐藏图标或关闭自启是否会中止读写，以及写入失败时能否看到警告。第二条构建并解包检查菜单程序、卷处理程序、磁盘服务、安装说明和卸载脚本。安装包内只允许这三个可执行文件，不含 `DiskBridgeCheck`、格式化工具或测试盘标识。

`pkgbuild` 默认会将构建者的本机账号写入组件归档目录。第 51 版在 `productbuild` 之前对本次生成的临时组件使用系统 `xar --distribution`，并检查安装、更新和卸载包的归档目录。发现本地账号或额外属性时停止构建。已发布的安装包不会被改写。

如需本机构建，在隔离的测试环境使用 `python3 -B tools/direct.py`。安装包、对应的卸载包和 SHA-256 清单输出到 `dist/`。更新包需通过 `--upgrade-from` 指定上次使用的安装包，更新器会先匹配已安装的文件及版本。保留对应版本的卸载包。安装前先正常退出旧版，避免替换正在写盘的程序。

第 63 版预览提供 [DMG 拖拽安装与按需配置的构建及验证方法](DMG-SETUP.md)。请使用 `--dmg` 生成单应用版本 `-ThreeStep.dmg`。先拖拽安装，再从「应用程序」打开 Disk Bridge。首次打开时，无盘则进入菜单栏，检测到符合条件的外接 NTFS 数据盘后再引导配置。可通过 `--upgrade-from` 指定一份匹配的旧版 DMG 或 PKG。此预览的直接升级来源为匹配的第 60 版。须同时更新磁盘服务，重新挂载后新版保存保护才会生效。设置底部提供完整卸载，主应用已移走时可从 DMG 打开程序清理残留。测试范围见[第 63 版保存验证](bench/direct-63-save.md)、[第 60 版卸载验证](bench/direct-60-uninstall.md)、[第 59 版安装验证](bench/direct-59-single-app.md)和[第 58 版改名验证](bench/direct-58-rename.md)。普通 PKG 构建入口保留旧的双应用布局。

从第 50 版起，Disk Bridge 改用 [SMAppService.mainApp](https://developer.apple.com/documentation/servicemanagement/smappservice/mainapp) 管理当前用户的登录项。首次运行默认申请登录时启动，之后以系统设置为准。安装包仍包含按需启动的磁盘服务。由旧版升级时，只有安装记录、所有者和文件摘要均匹配才会移除旧的菜单栏启动文件。隐藏图标不影响磁盘权限或正在运行的卷进程。操作入口见[安装指南](NTFS-DIRECT.md#界面语言与后台运行)。

第 51 版开始支持简体中文、繁體中文和 English。默认语言匹配和共用提示见 [Language.swift](../macos/Menu/Language.swift)，菜单、设置和授权提示见 [Strings.swift](../macos/Direct/Strings.swift)。每条提示应提供三种语言，卷名与路径按原文显示。切换语言只刷新界面，不应启动权限检查、重启卷进程或清除写入警告。

[Resources](../macos/Direct/Resources) 下的三个 `.lproj` 目录分别提供安装和卸载页面、卸载标题以及 macOS 权限说明。构建时将权限说明写入应用和磁盘服务，使用英文作为开发语言。不要在 `CFBundleLocalizations` 中重复列出目录已声明的语言。`test_direct_setup.py` 用独立进程验证语言顺序、简繁地区匹配和英文回退，离屏渲染三种语言的浅色与深色界面。`--verify-only` 同时核对安装和卸载资源，不会打开安装器。实际安装、系统权限弹窗和登录后启动仍需单独验证。

应用使用 ad hoc 签名。安装器没有 Developer ID 签名或 Apple 公证。构建验证不会更改系统安全设置或应用权限。首次启用需在本机确认磁盘访问，见[安装与授权](NTFS-DIRECT.md#安装与授权)。首次公开安装包为 `DiskBridge-0.4.0-49-mac-arm64.pkg`。旧受限测试包的设置不能启用整卷访问。普通更新器拒绝改变授权范围。维护者的本机迁移包只接受已知的第 48 版，结果保留在忽略目录中，严禁分发。

自动测试见[镜像实验](../lab/ntfs_local/README.md#构建与自动测试)。`python3 -B tools/check_direct_results.py` 可在没有 SSD 的情况下复算公开测速表，使用 Python 标准库。分发前核对安装包、移除包和测试数据的 SHA-256，并逐项检查发布清单。不得上传整个 `dist`、私有包、恢复日志或设备绑定信息。

## 本机开发扩展

未配置盘桥的 FSKit 扩展时，Mac 文件工具不会改变 NTFS 卷的读写状态。只核对核心或运行公开文件工具无需 Apple 开发证书。

希望自行运行旧版 FSKit 扩展的开发者，请使用自己的 Apple 开发团队和可用的本机开发证书。该流程需要开发者自行配置标识和权限，不能使用其他设备的开发描述文件。

1. 确定可由自己团队使用的宿主标识。默认值 `app.diskbridge.desktop` 用于维护者的开发配置。若需更换，在自己的分支上同步调整 `macos/Common/Access.swift`、`macos/Menu/Companion.swift`、`tools/macos.py`、`scripts/package.mjs`、`scripts/inspect.mjs` 和 `src/core/native.ts` 中对应的 macOS 标识，保持扩展后缀 `.filesystem`、辅助工具后缀 `.control` 和 `.tools` 一致。
2. 为扩展标识配置 [FSKit Module](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.developer.fskit.fsmodule)，确保共享应用组、团队和开发设备一致。使用 Xcode 配置本机开发描述文件。将 `DISKBRIDGE_PROFILE` 指向该文件的绝对路径。不要提交证书、私钥或描述文件。
3. 只需 Finder 读写时，执行 `python3 -B tools/macos.py lite`，生成 `.work/lite/` 下仅供本机使用的开发 ZIP。完整解压后，将 `DiskBridge.app` 放在稳定位置。这个流程不需要 Node.js、Electron 或 restic。使用 `python3 -B tools/macos.py lite-check` 可在没有开发凭据时临时构建并验证文件清单和解压结果，检查完即清除临时包。
4. 若还需要备份、核对和恢复，确认 `dist` 内没有正在使用的程序或尚未保存的文件，再执行 `npm run package:dev` 生成配套应用。`npm run inspect:dev` 可检查本机产物。以上使用个人开发凭据生成的应用和归档均不可上传。
5. 只保留一份已登记的 `DiskBridge.app`，打开后按[本机开发指引](开始使用.txt)启用扩展。第 38 版起，通过检查的外接 NTFS 数据卷首次接入即可写。先用可丢弃的测试镜像或有独立备份的测试盘验证。保持其他 NTFS 驱动关闭。菜单栏的“打开菜单”会显示原生状态，若旁边放有同一构建、签名匹配的 `DiskBridgeTools.app`，则会打开文件工具。

### 首次接入与只读保护验证

`npm run test:lite` 在不使用开发证书的情况下检查轻量版的内容清单、编译和解压。系统级测试则需要已经启用第 38 版本机扩展。以下脚本使用当前仓库的 `dist/DiskBridge.app`。如果只构建了轻量版，请将它解压到这个位置后再启用扩展，避免注册副本。

给 `.runtime/driver/` 提供上文的 NTFS 命令行工具。先运行 `python3 -B lab/native/generate_media.py` 生成样本，备份测试还需完成文件工具构建和依赖准备。使用普通用户，建议先断开物理测试盘。脚本只接受本轮创建的私有镜像，检查设备归属、文件系统提供者与挂载身份后才操作。

```sh
python3 -B lab/native/attached.py
python3 -B lab/native/partitioned.py
python3 -B lab/native/faults.py
python3 -B lab/native/finder.py --native
python3 -B lab/native/stream_io.py
python3 -B lab/native/system_recovery.py
python3 -B lab/native/large.py
```

`partitioned.py` 验证 GPT 和 MBR 两种双分区镜像，单独设为只读后比较整个分区的 SHA-256。`faults.py` 仅对未挂载的私有镜像制造异常。`finder.py --native` 使用系统文件接口验证卷可见性和原子保存。需要直接控制 Finder 时可单独执行 `python3 -B lab/native/finder.py --finder`，由 macOS 管理自动化权限。`large.py` 至少需要 16 GiB 可用空间。

## 依赖与发布范围

- [MIT](../LICENSE) 适用于盘桥原创代码。Mac NTFS 引擎使用 C++20、Swift、Apple 系统框架与系统加密接口。旧实验工程中的盘屿驱动及 NTFS-3G 源码均未放入本仓库。代码中的其他驱动名称用于识别卷提供者、提示冲突和对照测试。
- NTFS-3G 的独立命令行工具仅用于本地镜像构造和交叉验证，未链接至扩展，也不随发布包交付。
- 文件工具使用 Electron、React、Lucide 等组件。依赖版本记录在 [package-lock.json](../package-lock.json)。发布包内附第三方声明、Electron 和 Chromium 的许可文件。
- 版本备份通过单独调用 restic 0.20.0 完成。[restic 许可](../assets/restic-LICENSE.txt)随包提供。
- Windows 的第三方 APFS 驱动及其安装程序不在发布包中。连接可能含有重要资料的盘之前，先核查驱动状态和访问权限。
