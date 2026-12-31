# SPDX-License-Identifier: MIT
"""Check all transaction cuts against read-only originals on four NTFS geometries."""
from hashlib import shake_256
from pathlib import Path
from shutil import copyfile
from struct import pack
import sys
from tempfile import TemporaryDirectory

from appledouble import apple_double
from check import run, server, tools
from live import storage


def run_case(folder, sector, cluster, mixed):
    image = folder / "base.img"
    with image.open("xb") as f:
        f.truncate(128 << 20)
    run(tools / "mkntfs", "-F", "-Q", "-T", "-s", str(sector), "-c", str(cluster), image)
    before = image.stat().st_mtime_ns
    # Mix small tags, a large repetitive fork and a full-sized incompressible
    # fork. The third case forces real cluster allocation for the new stream.
    samples = () if mixed else (bytes(286), b"resource" * 4000,
                                 shake_256(b"allocation-check").digest(65536 - 3810))
    for data in samples:
        companion = folder / "companion.bin"
        companion.write_bytes(apple_double("Example", data))
        print(sector, cluster, run(server, cwd=folder).decode().strip())
        assert image.stat().st_mtime_ns == before
    run(tools / "ntfsfix", "-n", image)
    # Only the seed is written by ntfscp. All injected changes in the C++
    # harness must stay in the memory overlay.
    seed = folder / "downloads.img"
    copyfile(image, seed)
    scratch = folder / "text"
    for name, body in (("old.pdf", b"original" * 2000), ("draft.pdf", b"updated" * 1500)):
        scratch.write_bytes(body)
        run(tools / "ntfscp", seed, scratch, "/" + name)
    origin = folder / "origin.img"
    for length in (0, 8192):
        mark = b"[ZoneTransfer]\r\nZoneId=3\r\n" + b"X" * length
        copyfile(seed, origin)
        for name, mode in (("/old.pdf", "--origin"), ("/draft.pdf", "--duplicate")):
            scratch.write_bytes(mark)
            run(tools / "ntfscp", "-N", "Zone.Identifier", origin, scratch, name)
            if mixed:
                key = b"org.example"
                value = b"m" * (length + 1)
                mac = b"DBXA" + pack("<HHHI", 1, 1, len(key), len(value)) + key + value
                scratch.write_bytes(mac)
                run(tools / "ntfscp", "-N", "DiskBridge.Mac.v1", origin, scratch, name)
            before = origin.stat().st_mtime_ns
            args = [mode, "--mixed"] if mixed else [mode]
            print(sector, cluster, len(mark), run(server, *args, cwd=folder).decode().strip())
            assert origin.stat().st_mtime_ns == before
            assert run(tools / "ntfscat", "-n", "Zone.Identifier", origin, name) == mark
            if mixed:
                assert run(tools / "ntfscat", "-n", "DiskBridge.Mac.v1", origin, name) == mac
            run(tools / "ntfsfix", "-n", origin)


if __name__ == "__main__":
    assert sys.argv[2:] in ([], ["--mixed"])
    for layout in [(512, 4096), (4096, 4096), (512, 16384), (512, 65536)]:
        with TemporaryDirectory(dir=storage(), prefix="db-ad-recovery-") as name:
            run_case(Path(name), *layout, mixed=bool(sys.argv[2:]))
