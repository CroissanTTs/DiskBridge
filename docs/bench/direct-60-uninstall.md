# Disk Bridge 0.4.0（60）卸载与安装包验证

2026-12-23，Apple 芯片 Mac，macOS 26.5.1。此 DMG 为公开预览版。支持全新安装或从原版第 56 版 DMG 的匹配服务升级。[安装、升级、卸载与残留清理图解](../DMG-SETUP.md)提供简体中文、繁體中文和 English 三种说明。

## 分发内容

| 项目 | 逻辑字节数 | 核对结果 |
| --- | ---: | --- |
| 下载的 DMG | 2,740,982 | 一个 Finder 窗口，三步引导，只有一个 `Disk Bridge.app`。 |
| 拖入「应用程序」的 App | 3,475,989 | 包含菜单、卷程序、资源和仅用于配置或移除服务的内置包。 |
| 菜单主程序 | 1,471,616 | 随用户登录或手动打开，以当前用户身份运行。 |
| 内置卷程序 | 460,480 | `Contents/Helpers/DiskBridgeVolume`，按卷启动。 |
| 配置后的系统载荷 | 84,325 | 包括 83,664 字节的 `DiskBridge Access` 和 661 字节的启动配置。另有配对记录和系统收据。 |

菜单、卷程序和系统服务都是 arm64 可执行文件，均采用 ad hoc 签名。没有使用个人证书或提交 Apple 公证。系统服务单独存放在受保护的目录，不安装第二个 App。系统隐私设置中仍可能显示 DiskBridge Access。包体大小不代表运行内存或读写速度。

```text
e3e1c07a965474758c7fa3de209ed71aaadda645874ea83c98d7a4174fbb41d1  DiskBridge-0.4.0-60-mac-arm64-ThreeStep.dmg
```

## 测试与边界

| 项目 | 通过的检查 |
| --- | --- |
| 构建与分发 | 从独立的 Git 源码快照构建。核验镜像、程序签名、架构、布局、拖拽副本、固定摘要、内置包脚本及文件清单。安装和更新使用相同服务载荷，卸载和清理包没有文件载荷。 |
| 设置与卸载 | 用临时账户偏好和模拟登录项驱动真实 AppKit 控件。覆盖取消后返回设置、确认前新增占用、管理员取消、再次确认、卸载期间拒绝退出、注销失败及服务残留提示。 |
| 应用移到废纸篓 | 在独立的 256 MiB APFS 稀疏镜像上运行临时测试 App，调用与正式版相同的系统接口将自身移到废纸篓，复核原路径消失。首次测试因系统将临时目录表示为 `/tmp` 而在路径检查处退出，统一测试路径表示后通过。未移动真实安装。 |
| DMG 补救 | 覆盖主应用缺失且有当前服务、只剩已知服务、未配置服务和未知冲突四种情况。补救流程不安装替代服务，不授予写入权限。 |
| 历史样本 | 对第 55 至 59 版各一份归档 DMG 提取服务文件。每组都先改动一项，确认拒绝清理，再恢复原文件确认可清理。完整的第 56 版服务另测了严格匹配升级及主程序缺失时的移除。历史文件摘要仅用于识别缺失收据、配对和启动配置的孤立服务，不代表可以直接升级这些版本。 |
| 用户数据 | 只处理专用缓存和当前账户的设置。以临时目录验证应用被替换、路径重定向、同名前缀、链接、占用以及未完成日志。模拟访达列表验证手动固定、已改名或其他用户添加的条目保留。 |
| 恢复记录 | 默认保留。勾选清理时，每个卷目录必须只有有效尺寸的密钥文件和可独占加锁的空租约文件。发现会话、轮换目录、其他文件、非正常权限或链接时保留整个目录。 |
| 界面与空闲 | 简体中文、繁體中文、English 及明暗外观共 156 个安装和卸载界面状态、54 个 DMG 设置界面状态。另有 15 项打包检查及菜单、登录、改名、权限和推出回归。匿名 XPC 连接测试中，连接期间服务保持运行，断开最后一个连接后正常退出。 |
| NTFS | 30/30 项 CTest 通过，包括整卷、卷标、持久化、覆盖写入及故障恢复。在专用 1.5 GiB APFS 稀疏镜像内使用测试文件，未接管物理设备。 |

测试对本机旧服务仅做只读检查。安装、更新和移除脚本对真实包内的文件与临时目录执行，系统服务管理和收据命令由测试程序模拟。没有在这台 Mac 上安装、移除或重新注册真实服务，也没有更改登录项或隐私权限。

**仍需实机验证**　从浏览器首次下载、Gatekeeper 提示、真实管理员授权、系统隐私和登录项记录、重启、升级或移除后的重装、接入真实 NTFS SSD，以及 Windows 往返。本版未重新测速。早期版本的实盘结果只作历史参考。

## Reproduction and limits

Follow the [build and verification instructions](../DMG-SETUP.md#构建与验证). The build 60 preview passed 30 NTFS regression tests, the menu and onboarding suites, simulated service transactions, and a real move to the Trash by a running disposable app on an isolated APFS image. The disk image contains one app, an embedded per-volume worker and a separately installed on-demand broker. Service registration and administrator approval were simulated. We did not replace the host service, change privacy settings or run a new physical SSD benchmark. Use an independently backed-up test drive.
