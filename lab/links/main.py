#!/usr/bin/env python3
"""Explicit file-only runs. A no-argument invocation is a read-only inventory."""

import argparse
from datetime import datetime, timezone
import hashlib
import os
from pathlib import Path
import secrets
import shutil
import subprocess
import sys
from bench import run_trials, FILESYSTEMS, LENGTH
from hardware import PROJECT, InactiveMedia, require, probe, check_run
from report import LOG, GROUPS, read_all, report_lines, save_json, summarize, comparison, pct


def write_report(directory, current, rows):
    current = summarize(current)
    selected = [rows[0]]
    if len(rows) > 1:
        selected.append(rows[-1])
    lines = [
        '# ' + GROUPS[current['scenario']] + ' · 盘桥复测',
        '',
        current['timestamp'] + ' · ' + current['model'] + ' · macOS ' + current['os'],
        '',
        current['bus']
        + ' · '
        + current['link']['label']
        + ' · '
        + current['driver']
        + ' '
        + current['driverVersion'],
        '',
        '所有速度均为单轮速率的中位数。1 MB = 1,000,000 字节。',
        '',
        '本轮条件　' + current['note'],
    ]
    for prior in selected:
        lines.extend(
            [
                '',
                '## 与' + GROUPS[prior['scenario']] + '对比',
                '',
                comparison(prior, current) + '。',
                '',
                '| 文件系统 | 连续写入 MB/s | 写入变化 | 连续回读含校验 MB/s | 读取变化 | 同盘复制到此卷 MB/s | 小文件写入 个/秒 | 小文件回读 个/秒 |',
                '| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |',
            ]
        )
        for fs in FILESYSTEMS:
            v = current['rates'][fs]
            b = prior['rates'][fs]
            lines.append(
                f'| {fs} | {v["write"]:.2f} | {pct(v["write"], b["write"])} | {v["read"]:.2f} | {pct(v["read"], b["read"])} | {v["copyIn"]:.2f} | {v["smallWrite"]:.1f} | {v["smallRead"]:.1f} |'
            )
    lines += [
        '',
        '## 核对范围',
        '',
        '每卷各 4 次 1 GiB 连续读写，每方向 2 次同盘复制，每卷 4 组 512 个 4 KiB 文件。全部回读核对 SHA-256。',
        '读取包含 SHA-256 时间。写入包含同步请求和关闭文件的时间。小文件是即时回读，可能命中缓存。本轮未重新插拔，结果不能证明断电持久性。',
        '只有本轮新建并核实过的样本参与清理。原盘其他数据和现有分区均保留。',
    ]
    (directory / '报告.md').write_text('\n'.join(lines) + '\n')


def perform(args):
    try:
        before = probe()
    except InactiveMedia as error:
        if args.scenario:
            raise
        print(str(error))
        print('仅读取设备信息，未挂载、未测速。')
        return
    if not args.scenario:
        print(
            before['model'],
            before['bus'],
            before['link']['label'],
            '原分区匹配' if before['original'] else '设备或分区不同',
        )
        for key, volume in before['volumes'].items():
            print(
                key,
                volume['provider'],
                '可读写' if volume['rw'] else '只读',
                round(volume['freeBytes'] / 1e9, 1),
                'GB 可用',
            )
        print('仅读取设备信息，未测速。')
        if before['ready']:
            print('本次连接确认码', before['token'])
        return
    check_run(before, args.scenario, args.confirm, args.different_device)
    require(
        bool(args.note) and 1 <= len(args.note.strip()) <= 160 and args.note.isprintable(),
        '请用 --note 简述本轮实际线材、转接设备和变更项',
    )
    prior = read_all()
    require(
        PROJECT.stat().st_dev == Path.home().stat().st_dev
        and PROJECT.resolve() == PROJECT
        and not str(PROJECT).startswith('/Volumes/')
        and LOG.resolve() == LOG,
        '本地记录不能位于外置盘或链接目录',
    )
    require(shutil.disk_usage(PROJECT).free > 3 * LENGTH, '本机空间不足 3 GiB')
    timestamp = datetime.now(timezone.utc)
    path = LOG / (timestamp.strftime('%Y%m%d-%H%M%SZ-') + args.scenario + '-' + secrets.token_hex(4))
    path.mkdir(mode=0o700, parents=True)
    require(path.resolve() == path and path.stat().st_dev == PROJECT.stat().st_dev, '本地记录位置异常')
    method = {**before, 'scenario': args.scenario, 'note': args.note, 'timestamp': timestamp.isoformat()}
    save_json(path / 'before.json', method)
    events = []

    def guard():
        now = probe()
        check_run(now, args.scenario, before['token'], args.different_device)
        for fs in FILESYSTEMS:
            require(now['volumes'][fs]['stDev'] == before['volumes'][fs]['stDev'], '挂载发生变化')

    def record(event):
        events.append(event)
        save_json(path / ('round-%02d.json' % len(events)), event)
        unit = '个/秒' if event['kind'] == 'small' else 'MB/s'
        print(
            len(events),
            '/20',
            event['kind'],
            event['destination'],
            round(event['write'], 2),
            round(event['read'], 2),
            unit,
            'SHA-256 OK',
            flush=True,
        )

    paths = {key: Path(v['path']) for key, v in before['volumes'].items()}
    result = run_trials(
        paths, path, guard, record, expected_devices={k: v['stDev'] for k, v in before['volumes'].items()}
    )
    guard()
    finished = {**method, **result, 'events': events, 'finished': datetime.now(timezone.utc).isoformat()}
    summarize(finished)
    write_report(path, finished, prior)
    save_json(path / 'result.json', finished)
    checksum = hashlib.sha256((path / 'result.json').read_bytes()).hexdigest()
    (path / 'result.sha256').write_text(checksum + '\n')
    print('本地报告', path / '报告.md')
    print(*report_lines(read_all()), sep='\n')


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--scenario', choices=['cable', 'tb4', 'driver'])
    cli.add_argument('--note')
    cli.add_argument('--confirm')
    cli.add_argument('--different-device', action='store_true')
    cli.add_argument('--report', action='store_true')
    args = cli.parse_args()
    if args.report:
        print(*report_lines(read_all()), sep='\n')
        return
    require(sys.platform == 'darwin' and os.geteuid() != 0, '仅限 macOS 普通用户')
    perform(args)


if __name__ == '__main__':
    try:
        main()
    except (ValueError, KeyError, OSError, subprocess.SubprocessError) as error:
        print('未完成，停止测试。', str(error), file=sys.stderr)
        sys.exit(1)
