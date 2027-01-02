#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Create 52 synthetic files using only Python and system encoders on macOS."""

import bz2
import csv
import gzip
import hashlib
import json
import lzma
from pathlib import Path
import plistlib
import shutil
import sqlite3
import subprocess
import sys
import tarfile
import tempfile
import zipfile
import wave

from fixtures import PROJECT, read, require


def spreadsheet(dest):
    """Small OOXML workbook with inline strings and an independently readable numeric column."""
    office = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
    package = "http://schemas.openxmlformats.org/package/2006"
    sheet = "http://schemas.openxmlformats.org/spreadsheetml/2006/main"
    kind = "application/vnd.openxmlformats-officedocument.spreadsheetml"

    def relationship(target, role):
        return (f'<Relationships xmlns="{package}/relationships">'
                f'<Relationship Id="rId1" Type="{office}/{role}" Target="{target}"/></Relationships>')

    with zipfile.ZipFile(dest, "x", compression=zipfile.ZIP_DEFLATED) as archive:
        archive.writestr("[Content_Types].xml",
            f'<Types xmlns="{package}/content-types">'
            '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
            f'<Override PartName="/xl/workbook.xml" ContentType="{kind}.sheet.main+xml"/>'
            f'<Override PartName="/xl/worksheets/sheet1.xml" ContentType="{kind}.worksheet+xml"/></Types>')
        archive.writestr("_rels/.rels", relationship("xl/workbook.xml", "officeDocument"))
        archive.writestr("xl/_rels/workbook.xml.rels", relationship("worksheets/sheet1.xml", "worksheet"))
        archive.writestr("xl/workbook.xml", f'<workbook xmlns="{sheet}" xmlns:r="{office}">'
            '<sheets><sheet name="相册" sheetId="1" r:id="rId1"/></sheets></workbook>')
        rows = "".join(f'<row r="{i}"><c r="A{i}" t="inlineStr"><is><t>照片 {i}</t></is></c>'
                       f'<c r="B{i}"><v>{i*i}</v></c></row>' for i in range(1, 121))
        archive.writestr("xl/worksheets/sheet1.xml",
            f'<worksheet xmlns="{sheet}"><sheetData>{rows}</sheetData></worksheet>')


def generate(base):
    base.mkdir(mode=0o700)

    def sub(k):
        p = base / k
        p.mkdir(parents=True)
        return p

    def cmd(*args):
        subprocess.run(
            [str(s) for s in args],
            check=True,
            timeout=240,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
        )

    img = sub("01 照片 📷")
    mov = sub("02 影像")
    aud = sub("03 声音")
    doc = sub("04 文档")
    pkg = sub("05 压缩归档")
    db = sub("06 数据")
    misc = sub("07 边界")
    sub("07 边界/含 空格/旅行 🚉/空子目录")
    sub("07 边界/.hidden")
    print("1/6 Image fixtures", flush=True)
    with tempfile.TemporaryDirectory(dir=base.parent) as tools:
        encoder = Path(tools) / "media"
        cmd("/usr/bin/xcrun", "swiftc", "-O", Path(__file__).with_name("Media.swift"), "-o", encoder)
        cmd(encoder, base)
    cmd("/usr/bin/sips", "-s", "format", "heic", img / "图案.png", "--out", img / "手机 0001.heic")
    (img / "旅行 0001.xmp").write_text(
        '<x:xmpmeta xmlns:x="adobe:ns:meta/"><label>盘桥测试</label></x:xmpmeta>', encoding="utf8"
    )
    (img / "旅行 0001.AAE").write_bytes(
        plistlib.dumps(
            {"adjustmentFormatIdentifier": "org.diskbridge.test", "adjustmentData": b"test-only"}
        )
    )
    print("2/6 Video & audio fixtures", flush=True)
    (mov / "家庭.srt").write_text("1\\n00:00:00,100 --> 00:00:00,900\\n盘桥\\n", encoding="utf8")
    wav = aud / "测试.wav"
    with wave.open(str(wav), "wb") as stream:
        stream.setparams((1, 2, 48000, 0, "NONE", ""))
        stream.writeframes(bytes(96000))
    for extension, kind, fmt in (("flac", "flac", "flac"), ("aiff", "AIFF", "BEI16"), ("m4a", "m4af", "aac")):
        cmd("/usr/bin/afconvert", "-f", kind, "-d", fmt, wav, aud / ("测试." + extension))
    print("3/6 Documents", flush=True)
    t = "盘桥 DiskBridge 读写验证 2026\n中文与空格 / naïve / 한글 / カメラ / 📷\r\n"
    (doc / "中文 UTF8.txt").write_text(t, encoding="utf8")
    (doc / "中文 UTF16.txt").write_text(t, encoding="utf-16")
    (doc / "项目.md").write_text("# 临时样本\n\n" + t, encoding="utf8")
    (doc / "富文本.rtf").write_text(
        r"{\rtf1\ansi\deff0 DiskBridge \b test\b0\par USB file validation}", encoding="ascii"
    )
    (doc / "网页.html").write_text(
        '<!DOCTYPE html><html><head><meta charset="utf-8"><title>DiskBridge</title></head><body>盘桥测试</body></html>',
        encoding="utf8",
    )
    for fmt in ("docx", "odt"):
        cmd("/usr/bin/textutil", "-convert", fmt, "-output", doc / ("样本文档." + fmt), doc / "中文 UTF8.txt")
    spreadsheet(doc / "照片清单.xlsx")
    print("4/6 Archives and data", flush=True)
    with zipfile.ZipFile(pkg / "相册.zip", "x", compression=zipfile.ZIP_DEFLATED) as z:
        for f in [img / "旅行 0001.jpg", doc / "中文 UTF8.txt", doc / "照片清单.xlsx"]:
            z.write(f, "导出/" + f.name)

    def clean_metadata(entry):
        entry.uid = entry.gid = 0
        entry.uname = entry.gname = ""
        entry.mtime = 0
        return entry

    with tarfile.open(pkg / "资料.tar.gz", "x:gz") as tar:
        for f in [img / "手机 0001.heic", doc / "富文本.rtf", doc / "样本文档.docx"]:
            tar.add(f, arcname="归档/" + f.name, filter=clean_metadata)
    for name, compress in [
        ("文档.txt.gz", gzip.compress),
        ("文档.txt.bz2", bz2.compress),
        ("文档.txt.xz", lzma.compress),
    ]:
        (pkg / name).write_bytes(compress(t.encode() * 1000))
    (db / "index.json").write_text(
        json.dumps({"subject": t, "items": [1, 2, 3]}, ensure_ascii=False), encoding="utf8"
    )
    (db / "index.xml").write_text(
        '<?xml version="1.0" encoding="UTF-8"?><files><tag>校验</tag></files>', encoding="utf8"
    )
    with (db / "表格.csv").open("x", encoding="utf-8-sig", newline="") as f:
        cw = csv.writer(f)
        cw.writerow(["ID", "名称", "尺寸"])
        cw.writerows([[i, "照片, " + str(i), i**2] for i in range(1, 1025)])
    con = sqlite3.connect(db / "照片索引.sqlite3")
    con.execute("CREATE TABLE catalogue(id INTEGER PRIMARY KEY, filename TEXT NOT NULL, bytes INTEGER)")
    con.executemany(
        "INSERT INTO catalogue VALUES(?,?,?)", [(i, "照片 " + str(i), i**2) for i in range(1, 4097)]
    )
    con.commit()
    con.close()
    print("5/6 Edge cases", flush=True)
    (misc / "0-byte").write_bytes(b"")
    (misc / ".hidden" / "记录.ini").write_text("[DiskBridge]\nNumber=17\n", encoding="ascii")
    (misc / "含 空格" / "旅行 🚉" / "文件 #01 & (a).txt").write_text(t, encoding="utf8")
    (misc / ("long-name-" + "abcdefg" * 23 + ".bin")).write_bytes(bytes(range(256)))
    for i in [1, 511, 512, 513, 4095, 4096, 4097, 65535, 65536, 65537, 2097151, 2097152, 2097153]:
        (misc / ("块边界-%d.bin" % i)).write_bytes(
            hashlib.shake_256(("diskbridge" + str(i)).encode()).digest(i)
        )


def create(project=PROJECT):
    target = project / ".runtime/fixtures"
    require(
        sys.platform == "darwin" and Path("/usr/bin/sips").is_file(),
        "需要 macOS 和 Xcode 命令行工具",
    )
    require(
        target.resolve() == target and not target.exists() and not str(target).startswith("/Volumes/"),
        "需要本机工作区，已有 .runtime/fixtures 时不会覆盖",
    )
    target.parent.mkdir(exist_ok=True, mode=0o700)
    with tempfile.TemporaryDirectory(dir=target.parent, prefix="prepare-media-") as temp:
        work = Path(temp)
        require(work.resolve() == work and work.stat().st_dev == project.stat().st_dev, "临时目录异常")
        data = work / "data"
        generate(data)
        print("6/6 Fixture manifest", flush=True)
        stage = work / "output"
        stage.mkdir(mode=0o700)
        archive = stage / "media.zip"
        with zipfile.ZipFile(archive, "x", compression=zipfile.ZIP_DEFLATED) as z:
            for item in sorted(data.rglob("*")):
                require(item.resolve() == item and not item.is_symlink(), "样本路径变化")
                z.write(item, item.relative_to(work).as_posix())
        raw = archive.read_bytes()
        digest = hashlib.sha256(raw).hexdigest()
        dirs, files = read(raw, digest)
        require(len(dirs) == 12 and len(files) == 52, "生成内容未通过检查")
        (stage / "media.sha256").write_text(digest + "\n")
        # mkdir is the ownership check. Never replace an existing directory.
        target.mkdir(mode=0o700)
        for file in ("media.zip", "media.sha256"):
            with (stage / file).open("rb") as src, (target / file).open("xb") as dst:
                shutil.copyfileobj(src, dst)
        print(
            "Created",
            len(files),
            "synthetic test files,",
            sum(map(len, files.values())),
            "bytes. SHA-256",
            digest,
        )


if __name__ == "__main__":
    try:
        create()
    except (ValueError, OSError, subprocess.SubprocessError) as exc:
        raise SystemExit(str(exc)) from None
