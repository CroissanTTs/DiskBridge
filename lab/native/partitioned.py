"""Automatic mounts on private two-partition images. No device/path arguments."""

import binascii
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import re
import secrets
import shutil
import stat
import struct
import sys
import tempfile
import uuid

from attached import (
    DU,
    HD,
    HELPER,
    OUT,
    SIZE,
    images,
    plist,
    read_only_barrier,
    ready,
    require,
    require_auto,
    require_bound,
    run,
)

MIB = 2**20
PART = 112 * MIB
OFFSETS = (MIB, 128 * MIB)
GPT = 'GUID_partition_scheme'
MBR = 'FDisk_partition_scheme'
BASIC = uuid.UUID('ebd0a0a2-b9e5-4433-87c0-68b6b72699c7').bytes_le


def devices(report):
    # hdiutil can return children before their parent and in either order.
    devs = sorted(e['dev-entry'] for e in report.get('system-entities', []) if 'dev-entry' in e)
    require(
        len(devs) == 3
        and re.fullmatch(r'/dev/disk[0-9]+', devs[0])
        and devs[1:] == [devs[0] + 's1', devs[0] + 's2'],
        'unexpected image layout',
    )
    return devs


def partition_map(dest, scheme, labels):
    """Write the fixture's disk label to an already open, empty regular file."""
    require(
        scheme in (GPT, MBR) and len(labels) == 2 and stat.S_ISREG(os.fstat(dest.fileno()).st_mode),
        'invalid disk label',
    )
    total = SIZE // 512

    def mbr_entry(kind, start, count):
        return struct.pack('<8BII', 0, 0, 2, 0, kind, 255, 255, 255, start, count)

    dest.seek(446)
    if scheme == GPT:
        dest.write(mbr_entry(238, 1, total - 1))
    else:
        for offset in OFFSETS:
            dest.write(mbr_entry(7, offset // 512, PART // 512))
    dest.seek(510)
    dest.write(b'\x55\xaa')
    if scheme == MBR:
        return
    table = bytearray(128 * 128)
    guid = uuid.uuid4().bytes_le
    for i, (label, offset) in enumerate(zip(labels, OFFSETS)):
        start = offset // 512
        struct.pack_into(
            '<16s16sQQQ72s',
            table,
            128 * i,
            BASIC,
            uuid.uuid4().bytes_le,
            start,
            start + PART // 512 - 1,
            0,
            label.encode('utf-16le'),
        )
    for here, peer, entries in ((1, total - 1, 2), (total - 1, 1, total - 33)):
        header = bytearray(
            struct.pack(
                '<8sIIIIQQQQ16sQIII',
                b'EFI PART',
                65536,
                92,
                0,
                0,
                here,
                peer,
                34,
                total - 34,
                guid,
                entries,
                128,
                128,
                binascii.crc32(table),
            )
        )
        struct.pack_into('<I', header, 16, binascii.crc32(header))
        dest.seek(512 * here)
        dest.write(header)
        dest.seek(512 * entries)
        dest.write(table)


def create(image, scheme, labels):
    require(
        image.name == 'test.ntfs'
        and image.parent.parent == OUT
        and image.parent.name.startswith('finder-lab-')
        and image.parent.resolve() == image.parent
        and not str(image).startswith('/Volumes/'),
        'unsafe fixture',
    )
    with image.open('xb') as dest:
        dest.truncate(SIZE)
        partition_map(dest, scheme, labels)
        for i, offset in enumerate(OFFSETS):
            tmp = image.parent / f'seed-{i}.bin'
            with tmp.open('xb') as out:
                out.truncate(PART)
            run(
                OUT / 'mkntfs',
                '-F',
                '-Q',
                '-s',
                '512',
                '-c',
                '4096',
                '-p',
                str(offset // 512),
                '-L',
                labels[i],
                tmp,
            )
            # Avoid identical serials from tools seeded in the same second.
            with tmp.open('r+b') as src:
                serial = secrets.token_bytes(8)
                for pos in (72, PART - 512 + 72):
                    src.seek(pos)
                    src.write(serial)
                src.seek(0)
                dest.seek(offset)
                shutil.copyfileobj(src, dest, length=MIB)
        dest.flush()
        os.fsync(dest.fileno())
        return os.fstat(dest.fileno())


def check_file(image, held):
    current = image.lstat()
    require(
        image.resolve() == image
        and current.st_nlink == 1
        and current.st_size == SIZE
        and os.path.samestat(held, current)
        and stat.S_ISREG(current.st_mode),
        'fixture changed',
    )


def detached(image, held):
    check_file(image, held)
    require(
        all(not row.get('image-path') or Path(row['image-path']).resolve() != image for row in images()),
        'still attached',
    )


@contextmanager
def session(image, held, labels, scheme):
    ready()
    detached(image, held)
    report = plist(HD, 'attach', '-noautoopen', '-imagekey', 'diskimage-class=CRawDiskImage', '-plist', image)
    whole, *parts = devices(report)

    def bound():
        check_file(image, held)
        require_bound(image, whole, images(), plist(DU, 'info', '-plist', whole), scheme=scheme)

    def child(dev, label):
        path = Path('/Volumes') / label

        def guard():
            ready()
            bound()
            info = plist(DU, 'info', '-plist', dev)
            require(
                info.get('DeviceIdentifier') == dev[5:]
                and info.get('ParentWholeDisk') == whole[5:]
                and info.get('WholeDisk') is False
                and info.get('Size') == PART
                and info.get('MountPoint') == str(path)
                and path.resolve() == path
                and path.is_mount(),
                'partition changed',
            )
            require(
                any(
                    line.startswith(dev + ' on ' + str(path) + ' (diskbridgentfs,')
                    for line in run('/sbin/mount').decode().splitlines()
                ),
                'unexpected filesystem',
            )

        guard()
        anchor = path.stat()

        def access(action='volume', token=None):
            guard()
            require(os.path.samestat(anchor, path.stat()), 'mount disappeared')
            args = [HELPER, action, dev[5:], path]
            if token:
                args.append(token)
            return json.loads(run(*args))

        return path, access

    try:
        yield [child(dev, label) for dev, label in zip(parts, labels)]
    finally:
        bound()
        run(HD, 'detach', whole, timeout=90)
        detached(image, held)


def put(path, access, name, blob):
    require_auto(path, access)
    target = path / name
    with target.open('xb') as f:
        f.write(blob)
        f.flush()
        os.fsync(f.fileno())
    require(target.read_bytes() == blob, 'file readback')


def copy_partition(image, index, out=None):
    checksum = hashlib.sha256()
    with image.open('rb') as f:
        f.seek(OFFSETS[index])
        for _ in range(PART // MIB):
            data = f.read(MIB)
            require(len(data) == MIB, 'short partition')
            checksum.update(data)
            if out is not None:
                out.write(data)
    return checksum.digest()


def trial(scheme):
    ready()
    work = Path(tempfile.mkdtemp(prefix='finder-lab-', dir=OUT))
    image = work / 'test.ntfs'
    labels = ['DBG' + secrets.token_hex(4).upper() for _ in range(2)]
    first = secrets.token_bytes(123457)
    second = secrets.token_bytes(65537)
    try:
        held = create(image, scheme, labels)
        with session(image, held, labels, scheme) as ((a, ask), (b, check)):
            aa = require_auto(a, ask)
            bb = require_auto(b, check)
            require(aa['identity'] != bb['identity'] and aa['token'] != bb['token'], 'colliding IDs')
            put(a, ask, 'sample.bin', first)
            put(b, check, 'sample.bin', second)
            require(
                not ask('revoke', aa['token'])['nextWrite'] and check()['nextWrite'],
                'read-only preference leaked',
            )
            print('PASS', scheme, 'both partitions immediately writable without permits', flush=True)
        old = copy_partition(image, 0)
        with session(image, held, labels, scheme) as ((a, ask), (b, check)):
            m = ask()
            require(
                m['mode'] == 'read-only'
                and m['canGrant']
                and m['reason'] == 'preference'
                and not m['nextWrite'],
                'exception not effective',
            )
            read_only_barrier(a)
            put(b, check, 'continued.bin', first)
            require(
                (a / 'sample.bin').read_bytes() == first and (b / 'sample.bin').read_bytes() == second,
                'wrong bytes',
            )
            require(ask('allow', m['token'])['nextWrite'], 'reset failed')
        require(copy_partition(image, 0) == old, 'protected partition changed')
        with session(image, held, labels, scheme) as ((a, ask), (b, check)):
            put(a, ask, 'continued.bin', second)
            require_auto(b, check)
            require((b / 'continued.bin').read_bytes() == first, 'wrong second sample')
        for i in range(2):
            dest = work / f'verified-{i}.ntfs'
            with dest.open('xb') as f:
                copy_partition(image, i, f)
            require(run(OUT / 'ntfscat', dest, '/sample.bin') == (first, second)[i], 'independent read')
            require(run(OUT / 'ntfscat', dest, '/continued.bin') == (second, first)[i], 'independent read 2')
        print(
            'PASS',
            scheme,
            'first unchanged under protection, both automatic after reset, four offline reads',
            flush=True,
        )
    except BaseException:
        print('Retained diagnostic', work, file=sys.stderr)
        raise
    else:
        detached(image, held)
        shutil.rmtree(work)


if __name__ == '__main__':
    require(os.geteuid() != 0 and sys.platform == 'darwin' and len(sys.argv) == 1, 'local fixture only')
    for kind in (GPT, MBR):
        trial(kind)
