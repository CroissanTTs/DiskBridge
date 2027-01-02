#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Read and export only a locally created fixture. No raw devices or elevation."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def check(ok, reason):
    if not ok:
        raise RuntimeError(reason)


def run(cli, fixture):
    cli = cli.resolve(strict=True)
    fixture = fixture.resolve(strict=True)
    source = fixture / "native.img"
    expected = json.loads((fixture / "expected.json").read_text(encoding="utf-8"))
    check(source.is_file() and not source.is_symlink(), "Expected native.img")
    check(digest(source) == expected["image_sha256"], "Image does not match fixture")
    files = expected["files"]

    def execute(*args, fail=False):
        proc = subprocess.run([str(cli), *map(str, args)], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                              stdin=subprocess.DEVNULL, timeout=180)
        if fail:
            check(proc.returncode == 1 and not proc.stdout and b"Disk Bridge:" in proc.stderr,
                  f"Expected a controlled refusal for {args[0]}: {proc.returncode}")
        else:
            check(proc.returncode == 0, proc.stderr.decode("utf-8", "replace"))
            return json.loads(proc.stdout.decode("utf-8"))

    with tempfile.TemporaryDirectory(prefix="db-read-") as tmp:
        out = Path(tmp).resolve()
        dest = out / "export"
        volumes = execute("volumes", source)
        check(len(volumes) == 1 and volumes[0]["readable"] and volumes[0]["name"] == "Disk Bridge 示例",
              "Wrong volume")
        listing = execute("list", source, "/Bridge", "--volume", "0")
        check(any(i["name"] == "Empty.txt" and i["bytes"] == 0 for i in listing), "Empty file not found")
        check(any(i["name"] == "项目 notes 📷" and i["type"] == "directory" for i in listing), "Unicode mismatch")
        check(len(execute("list", source, "/Bridge/Branch")) == (8192 if expected.get("wide") else 750),
              "Split directory incomplete")
        if expected.get("wide"):
            root = execute("list", source, "/")
            check(any(e["name"] == "Wide.bin" and e["bytes"] == 64 << 30 and e["type"] == "file" for e in root),
                  "Incorrect wide-file size or sparse map")
        execute("list", source, "/Bridge", "--volume", "1", fail=True)
        execute("list", source, "/../Bridge", fail=True)
        result = execute("export", source, "/Bridge", dest)
        check(result == {"verified": True, "directories": len(expected["dirs"]), "files": len(files),
                         "bytes": sum(item[0] for item in files.values())}, "Export totals differ")
        execute("export", source, "/Bridge/A.bin", dest, fail=True)
        actual = {p.relative_to(dest).as_posix(): [p.stat().st_size, digest(p)] for p in dest.rglob("*") if p.is_file()}
        check(files == actual, "Name, size or content mismatch")
        check(sorted(p.relative_to(dest).as_posix() for p in dest.rglob("*") if p.is_dir()) == expected["dirs"],
              "Folder mismatch")
        single = out / "one"
        execute("export", source, "/Bridge/项目 notes 📷/File.txt", single)
        check(digest(single / "File.txt") == files["项目 notes 📷/File.txt"][1], "Replacement save lost")
        refuse = out / "refuse"
        for name in ["NUL.txt", "symbolic", "bad\\name", "a:b"]:
            execute("export", source, "/Unsupported/" + name, refuse, fail=True)
            check(not refuse.exists(), "Unsafe output created")
        if expected.get("sensitive"):
            execute("export", source, "/Collision", refuse, fail=True)
            check(not refuse.exists(), "Case collision not blocked")
        # Only small copies in this test's fresh output directory are damaged.
        with source.open("rb") as f:
            prefix = f.read(1 << 20)
        for name, data in (("truncated", prefix[:7900]), ("bad-gpt", prefix[:528] + b"\0" * 512 + prefix[1040:])):
            clone = out / (name + ".img")
            with clone.open("xb") as stream:
                stream.write(data)
            execute("volumes", clone, fail=True)
        # The truncated GPT case and a truncated raw container have different parsers.
        first = next(struct.unpack_from("<Q", prefix, offset + 32)[0] * 512 for offset in range(1024, 17408, 128)
                     if prefix[offset:offset + 16] == bytes.fromhex("ef57347c0000aa11aa1100306543ecac"))
        raw = out / "bad-nx.img"
        with raw.open("xb") as stream:
            stream.write(prefix[first:first+4096])
            stream.truncate(source.stat().st_size)
            stream.seek(1000)
            stream.write(b"test")
        execute("volumes", raw, fail=True)
    check(digest(source) == expected["image_sha256"], "Source image changed")
    print(f"PASS {len(files)} SHA-256 checks, {len(expected['dirs'])} directories, "
          "atomic replacement contents, invalid targets, corrupt images, source unchanged")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("folder", type=Path)
    options = parser.parse_args()
    run(options.cli, options.folder)
