"""Local seed → two fresh folders. Targets are directory descriptors, never block devices."""

from contextlib import contextmanager, ExitStack
import errno
import fcntl
import hashlib
import os
from pathlib import Path
import secrets
import stat
import tempfile
import time
from hardware import require

BLOCK = 4194304
LENGTH = 1073741824
N = 512
FILESYSTEMS = ('NTFS', 'APFS')
ORDER = {'direct': 'NAANANNA', 'cross': 'ANNA', 'small': 'ANNANAAN'}
READ = os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK
CREATE = os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW
DIR = os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW


def rate(total, elapsed):
    return round(total / 1e6 / elapsed, 4)


def syncflag(fd, flag):
    try:
        fcntl.fcntl(fd, flag, int(flag == fcntl.F_NOCACHE))
        return 'ok'
    except OSError as err:
        if err.errno not in (errno.EINVAL, errno.ENOTSUP, errno.ENOTTY, errno.ENOSYS):
            raise
        return errno.errorcode[err.errno]


def identity(s):
    return s.st_dev, s.st_ino, s.st_nlink, s.st_size, s.st_mtime_ns, s.st_ctime_ns


def check_file(s, dev, size):
    require(
        stat.S_ISREG(s.st_mode) and s.st_nlink == 1 and s.st_dev == dev and s.st_size == size,
        '文件身份、链接或内容长度异常',
    )


def write_all(fd, data):
    view = memoryview(data)
    while view:
        count = os.write(fd, view)
        require(count > 0, '写入中断')
        view = view[count:]


class Directory:
    def __init__(self, path, fd):
        self.path, self.fd = path, fd
        self.device = os.fstat(fd).st_dev

    def guard(self):
        require(
            self.path.resolve() == self.path and os.path.samestat(self.path.lstat(), os.fstat(self.fd)),
            '路径或挂载发生变化，保留本轮样本',
        )

    def info(self, name):
        require(name not in ('.', '..', '') and '/' not in name, '样本名称错误')
        return os.stat(name, dir_fd=self.fd, follow_symlinks=False)

    def remove(self, name, stamp):
        self.guard()
        require(identity(self.info(name)) == stamp, '文件已变化，停止清理')
        os.unlink(name, dir_fd=self.fd)

    @contextmanager
    def child(self, name):
        self.guard()
        require(name and name not in ('.', '..') and '/' not in name, '子目录名称错误')
        os.mkdir(name, mode=0o700, dir_fd=self.fd)
        before = self.info(name)
        opened = os.open(name, DIR, dir_fd=self.fd)
        try:
            child = Directory(self.path / name, opened)
            require(
                child.device == self.device and os.path.samestat(before, os.fstat(opened)), '新目录不属于原卷'
            )
            child.guard()
            yield child
            child.guard()
            self.guard()
            require(not os.listdir(opened), '测试目录内出现未识别文件，停止清理')
            require(os.path.samestat(self.info(name), before), '测试目录已改变')
            os.rmdir(name, dir_fd=self.fd)
        finally:
            os.close(opened)


@contextmanager
def folder(path):
    path = Path(path)
    require(path.is_absolute() and path.resolve() == path and not path.is_symlink(), '挂载点不能是链接')
    handle = os.open(path, DIR)
    try:
        d = Directory(path, handle)
        d.guard()
        yield d
    finally:
        os.close(handle)


def make_seed(d, size):
    fd = os.open('seed.bin', CREATE, 0o600, dir_fd=d.fd)
    digest = hashlib.sha256()
    try:
        remaining = size
        while remaining:
            part = os.urandom(min(remaining, BLOCK))
            write_all(fd, part)
            digest.update(part)
            remaining -= len(part)
        os.fsync(fd)
    finally:
        os.close(fd)
    return digest.hexdigest()


def copy_round(source, src, dst, target, kind, num, length, reference, guard):
    name = kind + '-%02d.bin' % num
    start_name = 'seed.bin' if kind == 'direct' else 'direct-01.bin'
    source.guard()
    target.guard()
    st = source.info(start_name)
    check_file(st, source.device, length)
    details = {
        'kind': kind,
        'round': num,
        'source': src,
        'destination': dst,
        'bytes': length,
        'blockSize': BLOCK,
    }
    reader = os.open(start_name, READ, dir_fd=source.fd)
    try:
        require(identity(st) == identity(os.fstat(reader)), '源文件已改变')
        if kind == 'cross':
            details['sourceNoCache'] = syncflag(reader, fcntl.F_NOCACHE)
        writer = os.open(name, CREATE, 0o600, dir_fd=target.fd)
        try:
            new = os.fstat(writer)
            check_file(new, target.device, 0)
            details['writeNoCache'] = syncflag(writer, fcntl.F_NOCACHE)
            total = 0
            start = time.perf_counter()
            while True:
                block = os.read(reader, BLOCK)
                if not block:
                    break
                total += len(block)
                require(total <= length, '源数据异常增长')
                write_all(writer, block)
            require(total == length, '源文件长度已变化')
            end = time.perf_counter()
            os.fsync(writer)
            details['fullSync'] = syncflag(writer, fcntl.F_FULLFSYNC)
        finally:
            os.close(writer)
        written = time.perf_counter() - start
        require(identity(st) == identity(os.fstat(reader)), '读取时源文件已变化')
    finally:
        os.close(reader)
    target.guard()
    current = target.info(name)
    check_file(current, target.device, length)
    require(os.path.samestat(current, new), '目标已替换')
    fd = os.open(name, READ, dir_fd=target.fd)
    try:
        require(identity(current) == identity(os.fstat(fd)), '目标重新打开时已变化')
        details['readNoCache'] = syncflag(fd, fcntl.F_NOCACHE)
        digest = hashlib.sha256()
        size = 0
        before = time.perf_counter()
        while True:
            data = os.read(fd, BLOCK)
            if not data:
                break
            size += len(data)
            require(size <= length, '回读字节数越界')
            digest.update(data)
        elapsed = time.perf_counter() - before
        require(identity(current) == identity(os.fstat(fd)), '回读时文件已变化')
        require(size == length and digest.hexdigest() == reference, '回读 SHA-256 不一致，保留现场')
    finally:
        os.close(fd)
    guard()
    require(identity(current) == identity(target.info(name)), '回读后文件已变化')
    details.update(
        writeSeconds=written,
        readSeconds=elapsed,
        write=rate(length, written),
        read=rate(size, elapsed),
        flushSeconds=written - (end - start),
        sha256=reference,
    )
    return details, (name, identity(current))


def small_round(target, dst, num, count, guard):
    records = []
    for i in range(count):
        name = '文档 %04d.bin' % i
        body = hashlib.shake_128(('DiskBridge-v1-' + name).encode()).digest(4096)
        records.append((name, body, hashlib.sha256(body).digest()))
    with target.child('small-%02d' % num) as d:
        created = {}
        start = time.perf_counter()
        for i, (name, body, _) in enumerate(records):
            fd = os.open(name, CREATE, 0o600, dir_fd=d.fd)
            try:
                created[name] = os.fstat(fd)
                check_file(created[name], d.device, 0)
                write_all(fd, body)
                os.fsync(fd)
                if i == count - 1:
                    sync = syncflag(fd, fcntl.F_FULLFSYNC)
            finally:
                os.close(fd)
        written = time.perf_counter() - start
        require(sorted(os.listdir(d.fd)) == [r[0] for r in records], '小文件集合异常')
        stamps = []
        passed = 0
        start = time.perf_counter()
        for name, _, digest in records:
            fd = os.open(name, READ, dir_fd=d.fd)
            try:
                saved = os.fstat(fd)
                check_file(saved, d.device, 4096)
                require(os.path.samestat(created[name], saved), '小文件已被替换，停止清理')
                stamps.append((name, identity(saved)))
                if syncflag(fd, fcntl.F_NOCACHE) == 'ok':
                    passed += 1
                block = os.read(fd, 4097)
                require(
                    len(block) == 4096
                    and hashlib.sha256(block).digest() == digest
                    and identity(saved) == identity(os.fstat(fd)),
                    '小文件核对失败',
                )
            finally:
                os.close(fd)
        elapsed = time.perf_counter() - start
        guard()
        for name, stamp in stamps:
            d.remove(name, stamp)
    return dict(
        kind='small',
        destination=dst,
        round=num,
        verified=count,
        readNoCache=passed,
        fullSync=sync,
        writeSeconds=written,
        readSeconds=elapsed,
        write=count / written,
        read=count / elapsed,
    )


def run_trials(paths, local, guard, record, file_bytes=LENGTH, small_count=N, *, expected_devices):
    require(set(paths) == set(FILESYSTEMS) and file_bytes > 0 and small_count > 0, '复测参数异常')
    guard()
    tag = 'DiskBridge-Speed-' + secrets.token_hex(10) + '.noindex'
    with ExitStack() as stack:
        parents = {k: stack.enter_context(folder(paths[k])) for k in FILESYSTEMS}
        require(
            set(expected_devices) == set(FILESYSTEMS)
            and all(d.device == expected_devices[k] for k, d in parents.items()),
            '挂载点与预检的设备不同，未创建测速目录',
        )
        # Validate the live connection again with both root descriptors held.
        # All later operations are relative to those descriptors.
        guard()
        require(not os.path.samestat(os.fstat(parents['NTFS'].fd), os.fstat(parents['APFS'].fd)), '卷重复')
        targets = {k: stack.enter_context(d.child(tag)) for k, d in parents.items()}
        scratch = stack.enter_context(tempfile.TemporaryDirectory(dir=local, prefix='local-seed-'))
        source = stack.enter_context(folder(Path(scratch)))
        reference = make_seed(source, file_bytes)
        keep = []
        for kind, order in ORDER.items():
            counts = {fs: 0 for fs in FILESYSTEMS}
            for letter in order:
                guard()
                dst = 'APFS' if letter == 'A' else 'NTFS'
                counts[dst] += 1
                num = counts[dst]
                target = targets[dst]
                if kind == 'small':
                    record(small_round(target, dst, num, small_count, guard))
                    continue
                src = 'LOCAL' if kind == 'direct' else ('NTFS' if dst == 'APFS' else 'APFS')
                origin = source if kind == 'direct' else targets[src]
                event, cleanup = copy_round(origin, src, dst, target, kind, num, file_bytes, reference, guard)
                record(event)
                if num == 1:
                    keep.append((target, cleanup))
                else:
                    target.remove(*cleanup)
        guard()
        for target, cleanup in keep:
            target.remove(*cleanup)
    return {'clean': True, 'seedSHA256': reference, 'sampleDirectory': tag}
