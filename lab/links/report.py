"""Validate every round before including a completed run in comparisons."""

import re
import hashlib
import json
import math
from statistics import median
from hardware import PROJECT, require
from bench import ORDER, LENGTH, BLOCK, N, FILESYSTEMS

DATA = PROJECT / 'docs/bench/usb2-summary.json'
PIN = 'e74834ef5452083f7912b6714da7a1641d0d50c5595b3f49eeb55dbd93b718a8'
GROUPS = {'baseline': '原线基线', 'cable': '换线复测', 'tb4': '雷电 4 设备及线材', 'driver': '驱动对照'}
LOG = PROJECT / '本地留存/速度复测'


def baseline():
    raw = DATA.read_bytes()
    require(hashlib.sha256(raw).hexdigest() == PIN, '原始基线已发生变化')
    d = json.loads(raw)
    data = d['measurements']
    require(all(data[k]['order'] == seq for k, seq in ORDER.items()), '基线轮次不一致')
    rates = {}
    for fs in FILESYSTEMS:
        big = data['direct']['byDestination'][fs]
        little = data['small']['byDestination'][fs]
        rates[fs] = {
            'write': big['writeMBs']['median'],
            'read': big['readMBs']['median'],
            'copyIn': data['cross']['byDestination'][fs]['writeMBs']['median'],
            'smallWrite': little['writeFilesPerSec']['median'],
            'smallRead': little['readFilesPerSec']['median'],
        }
    return {
        'scenario': 'baseline',
        'link': {'label': '480 Mb/s', 'mbps': 480, 'device': d['environment']['model']},
        'driver': 'volisle',
        'driverVersion': '0.9.22',
        'timestamp': '2026-12-17',
        'bus': 'USB',
        'original': True,
        'rates': rates,
        'flagsOK': True,
        'os': '26.5.1',
    }


def summarize(report):
    events = report['events']
    require(report['clean'] is True and len(events) == 20, '复测没有完整结束')
    require(report['scenario'] in ('driver', 'cable', 'tb4'), '未知复测组')
    require(
        isinstance(report['seedSHA256'], str) and re.fullmatch(r'[0-9a-f]{64}', report['seedSHA256']),
        '样本摘要格式错误',
    )
    flags = True
    rates = {fs: {} for fs in FILESYSTEMS}
    require(
        [(e['kind'], e['destination'][0]) for e in events]
        == [(kind, letter) for kind, order in ORDER.items() for letter in order],
        '轮次或次序不匹配',
    )
    for k in ORDER:
        for fs in FILESYSTEMS:
            matches = [e for e in events if e['kind'] == k and e['destination'] == fs]
            rounds = 2 if k == 'cross' else 4
            require([e['round'] for e in matches] == list(range(1, rounds + 1)), '轮号不匹配')
            for ev in matches:
                for name in ['write', 'read']:
                    speed, elapsed = ev[name], ev[name + 'Seconds']
                    require(
                        0 < elapsed < 86400
                        and 0 < speed < 1e7
                        and math.isclose(
                            speed, (N if k == 'small' else LENGTH / 1e6) / elapsed, abs_tol=0.000051
                        ),
                        '时间和速率不匹配',
                    )
                if k == 'small':
                    require(ev['verified'] == N, '小文件数量不匹配')
                    flags = flags and ev['readNoCache'] == N
                else:
                    src = 'LOCAL' if k == 'direct' else ('NTFS' if fs == 'APFS' else 'APFS')
                    require(
                        ev['source'] == src
                        and ev['bytes'] == LENGTH
                        and ev['blockSize'] == BLOCK
                        and ev['sha256'] == report['seedSHA256']
                        and len(ev['sha256']) == 64,
                        '数据校验不匹配',
                    )
                    flags = flags and ev['writeNoCache'] == ev['readNoCache'] == 'ok'
                    if k == 'cross':
                        flags = flags and ev['sourceNoCache'] == 'ok'
                flags = flags and ev['fullSync'] == 'ok'
            labels = {
                'direct': {'write': 'write', 'read': 'read'},
                'cross': {'write': 'copyIn'},
                'small': {'write': 'smallWrite', 'read': 'smallRead'},
            }[k]
            rates[fs].update({label: median(e[name] for e in matches) for name, label in labels.items()})
    return {**report, 'rates': rates, 'flagsOK': flags}


def comparison(first, second):
    if second['scenario'] == 'baseline' and first == second:
        return '基线'
    warnings = []
    if not second['original'] or not first['original']:
        warnings.append('设备或分区不同')
    if (first['driver'], first['driverVersion']) != (second['driver'], second['driverVersion']):
        if second['scenario'] == 'cable':
            warnings.append('线材与 NTFS 驱动两项均有变化，无法单独归因')
        else:
            warnings.append('NTFS 驱动发生变化')
    if first['os'] != second['os'] or (first.get('model') and first.get('model') != second.get('model')):
        warnings.append('主机或系统不同')
    if not second.get('flagsOK') or not first.get('flagsOK'):
        warnings.append('缓存或同步请求未全部接受')
    if (
        second['scenario'] == 'tb4'
        or first['bus'] != second['bus']
        or first['link'].get('device') != second['link'].get('device')
    ):
        warnings.append('设备或传输路径变化')
    if not second['link'].get('mbps'):
        warnings.append('端到端链路未确认')
    if second['scenario'] == 'driver' and first['link'].get('mbps') != second['link'].get('mbps'):
        warnings.append('协商速率也有变化')
    if second['scenario'] == 'tb4' and second['bus'] == 'USB':
        warnings.append('SSD 仍通过 USB 连接')
    return '、'.join(warnings) or '同一测试盘与驱动'


def save_json(path, value):
    with path.open('x', encoding='utf-8') as f:
        json.dump(value, f, ensure_ascii=False, indent=2, allow_nan=False)
        f.write('\n')


def read_all():
    rows = [baseline()]
    for item in sorted(LOG.glob('*/result.json')):
        checksum = (item.parent / 'result.sha256').read_text().strip()
        raw = item.read_bytes()
        require(hashlib.sha256(raw).hexdigest() == checksum, '本地结果校验失败')
        rows.append(summarize(json.loads(raw)))
    return rows


def pct(now, previous):
    return f'{(now / previous - 1) * 100:+.1f}%'


def report_lines(rows):
    for r in rows:
        yield (
            GROUPS[r['scenario']]
            + ' · '
            + r['link']['label']
            + ' · '
            + r['driver']
            + ' '
            + r['driverVersion']
        )
        for fs in FILESYSTEMS:
            v = r['rates'][fs]
            yield f'  {fs} 写 {v["write"]:.2f}，读 {v["read"]:.2f}，跨卷复制到此卷 {v["copyIn"]:.2f} MB/s'
        yield '  ' + comparison(rows[0], r)
    for k in ('cable', 'tb4', 'driver'):
        if not any(r['scenario'] == k for r in rows):
            yield GROUPS[k] + ' · 待实测'
