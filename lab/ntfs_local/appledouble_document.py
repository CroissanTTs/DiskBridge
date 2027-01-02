# SPDX-License-Identifier: MIT
"""Optional local AppKit saves, then offline NTFS request replay. No system mount."""
import os
from pathlib import Path
import plistlib
import subprocess
import sys

from appledouble import (blob, body, check_pair, connection, foreign_stream, i, move, names, opaque, pair,
                         prep, q, remove, remove_fixture, run, sample, seed, tools)
from appledouble_native import metadata, PACK, TAG, UNPACK
from whole import check_file

DOC = "DiskBridge-Test.pdf"
SIDE = "._" + DOC
ZONE = "Zone.Identifier"
ORIGIN = b"[ZoneTransfer]\r\nZoneId=3\r\nHostUrl=https://example.invalid/fixture.pdf\r\n"


def make_versions(root):
    helper = root / "document-fixture"
    source = Path(__file__).resolve().with_name("DocumentFixture.swift")
    try:
        run("/usr/bin/xcrun", "swiftc", "-parse-as-library", "-swift-version", "6",
            "-warnings-as-errors", source, "-o", helper)
        print(run(helper, cwd=root).decode().strip())
    except subprocess.CalledProcessError as error:
        sys.stderr.buffer.write(error.stderr)
        raise
    versions = []
    for number in range(3):
        pdf = root / "Versions" / f"{number}.pdf"
        carrier = root / f"{number}.ad"
        metadata(pdf, carrier, PACK)
        data, side = pdf.read_bytes(), carrier.read_bytes()
        assert data.startswith(b"%PDF-") and len(data) < 262144
        assert TAG.encode() in side and b"org.diskbridge.testnote" in side
        assert len(side) <= 65536
        versions.append((data, side))
    assert len({data for data, _ in versions}) == len(versions)
    return versions


def change(c, mode, previous, revision, number):
    main, companion = check_pair(c, c.root, DOC, previous[1], previous[0])
    if mode == "in-place":
        for handle, old, new in zip((main, companion), previous, revision):
            c.write(handle, 0, new)
            if len(new) < len(old):
                c.call(2, blob(handle) + i(0, 0, 0, 1) + q(len(new)) + i(0, 0, 0))
    elif mode == "unrelated":
        for name in (DOC, SIDE):
            move(c, c.root, name, c.root, name + str(number))
        pair(c, c.root, DOC, revision[1], revision[0])
    else:
        directory = "draft"
        folder = opaque(c.call(9, blob(c.root) + blob(directory) + i(1, 0o700, 0, 0, 0, 0, 0))[4:])
        pair(c, folder, DOC, revision[1], revision[0])
        if mode == "backup":
            for name in (DOC, SIDE):
                move(c, c.root, name, c.root, name + ".bak")
        for name in (DOC, SIDE):
            move(c, folder, name, c.root, name)
        c.call(13, blob(c.root) + blob(directory))
        if mode == "backup":
            check_pair(c, c.root, DOC + ".bak", previous[1], previous[0])
            for name in (DOC, SIDE):
                remove(c, c.root, name + ".bak")
    check_pair(c, c.root, DOC, revision[1], revision[0])


def replay(root, versions, mode, *, system):
    disk = sample(root)
    with connection(root) as client:
        pair(client, client.root, DOC, versions[0][1], versions[0][0])
    foreign_stream(root, disk, DOC, ZONE, ORIGIN)
    expected = {"old.bin", DOC, SIDE}
    missing = 0
    for number in (1, 2):
        data, side = versions[number]
        with connection(root) as client:
            change(client, mode, versions[number - 1], versions[number], number)
        if mode == "unrelated":
            expected.update((DOC + str(number), SIDE + str(number)))
        assert names(disk) == expected
        assert body(disk, "old.bin") == seed
        check_file(disk, "/" + DOC, data, False)
        check_file(disk, "/" + SIDE, side, True, system=system)
        origin = ZONE.encode() in run(tools / "ntfsinfo", "-F", "/" + DOC, disk)
        if origin:
            assert run(tools / "ntfscat", "-n", ZONE, disk, "/" + DOC) == ORIGIN
        if mode == "unrelated":
            assert not origin
            assert run(tools / "ntfscat", "-n", ZONE, disk, "/" + DOC + "1") == ORIGIN
        elif mode != "backup":
            assert origin
        # A missing origin in the multi-rename path is a known limitation.
        # Report it explicitly without requiring it to stay broken.
        before = disk.stat().st_mtime_ns
        with connection(root, "readonly") as client:
            main, companion = check_pair(client, client.root, DOC, side, data)
            pdf = root / f"reopened-{number}.pdf"
            carrier = root / f"reopened-{number}.ad"
            pdf.write_bytes(client.read(main, 0, len(data)))
            carrier.write_bytes(client.read(companion, 0, len(side)))
        metadata(carrier, pdf, UNPACK)
        assert pdf.read_bytes() == data
        tags = bytes.fromhex(run("/usr/bin/xattr", "-px", TAG, pdf).decode())
        assert plistlib.loads(tags) == ["文件标签\n4"]
        assert run("/usr/bin/xattr", "-p", "org.diskbridge.testnote", pdf).rstrip() == b"test note"
        run(tools / "ntfsfix", "-n", disk)
        assert disk.stat().st_mtime_ns == before
        lost = mode == "backup" and not origin
        missing += int(lost)
        result = "LIMIT" if lost else "PASS"
        print(result, mode, number, "PDF and attributes verified, Windows origin present", origin)
    return missing


if __name__ == "__main__":
    if set(sys.argv[2:]) - {"--require-origin", "--production"} or "DBPROOF_STORAGE_ROOT" in os.environ:
        raise SystemExit("Use a local service, optional --production / --require-origin and default local storage")
    output = prep()
    try:
        versions = make_versions(output)
    finally:
        remove_fixture(output)
    losses = 0
    for mode in ("in-place", "direct", "unrelated", "backup"):
        output = prep()
        try:
            losses += replay(output, versions, mode, system="--production" in sys.argv[2:])
        finally:
            remove_fixture(output)
    print("OVERALL 8 PDFs and attributes verified, Windows origin losses", losses)
    if losses and "--require-origin" in sys.argv[2:]:
        raise SystemExit(2)
