#!/usr/bin/env python3
"""Interoperability tests using independent NTFS command-line programs, never a device."""

import argparse
from hashlib import shake_256, sha256
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def require(ok, detail):
    if not ok:
        raise ValueError(detail)


def run(*args, timeout=180):
    job = subprocess.run(
        args, stdin=subprocess.DEVNULL, capture_output=True, timeout=timeout
    )
    if job.returncode:
        raise RuntimeError(
            f"{Path(args[0]).name} failed with exit code {job.returncode}\n"
            + (job.stdout + job.stderr)[-1024:].decode(errors="replace")
        )
    return job.stdout


def build_fixture(work, commands, sector=512, cluster=4096):
    empty = work / "empty.img"
    with empty.open("xb") as output:
        output.truncate(256 * 2**20)
    run(
        commands["mkntfs"],
        "-F",
        "-Q",
        "-T",
        "-s",
        str(sector),
        "-c",
        str(cluster),
        "-L",
        "BridgeSim",
        empty,
    )
    loaded = work / "loaded.img"
    shutil.copyfile(empty, loaded)
    values = [
        ("资料 café.txt", 193),
        ("long movie.bin", 1048653),
        ("空白", 0),
        ("测试📷.jpg", 2114197),
    ]
    values += [(f"sample-{n:02}", 31 + n) for n in range(41)]
    for i, (name, n) in enumerate(values):
        source = work / f"data{i}"
        source.write_bytes(shake_256(name.encode()).digest(n))
        run(commands["ntfscp"], loaded, source, "/" + name)
    return (empty, loaded), values


def independent(commands, f, prior):
    run(commands["ntfsfix"], "-n", f)
    result = run(commands["ntfsls"], "-R", "-l", "-i", f).decode()
    require("item-124.txt" in result, "independent directory walk failed")
    for i, (name, n) in enumerate(prior):
        require(
            run(commands["ntfscat"], f, "/" + name)
            == shake_256(name.encode()).digest(n),
            f"pre-existing data changed, sample {i}",
        )
    if "ntfsinfo" in commands:
        attrs = run(commands["ntfsinfo"], "-F", "/.fseventsd", f).decode().splitlines()
        flags = [line for line in attrs if line.strip().startswith("File attributes:")]
        require(len(flags) == 2 and all("HIDDEN" in line for line in flags),
                "independent SI or FILE_NAME hidden flag missing")
    edge = 256 * 1024 - 1
    expected = {
        "existing.bin": bytes([44]) * edge + bytes([221]) * (2 * edge + 4) + bytes([44]) * edge,
        "转移记录.txt": b"hello",
        "Movie.bin": bytes((i * 197 + i // 71) & 255 for i in range(1201))
        + bytes(20000 - 1201)
        + bytes([4, 5, 6]),
    }
    expected.update({f"Empty/item-{i}.txt": bytes([i]) * (50 + i) for i in range(125)})
    for name, data in expected.items():
        require(
            run(commands["ntfscat"], f, "/Hello 🏝/" + name) == data,
            "independent content check failed",
        )
    print(
        "Independent byte checks",
        len(prior),
        "prior and",
        len(expected),
        "new files, ntfsfix -n OK",
        flush=True,
    )
    return len(expected)


def independent_project(commands, image, prior):
    """A separate NTFS reader must see the final project and all older files."""
    run(commands["ntfsfix"], "-n", image)
    folder = "/工程索引/"
    listing = run(commands["ntfsls"], "-a", "-p", folder, image).decode().splitlines()
    names = {f"{prefix}asset-{i}.bin" for prefix in ("", "._") for i in range(1, 161)}
    require(set(listing) - {".", ".."} == names, "project directory differs")
    for i in range(160):
        name = f"asset-{i+1}.bin"
        revision = int(i % 3 == 2)
        n = 1253 + i * 9317 % 32768 + revision * 197
        content = bytes([9 + revision * 77 + i]) * n
        companion = bytes([i + 1]) * 4096
        require(run(commands["ntfscat"], image, folder + name) == content, "changed project content")
        require(run(commands["ntfscat"], image, folder + "._" + name) == companion, "changed companion")
    for name, n in prior:
        require(run(commands["ntfscat"], image, "/" + name) == shake_256(name.encode()).digest(n),
                "project changed a pre-existing file")
    print(f"Independent project checks: 320 files, {len(prior)} prior files and ntfsfix -n OK", flush=True)


def paths(location):
    out = {}
    for name in ["mkntfs", "ntfsls", "ntfscp", "ntfscat", "ntfsfix"]:
        p = location / name if location else shutil.which(name)
        require(
            p and Path(p).is_file() and os.access(p, os.X_OK),
            f"Missing external test utility {name}",
        )
        out[name] = str(p)
    info = location / "ntfsinfo" if location else shutil.which("ntfsinfo")
    if info and Path(info).is_file() and os.access(info, os.X_OK):
        out["ntfsinfo"] = str(info)
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path(".work/release/native"))
    parser.add_argument(
        "--tools",
        type=Path,
        help="Independent verification binaries, optional if on PATH",
    )
    parser.add_argument("--callbacks",action="store_true",help="Also test Swift FSKit callbacks on a private clone")
    parser.add_argument("--matrix", action="store_true")
    args = parser.parse_args()
    require(os.geteuid() != 0, "Run as a normal user")
    commands = paths(args.tools)
    options = [(512, 4096)]
    if args.matrix:
        options.extend([(4096, 4096), (512, 16384), (512, 65536)])
    for sector, cluster in options:
        print("Geometry", sector, cluster, flush=True)
        with tempfile.TemporaryDirectory(prefix="bridge-ntfs-") as tmp:
            base = Path(tmp).resolve()
            require(
                not str(base).startswith("/Volumes/"),
                "local temporary directory required",
            )
            pair, prior = build_fixture(base, commands, sector, cluster)
            for i, image in enumerate(pair):
                initial = sha256(image.read_bytes()).digest()
                print(
                    run(args.bin / "image_case", image, *([base] if i else []))
                    .decode()
                    .strip(),
                    flush=True,
                )
                if args.callbacks:
                    print(run(args.bin / "volume_case",image,str(sector)).decode().strip(),flush=True)
                for case in (
                    "pool_case",
                    "overwrite_case",
                    "alias_case",
                    "hidden_case",
                    "tree_case",
                    "parent_case",
                    "change_case",
                    "journal_case",
                    "compact_case",
                    "bridge_case",
                    "model_case",
                    "windows_case",
                ):
                    print(run(args.bin / case, image).decode().strip(), flush=True)
                result = base / f"result{i}.img"
                print(
                    run(args.bin / "edit_case", image, result).decode().strip(),
                    flush=True,
                )
                independent(commands, result, prior if i else [])
                project = base / f"project-{i}.img"
                print(run(args.bin / "project_index_case", image, project).decode().strip(), flush=True)
                independent_project(commands, project, prior if i else [])
                if not i and sector == 512 and cluster == 4096:
                    print(
                        run(args.bin / "process_case", image).decode().strip(),
                        flush=True,
                    )
                require(
                    sha256(image.read_bytes()).digest() == initial,
                    "input image changed",
                )


if __name__ == "__main__":
    main()
