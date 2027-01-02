# SPDX-License-Identifier: MIT
"""Exercise the normal whole-volume export using only generated local files."""
from pathlib import Path
import struct
from tempfile import TemporaryDirectory

from check import run, server, tools
from live import storage


def check_file(disk, path, data, hidden, *, system=False):
    assert run(tools / "ntfscat", disk, path) == data, path
    info = run(tools / "ntfsinfo", "-t", "-F", path, disk).decode()
    flags = [line for line in info.splitlines() if line.strip().startswith("File attributes:")]
    # Verify both the standard info and file name with an independent NTFS reader.
    assert len(flags) == 2, (path, flags)
    assert all(("HIDDEN" in f) == hidden and ("SYSTEM" in f) == system for f in flags), (path, flags)


def main():
    with TemporaryDirectory(dir=storage(), prefix="db-whole-") as name:
        root = Path(name)
        (root / "state").mkdir(mode=0o700)
        # Model a previously visible macOS sidecar imported from an older drive.
        metadata = bytearray(4096)
        struct.pack_into(">II16sH6I", metadata, 0, 0x00051607, 0x00020000,
                         b"Mac OS X        ", 2, 9, 50, 3760, 2, 3810, 286)
        struct.pack_into(">4sIII", metadata, 84, b"ATTR", 0, 3810, 120)
        (root / "metadata").write_bytes(metadata)
        samples = (("first.img", 128, 512, 17), ("second.img", 144, 4096, 83))
        for file, mib, sector, key in samples:
            disk = root / file
            with disk.open("xb") as image:
                image.truncate(mib << 20)
            source = root / "seed"
            source.write_bytes(bytes([key]) * 65539)
            run(tools / "mkntfs", "-F", "-Q", "-T", "-s", str(sector), "-c", "4096", "-L", "DB-整卷", disk)
            run(tools / "ntfscp", disk, source, "/existing.bin")
            run(tools / "ntfscp", disk, root / "metadata", "/._existing.bin")
            check_file(disk, "/._existing.bin", metadata, False)
        print(run(server, cwd=root).decode().strip())
        for file, _, _, key in samples:
            disk = root / file
            before = disk.stat().st_mtime_ns
            names = set(run(tools / "ntfsls", "-a", disk).decode().splitlines()) - {".", ".."}
            stores = {".DS_Store", "._.DS_Store"}
            assert names == stores | {"existing.bin", "._existing.bin", "工程", "System Volume Information", "$RECYCLE.BIN",
                             "RECYCLER", "._RECYCLER", "RECYCLED", "Personal"}, names
            assert run(tools / "ntfscat", disk, "/._RECYCLER") == bytes((1, 2, 3))
            target = "/工程/文档"
            entries = set(run(tools / "ntfsls", "-a", "-p", target, disk).decode().splitlines())
            assert entries - {".", ".."} == stores | {"report.docx", "._report.docx"}
            for name in stores:
                check_file(disk, "/" + name, bytes((key, 1)), True)
                check_file(disk, target + "/" + name, bytes((key, 2)), True)
            check_file(disk, target + "/._report.docx", bytes((key, 3)), False)
            check_file(disk, "/._existing.bin", metadata, True, system=True)
            expected = bytearray([key]) * 65539
            expected[4093:4093 + 8195] = bytes([key + 1]) * 8195
            assert run(tools / "ntfscat", disk, "/existing.bin") == expected
            assert run(tools / "ntfscat", disk, target + "/report.docx") == bytes([key + 2]) * 40973
            run(tools / "ntfsfix", "-n", disk)
            assert disk.stat().st_mtime_ns == before
        print("PASS independent NTFS listing, exact bytes and no-action checks for both volumes")


if __name__ == "__main__":
    main()
