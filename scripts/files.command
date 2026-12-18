#!/bin/zsh -f
# DiskBridge file tools. No drive mounts, installation, or remote downloads.
set -eu
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
unset NODE_OPTIONS NODE_PATH ELECTRON_RUN_AS_NODE ELECTRON_NO_ASAR ELECTRON_ENABLE_LOGGING
cd -P -- "${0:A:h}"
if [[ $# -gt 1 || ( $# -eq 1 && ${1-} != --diskbridge-check ) ]]; then
  print -u2 '不支持的命令参数。'
  exit 2
fi
if ! /usr/bin/shasum -a 256 -c SHA256SUMS.txt >/dev/null; then
  print -u2 '文件校验失败，请重新下载完整的盘桥文件工具。'
  exit 1
fi
exec "$PWD/.runtime/Electron.app/Contents/MacOS/Electron" "$PWD/.runtime/app.asar" "$@"
