"""Finder script for a disposable, automatically mounted NTFS image only."""

from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import secrets
import subprocess
import sys
import tempfile

from attached import OUT, PROJECT, SIZE, ready, run, require, images, session, read_only_barrier


def finder_step(step, body, *args):
    # Keep progress messages in Python. Sending AppleScript "log" inside
    # a Finder tell block may wait for a reply even with no disk mounted.
    script = (
        'on run argv'
        + chr(10)
        + 'with timeout of 30 seconds'
        + chr(10)
        + body
        + chr(10)
        + 'end timeout'
        + chr(10)
        + 'end run'
    )
    p = subprocess.run(
        ['/usr/bin/osascript', '-e', script, *args], capture_output=True, text=True, timeout=60
    )
    require(p.returncode == 0, step + ' ' + p.stderr[:300])
    print('PASS Finder ' + step, flush=True)
    return p.stdout.strip()


def round_trip(root, label, source, dest, guard):
    guard()
    location = finder_step(
        'lookup',
        """
    set labelName to item 1 of argv
    tell application "Finder"
        if not (exists disk labelName) then error "Test disk not visible in Finder"
        set volumeAlias to (disk labelName) as alias
    end tell
    return POSIX path of volumeAlias
    """,
        label,
    )
    require(location == str(root) + '/', 'Finder 卷路径不匹配')
    guard()
    name = root / '移入测试'
    require(not name.exists(), '意外同名目录')
    finder_step(
        'mkdir',
        """
    set labelName to item 1 of argv
    tell application "Finder" to make new folder at (disk labelName) with properties {name:"移入测试"}
    return "ready"
    """,
        label,
    )
    require(name.is_dir() and name.resolve() == name, '未创建测试目录')
    copy = """
    set fromFile to (POSIX file (item 1 of argv)) as alias
    set destinationFolder to (POSIX file (item 2 of argv)) as alias
    tell application "Finder" to duplicate fromFile to destinationFolder
    return "ready"
    """
    guard()
    finder_step('copy to NTFS', copy, source, name)
    incoming = name / source.name
    require(incoming.read_bytes() == source.read_bytes(), '首次复制内容不符')
    guard()
    finder_step(
        'rename',
        """
    set staged to (POSIX file (item 1 of argv)) as alias
    tell application "Finder" to set name of staged to "返回样本.txt"
    return "ready"
    """,
        incoming,
    )
    require(not incoming.exists(), '旧文件名仍然存在')
    guard()
    finder_step('copy to APFS', copy, name / '返回样本.txt', dest)


def native_copy(path, label, original, guard):
    guard()
    # Confirm Finder sees this exact mounted volume. A successful request to
    # reveal a file is not treated as evidence of an interactive drag/drop.
    answer = finder_step(
        'disk visible',
        """
    set diskLabel to item 1 of argv
    tell application "Finder" to return (exists disk diskLabel)
    """,
        label,
    )
    require(answer == 'true', 'Finder 中没有本次测试卷')
    guard()
    st = path.stat()
    p = subprocess.run(
        [OUT / 'FileManagerLab', path, original.parent, str(st.st_dev), str(st.st_ino)],
        cwd=PROJECT,
        capture_output=True,
        text=True,
        timeout=90,
    )
    print(p.stdout.strip(), flush=True)
    require(p.returncode == 0, 'FileManager ' + p.stderr[:430])
    guard()
    item = path / '移入测试/返回样本.txt'
    require(item.read_bytes() == b'swift-save' + bytes([10]) + original.read_bytes(), '原子保存内容不符')
    reveal = subprocess.run(['/usr/bin/open', '-g', '-R', item], capture_output=True, timeout=30)
    print('Finder reveal request accepted:', reveal.returncode == 0, flush=True)
    return reveal.returncode == 0


def trial():
    require(
        sys.platform == 'darwin' and os.geteuid() != 0 and sys.argv[1:] in (['--native'], ['--finder']),
        '只允许本机非管理员运行指定实验',
    )
    native = sys.argv[1] == '--native'
    ready()
    if native:
        subprocess.run(
            [
                'xcrun',
                'swiftc',
                '-parse-as-library',
                '-swift-version',
                '6',
                PROJECT / 'lab/native/FileManagerLab.swift',
                '-o',
                OUT / 'FileManagerLab',
            ],
            check=True,
        )
    work = Path(tempfile.mkdtemp(dir=OUT, prefix='finder-lab-'))
    image = work / 'test.ntfs'
    label = 'DBF' + secrets.token_hex(4).upper()
    content = '盘桥 · 中文 Finder 往返 📷\n'.encode() + secrets.token_hex(524288).encode()
    original = work / '原始样本.txt'
    restored = work / 'back'
    result = restored / '返回样本.txt'
    report = {
        'physical': False,
        'imageBytes': SIZE,
        'provider': 'diskbridgentfs',
        'fileBytes': len(content),
        'sha256': hashlib.sha256(content).hexdigest(),
    }
    try:
        restored.mkdir()
        with original.open('xb') as f:
            f.write(content)
        with image.open('xb') as f:
            f.truncate(SIZE)
        run(OUT / 'mkntfs', '-F', '-Q', '-s', '512', '-L', label, image)
        with session(image, label, automatic=True) as (path, access, guard):
            first = access()
            require(first['canGrant'] and not first['nextWrite'], '初次接入状态无效')
            read_only_barrier(path)
            require(access('allow', first['token'])['nextWrite'], '授权失败')
            print('PASS Automatic read-only mount', flush=True)
        with session(image, label, automatic=True) as (path, access, guard):
            active = access()
            try:
                require(
                    active['mode'] == 'read-write' and active['token'] != first['token'], '系统未自动读写挂载'
                )
                guard()
                if native:
                    report['revealRequestAccepted'] = native_copy(path, label, original, guard)
                    report['finderRecognizedDisk'] = True
                else:
                    round_trip(path, label, original, restored, guard)
                guard()
                require(result.read_bytes() == content == original.read_bytes(), 'Finder 复制回读有差异')
                check = path / '移入测试/返回样本.txt'
                expected = (b'swift-save' + bytes([10]) if native else b'') + content
                require(check.read_bytes() == expected, '目标有差异')
                print('PASS Volume copy and rename checked', flush=True)
                # Reproduce an editor saving over an existing file in the same directory.
                staging = check.with_name('editor-temp.txt')
                with staging.open('xb') as f:
                    f.write(b'v2\n' + content)
                    f.flush()
                    os.fsync(f.fileno())
                guard()
                os.replace(staging, check)
                require(check.read_bytes() == b'v2\n' + content and not staging.exists(), '替换保存结果无效')
                print('PASS Replace existing file in a single rename operation', flush=True)
            finally:
                require(not access('revoke', active['token'])['nextWrite'], '撤销失败')
        with session(image, label, automatic=True) as (path, access, guard):
            current = access()
            require(current['mode'] == 'read-only' and not current['nextWrite'], '撤销未生效')
            read_only_barrier(path)
            require((path / '移入测试/返回样本.txt').read_bytes() == b'v2\n' + content, '重挂载后内容不符')
        require(run(OUT / 'ntfscat', image, '/移入测试/返回样本.txt') == b'v2\n' + content, '独立回读有差异')
        report.update(
            time=datetime.now(timezone.utc).isoformat(),
            automaticMounts=3,
            finderRoundTrip=not native,
            nativeRoundTrip=native,
            replacementVerified=True,
            grantRevoked=True,
            independentRead=True,
        )
        (OUT / ('native.json' if native else 'finder.json')).write_text(json.dumps(report, indent=2) + '\n')
        print('PASS Reopened read-only and verified saved data after detach', flush=True)
    except BaseException:
        print('保留供检查的测试镜像', work, file=sys.stderr)
        raise
    else:
        if not any(Path(i.get('image-path', '')).resolve() == image for i in images()):
            image.unlink()
            original.unlink()
            result.unlink()
            restored.rmdir()
            work.rmdir()


if __name__ == '__main__':
    try:
        trial()
    except subprocess.CalledProcessError as err:
        print(Path(err.cmd[0]).name, err.stderr.decode(errors='replace')[:500], file=sys.stderr)
        sys.exit(2)
    except ValueError as err:
        print(str(err), file=sys.stderr)
        sys.exit(2)
