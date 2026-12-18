"""Negative tests limited to fresh, detached, private regular image files."""

from pathlib import Path
import hashlib
import os
import secrets
import shutil
import stat
import sys
import tempfile

from attached import OUT, SIZE, ready, run, require, images, session, read_only_barrier


def require_private(base, image, expected, attachments):
    require(
        image.parent.parent == base
        and image.parent.name.startswith("finder-lab-")
        and image.name == "test.ntfs"
        and image.resolve() == image
        and image.is_file()
        and expected.st_size == SIZE
        and stat.S_ISREG(expected.st_mode)
        and expected.st_nlink == 1
        and expected.st_uid == os.geteuid()
        and os.path.samestat(image.lstat(), expected)
        and image.lstat().st_size == SIZE
        and image.lstat().st_nlink == 1,
        "Not a dedicated private test image",
    )
    require(
        not any(Path(i.get("image-path", "")).resolve() == image for i in attachments),
        "Image is still mounted",
    )


def corrupt(image, held, case):
    require_private(OUT, image, held, images())
    fd = os.open(image, os.O_RDWR | os.O_NOFOLLOW | os.O_CLOEXEC)
    try:
        require(os.path.samestat(os.fstat(fd), held), "Changed test file")
        boot = os.pread(fd, 512, 0)
        require(
            boot[3:11] == b"NTFS    " and boot[11:14] == b"\x00\x02\x08",
            "Unexpected test geometry",
        )

        def number(b, i, n):
            return int.from_bytes(b[i : i + n], "little")

        primary = number(boot, 48, 8) * 4096
        mirror = number(boot, 56, 8) * 4096
        require(
            boot[64] == 246 and 0 < primary < SIZE - 4096 and 0 < mirror < SIZE - 4096,
            "Unexpected MFT",
        )

        def change(position, expected, updated):
            require(
                0 <= position < SIZE and os.pread(fd, 1, position) == bytes([expected]),
                "Wrong target field",
            )
            require(
                os.pwrite(fd, bytes([updated]), position) == 1,
                "Incomplete fixture change",
            )

        def attr(slot, kind):
            record = os.pread(fd, 1024, primary + slot * 1024)
            require(record[:4] == b"FILE", "No test record")
            pos = number(record, 20, 2)
            while pos + 24 <= 1024 and number(record, pos, 4) != kind:
                step = number(record, pos + 4, 4)
                require(step >= 24, "Missing test attribute")
                pos += step
            require(pos + 24 <= 1024, "Attribute not found")
            return record, pos

        if case == "mirror":
            position = mirror + 16
            original = os.pread(fd, 1, position)[0]
            change(position, original, original ^ 4)
        elif case == "backup":
            position = SIZE - 512 + 72
            change(position, boot[72], boot[72] ^ 1)
        elif case == "dirty":
            record, pos = attr(3, 0x70)
            target = pos + number(record, pos + 20, 2) + 10
            require(
                record[pos + 8] == 0 and target < 510, "Unexpected volume flags offset"
            )
            for start in (primary, mirror):
                change(start + 3 * 1024 + target, 0, 1)
        elif case == "restart":
            record, pos = attr(2, 0x80)
            require(record[pos + 8] == 1, "No mapped log")
            pair = pos + number(record, pos + 32, 2)
            length, offset = record[pair] & 15, record[pair] >> 4
            require(0 < length < 9 and 0 < offset < 9, "Unsupported fixture mapping")
            location = number(record, pair + 1 + length, offset) * 4096
            require(0 < location < SIZE - 8192, "Invalid log location")
            change(location, 255, 82)
        else:
            raise ValueError("Unknown test condition")
        os.fsync(fd)
    finally:
        os.close(fd)


def run_case(case):
    work = Path(tempfile.mkdtemp(prefix="finder-lab-", dir=OUT))
    image = work / "test.ntfs"
    label = "DBF" + secrets.token_hex(4).upper()
    try:
        with image.open("xb") as file:
            file.truncate(SIZE)
            held = os.fstat(file.fileno())
        run(OUT / "mkntfs", "-F", "-Q", "-s", "512", "-c", "4096", "-L", label, image)
        if case == "sleep":
            fixture = work / "fake-sleep"
            fixture.write_bytes(b"hibr" + bytes(4092))
            require_private(OUT, image, held, images())
            run(OUT / "ntfscp", image, fixture, "/hiberfil.sys")
        else:
            corrupt(image, held, case)
        before = hashlib.sha256(image.read_bytes()).digest()
        with session(image, label,rescue=True) as (root, access, guard):
            info = access()
            require(
                info["mode"] == "read-only"
                and not info["canGrant"]
                and not info["nextWrite"],
                "Unsafe volume can be authorized",
            )
            read_only_barrier(root)
            guard()
        require_private(OUT, image, held, images())
        require(
            hashlib.sha256(image.read_bytes()).digest() == before,
            "Read-only image changed",
        )
        print("PASS", case, info.get("reason"), "ro and unchanged", flush=True)
    except BaseException:
        print("Retained diagnostic image", work, file=sys.stderr)
        raise
    else:
        require_private(OUT, image, held, images())
        shutil.rmtree(work)


if __name__ == "__main__":
    require(
        len(sys.argv) == 1 and os.geteuid() != 0 and sys.platform == "darwin",
        "Run without arguments on a Mac",
    )
    ready()
    for scenario in ["backup", "mirror", "dirty", "restart", "sleep"]:
        run_case(scenario)
