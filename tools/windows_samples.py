#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify separately downloaded, pinned NTFS samples from msuhanov/ntfs-samples.

No input is ever mounted. The samples are not redistributed. Writes are made
only in a private memory overlay which is then saved as a new local file.
"""

import argparse
import gzip
from hashlib import sha256
import os
from pathlib import Path, PurePosixPath
import subprocess
import tempfile

from images import independent, paths, require, run

# Source and licensing at https://github.com/msuhanov/ntfs-samples
SAMPLES = {
    "ntfs-lastaccess": "e5173daef791e8dd0a6ad8d873e90384bc8b0ff48adbec4b6c377e32ec663179",
    "ntfs-ptrn": "973028ed11877b9e521223fe9bd67075fd3b5597e6d585124d810dc844cca091",
    "ntfs-si-vs-fn": "06a8698b01774e33f0d354d12cbeadfbdc32e993ac283b72ef19a90c2d3707c2",
    "ntfs-2m": "42589753c10c754de3f69375145296846850d173ae7c364567626897783ad65c",
    "ntfs-ramslack": "f0e1ef474eeef634ff60351ebefbef61d3cd5755b002e4e0ea0658aef7a88f07",
}
PROTECTED = {
    "ntfs-2m": b"unsupported writable geometry",
    "ntfs-ramslack": b"compressed or special root",
}


def read_partition(archive, key, destination):
    require(
        archive.is_file()
        and not archive.is_symlink()
        and archive.stat().st_size <= 2**21,
        "Expected a small local sample archive",
    )
    data = archive.read_bytes()
    require(
        sha256(data).hexdigest() == SAMPLES[key],
        "Image archive failed SHA-256 verification",
    )
    from io import BytesIO

    with (
        gzip.GzipFile(fileobj=BytesIO(data)) as raw,
        destination.open("xb") as partition,
    ):
        boot = raw.read(512)
        require(
            boot[450] == 7 and boot[-2:] == bytes.fromhex("55aa"),
            "Expected an MBR data partition",
        )
        start = int.from_bytes(boot[454:458], "little") * 512
        size = int.from_bytes(boot[458:462], "little") * 512
        require(0 < start < start + size <= 2**30, "Invalid fixture bounds")
        raw.seek(start)
        while size:
            chunk = raw.read(min(size, 1024 * 1024))
            require(chunk, "Truncated fixture")
            partition.write(chunk)
            size -= len(chunk)
        while raw.read(1024 * 1024):
            require(raw.tell() <= 2**30, "Oversize fixture")
    destination.chmod(0o400)


def snapshot(helpers, image):
    listing = run(helpers["ntfsls"], "-R", "-a", image).decode()
    folders = set()
    entries = set()
    here = None
    for line in listing.splitlines():
        if not line or line in (".", ".."):
            continue
        if line.startswith("/") and line.endswith(":"):
            here = PurePosixPath(line[:-1])
            folders.add(here)
        else:
            require(here is not None and "/" not in line, "Invalid directory entry")
            entries.add(here / line)
    return folders, {
        obj: sha256(run(helpers["ntfscat"], image, str(obj))).hexdigest()
        for obj in entries - folders
    }


def compare(args, commands, key, folder):
    src = folder / "original.ntfs"
    new = folder / "edited.ntfs"
    read_partition(args.samples / (key + ".raw.gz"), key, src)
    job = [args.bin / "edit_case", src, new]
    if key in PROTECTED:
        trial = subprocess.run(
            job, stdin=subprocess.DEVNULL, capture_output=True, timeout=45
        )
        require(
            trial.returncode == 1
            and PROTECTED[key] in trial.stderr
            and not new.exists(),
            "Expected an explicit refusal to write",
        )
        print(key, "write denied as expected, no output volume")
        return
    if key=="ntfs-lastaccess":
        print(run(args.bin/"existing_case",src).decode().strip())
    directories, files = snapshot(commands, src)
    require(files and directories, "Empty independent snapshot")
    run(*job)
    changed, after = snapshot(commands, new)
    require(
        directories <= changed and files.items() <= after.items(),
        "Existing data or directory changed",
    )
    require(
        run(commands["ntfscat"], src, "/$LogFile")
        == run(commands["ntfscat"], new, "/$LogFile"),
        "Windows log changed",
    )
    added = independent(commands, new, [])
    require(len(after) == len(files) + added, "Unexpected new files")
    print(
        key,
        len(files),
        "existing files and",
        len(directories),
        "existing folders preserved. Windows log unchanged",
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("samples", type=Path)
    parser.add_argument("--bin", type=Path, default=Path(".work/release/native"))
    parser.add_argument("--tools", type=Path)
    args = parser.parse_args()
    require(os.geteuid() != 0, "A regular user account is required")
    commands = paths(args.tools)
    for name in SAMPLES:
        with tempfile.TemporaryDirectory(prefix="db-interop-") as folder:
            location = Path(folder).resolve()
            require(
                not str(location).startswith("/Volumes/"), "Use a local scratch folder"
            )
            compare(args, commands, name, location)


if __name__ == "__main__":
    main()
