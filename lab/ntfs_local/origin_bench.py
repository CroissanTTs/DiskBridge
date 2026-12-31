# SPDX-License-Identifier: MIT
"""Compare direct replacements on private APFS clones of a synthetic NTFS image."""
from contextlib import redirect_stdout
import csv
import ctypes
import os
from pathlib import Path
import resource
import sys
import time

import check
from appledouble import apple_double, connection, foreign_stream, move, names, pair
from check import run, sample, tools
from live import prep, remove_fixture
from whole import check_file


CLONE = ctypes.CDLL(None, use_errno=True).clonefile
CLONE.argtypes = (ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint32)
CLONE.restype = ctypes.c_int
MARK = b"[ZoneTransfer]\r\nZoneId=3\r\n"
ZONE = "Zone.Identifier"
REVISION = b"new!" * 3072
SIDE = apple_double("updated")
DOCS = tuple("Doc-%02d" % i for i in range(16))


def seed(root, reference, marked):
    check.server = reference
    disk = sample(root)
    with redirect_stdout(sys.stderr), connection(root) as c:
        for name in DOCS:
            pair(c, c.root, name, apple_double("previous"), b"old!" * 3072)
            pair(c, c.root, "draft-" + name, SIDE, REVISION)
    if marked:
        for name in DOCS:
            foreign_stream(root, disk, name, ZONE, MARK)
            assert run(tools / "ntfscat", "-n", ZONE, disk, "/" + name) == MARK
    run(tools / "ntfsfix", "-n", disk)
    return disk


def measure(source, server, expected):
    root = prep()
    try:
        (root / "state").mkdir()
        disk = root / "test.img"
        if CLONE(os.fsencode(source), os.fsencode(disk), 0):
            error = ctypes.get_errno()
            raise OSError(error, os.strerror(error))
        assert not disk.samefile(source) and disk.stat().st_size == source.stat().st_size
        check.server = server
        # Only the serving process is a child during this interval.
        start = resource.getrusage(resource.RUSAGE_CHILDREN)
        with redirect_stdout(sys.stderr), connection(root) as c:
            begin = time.monotonic_ns()
            for name in DOCS:
                for prefix in ("", "._"):
                    move(c, c.root, prefix + "draft-" + name, c.root, prefix + name)
            elapsed = time.monotonic_ns() - begin
        end = resource.getrusage(resource.RUSAGE_CHILDREN)
        cpu = end.ru_utime + end.ru_stime - start.ru_utime - start.ru_stime
        assert names(disk) == {"old.bin"} | set(DOCS) | {"._" + name for name in DOCS}
        kept = 0
        for name in DOCS:
            check_file(disk, "/" + name, REVISION, False)
            check_file(disk, "/._" + name, SIDE, True)
            if ZONE.encode() in run(tools / "ntfsinfo", "-F", "/" + name, disk):
                assert run(tools / "ntfscat", "-n", ZONE, disk, "/" + name) == MARK
                kept += 1
        assert kept == expected
        run(tools / "ntfsfix", "-n", disk)
        return f"{elapsed / 1e6:.3f}", f"{cpu * 1000:.3f}", kept
    finally:
        remove_fixture(root)


if __name__ == "__main__":
    if len(sys.argv) != 3 or "DBPROOF_STORAGE_ROOT" in os.environ:
        raise SystemExit("Use origin_bench.py ntfs_origin_service ntfs_local_service on local temporary storage")
    candidate, reference = (Path(arg).resolve(strict=True) for arg in sys.argv[1:])
    assert candidate.is_file() and reference.is_file() and not candidate.samefile(reference)
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["scenario", "round", "order", "profile", "documents", "renameMs", "workerCpuMs",
                     "originsKept"])
    for marked in (False, True):
        parent = prep()
        try:
            image = seed(parent, reference, marked)
            before = image.stat().st_mtime_ns
            for number in range(1, 11):
                services = [("reference", reference), ("origin", candidate)]
                if number % 2 == 0:
                    services.reverse()
                for order, (label, server) in enumerate(services, 1):
                    expected = len(DOCS) if marked and server == candidate else 0
                    result = measure(image, server, expected)
                    assert image.stat().st_mtime_ns == before
                    writer.writerow(["marked" if marked else "plain", number, order, label, len(DOCS), *result])
        finally:
            remove_fixture(parent)
