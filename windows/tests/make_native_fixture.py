#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Make a private APFS GPT image with Apple's formatter. No device arguments."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import subprocess
import sys
import time


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def populate(mount, media, count):
    base = mount / "Bridge"
    base.mkdir()
    (base / "Empty").mkdir()
    (base / "Empty.txt").touch()
    nested = base / "项目 notes 📷"
    nested.mkdir()
    (nested / "File.txt").write_text("old content to be replaced", encoding="utf-8")
    staged = nested / "Edit.tmp"
    staged.write_text("new content after rename · 你好\n", encoding="utf-8")
    os.replace(staged, nested / "File.txt")
    (nested / "e\u0301.txt").write_bytes(b"decomposed")
    (base / ".hello").write_bytes(bytes(range(256)))
    (base / "A.bin").write_bytes(hashlib.shake_256(b"APFS synthetic file").digest(5 * 1024**2 + 17))
    with (base / "A.bin").open("r+b") as out:
        out.seek(4093)
        out.write(bytes(range(127)))
    os.link(base / "A.bin", base / "Another link.bin")
    with (base / "Sparse.bin").open("wb") as out:
        out.seek(8099)
        out.write(b"write after hole")
        out.seek(6 * 1024**2 + 11)
        out.write(b"tail")
    tree = base / "Branch"
    tree.mkdir()
    for i in range(count):
        (tree / f"item-{i:04d}").write_bytes(f"value {i}\n".encode())
    # Deliberately hostile names live outside the transferable folder.
    rejected = mount / "Unsupported"
    rejected.mkdir()
    (rejected / "NUL.txt").write_bytes(b"windows device name")
    (rejected / "symbolic").symlink_to("../Bridge/A.bin")
    (rejected / "bad\\name").write_bytes(b"windows separator")
    (rejected / "a:b").write_bytes(b"windows alternate stream")
    if media:
        sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "lab/native"))
        import fixtures
        path = fixtures.PROJECT / ".runtime/fixtures/media.zip"
        expected = path.with_suffix(".sha256").read_text().strip()
        dirs, blobs = fixtures.read(path.read_bytes(), expected)
        for directory in dirs:
            (base / directory).mkdir()
        for name, blob in blobs.items():
            (base / name).write_bytes(blob)
    return {"files": {p.relative_to(base).as_posix(): [p.stat().st_size, digest(p)]
                      for p in sorted(base.rglob("*")) if p.is_file()},
            "dirs": sorted(p.relative_to(base).as_posix() for p in base.rglob("*") if p.is_dir())}


def run(*args):
    return subprocess.check_output(["/usr/bin/hdiutil", *map(str, args)], stdin=subprocess.DEVNULL)


def create(folder, media=False, sensitive=False, stress=False):
    if sys.platform != "darwin" or os.getuid() == 0:
        raise SystemExit("Use an ordinary macOS account")
    folder = Path(folder).resolve()
    if any(p in folder.parents or folder == p for p in (Path("/Volumes"), Path("/dev"))):
        raise SystemExit("Select a new local scratch folder")
    folder.mkdir(mode=0o700)
    image = folder / "native.dmg"
    run("create", "-size", "512m", "-fs", "Case-sensitive APFS" if sensitive else "APFS", "-layout", "GPTSPUD",
        "-volname", "Disk Bridge 示例", image)
    if not image.is_file() or image.is_symlink():
        raise RuntimeError("unexpected image file")
    mount = folder / "only-our-image"
    mount.mkdir()
    info = plistlib.loads(run("attach", image, "-nobrowse", "-noautoopen", "-mountpoint", mount, "-plist"))
    if (not os.path.ismount(mount)
            or not any(Path(e.get("mount-point", "/")).resolve() == mount for e in info["system-entities"])):
        raise RuntimeError("unexpected mount, inspect the image before continuing")
    try:
        expected = populate(mount, media, 8192 if stress else 750)
        if stress:
            # The logical length is large. The APFS fixture never contains
            # 64 GiB of physical data and is not a performance benchmark.
            tail = mount / "Wide.bin"
            with tail.open("xb") as stream:
                stream.write(b"head")
                stream.seek((64 << 30) - 4)
                stream.write(b"tail")
            if tail.stat().st_blocks * 512 > 1024**2:
                raise RuntimeError("Unexpected allocation for sparse fixture")
            expected["wide"] = True
        if sensitive:
            pair = mount / "Collision"
            pair.mkdir()
            for name in ("Memo.txt", "memo.txt"):
                with (pair / name).open("xb") as stream:
                    stream.write(name.encode())
            expected["sensitive"] = True
    finally:
        for attempt in range(4):
            if not os.path.ismount(mount):
                break
            try:
                run("detach", mount, "-quiet")
                break
            except subprocess.CalledProcessError:
                if attempt == 3:
                    raise
                time.sleep(1)
        if os.path.ismount(mount):
            raise RuntimeError("detach this test image normally")
    if mount.exists():
        mount.rmdir()
    # An uncompressed, sector-addressable UDRW image. The GPT precedes its trailer.
    raw = folder / "native.img"
    image.rename(raw)
    expected["image_sha256"] = digest(raw)
    (folder / "expected.json").write_text(json.dumps(expected, ensure_ascii=False, indent=2), encoding="utf-8")
    print("APFS files:", len(expected["files"]), "directories:", len(expected["dirs"]))
    return raw


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--media", action="store_true", help="Include the 52 generated examples")
    parser.add_argument("--case-sensitive", action="store_true")
    parser.add_argument("--stress", action="store_true", help="Larger trees and a sparse 64 GiB file")
    args = parser.parse_args()
    create(args.folder, args.media, args.case_sensitive, args.stress)
