#!/usr/bin/env python3
"""用 Python 3.9+ 核对普通文件的路径、字节数、SHA-256 和目录。仅 record 新建指定清单。"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import sys
import unicodedata

FORMAT = "sha256-tree-v1"
CHUNK = 2 * 1024 * 1024
RESERVED = re.compile(r"^(CON|PRN|AUX|NUL|COM[1-9¹²³]|LPT[1-9¹²³])$", re.I)


def safe_stat(path):
    info = path.lstat()
    if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & 0x400:
        raise ValueError(f"无法核对链接或 Windows 重解析点 {str(path)!r}")
    return info


def fingerprint(info):
    # Windows may infer execute permission from the filename in stat but not in fstat.
    return (info.st_dev, info.st_ino, stat.S_IFMT(info.st_mode), info.st_size,
            info.st_mtime_ns, info.st_ctime_ns)


def file_entry(path, initial):
    flags = os.O_RDONLY | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0)
    flags |= getattr(os, "O_NONBLOCK", 0)
    hasher = hashlib.sha256()
    size = 0
    with os.fdopen(os.open(path, flags), "rb") as stream:
        opened = os.fstat(stream.fileno())
        if fingerprint(initial) != fingerprint(opened):
            raise ValueError(f"打开时文件已变动 {str(path)!r}")
        for block in iter(lambda: stream.read(CHUNK), b""):
            size += len(block)
            hasher.update(block)
        final = os.fstat(stream.fileno())
    if size != initial.st_size or fingerprint(final) != fingerprint(initial):
        raise ValueError(f"文件读取不完整或读取中有变动 {str(path)!r}")
    return {"type": "file", "bytes": size, "sha256": hasher.hexdigest(),
            "mtime_ns": initial.st_mtime_ns}


def source_dir(value):
    path = Path(value).expanduser()
    if not stat.S_ISDIR(safe_stat(path).st_mode):
        raise ValueError(f"请选择文件夹 {str(path)!r}")
    return path.resolve(strict=True)


def scan(root):
    entries = {}
    initial = safe_stat(root)
    before = {root: fingerprint(initial)}
    pending = [root]
    while pending:
        parent = pending.pop()
        with os.scandir(parent) as listing:
            for item in listing:
                path = Path(item.path)
                info = safe_stat(path)
                rel = path.relative_to(root).as_posix()
                rel.encode("utf-8", "strict")
                if rel in entries:
                    raise ValueError(f"目录重复返回了同一路径 {rel!r}")
                if info.st_dev != initial.st_dev:
                    raise ValueError(f"发现嵌套卷 {rel!r}")
                before[path] = fingerprint(info)
                if stat.S_ISDIR(info.st_mode):
                    entries[rel] = {"type": "dir"}
                    pending.append(path)
                elif stat.S_ISREG(info.st_mode):
                    entries[rel] = file_entry(path, info)
                else:
                    raise ValueError(f"无法核对特殊文件 {rel!r}")
    # Recheck the names after hashing. A live filesystem is not a snapshot.
    for path, old in before.items():
        if old != fingerprint(safe_stat(path)):
            raise ValueError(f"扫描期间有变动，请关闭编辑程序后重试 {str(path)!r}")
    return entries


def portability(entries):
    seen = {}
    for name in sorted(entries):
        key = unicodedata.normalize("NFC", name).casefold()
        if key in seen:
            yield f"大小写或 Unicode 可能冲突 {seen[key]!r} 和 {name!r}"
        seen[key] = name
        leaf = name.rsplit("/", 1)[-1]
        if (leaf.endswith((" ", ".")) or RESERVED.fullmatch(leaf.split(".")[0].rstrip(" "))
                or any(ord(c) < 32 or c in '<>:"\\|?*' for c in leaf)):
            yield f"Windows 可能无法使用此名称 {name!r}"


def check_entries(entries):
    if not isinstance(entries, dict):
        raise ValueError("清单缺少路径记录")
    for name, entry in entries.items():
        parts = name.split("/")
        if any(part in ("", ".", "..") for part in parts) or not isinstance(entry, dict):
            raise ValueError(f"清单记录无效 {name!r}")
        if len(parts) > 1 and entries.get(name.rsplit("/", 1)[0]) != {"type": "dir"}:
            raise ValueError(f"清单缺少父目录 {name!r}")
        if entry == {"type": "dir"}:
            continue
        if (set(entry) != {"type", "bytes", "sha256", "mtime_ns"}
                or entry.get("type") != "file" or type(entry.get("bytes")) is not int
                or entry["bytes"] < 0 or type(entry.get("mtime_ns")) is not int
                or not isinstance(entry.get("sha256"), str)
                or not re.fullmatch("[0-9a-f]{64}", entry["sha256"])):
            raise ValueError(f"清单文件记录无效 {name!r}")


def seal(entries):
    data = json.dumps(entries, ensure_ascii=False, sort_keys=True,
                      separators=(",", ":")).encode("utf-8")
    return hashlib.sha256(data).hexdigest()


def unique_object(pairs):
    data = dict(pairs)
    if len(data) != len(pairs):
        raise ValueError("清单有重复字段或路径")
    return data


def load_manifest(path):
    if not stat.S_ISREG(safe_stat(path).st_mode):
        raise ValueError("请选择普通 JSON 清单文件")
    with path.open(encoding="utf-8") as f:
        record = json.load(f, object_pairs_hook=unique_object)
    if not isinstance(record, dict) or record.get("format") != FORMAT:
        raise ValueError("不支持的清单格式")
    entries = record.get("entries")
    check_entries(entries)
    if record.get("digest") != seal(entries):
        raise ValueError("清单校验不通过，请使用原始清单")
    return entries


def write_manifest(root, path, entries):
    target = path.parent.resolve(strict=True) / path.name
    if target.suffix.lower() != ".json" or any(root.samefile(p) for p in target.parents):
        raise ValueError("请把新建的 .json 清单保存在待查目录之外")
    if os.name == "nt" and ":" in target.name:
        raise ValueError("不允许把清单写入 NTFS 备用数据流")
    record = {"format": FORMAT, "digest": seal(entries), "entries": entries}
    fd = os.open(target, os.O_WRONLY | os.O_CREAT | os.O_EXCL | getattr(os, "O_BINARY", 0), 0o600)
    with os.fdopen(fd, "w", encoding="utf-8", newline="\n") as f:
        json.dump(record, f, ensure_ascii=False, sort_keys=True, indent=2)
        f.write("\n")
        f.flush()
        os.fsync(f.fileno())
    if load_manifest(target) != entries:
        raise ValueError("写后回读未通过，请勿使用本次清单")
    print(f"已新建清单 {target}")


def differences(expected, actual, times):
    for name in sorted(expected.keys() | actual.keys()):
        left, right = expected.get(name), actual.get(name)
        if left is None:
            yield f"新增 {name!r}"
        elif right is None:
            yield f"缺失 {name!r}"
        elif left["type"] != right["type"]:
            yield f"文件类型不同 {name!r}"
        elif left["type"] == "file":
            if left["bytes"] != right["bytes"] or left["sha256"] != right["sha256"]:
                yield f"内容不同 {name!r}"
            elif times and left["mtime_ns"] != right["mtime_ns"]:
                yield f"修改时间不同 {name!r}"


def summary(label, entries):
    files = [e for e in entries.values() if e["type"] == "file"]
    print(f"{label}共 {len(files)} 个文件，{len(entries)-len(files)} 个目录，"
          f"{sum(e['bytes'] for e in files)} 字节。")


def main():
    parser = argparse.ArgumentParser(description=__doc__,
        epilog="不挂载、不修复、不复制。返回值 0 表示通过，1 表示有差异或命名风险，2 表示未完成。")
    commands = parser.add_subparsers(dest="action", required=True)
    for key, help_text, names in [
        ("record", "生成原件清单，拒绝覆盖", ("原件目录", "新清单.json")),
        ("verify", "依据清单核对目录", ("已有清单.json", "待查目录")),
        ("compare", "直接核对两个目录", ("原件目录", "副本目录")),
    ]:
        cmd = commands.add_parser(key, help=help_text)
        cmd.add_argument("first", metavar=names[0], type=Path)
        cmd.add_argument("second", metavar=names[1], type=Path)
        if key != "record":
            cmd.add_argument("--mtime", action="store_true", help="还要求文件修改时间精确一致")
    args = parser.parse_args()
    if args.action == "verify":
        expected = load_manifest(args.first.expanduser())
        dest = source_dir(args.second)
    else:
        root = source_dir(args.first)
        if args.action == "compare":
            dest = source_dir(args.second)
            if root.samefile(dest) or root in dest.parents or dest in root.parents:
                raise ValueError("请选择两个不同、互不包含的目录")
        expected = scan(root)
    summary("基准", expected)
    warnings = set(portability(expected))
    changes = []
    if args.action == "record":
        write_manifest(root, args.second.expanduser(), expected)
    else:
        actual = scan(dest)
        summary("待查目录", actual)
        warnings.update(portability(actual))
        changes = list(differences(expected, actual, args.mtime))
    if warnings or changes:
        print(f"发现 {len(changes)} 项差异和 {len(warnings)} 项命名风险。请保留原件。")
        for item in changes + sorted(warnings):
            print(item)
        return 1
    if args.action != "record":
        extra = "文件修改时间也一致。" if args.mtime else ""
        print(f"核对通过。路径、目录、文件大小和 SHA-256 一致。{extra}")
    return 0


if __name__ == "__main__":
    for output in (sys.stdout, sys.stderr):
        if hasattr(output, "reconfigure"):
            output.reconfigure(errors="backslashreplace")
    try:
        sys.exit(main())
    except (OSError, ValueError, RecursionError, KeyboardInterrupt) as exc:
        print(f"核对未完成，请保留原件。{exc}", file=sys.stderr)
        sys.exit(2)
