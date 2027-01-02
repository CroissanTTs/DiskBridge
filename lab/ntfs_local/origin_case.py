# SPDX-License-Identifier: MIT
"""Protected Mac companions and safe single-rename replacements on NTFS images."""
from struct import pack

from appledouble import (PAYLOAD, STREAM, apple_double, blob, body, check_pair, connection, foreign_stream,
                         keep_origin, matching_origin, move, names, pair, prep, remove, remove_fixture,
                         run, sample, tools)
from appledouble_native import portable_fixture
from whole import check_file


def ordinary_files(root, disk):
    keep_origin(root, disk, packed=False)
    for path in ("long.pdf", "moved.pdf"):
        expected = apple_double("edited" if path == "moved.pdf" else "tag on a download")
        check_file(disk, "/._" + path, expected, True, system=True)
        assert STREAM.encode() not in run(tools / "ntfsinfo", "-F", "/" + path, disk)
    print("PASS real companions survive direct replacement, staging and rename without packing")


def finder_files(root, disk):
    # Manufacture only the recognisable Finder allocator header, no real paths.
    store = pack(">I4sIII", 1, b"Bud1", 4096, 2048, 4096).ljust(6148, b"\0")
    companion = apple_double("Finder")
    marker = "DiskBridge.Finder.v1"
    with connection(root) as c:
        pair(c, c.root, ".DS_Store", companion, store)
        c.write(c.make(c.root, "._notes"), 0, b"personal")
    for key, content in ((".DS_Store", store), ("._.DS_Store", companion)):
        check_file(disk, "/" + key, content, True, system=True)
        stamp = run(tools / "ntfscat", "-n", marker, disk, "/" + key)
        assert len(stamp) == 24 and stamp.startswith(b"DBFM\x01")
    check_file(disk, "/._notes", b"personal", False)
    with connection(root) as c:
        check_pair(c, c.root, ".DS_Store", companion, store)
        c.write(c.lookup(c.root, ".DS_Store"), 0, store)
        pair(c, c.root, "stage", apple_double("New"), store)
        move(c, c.root, "stage", c.root, ".DS_Store")
        move(c, c.root, "._stage", c.root, "._.DS_Store")
        move(c, c.root, "._.DS_Store", c.root, "plain")
        remove(c, c.root, ".DS_Store")
    assert names(disk) == {"old.bin", "._notes", "plain"}
    check_file(disk, "/plain", apple_double("New"), False)
    assert marker.encode() not in run(tools / "ntfsinfo", "-F", "/plain", disk)
    print("PASS Finder stores, two NTFS attributes, deliberate unhide on rename and original bytes")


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
    check_file(disk, "/._old", apple_double("original"), True, system=True)
    check_file(disk, "/._new", apple_double("revised"), True, system=True)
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
    for case in (finder_files, ordinary_files, matching_origin, portable_fixture, unsupported_target, diskbridge_metadata):
        root = prep()
        try:
            disk = sample(root)
            case(root, disk)
            run(tools / "ntfsfix", "-n", disk)
        finally:
            remove_fixture(root)
