# 构建与验证

本开发分支只构建 Disk Bridge 原生程序。第三方桌面运行时、原有备份工具及其独立许可可在[第 64 版移交快照](https://github.com/CroissanTTs/DiskBridge/tree/3f94cafed7e82b9e5c3d5a98ce9e8bfa2f388bd9)中查阅。历史版本的复现步骤应以相应提交为准。

## Windows APFS 只读预览

参阅 [Windows 构建与验收](../windows/README.md) 和[本轮测试记录](bench/apfs-read.md)。

## macOS 菜单栏版

在普通用户账户下使用 Xcode 命令行工具、CMake 3.20+ 和 Python 3.9+。不需要 npm 或 pip。详细的 Finder 布局和升级校验见 [DMG 说明](DMG-SETUP.md)。

```sh
python3 -B -S tools/test_finder_layout.py
python3 -B -S tools/direct.py --dmg --verify-only
python3 -B -S tools/test_direct_setup.py
python3 -B -S tools/test_dmg_setup.py
```

去掉 `--verify-only` 可以保留本地镜像。构建或运行上述测试不会安装服务或取得磁盘写权限。使用 ad hoc 本机签名，未经 Apple 公证。

```sh
cmake -S . -B build/core -DCMAKE_BUILD_TYPE=Debug
cmake --build build/core --parallel
ctest --test-dir build/core --output-on-failure
python3 -B -S -m unittest discover -s lab/native
python3 -B -S -m unittest discover -s lab/links
python3 -B -S lab/native/generate_media.py
```

最后一条使用系统媒体编码器、文本转换工具和标准库生成 52 个合成文件，包含文档、照片、视频、无声样本、归档和边界大小文件。目标为忽略提交的 `.runtime/fixtures/`，已有样本时会停止。格式与早期的测试集不同。旧版可复查[原始生成器](https://github.com/CroissanTTs/DiskBridge/blob/3f94cafed7e82b9e5c3d5a98ce9e8bfa2f388bd9/lab/native/generate_media.py)。

## 可选的独立 NTFS 交叉验证

原生引擎和 DMG 均不需要 NTFS-3G。若要使用第二套实现生成和复核临时 NTFS 镜像，在单独目录准备 `mkntfs`、`ntfsls`、`ntfscp`、`ntfscat`、`ntfsfix`、`ntfsinfo`，将 `DBPROOF_TOOLS` 指向该目录。这些工具不放入仓库或发布包。以下操作只针对新建的测试镜像。

```sh
cmake -S . -B build/interop -DCMAKE_BUILD_TYPE=Debug -DDISKBRIDGE_NTFS_LOCAL_LAB=ON -DDISKBRIDGE_DIRECT_IO=ON
cmake --build build/interop --parallel
ctest --test-dir build/interop --output-on-failure
python3 -B -S tools/images.py --bin build/interop/native --tools "$DBPROOF_TOOLS" --matrix
```

其他 FSKit 实验的环境和签名要求见[历史构建文档](https://github.com/CroissanTTs/DiskBridge/blob/3f94cafed7e82b9e5c3d5a98ce9e8bfa2f388bd9/docs/BUILD.md)。不要把实验扩展与当前菜单栏版同时用于一个卷。
