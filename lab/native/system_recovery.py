"""Exercise DiskBridge's own file protection on a real macOS mount of a fresh NTFS image."""

from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import secrets
import shutil
import subprocess
import sys
import tempfile

from attached import OUT, PROJECT, SIZE, ready, run, require, images, session, read_only_barrier
from fixtures import sample_set


def expected_changes(files):
    changed = files.copy()

    def pick(ext):
        return next(k for k in files if k.suffix == ext)

    jpg = pick('.jpg')
    photo = bytearray(files[jpg])
    photo[len(photo) // 2] ^= 1
    changed[jpg] = bytes(photo)
    mov = pick('.mov')
    changed[mov] = files[mov][:8192]
    del changed[pick('.docx')]
    changed[pick('.sqlite3')] = b''
    book = pick('.xlsx')
    changed[book] = b'bad header' + files[book][10:]
    effects = [k for k in files if changed.get(k) != files[k]]
    require(len(effects) == 5, '故障种类异常')
    return changed, effects


def checked_path(root, relative):
    require(not Path(relative).is_absolute() and '..' not in Path(relative).parts, '非法样本路径')
    path = root / relative
    require(
        path.resolve() == path and path.is_relative_to(root) and path.stat().st_dev == root.stat().st_dev,
        '样本不在测试目录',
    )
    return path


def verify(root, dirs, files):
    for folder in dirs:
        require(checked_path(root, folder).is_dir(), '样本目录缺失')
    for key, content in files.items():
        require(checked_path(root, key).read_bytes() == content, '文件内容不一致 ' + str(key))


def damage(current, files, changed, effects, guard):
    # Only mutate a just-verified, newly generated copy of this fixture.
    for key in effects:
        guard()
        item = checked_path(current, key)
        require(
            item.is_file() and item.stat().st_nlink == 1 and item.read_bytes() == files[key], '样本已变化'
        )
        if key not in changed:
            item.unlink()
            continue
        with item.open('r+b') as f:
            if key.suffix in ('.mov', '.sqlite3'):
                f.truncate(len(changed[key]))
            elif key.suffix == '.jpg':
                offset = len(changed[key]) // 2
                f.seek(offset)
                f.write(changed[key][offset : offset + 1])
            elif key.suffix == '.xlsx':
                f.write(changed[key][:10])
            else:
                raise ValueError('未知测试样本')
            f.flush()
            os.fsync(f.fileno())


def trial():
    require(
        sys.platform == 'darwin' and os.geteuid() != 0 and len(sys.argv) == 1 and __debug__,
        '只允许在本机非管理员、启用断言的环境运行',
    )
    ready()
    dirs, files, digest = sample_set()
    changed, effects = expected_changes(files)
    work = Path(tempfile.mkdtemp(dir=OUT, prefix='finder-lab-'))
    label = 'DBR' + secrets.token_hex(4).upper()
    image = work / 'test.ntfs'
    password = secrets.token_hex(32)

    def app(phase, root, access, **version):
        state = access()
        require(state['mode'] == 'read-write' and state['nextWrite'], '挂载状态不支持本次临时测试')
        config = dict(
            work=str(work),
            path=str(root),
            device=root.stat().st_dev,
            token=state['token'],
            bsd=state['bsd'],
            password=password,
            phase=phase,
            **version,
        )
        p = subprocess.run(
            ['node', 'scripts/volume-recovery.ts'],
            cwd=PROJECT,
            input=json.dumps(config),
            capture_output=True,
            text=True,
            timeout=300,
        )
        require(
            p.returncode == 0, '盘桥 ' + phase + ' 未完成 ' + p.stderr.replace(password, '[redacted]')[:1000]
        )
        return json.loads(p.stdout)

    try:
        seed = work / 'seed'
        seed.mkdir()
        for folder in dirs:
            (seed / folder).mkdir()
        for key, blob in files.items():
            with (seed / key).open('xb') as f:
                f.write(blob)
        with image.open('xb') as f:
            f.truncate(SIZE)
        run(OUT / 'mkntfs', '-F', '-Q', '-s', '512', '-L', label, image)
        with session(image, label, automatic=True) as (root, access, guard):
            first = access()
            read_only_barrier(root)
            require(first['canGrant'] and not first['nextWrite'], '初次接入权限异常')
            require(access('allow', first['token'])['nextWrite'], '未能授权测试镜像')
        with session(image, label, automatic=True) as (root, access, guard):
            try:
                version = app('prepare', root, access)
                current = checked_path(root, version['copied'])
                verify(current, dirs, files)
                print(
                    'PASS App protected copy APFS to NTFS, backup read from NTFS and restic full check',
                    flush=True,
                )
                damage(current, files, changed, effects, guard)
                verify(current, dirs, changed)
                (work / 'seed').rename(work / 'offline-seed')
                print('PASS 5 deliberate faults on the disposable mounted NTFS copy', flush=True)
            except BaseException:
                access('revoke', access()['token'])
                raise
        with session(image, label, automatic=True) as (root, access, guard):
            try:
                current = checked_path(root, version['copied'])
                verify(current, dirs, changed)
                result = app('recover', root, access, **version)
                recovered = checked_path(root, result['full'])
                verify(recovered, dirs, files)
                part = Path(result['selected'])
                require(part.is_relative_to(work / 'local') and part.resolve() == part, '选择性恢复位置异常')
                for key in files:
                    if key in effects:
                        require((part / key).read_bytes() == files[key], '选择性恢复内容差异')
                    else:
                        require(not (part / key).exists(), '恢复了不需要的文件')
                verify(current, dirs, changed)
                require(
                    not (current / next(k for k in effects if k not in changed)).exists(), '损坏目录被改写'
                )
                print(
                    'PASS 4 changed, 1 missing, recovered 5 to APFS and full 52 into separate NTFS directory',
                    flush=True,
                )
            finally:
                require(not access('revoke', access()['token'])['nextWrite'], '撤销测试授权失败')
        with session(image, label, automatic=True) as (root, access, guard):
            require(not access()['nextWrite'], '未撤销授权')
            read_only_barrier(root)
            verify(checked_path(root, result['full']), dirs, files)
            verify(checked_path(root, version['copied']), dirs, changed)
        for key, blob in files.items():
            ntfs_path = '/' + str(Path(result['full']) / key)
            require(run(OUT / 'ntfscat', image, ntfs_path) == blob, 'NTFS 离线核验失败')
        verify(work / 'offline-seed', dirs, files)
        summary = {
            'time': datetime.now(timezone.utc).isoformat(),
            'physical': False,
            'provider': 'diskbridgentfs',
            'imageBytes': SIZE,
            'inputSHA256': digest,
            'copiedFromAPFS': len(files),
            'backupFromNTFS': True,
            'resticFullCheck': True,
            'modified': result['modified'],
            'missing': result['missing'],
            'recoveredToAPFS': len(effects),
            'fullRestoreToNTFS': len(files),
            'readOnlyRecheck': True,
            'ntfscatRecheck': len(files),
            'damagedContentPreserved': True,
            'originalsPreserved': True,
            'faults': [str(k) for k in effects],
            'fileSHA256': {str(k): hashlib.sha256(v).hexdigest() for k, v in files.items()},
        }
        (OUT / 'system-recovery.json').write_text(json.dumps(summary, ensure_ascii=False, indent=2) + '\n')
        print(
            'PASS Remount read-only and 52 detached content checks. Original and damaged files preserved.',
            flush=True,
        )
    except BaseException:
        print('测试未完成，保留隔离镜像', work, file=sys.stderr)
        raise
    else:
        require(not any(Path(i.get('image-path', '')).resolve() == image for i in images()), '镜像仍挂载')
        require(
            work.parent == OUT and work.name.startswith('finder-lab-') and work.resolve() == work,
            '测试目录变化',
        )
        shutil.rmtree(work)


if __name__ == '__main__':
    try:
        trial()
    except ValueError as err:
        print(err, file=sys.stderr)
        sys.exit(2)
