# SPDX-License-Identifier: MIT
"""Exercise the normal whole-volume export using only generated local files."""
from pathlib import Path
from tempfile import TemporaryDirectory

from check import run, server, tools
from live import storage


def main():
    with TemporaryDirectory(dir=storage(), prefix="db-whole-") as name:
        root = Path(name)
        (root / "state").mkdir(mode=0o700)
        samples = (("first.img", 128, 512, 17), ("second.img", 144, 4096, 83))
        for file, mib, sector, key in samples:
            disk = root / file
            with disk.open("xb") as image:
                image.truncate(mib << 20)
            source = root / "seed"
            source.write_bytes(bytes([key]) * 65539)
            run(tools / "mkntfs", "-F", "-Q", "-T", "-s", str(sector), "-c", "4096", "-L", "DB-整卷", disk)
            run(tools / "ntfscp", disk, source, "/existing.bin")
        print(run(server, cwd=root).decode().strip())
        for file, _, _, key in samples:
            disk = root / file
            before = disk.stat().st_mtime_ns
            names = set(run(tools / "ntfsls", "-a", disk).decode().splitlines()) - {".", ".."}
            assert names == {"existing.bin", "工程", "System Volume Information", "$RECYCLE.BIN",
                             "RECYCLER", "._RECYCLER", "RECYCLED", "Personal"}, names
            assert run(tools / "ntfscat", disk, "/._RECYCLER") == bytes((1, 2, 3))
            target = "/工程/文档"
            entries = set(run(tools / "ntfsls", "-a", "-p", target, disk).decode().splitlines())
            assert entries - {".", ".."} == {"report.docx"}
            expected = bytearray([key]) * 65539
            expected[4093:4093 + 8195] = bytes([key + 1]) * 8195
            assert run(tools / "ntfscat", disk, "/existing.bin") == expected
            assert run(tools / "ntfscat", disk, target + "/report.docx") == bytes([key + 2]) * 40973
            run(tools / "ntfsfix", "-n", disk)
            assert disk.stat().st_mtime_ns == before
        print("PASS independent NTFS listing, exact bytes and no-action checks for both volumes")


if __name__ == "__main__":
    main()
