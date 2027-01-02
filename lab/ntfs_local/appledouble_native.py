# SPDX-License-Identifier: MIT
"""Use macOS copyfile and a second NTFS client. No volume mounts or GUI permissions."""
import ctypes
import os
import plistlib
from pathlib import Path
import sys

import check
from appledouble import (apple_double, blob, body, check_pair, connection, foreign_stream,
                         move, names, pair, prep, remove_fixture, run, sample, stream, tools)
from whole import check_file

# Darwin <copyfile.h>. All inputs are manufactured by this test.
XATTR = 1 << 2
NOFOLLOW = (1 << 18) | (1 << 19)
PACK, UNPACK = 1 << 22, 1 << 23
TAG = "com.apple.metadata:_kMDItemUserTags"
COPY = ctypes.CDLL(None, use_errno=True).copyfile
COPY.argtypes = (ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p, ctypes.c_uint32)
COPY.restype = ctypes.c_int


def metadata(source, destination, flag):
    if COPY(os.fsencode(source), os.fsencode(destination), None, XATTR | NOFOLLOW | flag):
        error = ctypes.get_errno()
        raise OSError(error, os.strerror(error))


def portable_fixture(root, disk, *, system=True):
    """A native AppleDouble with a non-Finder attribute must keep its original name."""
    source = root / "template"
    source.write_bytes(b"example")
    run("/usr/bin/xattr", "-w", "org.diskbridge.sample", "portable", source)
    companion = root / "portable.bin"
    metadata(source, companion, PACK)
    packed = companion.read_bytes()
    assert packed[:8] == bytes.fromhex("0005160700020000")
    with connection(root) as c:
        pair(c, c.root, "portable.txt", packed, source.read_bytes())
    check_file(disk, "/._portable.txt", packed, True, system=system)
    check_file(disk, "/portable.txt", source.read_bytes(), False)
    # A staged copy may carry its own copy of the Windows download stream.
    # A second, unrelated document can carry identical Mac metadata as well.
    marker = b"[ZoneTransfer]\r\nZoneId=3\r\nHostUrl=https://example.invalid/template\r\n"
    zone = "Zone.Identifier"
    revision = b"edited"
    tags = plistlib.dumps(["文稿\n4"], fmt=plistlib.FMT_BINARY)
    run("/usr/bin/xattr", "-wx", TAG, tags.hex(), source)
    saved = root / "tagged.bin"
    metadata(source, saved, PACK)
    data = saved.read_bytes()
    with connection(root) as c:
        pair(c, c.root, "draft.txt", data, revision)
    for name in ("portable.txt", "draft.txt"):
        foreign_stream(root, disk, name, zone, marker)
    with connection(root) as c:
        move(c, c.root, "draft.txt", c.root, "portable.txt")
        move(c, c.root, "._draft.txt", c.root, "._portable.txt")
    check_file(disk, "/._portable.txt", data, True, system=system)
    check_file(disk, "/portable.txt", revision, False)
    assert run(tools / "ntfscat", "-n", zone, disk, "/portable.txt") == marker
    with connection(root) as c:
        check_pair(c, c.root, "portable.txt", data, revision)
        move(c, c.root, "portable.txt", c.root, "kept.txt")
        move(c, c.root, "._portable.txt", c.root, "._kept.txt")
        pair(c, c.root, "portable.txt", data, b"unrelated")
    assert run(tools / "ntfscat", "-n", zone, disk, "/kept.txt") == marker
    assert zone.encode() not in run(tools / "ntfsinfo", "-F", "/portable.txt", disk)
    check_file(disk, "/._portable.txt", data, True, system=system)
    check_file(disk, "/._kept.txt", data, True, system=system)
    recovered = root / "recovered.txt"
    recovered.write_bytes(body(disk, "kept.txt"))
    saved.write_bytes(body(disk, "._kept.txt"))
    metadata(saved, recovered, UNPACK)
    assert bytes.fromhex(run("/usr/bin/xattr", "-px", TAG, recovered).decode()) == tags
    assert run("/usr/bin/xattr", "-p", "org.diskbridge.sample", recovered).rstrip() == b"portable"
    assert recovered.read_bytes() == revision
    print("PASS native tags and app metadata survive replacement without leaking the old origin")


def edit_and_reopen(root, disk, reference):
    documents = {"工作.txt": ("project", b"resource" * 4000),
                 "Notes.txt": ("笔记", bytes(286))}
    newer = root / "new-version"
    newer.write_bytes(b"changed by another NTFS implementation\n" * 135)
    with connection(root) as c:
        for name, (tag, fork) in documents.items():
            pair(c, c.root, name, apple_double(tag, fork))
    stored = {name: stream(disk, name) for name in documents}
    for name in documents:
        run(tools / "ntfscp", disk, newer, "/" + name)
        assert body(disk, name) == newer.read_bytes() and stream(disk, name) == stored[name]

    # This is a normal NTFS rename by a client unaware of this experiment.
    # It does not emulate Windows applications' choice of save methods.
    original = check.server
    try:
        check.server = reference.resolve(strict=True)
        with connection(root) as c:
            for name in documents:
                c.call(3, blob(c.root) + blob("._" + name), wants=2)
                move(c, c.root, name, c.root, "new-" + name)
    finally:
        check.server = original
    entries = names(disk)
    for name in documents:
        renamed = "new-" + name
        assert renamed in entries and "._" + renamed not in entries
        assert stream(disk, renamed) == stored[name]
        assert body(disk, renamed) == newer.read_bytes()
    before = disk.stat().st_mtime_ns
    with connection(root, "readonly") as c:
        for name, (tag, fork) in documents.items():
            raw = apple_double(tag, fork)
            main, side = check_pair(c, c.root, "new-" + name, raw, newer.read_bytes())
            receipt = root / ("packed-" + name)
            receipt.write_bytes(c.read(side, 0, len(raw)))
            assert receipt.read_bytes() == raw
            dest = root / ("reopened-" + name)
            dest.write_bytes(c.read(main, 0, newer.stat().st_size))
            metadata(receipt, dest, UNPACK)
            tags = bytes.fromhex(run("/usr/bin/xattr", "-px", TAG, dest).decode())
            assert plistlib.loads(tags) == [tag + "\n4"]
            assert (dest / "..namedfork" / "rsrc").read_bytes() == fork
            assert dest.read_bytes() == newer.read_bytes()
            print("PASS independent write, rename, native readback of tags and", len(fork), "fork bytes")
    run(tools / "ntfsfix", "-n", disk)
    assert disk.stat().st_mtime_ns == before


if __name__ == "__main__":
    root = prep()
    try:
        disk = sample(root)
        portable_fixture(root, disk, system=False)  # Experimental packing engine.
        edit_and_reopen(root, disk, Path(sys.argv[2]))
    finally:
        remove_fixture(root)
