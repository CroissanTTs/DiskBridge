#!/usr/bin/env python3
"""创建全新的跨电脑读写测试样本及改名前后清单。只接受尚不存在的输出文件夹。"""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import struct
import sys

sys.dont_write_bytecode = True
import verify_files as vf

MIB = 1024 * 1024
FOLDER = "相片 2026"
BEFORE = "文档/报告 📷.txt"
AFTER = "文档/改名后.txt"
REMOVE = "文档/empty.txt"
VIDEO = "素材/大视频.mov"
LARGE_HASH = "d78e5daab552886713e0fb8e2cdda18ed0d48c6f5c2d184eb6001883ab550c89"
SMALL_HASH = "7b9d386ea81be564c137039027ef122b15fede1e144561996c99e7a753692cda"


def movie(size):
    for offset in range(0, size, MIB):
        digest = hashlib.sha512(struct.pack("<Q", offset)).digest()
        yield (digest * (MIB // len(digest)))[:size - offset]


def prepare(destination, large=False):
    dest = destination.expanduser()
    if dest.name in ("", ".", ".."):
        raise ValueError("请指定新的普通子目录")
    dest = dest.parent.resolve(strict=True) / dest.name
    size = (4096 if large else 5) * MIB + 12345
    if shutil.disk_usage(dest.parent).free < size + 128 * MIB:
        raise ValueError("可用空间不足，另需预留 128 MiB")
    dest.mkdir(mode=0o700, exist_ok=False)
    data = dest / "data"
    data.mkdir(mode=0o700)
    expected = {}

    def write_file(name, blocks):
        digest = hashlib.sha256()
        count = 0
        path = data / name
        with path.open("xb") as f:
            for block in blocks:
                if f.write(block) != len(block):
                    raise OSError("测试文件未完整写入")
                digest.update(block)
                count += len(block)
            if name == VIDEO:
                f.flush()
                os.fsync(f.fileno())
        expected[name] = {"type": "file", "bytes": count, "sha256": digest.hexdigest(),
                          "mtime_ns": path.lstat().st_mtime_ns}

    for name in [FOLDER, FOLDER + "/空文件夹", "文档", "素材"]:
        (data / name).mkdir()
        expected[name] = {"type": "dir"}
    original = b"ORIGINAL\r\n" + hashlib.shake_128(b"original").digest(65537)
    write_file("保留原件.txt", [original])
    for number in range(2048):
        name = f"{FOLDER}/旅行 {number:04d}.jpg"
        content = hashlib.shake_128(("/" + name).encode()).digest(513 + number % 1024)
        write_file(name, [content])
    write_file(FOLDER + "/旅行 0001.xmp", [b"<x:xmpmeta/>"])
    write_file(FOLDER + "/旅行 0001.AAE", [b"AAE"])
    write_file(BEFORE, ["测试 照片\n".encode()])
    write_file(REMOVE, [])
    write_file(VIDEO, movie(size))
    if expected[VIDEO]["sha256"] != (LARGE_HASH if large else SMALL_HASH):
        raise ValueError("模拟大文件与固定参考摘要不符")
    print("正在回读新建的测试副本……", flush=True)
    result = vf.scan(data)
    if result != expected or len(result) != 2058:
        raise ValueError("初次回读与生成数据不一致，请勿使用此测试集")
    vf.write_manifest(data, dest / "before.json", expected)
    expected[AFTER] = expected.pop(BEFORE)
    del expected[REMOVE]
    vf.write_manifest(data, dest / "after.json", expected)
    print(f"已生成 2,054 个模拟文件和 4 个目录。模拟视频长 {size} 字节。")
    print("仅供文件读写测试，图片和视频内容不可播放。请保留本机原样本。")
    print("只在空白盘上的 data 副本中将“文档/报告 📷.txt”改名为“改名后.txt”，")
    print("再删除同目录中的 empty.txt。两份清单分别对应操作前和操作后。")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path, metavar="新文件夹")
    parser.add_argument("--large", action="store_true", help="完整写入超过 4 GiB 的模拟视频")
    args = parser.parse_args()
    prepare(args.destination, args.large)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, KeyboardInterrupt) as exc:
        print(f"测试集未生成或不完整，请勿用于验收。{exc}", file=sys.stderr)
        sys.exit(2)
