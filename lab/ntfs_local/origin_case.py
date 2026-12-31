# SPDX-License-Identifier: MIT
"""Ordinary hidden Mac companions and safe single-rename replacements on NTFS images."""
from struct import pack

from appledouble import (PAYLOAD, STREAM, apple_double, blob, body, connection, foreign_stream,
                         keep_origin, matching_origin, names, pair, prep, remove_fixture, run, sample, tools)
from appledouble_native import portable_fixture
from whole import check_file


def ordinary_files(root, disk):
    keep_origin(root, disk, packed=False)
    for path in ("long.pdf", "moved.pdf"):
        expected = apple_double("edited" if path == "moved.pdf" else "tag on a download")
        check_file(disk, "/._" + path, expected, True)
        assert STREAM.encode() not in run(tools / "ntfsinfo", "-F", "/" + path, disk)
    print("PASS real companions survive direct replacement, staging and rename without packing")


def unsupported_target(root, disk):
    # Even a valid origin does not permit discarding a second NTFS stream.
    zone = "Zone.Identifier"
    mark = b"[ZoneTransfer]\r\nZoneId=3\r\n"
    app = "Application.Data"
    with connection(root) as c:
        pair(c, c.root, "old", apple_double("original"))
        pair(c, c.root, "new", apple_double("revised"), b"revision")
    foreign_stream(root, disk, "old", zone, mark)
    foreign_stream(root, disk, "old", app, b"preserve")
    with connection(root) as c:
        c.call(14, blob(c.root) + blob("new") + blob(c.root) + blob("old"), wants=10004)
    assert body(disk, "old") == PAYLOAD and body(disk, "new") == b"revision"
    for name, content in ((zone, mark), (app, b"preserve")):
        assert run(tools / "ntfscat", "-n", name, disk, "/old") == content
    check_file(disk, "/._old", apple_double("original"), True)
    check_file(disk, "/._new", apple_double("revised"), True)
    print("PASS extra target stream blocks replacement without discarding either document")


def diskbridge_metadata(root, disk):
    """A native DBXA attribute stream can coexist with an independent Windows marker."""
    def metadata(value, key=b"org.example"):
        return b"DBXA" + pack("<HHHI", 1, 1, len(key), len(value)) + key + value

    mac, zone = "DiskBridge.Mac.v1", "Zone.Identifier"
    mark = b"[ZoneTransfer]\r\nZoneId=3\r\n"
    small = metadata(b"*")
    large = metadata(b"x" * 8192)
    finder = b"com.apple.FinderInfo"
    empty_info = metadata(bytes(32), finder)
    ok = {"legacy": ({mac: small}, {}),
          ".DS_Store": ({mac: empty_info}, {}),
          "._.DS_Store": ({mac: empty_info}, {}),
          "both": ({mac: large, zone: mark}, {}),
          "partial": ({mac: large, zone: mark}, {mac: large}),
          "match": ({mac: small, zone: mark}, {zone: mark, mac: small})}
    blocked = {"conflict": ({zone: mark, mac: large}, {mac: large[:-1] + b"y"}),
               "._marked": ({mac: empty_info, zone: mark}, {}),
               "._custom": ({mac: small}, {}),
               "info": ({mac: metadata(bytes(31) + b"x", finder)}, {}),
               "length": ({mac: metadata(bytes(31), finder)}, {}),
               "case": ({mac.lower(): small}, {}),
               "fork": ({mac: metadata(b"old resources", b"com.apple.ResourceFork")}, {}),
               "unknown": ({mac: small, zone: mark, "Other.Data": b"keep"}, {}),
               "malformed": ({mac: small[:-1]}, {})}
    cases = {**ok, **blocked}
    with connection(root) as c:
        for key in cases:
            c.write(c.make(c.root, key), 0, b"original")
            c.write(c.make(c.root, "draft-" + key), 0, b"revision")
    for key, (old, new) in cases.items():
        for path, streams in ((key, old), ("draft-" + key, new)):
            for name, value in streams.items():
                foreign_stream(root, disk, path, name, value)
    with connection(root) as c:
        for key in cases:
            c.call(14, blob(c.root) + blob("draft-" + key) + blob(c.root) + blob(key),
                   wants=0 if key in ok else 5 if key == "malformed" else 10004)
    listing = names(disk)
    for key, (old, new) in cases.items():
        assert body(disk, key) == (b"revision" if key in ok else b"original")
        assert ("draft-" + key in listing) == (key in blocked)
        if key in blocked:
            assert body(disk, "draft-" + key) == b"revision"
        for path, streams in ((key, old), ("draft-" + key, new if key in blocked else {})):
            for name, value in streams.items():
                assert run(tools / "ntfscat", "-n", name, disk, "/" + path) == value
    print("PASS legacy attributes, mixed streams, conflicts, resource fork and malformed data")


if __name__ == "__main__":
    for case in (ordinary_files, matching_origin, portable_fixture, unsupported_target, diskbridge_metadata):
        root = prep()
        try:
            disk = sample(root)
            case(root, disk)
            run(tools / "ntfsfix", "-n", disk)
        finally:
            remove_fixture(root)
