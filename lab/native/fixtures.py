"""Local-only media fixtures. Public checkouts can generate an independent set."""

import hashlib
import io
from pathlib import Path, PurePosixPath
import re
import stat
from zipfile import ZipFile

PROJECT = Path(__file__).resolve().parents[2]
ORIGINAL = Path("docs/实盘验收-2026-12-17/多格式原始样本.zip")
HISTORIC_SHA = "b0ed597cc58de76e3a96c7f9ebb8f03bce94be3a52a0fd645f662d40a059ac03"
LIMIT = 96 * 2**20


def require(ok, msg):
    if not ok:
        raise ValueError(msg)


def select(project=PROJECT):
    prior = project / ORIGINAL
    if prior.exists() or prior.is_symlink():
        return prior, HISTORIC_SHA, True
    generated = project / ".runtime/fixtures"
    media = generated / "media.zip"
    sha = generated / "media.sha256"
    require(
        generated.resolve() == generated
        and media.is_file()
        and sha.is_file()
        and not sha.is_symlink()
        and sha.stat().st_size <= 66,
        "请先在本机生成 52 个样本。运行 python3 -B lab/native/generate_media.py",
    )
    digest = sha.read_text().strip()
    require(re.fullmatch(r"[a-f0-9]{64}", digest), "本机样本摘要格式错误")
    return media, digest, False


def read(raw, digest, historic=False):
    require(hashlib.sha256(raw).hexdigest() == digest, "多格式样本 SHA-256 不匹配")
    dirs = {PurePosixPath("data")}
    blobs = {}
    total = 0
    names = set()
    with ZipFile(io.BytesIO(raw)) as z:
        require(len(z.infolist()) <= 100, "样本目录项过多")
        for entry in z.infolist():
            key = PurePosixPath(entry.filename)
            name = str(key)
            require(
                entry.filename == name + ("/" if entry.is_dir() else "")
                and key.parts
                and key.parts[0] == "data"
                and ".." not in key.parts
                and ":" not in name
                and "\\" not in name
                and name.casefold() not in names
                and not stat.S_ISLNK(entry.external_attr >> 16),
                "样本目录无效",
            )
            names.add(name.casefold())
            if entry.is_dir():
                dirs.add(key)
            else:
                total += entry.file_size
                require(len(key.parts) >= 2 and total <= LIMIT, "样本大小超限")
                blobs[key] = z.read(entry)
    require(
        len(blobs) == 52
        and (not historic or total == 49460003)
        and all(k.parent in dirs for k in dirs | set(blobs) if str(k) != "data")
        and {".jpg", ".mov", ".docx", ".xlsx", ".sqlite3"} <= {k.suffix for k in blobs},
        "多格式样本目录不完整",
    )
    return sorted(dirs, key=lambda d: (len(d.parts), str(d))), blobs


def sample_set(project=PROJECT):
    path, digest, historic = select(project)
    require(path.resolve() == path and path.is_file() and path.stat().st_size <= LIMIT, "无效样本路径")
    dirs, files = read(path.read_bytes(), digest, historic)
    return dirs, files, digest


def originals(project=PROJECT):
    dirs, files, _ = sample_set(project)
    return dirs, files
