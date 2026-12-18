"""Large macOS trial on an isolated 10 GiB sparse NTFS image. No disk argument."""

from datetime import datetime, timezone
from pathlib import Path
import hashlib
import json
import os
import re
import secrets
import shutil
import subprocess
import sys
import tempfile
from attached import OUT, PROJECT, LARGE, ready, run, require, images, session, read_only_barrier

BIG = 4294979641
DIGEST = 'd78e5daab552886713e0fb8e2cdda18ed0d48c6f5c2d184eb6001883ab550c89'


def verify_large(image, folder):
    name = '/' + folder + '/data/素材/大视频.mov'
    h = hashlib.sha256()
    count = 0
    with subprocess.Popen([OUT / 'ntfscat', image, name], stdout=subprocess.PIPE) as p:
        for block in iter(lambda: p.stdout.read(4 * 1024**2), b''):
            h.update(block)
            count += len(block)
        require(p.wait(timeout=30) == 0 and count == BIG and h.hexdigest() == DIGEST, '大文件离线校验失败')
    return h.hexdigest()


def phase(work, path, access, kind, folder):
    live = access()
    conf = {
        'phase': kind,
        'work': str(work),
        'path': str(path),
        'bsd': live['bsd'],
        'token': live['token'],
        'device': path.stat().st_dev,
        'folder': folder,
    }
    print('Starting', kind, live['mode'], flush=True)
    p = subprocess.run(
        ['node', 'scripts/volume-trial.ts'],
        cwd=PROJECT,
        input=json.dumps(conf),
        capture_output=True,
        text=True,
        timeout=1500,
    )
    require(p.returncode == 0, '大文件验收未完成 ' + p.stderr.replace(live['token'], '[token]')[:1350])
    result = json.loads(p.stdout)
    require(re.fullmatch(r'盘桥验收-\d{8}-\d{6}Z-[a-f0-9]{8}', result['folder']), '验收目录不匹配')
    print('PASS', kind, result['counts'], flush=True)
    return result


def exercise():
    require(len(sys.argv) == 1 and os.geteuid() != 0 and sys.platform == 'darwin', '不接受设备参数')
    ready()
    require(shutil.disk_usage(OUT).free > LARGE + 6 * 1024**3, '可用空间不足 16 GiB')
    label = 'DBL' + secrets.token_hex(4).upper()
    work = Path(tempfile.mkdtemp(prefix='finder-lab-', dir=OUT))
    image = work / 'test.ntfs'
    history = []
    try:
        with image.open('xb') as f:
            f.truncate(LARGE)
        run(OUT / 'mkntfs', '-F', '-Q', '-s', '512', '-L', label, image)
        with session(image, label, automatic=True) as (path, access, guard):
            read_only_barrier(path)
            state = access()
            require(state['canGrant'] and not state['nextWrite'], '首次挂载状态异常')
            require(access('allow', state['token'])['nextWrite'], '授权失败')
        folder = None
        for kind in ('trialStart', 'trialReply', 'trialVerify'):
            with session(image, label, automatic=True) as (path, access, guard):
                if kind == 'trialVerify':
                    read_only_barrier(path)
                current = access()
                revoke = kind == 'trialReply'
                try:
                    result = phase(work, path, access, kind, folder)
                    folder = result.pop('folder')
                    history.append(result)
                except BaseException:
                    revoke = True
                    raise
                finally:
                    if current['nextWrite'] and revoke:
                        require(not access('revoke', current['token'])['nextWrite'], '撤销失败')
        require(
            history[-1]['counts']['bytes'] == 8594286786 and history[-1]['counts']['files'] == 4107,
            '内容统计差异',
        )
        reply = json.loads(run(OUT / 'ntfscat', image, '/' + folder + '/回程.json'))['name']
        require(re.fullmatch(r'盘桥回程-\d{8}-\d{6}Z-[a-f0-9]{8}', reply), '回程路径无效')
        hashes = [verify_large(image, name) for name in [folder, folder + '/' + reply]]
        summary = {
            'time': datetime.now(timezone.utc).isoformat(),
            'physical': False,
            'provider': 'diskbridgentfs',
            'imageBytes': LARGE,
            'largeFileBytes': BIG,
            'checks': history,
            'ntfscatSHA256': hashes,
            'differentSystems': False,
            'readOnlyVerification': True,
        }
        (OUT / 'large-mounted.json').write_text(json.dumps(summary, indent=2, ensure_ascii=False) + '\n')
        print('PASS independent checks of both >4 GiB files', flush=True)
    except BaseException:
        print('保留隔离镜像', work, file=sys.stderr)
        raise
    else:
        require(not any(Path(i.get('image-path', '')).resolve() == image for i in images()), '镜像仍然挂载')
        require(
            work.parent == OUT and work.name.startswith('finder-lab-') and work.resolve() == work,
            '测试目录变化',
        )
        shutil.rmtree(work)


if __name__ == '__main__':
    try:
        exercise()
    except ValueError as e:
        print(e, file=sys.stderr)
        sys.exit(2)
