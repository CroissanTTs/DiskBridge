"""FSKit OS integration on a fresh temporary image. No drive or path arguments accepted."""

from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import secrets
import errno
import subprocess
import sys
import tempfile
import time

PROJECT = Path(__file__).resolve().parents[2]
OUT = PROJECT / '.runtime/driver'
APP = PROJECT / 'dist/DiskBridge.app'
HELPER = APP / 'Contents/Helpers/DiskBridgeControl'
SIZE = 268435456
LARGE = 10737418240
HD = '/usr/bin/hdiutil'
DU = '/usr/sbin/diskutil'


def require(ok, message):
    if not ok:
        raise ValueError(message)


def run(*args, timeout=60):
    return subprocess.check_output(args, stderr=subprocess.PIPE, timeout=timeout)


def plist(*args):
    return plistlib.loads(run(*args))


def require_idle(physical, pair, mounts):
    # Ejection may leave a USB enclosure enumerated with no mounted volumes.
    # Only the original test layout is eligible. No path on it is ever opened.
    media, volumes, _, original, _ = pair
    disk = media.get('DeviceIdentifier', '')
    nt, ap = volumes['NTFS'], volumes['APFS']
    container = ap.get('ParentWholeDisk', '')
    require(
        original
        and physical == [disk]
        and media.get('WholeDisk') is True
        and media.get('VirtualOrPhysical') == 'Physical'
        and media.get('Internal') is False
        and media.get('BusProtocol') == 'USB'
        and media.get('MountPoint') == ''
        and all(re.fullmatch(r'disk[0-9]+', d) for d in (disk, container))
        and disk != container
        and nt.get('ParentWholeDisk') == disk
        and all(v.get('MountPoint') == '' and v.get('WritableVolume') is False for v in (nt, ap)),
        '检测到其他实盘或已挂载数据卷，虚拟盘测试已停止',
    )
    for parent in (disk, container):
        require(
            not re.search(r'^/dev/' + parent + r'(?:s[0-9]+)* on ', mounts, re.M),
            '实盘设备仍在挂载表，虚拟盘测试已停止',
        )


def require_driver(status, physical, observed=None, *, rows=None):
    require(
        status.get('installed')
        and status.get('groupAvailable')
        and status.get('locationMatches')
        and status.get('enabled')
        and status.get('otherNTFS') is False,
        '请先确认系统已启用当前盘桥扩展，且没有其他 NTFS 扩展接管',
    )
    if physical and not (rows is not None and apfs_only(physical, rows)):
        require(observed is not None, '检测到未核实的外接实盘，虚拟盘实验尚未开始')
        require_idle(physical, *observed)


def require_bound(image, dev, rows, disk, size=SIZE, *, scheme=None):
    require(re.fullmatch(r'/dev/disk[0-9]+', dev), '本次镜像编号无效')
    owned = [
        e['dev-entry']
        for i in rows
        if i.get('image-path') and Path(i['image-path']).resolve() == image
        for e in i.get('system-entities', [])
        if 'dev-entry' in e
    ]
    expected = [dev]
    if scheme is not None:
        require(scheme in ('GUID_partition_scheme', 'FDisk_partition_scheme') and size == SIZE
                and disk.get('Content') == scheme, '测试镜像分区表不符')
        expected += [dev + 's1', dev + 's2']
    require(
        sorted(owned) == expected
        and disk.get('DeviceIdentifier') == dev[5:]
        and disk.get('WholeDisk') is True
        and disk.get('VirtualOrPhysical') == 'Virtual'
        and disk.get('BusProtocol') == 'Disk Image'
        and size in (SIZE, LARGE)
        and disk.get('Size') == size,
        '镜像身份变化，已停止',
    )


def images():
    return plist(HD, 'info', '-plist').get('images', [])


def check(image, dev):
    info = plist(DU, 'info', '-plist', dev)
    require(image.is_file() and image.resolve() == image and image.stat().st_nlink == 1, '镜像位置异常')
    require_bound(image, dev, images(), info, image.stat().st_size)
    return info


def apfs_only(physical, rows):
    # A mounted APFS-only physical disk cannot be a target for this driver.
    # Do not open any path on it or change its mount state.
    if not physical or len(physical) != len(rows) or len(set(physical)) != len(physical):
        return False
    if {d.get('DeviceIdentifier') for d in rows} != set(physical):
        return False
    for d in rows:
        disk = d.get('DeviceIdentifier', '')
        if not re.fullmatch(r'disk[0-9]+', disk) or d.get('OSInternal') is not False:
            return False
        parts = d.get('Partitions', [])
        if d.get('Content') != 'GUID_partition_scheme' or not any(p.get('Content') == 'Apple_APFS' for p in parts):
            return False
        if len({p.get('DeviceIdentifier') for p in parts}) != len(parts):
            return False
        for p in parts:
            if p.get('Content') not in ('Apple_APFS', 'EFI', 'Microsoft Reserved'):
                return False
            if not re.fullmatch(disk + r's[0-9]+', p.get('DeviceIdentifier', '')):
                return False
    return True


def automatic_state(state, *, pending=False):
    return (
        state.get('mode') == 'read-write'
        and state.get('nextWrite') is True
        and state.get('canGrant') is False
        and state.get('writing') is pending
        and not state.get('reason') and not state.get('recovery')
    )


def require_auto(path, access):
    state = access()
    if automatic_state(state, pending=True):
        # macOS can create .fseventsd immediately. Flush only this verified test
        # mount, never use a system-wide sync or accept a changed connection.
        ref = tuple(state.get(k) for k in ('bsd', 'identity', 'token'))
        require(all(ref), '缺少测试卷身份')
        fd = os.open(path, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
        try:
            limit = time.monotonic() + 10
            while time.monotonic() < limit:
                state = access()
                require(tuple(state.get(k) for k in ('bsd', 'identity', 'token')) == ref
                        and os.path.samestat(os.fstat(fd), os.stat(path, follow_symlinks=False))
                        and not os.fstatvfs(fd).f_flag & os.ST_RDONLY, '镜像挂载身份或读写状态已变化')
                if not automatic_state(state, pending=True):
                    break
                os.fsync(fd)
                time.sleep(0.1)
        finally:
            os.close(fd)
    require(not state.get('writing'), '首次挂载仍有待提交写入')
    require(automatic_state(state) and not os.statvfs(path).f_flag & os.ST_RDONLY,
            '首次接入没有自动读写挂载 ' + str(state.get('reason', state.get('mode'))))
    return state


def ready():
    run('/usr/bin/codesign', '--verify', '--deep', '--strict', APP)
    listing = plist(DU, 'list', '-plist', 'external', 'physical')
    physical = listing['WholeDisks']
    rows = listing['AllDisksAndPartitions']
    observed = None
    if physical and not apfs_only(physical, rows):
        if str(PROJECT / 'lab/links') not in sys.path:
            sys.path.insert(0, str(PROJECT / 'lab/links'))
        from hardware import disk_pair

        observed = (disk_pair(), run('/sbin/mount').decode())
    require_driver(json.loads(run(HELPER, 'status')), physical, observed, rows=rows)


@contextmanager
def session(image, label, *, automatic=False, rescue=False):
    ready()
    require(
        image.name == 'test.ntfs'
        and image.parent.parent == OUT
        and image.parent.name.startswith('finder-lab-')
        and image.is_file()
        and image.resolve() == image
        and image.stat().st_nlink == 1
        and image.stat().st_size in (SIZE, LARGE),
        '仅允许本轮私有普通文件镜像',
    )
    flags = [] if automatic else ['-nomount', '-nobrowse']
    attached = plist(
        HD, 'attach', *flags, '-noautoopen', '-imagekey', 'diskimage-class=CRawDiskImage', '-plist', image
    )
    parts = [p['dev-entry'] for p in attached['system-entities'] if 'dev-entry' in p]
    require(len(parts) == 1, '不是单一镜像')
    dev = parts[0]
    try:
        info = check(image, dev)
        if not info.get('MountPoint'):
            require(not automatic, '系统未自动挂载本次镜像')
            try:
                run(DU, 'mount', dev, timeout=90)
            except subprocess.CalledProcessError:
                if not rescue:
                    raise
                ready()
                require(not check(image,dev).get('MountPoint'), '意外挂载，取消后续操作')
                print('Normal mount refused, requesting a read-only mount', flush=True)
                run(DU,'mount','readOnly',dev,timeout=90)
        info = check(image, dev)
        path = Path('/Volumes') / label
        require(
            info.get('MountPoint') == str(path) and path.is_mount() and path.resolve() == path,
            '未挂载到指定测试点',
        )
        lines = [line for line in run('/sbin/mount').decode().splitlines() if line.startswith(dev + ' on ')]
        require(
            len(lines) == 1 and lines[0].startswith(dev + ' on ' + str(path) + ' (diskbridgentfs,'),
            '该虚拟盘未由盘桥接管，停止测试',
        )
        stamp = path.stat()

        def guard():
            ready()
            now = check(image, dev)
            require(
                now.get('MountPoint') == str(path) and os.path.samestat(stamp, path.stat()),
                '测试盘挂载身份已变化',
            )

        def access(action='volume', token=None):
            guard()
            args = [HELPER, action, dev[5:], path]
            if token is not None:
                args.append(token)
            return json.loads(run(*args))

        print('Verified isolated disk image and diskbridgentfs mount', flush=True)
        yield path, access, guard
    finally:
        check(image, dev)
        run(HD, 'detach', dev, timeout=90)
        require(not any(Path(i.get('image-path', '')).resolve() == image for i in images()), '镜像仍然挂载')


def read_only_barrier(path):
    require(os.statvfs(path).f_flag & os.ST_RDONLY, '系统没有执行只读标志')
    try:
        with (path / 'block-write-check').open('xb'):
            raise ValueError('只读挂载允许新建文件')
    except OSError as exc:
        require(exc.errno == errno.EROFS, '系统没有返回只读卷错误')


def independent(image, dirs, files):
    require(not any(Path(i.get('image-path', '')).resolve() == image for i in images()), '镜像仍在使用')
    for key, data in files.items():
        require(run(OUT / 'ntfscat', image, '/' + str(key)) == data, '独立回读不一致')
    for folder in dirs:
        listing = run(OUT / 'ntfsls', '-p', '/' + str(folder), image).decode().splitlines()
        names = {k.name for k in [*files, *dirs] if k.parent == folder}
        require(
            sorted(k for k in listing if k not in ('.', '..')) == sorted(names), '目录不一致 ' + str(folder)
        )


def exercise():
    require(
        len(sys.argv) == 1 and os.geteuid() != 0 and sys.platform == 'darwin', '仅接受本机非管理员无参数运行'
    )
    ready()
    from fixtures import originals

    dirs, files = originals()
    work = Path(tempfile.mkdtemp(prefix='finder-lab-', dir=OUT))
    image = work / 'test.ntfs'
    label = 'DBT' + secrets.token_hex(4).upper()
    evidence = []
    try:
        with image.open('xb') as f:
            f.truncate(SIZE)
        run(OUT / 'mkntfs', '-F', '-Q', '-s', '512', '-L', label, image)
        with session(image, label, automatic=True) as (path, access, guard):
            state = require_auto(path, access)
            guard()
            sample = path / 'first-connection.bin'
            with sample.open('xb') as f:
                f.write(b'first')
                f.flush()
                os.fsync(f.fileno())
            require(sample.read_bytes() == b'first', '首次挂载即时回读失败')
            sample.unlink()
            guard()
            require(not access('revoke', state['token'])['nextWrite'], '无法保存只读例外')
            evidence.append('initial:auto-rw')
            print('PASS First insertion automatic RW, write and read without a permit', flush=True)
        clean = hashlib.sha256(image.read_bytes()).hexdigest()
        with session(image, label) as (path, access, guard):
            initial = access()
            require(
                initial['mode'] == 'read-only' and initial['canGrant'] and not initial['nextWrite'],
                '只读例外未生效',
            )
            read_only_barrier(path)
            require(access('allow', initial['token'])['nextWrite'], '无法恢复自动写入')
            evidence.append('protected:ro')
            print('PASS explicit read-only protection, kernel denied creation, automatic mode restored', flush=True)
        require(hashlib.sha256(image.read_bytes()).hexdigest() == clean, '只读镜像发生改变')
        with session(image, label) as (path, access, guard):
            current = access()
            require(
                current['mode'] == 'read-write'
                and current['token'] != initial['token']
                and not os.statvfs(path).f_flag & os.ST_RDONLY,
                '未能进入真实读写挂载',
            )
            try:
                access('revoke', initial['token'])
            except subprocess.CalledProcessError:
                require(access()['nextWrite'], '错误的会话令牌导致权限丢失')
            else:
                raise ValueError('重连后仍能用过期令牌撤销权限')
            for key in dirs:
                (path / key).mkdir(mode=0o700)
            for key, data in files.items():
                with (path / key).open('xb') as f:
                    f.write(data)
                    f.flush()
                    os.fsync(f.fileno())
                require((path / key).read_bytes() == data, '即时回读不一致')
            guard()
            evidence.append('write:52')
            print('PASS stale token refused, 52 files written and read back', flush=True)
        independent(image, dirs, files)
        print('PASS detached NTFS data verified with ntfscat and ntfsls', flush=True)
        with session(image, label) as (path, access, guard):
            current = access()
            require(current['mode'] == 'read-write', '重新连接未能写入')
            for key, data in files.items():
                require((path / key).read_bytes() == data, '重新挂载后不一致')
            guard()
            test = path / 'data' / '改名 🧭.txt'
            with test.open('xb') as f:
                f.write(b'diskbridge')
            renamed = path / 'data' / 'renamed.txt'
            test.rename(renamed)
            require(renamed.read_bytes() == b'diskbridge', '重命名后不一致')
            renamed.unlink()
            require(not access('revoke', current['token'])['nextWrite'], '撤销失败')
            evidence.append('remount:52')
            print('PASS 52 files after remount, rename, deletion and revocation', flush=True)
        again = hashlib.sha256(image.read_bytes()).hexdigest()
        with session(image, label) as (path, access, guard):
            final = access()
            require(final['mode'] == 'read-only' and not final['nextWrite'], '撤销后仍可写')
            read_only_barrier(path)
            require(not (path / 'data/renamed.txt').exists(), '先前删除的文件仍然存在')
            for key, data in files.items():
                require((path / key).read_bytes() == data, '再次连接后不一致')
            evidence.append('revoked:ro')
        require(again == hashlib.sha256(image.read_bytes()).hexdigest(), '撤销后只读挂载修改了镜像')
        independent(image, dirs, files)
        history = {
            'passes': evidence,
            'files': len(files),
            'directories': len(dirs),
            'time': time.time(),
            'physical': False,
            'imageBytes': SIZE,
            'provider': 'diskbridgentfs',
            'normalDetachments': 5,
            'staleTokenRefused': True,
            'readOnlyCreationErrors': ['EROFS', 'EROFS'],
            'readOnlyHashStable': True,
            'standaloneReads': 2 * len(files),
            'contentBytes': sum(map(len, files.values())),
            'filesSHA256': {str(k): hashlib.sha256(v).hexdigest() for k, v in files.items()},
        }
        (OUT / 'attached.json').write_text(json.dumps(history, indent=2) + '\n')
        print('PASS revoked mount read-only and detached. Evidence saved to attached.json')
    except BaseException:
        print('实验未完成，保留本地镜像', work, file=sys.stderr)
        raise
    else:
        if not any(Path(i.get('image-path', '')).resolve() == image for i in images()):
            image.unlink()
            work.rmdir()


if __name__ == '__main__':
    try:
        exercise()
    except subprocess.CalledProcessError as error:
        print(
            Path(error.cmd[0]).name,
            error.returncode,
            error.stderr.decode(errors='replace')[:480],
            file=sys.stderr,
        )
        sys.exit(2)
    except ValueError as error:
        print(str(error), file=sys.stderr)
        sys.exit(2)
