# SPDX-License-Identifier: MIT
"""Disk Bridge's fixed, single-window Finder layout for an HFS+ installer.

Only emits the records used by our disk image. This is deliberately not a
general Finder database editor. Neither input nor output includes build paths.
"""
from pathlib import Path
import plistlib
from struct import pack, pack_into, unpack_from


def check(value, reason):
    if not value:
        raise ValueError("Installer layout: " + reason)


def alias_for(mount, volume, target):
    """Create a version-2 file alias for .background/layout.tiff on this image."""
    check(target == mount / ".background" / "layout.tiff" and not target.is_symlink(),
          "background must be on the image")
    name = volume.encode("ascii")
    check(0 < len(name) < 28 and b"/" not in name and b":" not in name, "volume name")
    folder, file = target.parent.name.encode(), target.name.encode()
    parent_id, file_id = target.parent.stat().st_ino, target.stat().st_ino
    seconds = [int(p.stat().st_birthtime) + 2082844800 for p in (mount, target)]
    # Mac epoch, HFS+ volume signature, parent and file catalog identifiers.
    buf = bytearray(150)
    pack_into(">H", buf, 6, 2)
    pack_into(">28pI2sHI64pII", buf, 10, name, seconds[0], b"H+", 0,
              parent_id, file, file_id, seconds[1])
    pack_into(">hh", buf, 130, -1, -1)

    def tag(kind, data):
        buf.extend(pack(">hH", kind, len(data)))
        buf.extend(data)
        if len(data) & 1:
            buf.append(0)

    tag(0, folder)
    for kind, date in enumerate(seconds, 16):
        tag(kind, pack(">Q", date << 16))
    tag(1, pack(">I", parent_id))
    tag(2, name + b":" + folder + b":\0" + file)
    for kind, text in ((14, target.name), (15, volume)):
        encoded = text.encode("utf-16-be")
        tag(kind, pack(">H", len(encoded) // 2) + encoded)
    tag(18, b"/" + folder + b"/" + file)
    tag(19, b"/Volumes/" + name)
    tag(-1, b"")
    pack_into(">H", buf, 4, len(buf))
    return bytes(buf)


def check_alias(buf, volume):
    check(len(buf) >= 154 and unpack_from(">HHH", buf, 4) == (len(buf), 2, 0),
          "file alias header")
    tags, cursor = {}, 150
    while cursor + 4 <= len(buf):
        kind, count = unpack_from(">hH", buf, cursor)
        cursor += 4
        check(kind not in tags and cursor + count <= len(buf), "alias tag")
        tags[kind] = buf[cursor:cursor + count]
        cursor += count + (count & 1)
        if kind == -1:
            break
    check(tags.get(-1) == b"" and cursor == len(buf), "alias terminator")
    check(unpack_from(">28p", buf, 10)[0] == volume.encode() and
          unpack_from(">64p", buf, 50)[0] == b"layout.tiff" and
          tags.get(0) == b".background" and tags.get(18) == b"/.background/layout.tiff" and
          tags.get(19) == ("/Volumes/" + volume).encode(), "background target")
    for kind, text in ((14, "layout.tiff"), (15, volume)):
        check(tags.get(kind) == pack(">H", len(text)) + text.encode("utf-16-be"), "alias name")


def record(name, code, kind, value):
    key = name.encode("utf-16-be")
    size = pack(">I", len(value)) if kind == b"blob" else b""
    return pack(">I", len(key) // 2) + key + code + kind + size + value


def write_layout(mount: Path, window, view, positions):
    # The first four bytes precede the arena. Block 0 contains the allocation
    # table, block 1 the DSDB superblock and block 2 the sole B-tree leaf.
    arena = bytearray(16384)
    pack_into(">4sIII", arena, 0, b"Bud1", 2048, 2048, 2048)
    slots = [(2048, 11), (32, 5), (8192, 13)]
    pack_into(">I", arena, 2048, len(slots))
    for index, (start, order) in enumerate(slots):
        pack_into(">I", arena, 2056 + index * 4, start | order)
    cursor = 2056 + 256 * 4
    pack_into(">IB4sI", arena, cursor, 1, 4, b"DSDB", 1)
    cursor += 13
    for order in range(32):
        free = 6 <= order <= 10 or order == 12 or 14 <= order <= 30
        pack_into(">I", arena, cursor, int(free))
        cursor += 4
        if free:
            pack_into(">I", arena, cursor, 1 << order)
            cursor += 4

    records = [
        record(".", key, b"blob", plistlib.dumps(data, fmt=plistlib.FMT_BINARY))
        for key, data in ((b"bwsp", window), (b"icvp", view))
    ]
    records.extend([record(".", b"vSrn", b"long", pack(">I", 1)),
                    record(".", b"vstl", b"type", b"icnv")])
    for name in sorted(positions, key=str.casefold):
        records.append(record(name, b"Iloc", b"blob", pack(">IIQ", *positions[name], 0xffffffffffff0000)))
    page = b"".join(records)
    check(len(page) + 8 <= 4096, "too many items for the installer window")
    pack_into(">IIIII", arena, 32, 2, 0, len(records), 1, 4096)
    pack_into(">II", arena, 8192, 0, len(records))
    arena[8200:8200 + len(page)] = page
    with (mount / ".DS_Store").open("xb") as stream:
        stream.write(pack(">I", 1) + arena)


def read_layout(mount: Path):
    """Read only our bounded single-page format, also used in earlier DMGs."""
    file = mount / ".DS_Store"
    check(not file.is_symlink() and file.stat().st_size == 16388, "database size")
    data = file.read_bytes()
    check(unpack_from(">I4sIII", data) == (1, b"Bud1", 2048, 2048, 2048), "arena")
    check(unpack_from(">IIIII", data, 2052) == (3, 0, 2059, 37, 8205) and
          unpack_from(">IB4sI", data, 3084) == (1, 4, b"DSDB", 1), "block addresses")
    leaf, depth, count, pages, size = unpack_from(">IIIII", data, 36)
    check((leaf, depth, pages, size) == (2, 0, 1, 4096) and 4 <= count <= 32 and
          unpack_from(">II", data, 8196) == (0, count), "single leaf")
    cursor, result = 8204, {}

    def take(n):
        nonlocal cursor
        check(cursor + n <= 8196 + size, "record exceeds page")
        cursor += n
        return data[cursor - n:cursor]

    def number():
        return int.from_bytes(take(4), "big")

    for _ in range(count):
        name = take(2 * number()).decode("utf-16-be")
        key, kind = take(4).decode("ascii"), take(4)
        item = result.setdefault(name, {})
        check(key not in item, "duplicate record")
        if kind == b"blob":
            blob = take(number())
            if key == "Iloc":
                check(len(blob) == 16, "icon position")
                item[key] = unpack_from(">II", blob)
            else:
                check(key in ("bwsp", "icvp") and name == ".", "unexpected property")
                item[key] = plistlib.loads(blob)
        else:
            check(name == "." and (key, kind) in (("vSrn", b"long"), ("vstl", b"type")), "record type")
            item[key] = take(4)
    check(result["."].get("vstl") == b"icnv" and result["."].get("vSrn") == pack(">I", 1),
          "Finder icon view")
    return result
