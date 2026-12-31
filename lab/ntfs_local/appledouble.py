# SPDX-License-Identifier: MIT
"""AppleDouble / NTFS stream round trips on a disposable image, without mounting it."""
import hashlib
import plistlib
import struct
import zlib
from contextlib import contextmanager

from check import Client, blob, i, opaque, q, run, sample, seed, session, tools, word
from live import prep, remove_fixture

STREAM = "DiskBridge.AD.v1"
DOC = "笔记.pdf"
SIDE = "._" + DOC
PAYLOAD = b"sample document contents" * 510


def apple_double(label, fork=bytes(286), key=b"com.apple.metadata:_kMDItemUserTags"):
    """Mac OS X AppleDouble v2, one Finder tag and optional resource fork."""
    key += b"\0"
    data = plistlib.dumps([label + "\n4"], fmt=plistlib.FMT_BINARY)
    start = (120 + 11 + len(key) + 3) & ~3
    end = 3810
    assert start + len(data) <= end
    out = bytearray(end + len(fork))
    struct.pack_into(">II16sH6I", out, 0, 0x51607, 0x20000, b"Mac OS X        ",
                     2, 9, 50, end - 50, 2, end, len(fork))
    struct.pack_into(">4s4I", out, 84, b"ATTR", 0, end, start, len(data))
    struct.pack_into(">HIIHB", out, 118, 1, start, len(data), 0, len(key))
    out[131:131 + len(key)] = key
    out[start:start + len(data)] = data
    out[end:] = fork
    return bytes(out)


@contextmanager
def connection(root, mode="client"):
    with session(root, mode):
        c = Client(root)
        try:
            yield c
        finally:
            c.close()


def names(disk, folder="/"):
    listing = run(tools / "ntfsls", "-a", "-p", folder, disk).decode().splitlines()
    return set(listing) - {".", ".."}


def stream(disk, name):
    return run(tools / "ntfscat", "-n", STREAM, disk, "/" + name)


def body(disk, name):
    return run(tools / "ntfscat", disk, "/" + name)


def tree(c, folder, plus=True, limit=330):
    """Use byte-constrained pages to exercise both kinds of directory cookies."""
    cursor = 0
    found = {}
    for _ in range(512):
        page = c.call(17 if plus else 16, blob(folder) + q(cursor, 0) +
                      (i(limit, limit) if plus else i(limit)))
        assert word(page) == 1
        at = 96
        while word(page[at:]):
            ident = struct.unpack_from(">Q", page, at + 4)[0]
            name = opaque(page[at + 12:]).decode()
            assert name not in found, name
            at += 12 + len(blob(name))
            index = struct.unpack_from(">Q", page, at)[0]
            assert index > cursor
            cursor = index
            at += 8
            if plus:
                assert word(page[at:]) == word(page[at + 88:]) == 1
                handle = opaque(page[at + 92:])
                assert handle == c.lookup(folder, name)
                assert ident == struct.unpack_from(">Q", handle)[0]
                at += 92 + len(blob(handle))
            found[name] = ident
        if page[at:] == i(0, 1):
            return found
        assert page[at:] == i(0, 0) and at > 96
    raise AssertionError("directory did not terminate")


def pair(c, folder, title, metadata, content=PAYLOAD):
    main = c.make(folder, title)
    c.write(main, 0, content)
    side = c.make(folder, "._" + title)
    c.write(side, 0, metadata[:24])
    c.write(side, 24, metadata[24:])
    assert c.read(side, 0, len(metadata) + 1) == metadata
    return main, side


def check_pair(c, folder, name, meta, data=PAYLOAD):
    main = c.lookup(folder, name)
    side = c.lookup(folder, "._" + name)
    assert main != side
    assert c.read(main, 0, len(data) + 1) == data
    assert c.read(side, 0, len(meta) + 1) == meta
    assert c.read(side, 21, 123) == meta[21:144]
    assert c.read(side, len(meta), 42) == b""
    return main, side


def roundtrip(root, disk):
    meta = apple_double("first")
    with connection(root) as c:
        pair(c, c.root, DOC, meta)
    entries = names(disk)
    assert entries == {"old.bin", DOC}, ("physical namespace", entries)
    assert body(disk, DOC) == PAYLOAD and body(disk, "old.bin") == seed
    assert 0 < len(stream(disk, DOC)) <= len(meta)
    before = disk.stat().st_mtime_ns
    for mode in ("readonly", "client"):
        with connection(root, mode) as c:
            _, side = check_pair(c, c.root, DOC, meta)
            if mode == "client":
                # An exact mode replay is not a change to the packed item.
                c.call(2, blob(side) + i(1, 0o100600, 0, 0, 0, 0, 0, 0))
            listing = tree(c, c.root)
            assert listing == tree(c, c.root, False)
            assert set(listing) == {".", "..", "old.bin", DOC, SIDE}
        assert disk.stat().st_mtime_ns == before, "lookup and mode replay must not rewrite a drive"
    with connection(root) as c:
        # An exclusive create cannot shadow a projected name. Reject it
        # before starting a writer, even when the spelling differs in case.
        for name in (SIDE, SIDE.upper()):
            c.call(8, blob(c.root) + blob(name) + i(1, 0, 0, 0, 0, 0, 0), wants=17)
            c.call(9, blob(c.root) + blob(name) + i(0, 0, 0, 0, 0, 0), wants=17)
        check_pair(c, c.root, DOC, meta)
    assert disk.stat().st_mtime_ns == before
    with connection(root) as c:
        c.write(c.make(c.root, "new"), 0, PAYLOAD)
        c.call(8, blob(c.root) + blob(SIDE.upper()) + i(1, 0, 0, 0, 0, 0, 0), wants=17)
        c.call(9, blob(c.root) + blob(SIDE) + i(0, 0, 0, 0, 0, 0), wants=17)
        check_pair(c, c.root, DOC, meta)
        remove(c, c.root, "new")
    assert names(disk) == entries
    run(tools / "ntfsfix", "-n", disk)
    print("PASS one physical document, paginated Mac view, read-only and idle remounts")


def move(c, folder, src, to, dest):
    c.call(14, blob(folder) + blob(src) + blob(to) + blob(dest))


def remove(c, folder, name):
    c.call(12, blob(folder) + blob(name))


def edit_cycle(root, disk):
    first = apple_double("first")
    second = apple_double("other", b"G" * 32000)
    third = apple_double("third")
    with connection(root, "readonly") as c:
        _, side = check_pair(c, c.root, DOC, first)
        c.call(7, blob(side) + q(0) + i(1, 2) + blob(b"0"), wants=30)
    with connection(root) as c:
        main, side = check_pair(c, c.root, DOC, first)
        c.call(8, blob(c.root) + blob(SIDE) + i(1, 0, 0, 0, 0, 0, 0), wants=17)
        c.write(main, 9, b"++")
        c.write(side, 0, second[:512])
        c.write(side, 512, second[512:])
        assert side == c.lookup(c.root, SIDE)
        assert c.read(side, 0, len(second)) == second
        assert tree(c, c.root) == tree(c, c.root, False)
    assert names(disk) == {"old.bin", DOC}
    modified = PAYLOAD[:9] + b"++" + PAYLOAD[11:]
    assert body(disk, DOC) == modified
    with connection(root) as c:
        main, side = check_pair(c, c.root, DOC, second, modified)
        # Preview may replay an exact mode before the two-step cross-directory rename.
        c.call(2, blob(side) + i(1, 0o100600, 0, 0, 0, 0, 0, 0))
        folder = opaque(c.call(9, blob(c.root) + blob("编辑") + i(0, 0, 0, 0, 0, 0))[4:])
        move(c, c.root, DOC, folder, DOC)
        move(c, c.root, SIDE, folder, SIDE)
        assert check_pair(c, folder, DOC, second, modified) == (main, side)
        c.call(3, blob(c.root) + blob(SIDE), wants=2)
    assert names(disk, "/编辑") == {DOC}
    with connection(root) as c:
        folder = c.lookup(c.root, "编辑")
        _, old = check_pair(c, folder, DOC, second, modified)
        tmp = "暂存.pdf"
        pair(c, c.root, tmp, third, b"saved")
        move(c, c.root, tmp, folder, DOC)
        move(c, c.root, "._" + tmp, folder, SIDE)
        c.call(1, blob(old), wants=70)
        check_pair(c, folder, DOC, third, b"saved")
    assert names(disk, "/编辑") == {DOC}
    assert body(disk, "编辑/" + DOC) == b"saved"
    with connection(root) as c:
        folder = c.lookup(c.root, "编辑")
        _, side = check_pair(c, folder, DOC, third, b"saved")
        remove(c, folder, SIDE)
        c.call(1, blob(side), wants=70)
        c.call(3, blob(folder) + blob(SIDE), wants=2)
    assert body(disk, "编辑/" + DOC) == b"saved"
    assert STREAM.encode() not in run(tools / "ntfsinfo", "-F", "/编辑/" + DOC, disk)
    run(tools / "ntfsfix", "-n", disk)
    print("PASS partial writes, alias handles, cross-directory rename, replacement and metadata removal")


def foreign_stream(root, disk, filename, stream_name, contents):
    (root / "foreign").write_bytes(contents)
    run(tools / "ntfscp", "-N", stream_name, disk, root / "foreign", "/" + filename)


def compact(root, disk):
    """A small tag should use the document's MFT record, with no data cluster."""
    metadata = apple_double("light", b"R" * 64 + bytes(196) + b"R" * 26)
    with connection(root) as c:
        pair(c, c.root, DOC, metadata)
    raw = stream(disk, DOC)
    assert len(raw) < 340, len(raw)
    stats = run(tools / "ntfsinfo", "-F", "/" + DOC, disk)
    attribute = stats.split(STREAM.encode())[0].rsplit(b"Resident:", 1)[-1]
    assert attribute.strip().startswith(b"Yes")
    assert raw[:8] == b"DBADv001"
    assert struct.unpack_from("<I", raw, 8)[0] == len(metadata)
    combined = zlib.decompress(raw[44:])
    assert len(combined) == len(metadata) + 48 and combined[48:] == metadata

    def sealed(payload, length=len(metadata)):
        block = raw[:8] + struct.pack("<I", length) + bytes(32) + payload
        return block[:12] + hashlib.sha256(block).digest() + payload

    assert raw == sealed(raw[44:])
    for bad in (sealed(b""), sealed(raw[44:-1]), sealed(raw[44:] + b"trailing"),
                sealed(zlib.compress(combined + b"!")), sealed(zlib.compress(bytes(1 << 20))),
                sealed(zlib.compress(bytes(48) + metadata)), sealed(raw[44:], 0xffffffff)):
        foreign_stream(root, disk, DOC, STREAM, bad)
        with connection(root, "readonly") as c:
            c.call(3, blob(c.root) + blob(SIDE), wants=2)
        assert stream(disk, DOC) == bad and body(disk, DOC) == PAYLOAD
    print("PASS small tags are resident, malformed and oversized compressed inputs rejected")


def owner_binding(root, disk):
    meta = apple_double("belongs to the original")
    with connection(root) as c:
        pair(c, c.root, DOC, meta)
        # A replacement or an interrupted two-part rename can leave the old
        # sidecar next to an unrelated document with exactly the same name.
        draft = c.make(c.root, "replacement")
        c.write(draft, 0, b"different")
        move(c, c.root, "replacement", c.root, DOC)
        c.write(c.make(c.root, "._late"), 0, meta)
        c.write(c.make(c.root, "late"), 0, b"created afterwards")
        pair(c, c.root, "other", meta)
        c.write(c.make(c.root, "mismatch"), 0, b"separate")
        move(c, c.root, "._other", c.root, "._mismatch")
    assert body(disk, DOC) == b"different"
    assert {SIDE, "._late", "._mismatch"} <= names(disk), "metadata reassigned by name"
    for title in (DOC, "late", "mismatch"):
        assert body(disk, "._" + title) == meta
        assert STREAM.encode() not in run(tools / "ntfsinfo", "-F", "/" + title, disk)
    print("PASS interrupted replacement, late owner and unrelated rename cannot redirect tags")


def portable(root, disk):
    """Keep OS provenance, security information and unknown attributes interoperable."""
    keys = (b"com.apple.quarantine", b"com.apple.provenance", b"com.apple.system.Security",
            b"com.apple.decmpfs", b"com.apple.macl", b"com.apple.metadata:_kMDItemUserTagsX",
            b"org.example.custom")
    samples = {"portable-%d" % i: apple_double("sentinel", key=key) for i, key in enumerate(keys)}
    altered = bytearray(apple_double("sentinel"))
    altered[129] = 1
    samples["flags"] = bytes(altered)
    with connection(root) as c:
        for name, meta in samples.items():
            pair(c, c.root, name, meta)
    assert all("._" + name in names(disk) for name in samples), "OS metadata needs its original name"
    for name, meta in samples.items():
        assert body(disk, name) == PAYLOAD and body(disk, "._" + name) == meta
        assert STREAM.encode() not in run(tools / "ntfsinfo", "-F", "/" + name, disk)
    print("PASS security, provenance, unknown attributes and nonzero flags stay portable")


def close_cost(root, disk):
    """An unsupported companion must not trigger an extra directory scan on eject."""
    def workload(folder, prefix, contents):
        with session(folder, "client") as job:
            c = Client(folder)
            try:
                for number, meta in enumerate(contents):
                    name = prefix + str(number)
                    if number % 3 == 0:
                        pair(c, c.root, name, meta)
                        continue
                    c.write(c.make(c.root, name), 0, PAYLOAD)
                    ad = c.make(c.root, "._" + name)
                    # Attribute count and name can arrive in separate writes,
                    # including back-to-front and at single-byte boundaries.
                    cuts = (0, 118, 119, 120, 130, 131, 148, len(meta))
                    pieces = list(zip(cuts, cuts[1:]))
                    if number % 3 == 1:
                        pieces.reverse()
                    for a, b in pieces:
                        c.write(ad, a, meta[a:b])
            finally:
                c.close()
        fields = dict(field.split("=", 1) for field in job.summary.split() if "=" in field)
        return int(fields["closeReads"]), int(fields["closeBytes"])

    raw = apple_double("origin", key=b"com.apple.provenance")
    multi = bytearray(apple_double("multi"))
    struct.pack_into(">H", multi, 118, 2)
    # Fresh, identical volumes and equal name lengths keep the journal
    # readback workload constant. Dot-prefixed owners are never candidates.
    other = apple_double("origin", key=b"com.apple.metadata:_kMDItemUserTagZ")
    items = [raw, bytes(multi), other, raw] * 3
    control = prep()
    try:
        sample(control)
        baseline = workload(control, ".ignore-", items)
    finally:
        remove_fixture(control)
    actual = workload(root, "visible-", items)
    assert actual == baseline, ("extra close I/O on portable-only volume", actual, baseline)
    for number, content in enumerate(items):
        assert body(disk, "._visible-" + str(number)) == content
    print("PASS portable-only close matches baseline", baseline)


def create_cost(root, disk):
    """One owner-record check is enough. Building the directory twice is unnecessary."""
    data = apple_double("origin", key=b"com.apple.provenance")
    titles = ["visible-" + str(n) for n in range(21)]

    def workload(folder, prefix):
        with session(folder, "client") as job:
            c = Client(folder)
            try:
                for name in titles:
                    c.write(c.make(c.root, name), 0, PAYLOAD)
                    c.write(c.make(c.root, prefix + name), 0, data)
            finally:
                c.close()
        fields = dict(field.split("=", 1) for field in job.summary.split() if "=" in field)
        return int(fields["deviceReads"]), int(fields["deviceBytes"])

    control = prep()
    try:
        sample(control)
        base_reads, base_bytes = workload(control, ".-")
    finally:
        remove_fixture(control)
    reads, size = workload(root, "._")
    # Stage::readSource serves each 1 KiB record from a 4 KiB edit page.
    # An adjacent allocation often reuses that page without a second read.
    assert reads <= base_reads + len(titles), (base_reads, reads)
    assert size <= base_bytes + 4096 * len(titles), (base_bytes, size)
    assert names(disk) == {"old.bin", *titles, *("._" + name for name in titles)}
    assert body(disk, "._" + titles[-1]) == data
    print("PASS one directory scan on companion creation", reads - base_reads, size - base_bytes)


def fragmented_tables(root, disk):
    # No partial write can approve a companion. Only a complete, current
    # on-disk table is eligible. Recognized nonportable writes opt out early.
    valid = apple_double("tags")
    foreign = apple_double("tags", key=b"com.apple.provenance")
    invalid = bytearray(valid)
    invalid[146] ^= 1  # same key length, different name
    keys = ("split-valid", "split-invalid", "late-edit", "was-foreign", "changed-key")
    with connection(root) as c:
        for title in keys:
            c.write(c.make(c.root, title), 0, PAYLOAD)
            ad = c.make(c.root, "._" + title)
            if title.startswith("split-"):
                data = valid if title == "split-valid" else invalid
                cuts = [0, 24, 116, 117, 119, 120, 129, 131, 139, 167, len(data)]
                for a, b in zip(cuts, cuts[1:]):
                    c.write(ad, a, bytes(data[a:b]))
            elif title == "late-edit":
                c.write(ad, 0, valid)
                c.write(ad, 146, bytes(invalid[146:147]))
            else:
                other = foreign if title == "was-foreign" else invalid
                c.write(ad, 0, bytes(other))
                c.write(ad, 0, valid)
    expected = {key: bytes(invalid) if key in ("split-invalid", "late-edit") else valid for key in keys}
    listing = names(disk)
    assert "._split-valid" not in listing
    for title in keys[1:]:
        assert "._" + title in listing, title
        assert body(disk, "._" + title) == expected[title]
    with connection(root, "readonly") as c:
        for title, content in expected.items():
            check_pair(c, c.root, title, content)
    print("PASS split writes, late edits and overwritten unsupported metadata")


def read_cost(root, disk):
    """Attribute reads and short fragments of one handle should decode its stream once."""
    fork = hashlib.shake_256(b"random test fork").digest(32000)
    raw, other = apple_double("left", fork), apple_double("right", fork)
    with connection(root) as c:
        pair(c, c.root, "left", raw)
        pair(c, c.root, "right", other)
    assert names(disk) == {"old.bin", "left", "right"}
    before = disk.stat().st_mtime_ns

    def read_parts(count):
        with session(root, "readonly") as job:
            c = Client(root)
            try:
                handle = c.lookup(c.root, "._left")
                for n in range(count):
                    offset = n * 2113
                    c.call(1, blob(handle))
                    assert c.read(handle, offset, 514) == raw[offset:offset + 514]
            finally:
                c.close()
        fields = dict(field.split("=", 1) for field in job.summary.split() if "=" in field)
        return int(fields["deviceReads"]), int(fields["deviceBytes"])

    lookup, once, many = read_parts(0), read_parts(1), read_parts(16)
    assert lookup == once == many, ("repeated reads of the same metadata", lookup, once, many)
    assert disk.stat().st_mtime_ns == before
    with connection(root) as c:
        left = c.lookup(c.root, "._left")
        right = c.lookup(c.root, "._right")
        for f, data in ((left, raw), (right, other), (left, raw)):
            assert c.read(f, 0, len(data)) == data
        c.write(left, 4000, b"After")
        changed = raw[:4000] + b"After" + raw[4005:]
        assert c.read(left, 0, len(raw)) == changed
        assert c.read(right, 0, len(other)) == other
    with connection(root, "readonly") as c:
        check_pair(c, c.root, "left", changed)
        check_pair(c, c.root, "right", other)
    print("PASS repeated reads, alternate handles, edit and reopen", once)


def matching_origin(root, disk):
    """An explicit replace may already carry an independent copy of the same stream."""
    zone = "Zone.Identifier"
    mark = b"[ZoneTransfer]\r\nZoneId=3\r\nHostUrl=https://example.invalid/file\r\n"
    large = mark + b"A" * (65536 - len(mark))
    pairs = {"short": (mark, mark), "limit": (large, large),
             "diff": (large, large[:-1] + b"B"), "excess": (large + b"X", large + b"X"),
             "extra": (mark, mark)}
    with connection(root) as c:
        for title in pairs:
            c.write(c.make(c.root, title), 0, b"original")
            c.write(c.make(c.root, "draft-" + title), 0, b"revision")
    for title, (old, new) in pairs.items():
        foreign_stream(root, disk, title, zone, old)
        foreign_stream(root, disk, "draft-" + title, zone, new)
    foreign_stream(root, disk, "draft-extra", "Other.Data", b"unrelated")
    good = {"short", "limit"}
    with connection(root) as c:
        for title in pairs:
            c.call(14, blob(c.root) + blob("draft-" + title) + blob(c.root) + blob(title),
                   wants=0 if title in good else 10004)
    listing = names(disk)
    for title, (old, new) in pairs.items():
        assert body(disk, title) == (b"revision" if title in good else b"original")
        assert run(tools / "ntfscat", "-n", zone, disk, "/" + title) == old
        draft = "draft-" + title
        if title in good:
            assert draft not in listing
        else:
            assert body(disk, draft) == b"revision"
            assert run(tools / "ntfscat", "-n", zone, disk, "/" + draft) == new
    assert run(tools / "ntfscat", "-n", "Other.Data", disk, "/draft-extra") == b"unrelated"
    run(tools / "ntfsfix", "-n", disk)
    print("PASS identical origin, size boundaries, byte conflicts and additional streams")


def keep_origin(root, disk, *, packed=True):
    zone = "Zone.Identifier"
    mark = b"[ZoneTransfer]\r\nZoneId=3\r\nHostUrl=https://example.invalid/sample.pdf\r\n"
    marks = {"short.pdf": mark, "long.pdf": mark + b"X" * 8192}
    conflicts = {"source.pdf": (zone, b"second origin"),
                 "case.pdf": (zone.lower(), mark),
                 "different.pdf": ("Other.Data", b"separate data")}
    with connection(root) as c:
        for name in [*marks, *conflicts]:
            c.write(c.make(c.root, name), 0, PAYLOAD)
            c.write(c.make(c.root, "save-" + name), 0, b"new content")
    for name in [*marks, *conflicts]:
        foreign_stream(root, disk, name, zone, marks.get(name, mark))
    for name, (ads, data) in conflicts.items():
        foreign_stream(root, disk, "save-" + name, ads, data)
    with connection(root) as c:
        for name in marks:
            move(c, c.root, "save-" + name, c.root, name)
        for name in conflicts:
            c.call(14, blob(c.root) + blob("save-" + name) + blob(c.root) + blob(name), wants=10004)
    for name, data in marks.items():
        assert body(disk, name) == b"new content"
        assert run(tools / "ntfscat", "-n", zone, disk, "/" + name) == data
        assert "save-" + name not in names(disk)
    for name, (ads, data) in conflicts.items():
        assert body(disk, name) == PAYLOAD and body(disk, "save-" + name) == b"new content"
        assert run(tools / "ntfscat", "-n", zone, disk, "/" + name) == mark
        assert run(tools / "ntfscat", "-n", ads, disk, "/save-" + name) == data
    meta = apple_double("tag on a download")
    with connection(root) as c:
        for name in marks:
            c.write(c.make(c.root, "._" + name), 0, meta)
    listing = names(disk)
    for name in marks:
        assert ("._" + name in listing) != packed, ("unexpected companion storage", name)
        if not packed:
            assert body(disk, "._" + name) == meta
            assert STREAM.encode() not in run(tools / "ntfsinfo", "-F", "/" + name, disk)
    with connection(root) as c:
        for name in marks:
            check_pair(c, c.root, name, meta, b"new content")
            draft = "save-" + name
            pair(c, c.root, draft, apple_double("edited"))
            move(c, c.root, draft, c.root, name)
            move(c, c.root, "._" + draft, c.root, "._" + name)
    for name, data in marks.items():
        assert body(disk, name) == PAYLOAD and (("._" + name in names(disk)) != packed)
        assert run(tools / "ntfscat", "-n", zone, disk, "/" + name) == data
    with connection(root, "readonly") as c:
        for name in marks:
            check_pair(c, c.root, name, apple_double("edited"))
    # A document app may stage its save in another directory on this
    # volume. Matching file permissions, not directory names, govern access.
    with connection(root) as c:
        folder = opaque(c.call(9, blob(c.root) + blob("staging") + i(0, 0, 0, 0, 0, 0))[4:])
        pair(c, folder, "draft.pdf", meta, b"second revision")
        move(c, folder, "draft.pdf", c.root, "long.pdf")
        move(c, folder, "._draft.pdf", c.root, "._long.pdf")
    assert body(disk, "long.pdf") == b"second revision"
    assert run(tools / "ntfscat", "-n", zone, disk, "/long.pdf") == marks["long.pdf"]
    with connection(root, "readonly") as c:
        check_pair(c, c.root, "long.pdf", meta, b"second revision")
    # A sequence of separate renames can also be an intentional move and
    # reuse of the old name. NFSv3 gives no proof the two files are related.
    # In particular, do not leak an origin URL to an unrelated document.
    with connection(root) as c:
        move(c, c.root, "short.pdf", c.root, "moved.pdf")
        move(c, c.root, "._short.pdf", c.root, "._moved.pdf")
        draft = c.make(c.root, "new.pdf")
        c.write(draft, 0, b"unrelated")
        move(c, c.root, "new.pdf", c.root, "short.pdf")
    assert body(disk, "short.pdf") == b"unrelated"
    assert run(tools / "ntfscat", "-n", zone, disk, "/moved.pdf") == mark
    assert zone.encode() not in run(tools / "ntfsinfo", "-F", "/short.pdf", disk)
    assert STREAM.encode() not in run(tools / "ntfsinfo", "-F", "/short.pdf", disk)
    with connection(root, "readonly") as c:
        check_pair(c, c.root, "moved.pdf", apple_double("edited"))
        c.call(3, blob(c.root) + blob("._short.pdf"), wants=2)
    run(tools / "ntfsfix", "-n", disk)
    print("PASS replacement preserves resident and nonresident Windows origin, rejects conflicts")


def guardrails(root, disk):
    real = apple_double("foreign")
    # Seed a visible pair using another implementation. Mounting or editing
    # this existing companion must never silently migrate it behind the user.
    (root / "other").write_bytes(real)
    run(tools / "ntfscp", disk, root / "other", "/._old.bin")
    cases = {"plain": b"X" * 4096, "bad": bytes(4096), "orphan": real,
             "huge": apple_double("big", bytes(65537)), ".DS_Store": real}
    for field in (0, 4, 8, 24, 28, 32, 37, 41, 45, 48, 84, 94, 99, 101, 118, 120, 125, 130):
        altered = bytearray(real)
        altered[field] ^= 0xff
        cases["bad-%d" % field] = bytes(altered)
    foreign = {"shadow": STREAM, "case": STREAM.upper(), "origin": "ThirdParty.Metadata"}
    external = b"preserve this Windows stream"
    with connection(root) as c:
        original = c.lookup(c.root, "._old.bin")
        c.write(original, 84, real[84:88])
        for name, data in cases.items():
            if name == "orphan":
                f = c.make(c.root, "._" + name)
                c.write(f, 0, data)
            else:
                pair(c, c.root, name, data)
        for name in foreign:
            c.write(c.make(c.root, name), 0, PAYLOAD)
    for name, ads in foreign.items():
        foreign_stream(root, disk, name, ads, external)
    with connection(root) as c:
        for name in foreign:
            c.write(c.make(c.root, "._" + name), 0, real)
            c.write(c.lookup(c.root, name), 0, PAYLOAD[:100])
    for name, ads in foreign.items():
        assert run(tools / "ntfscat", "-n", ads, disk, "/" + name) == external
        assert body(disk, name) == PAYLOAD and body(disk, "._" + name) == real
    assert body(disk, "old.bin") == seed and body(disk, "._old.bin") == real
    for name, data in cases.items():
        assert body(disk, "._" + name) == data, name
    with connection(root) as c:
        temporary = c.make(c.root, "draft")
        c.write(temporary, 0, b"draft")
        for name in foreign:
            c.call(14, blob(c.root) + blob("draft") + blob(c.root) + blob(name), wants=10004)
            assert c.read(c.lookup(c.root, name), 0, len(PAYLOAD)) == PAYLOAD
            assert c.read(temporary, 0, 5) == b"draft"
    for name, ads in foreign.items():
        assert run(tools / "ntfscat", "-n", ads, disk, "/" + name) == external
    run(tools / "ntfsfix", "-n", disk)
    print("PASS older pair, unknown ._ contents, malformed headers, oversized and foreign streams")


def damaged(root, disk):
    meta = apple_double("demo")
    with connection(root) as c:
        pair(c, c.root, DOC, meta)
    good = stream(disk, DOC)
    for at in (0, 8, 12, 16, 24, 72, 104, len(good) - 1):
        bad = bytearray(good)
        bad[at] ^= 255
        foreign_stream(root, disk, DOC, STREAM, bad)
        with connection(root) as c:
            c.call(3, blob(c.root) + blob(SIDE), wants=2)
            assert SIDE not in tree(c, c.root)
        assert stream(disk, DOC) == bad and body(disk, DOC) == PAYLOAD
    foreign_stream(root, disk, DOC, STREAM, good)
    # A physical name always wins. Never shadow it or append a duplicate.
    (root / "collision").write_bytes(b"user authored")
    run(tools / "ntfscp", disk, root / "collision", "/" + SIDE)
    with connection(root) as c:
        check_pair(c, c.root, DOC, b"user authored")
        assert set(tree(c, c.root)) == {".", "..", "old.bin", DOC, SIDE}
    assert stream(disk, DOC) == good
    run(tools / "ntfsfix", "-n", disk)
    print("PASS damaged streams and real-name conflicts are preserved")


if __name__ == "__main__":
    for cases in ((roundtrip, edit_cycle), (guardrails,), (damaged,), (compact,),
                  (owner_binding,), (keep_origin,), (matching_origin,), (portable, fragmented_tables),
                  (close_cost,), (create_cost,), (read_cost,)):
        root = prep()
        try:
            disk = sample(root)
            for test in cases:
                test(root, disk)
        finally:
            remove_fixture(root)
