"""File-only lab. No tests here can start a run on external media."""

import copy
from pathlib import Path
import tempfile
import unittest


class LinkTests(unittest.TestCase):
    def test_disconnected_and_unmounted_inventory(self):
        import contextlib
        import io
        from types import SimpleNamespace
        from unittest.mock import patch

        import main

        pair = (
            {'DeviceIdentifier': 'disk8'},
            {'NTFS': {'MountPoint': ''}, 'APFS': {'MountPoint': ''}},
            99,
            True,
            'abc',
        )
        with patch('main.run_trials') as write, patch('hardware.command') as system:
            for source, expected in [
                (patch('hardware.du', return_value={'AllDisksAndPartitions': []}), '未检测到外接物理盘'),
                (patch('hardware.disk_pair', return_value=pair), '两个数据卷均未挂载'),
                (
                    patch(
                        'hardware.disk_pair',
                        return_value=(
                            pair[0],
                            {**pair[1], 'APFS': {'MountPoint': '/Volumes/DB-APFS'}},
                            *pair[2:],
                        ),
                    ),
                    'DB-NTFS 未挂载',
                ),
            ]:
                with source, contextlib.redirect_stdout(io.StringIO()) as output:
                    main.perform(SimpleNamespace(scenario=None))
                    self.assertIn(expected, output.getvalue())
                    self.assertNotIn('确认码', output.getvalue())
                    with self.assertRaisesRegex(ValueError, expected):
                        main.perform(SimpleNamespace(scenario='driver'))
            system.assert_not_called()
            write.assert_not_called()

    def test_unrecognized_layout_remains_an_error(self):
        from unittest.mock import patch
        from types import SimpleNamespace
        import main

        with patch('hardware.du', side_effect=[{'AllDisksAndPartitions': [{}]}, {'Containers': []}]):
            with self.assertRaisesRegex(ValueError, '没有唯一匹配'):
                main.perform(SimpleNamespace(scenario=None))

    def test_usb_port_beats_similar_names(self):
        from hardware import usb_link, mbps

        hub = {
            'USBKeyLocationID': '0x70100000',
            'USBDeviceKeyLinkSpeed': 'Up to 10 Gb/s',
            '_name': 'NVME',
            '_items': [
                {'_name': 'NVME', 'USBDeviceKeyLinkSpeed': '480 Mb/s', 'USBKeyLocationID': '0x70200000'}
            ],
        }
        selected = usb_link('IODeviceTree:/root@11110000/port-ss@70200000', [hub])
        self.assertEqual(selected['mbps'], 480)
        self.assertEqual(mbps('Up to 10 Gb/s'), 10000)
        self.assertEqual(mbps('5 Gbps'), 5000)
        self.assertEqual(mbps('40 Gb/s x1'), 40000)
        self.assertIsNone(mbps('USB 3.2 Gen 2'))
        self.assertIsNone(usb_link('...@99990000', [hub]))
        self.assertIsNone(usb_link('...@70200000', [hub, hub]))

    def test_ambiguous_paths_and_identity(self):
        from hardware import provider, check_run

        line = '/dev/disk17s3 on /Volumes/DB-NTFS (volisle, local, noowners, fskit)'
        root = '/Volumes/DB-NTFS'
        self.assertEqual(provider(line, 'disk17s3', root), 'volisle')
        for changed in [line + '\n' + line, line.replace('s3', 's4'), line.replace('DB-NTFS', 'DB-NTFS 1')]:
            with self.assertRaises(ValueError):
                provider(changed, 'disk17s3', root)
        state = {'token': 'a' * 16, 'original': True, 'bus': 'USB', 'ready': True, 'link': {'mbps': 480}}
        with self.assertRaises(ValueError):
            check_run(state, 'cable', 'a' * 16, False)
        with self.assertRaises(ValueError):
            check_run(state, 'cable', 'bad', False)
        with self.assertRaises(ValueError):
            check_run(dict(state, ready=False), 'driver', 'a' * 16, False)
        with self.assertRaises(ValueError):
            check_run(dict(state, original=False), 'driver', 'a' * 16, False)
        check_run(state, 'driver', 'a' * 16, False)
        check_run(dict(state, link={'mbps': 10000}), 'cable', 'a' * 16, False)

    def test_diskbridge_fallback_requires_concordant_live_session(self):
        from hardware import bridge_identity_ok

        v = dict(DeviceIdentifier='disk8s3', Content='Microsoft Basic Data', FilesystemType='msdos')
        status = dict(
            enabled=True, installed=True, locationMatches=True, groupAvailable=True, otherNTFS=False
        )
        active = dict(
            bsd='disk8s3',
            mode='read-write',
            token='12345678-1234-1234-1234-123456789abc',
            canGrant=False,
            nextWrite=True,
            writing=False,
        )
        self.assertTrue(bridge_identity_ok(v, 'diskbridgentfs', True, status, active))
        self.assertTrue(
            bridge_identity_ok(
                v,
                'diskbridgentfs',
                False,
                status,
                dict(active, mode='read-only', reason='preference', nextWrite=False, canGrant=True),
            )
        )
        for driver in ['ntfs', 'volisle', 'msdos']:
            self.assertFalse(bridge_identity_ok(v, driver, True, status, active))
        for patch in [dict(Content='EFI'), dict(FilesystemType='apfs'), dict(FilesystemType='exfat')]:
            self.assertFalse(bridge_identity_ok({**v, **patch}, 'diskbridgentfs', True, status, active))
        for name in status:
            self.assertFalse(
                bridge_identity_ok(v, 'diskbridgentfs', True, {**status, name: not status[name]}, active)
            )
        for patch in [
            dict(token='abc'),
            dict(mode='read-only'),
            dict(bsd='disk8s2'),
            dict(reason='check:dirty'),
            dict(mode='stopped'),
        ]:
            self.assertFalse(bridge_identity_ok(v, 'diskbridgentfs', True, status, {**active, **patch}))

    def test_mixed_cable_and_driver_change_report(self):
        from report import baseline, report_lines, comparison

        old = baseline()
        new = dict(
            old,
            scenario='cable',
            link={**old['link'], 'label': '10 Gb/s', 'mbps': 10000},
            driver='diskbridgentfs',
            driverVersion='0.2.0',
        )
        text = chr(10).join(report_lines([old, new]))
        self.assertNotIn('仅换线', text)
        self.assertIn('换线复测', text)
        self.assertIn('两项', comparison(old, new))
        self.assertNotIn(
            '两项', comparison(old, dict(new, driver=old['driver'], driverVersion=old['driverVersion']))
        )

    def test_baseline(self):
        from report import baseline, comparison

        base = baseline()
        self.assertEqual(base['link']['mbps'], 480)
        self.assertEqual(round(base['rates']['NTFS']['write'], 2), 28.38)
        self.assertEqual(round(base['rates']['APFS']['read'], 2), 37.77)
        self.assertIn('驱动', comparison(base, dict(base, driver='diskbridgentfs')))
        self.assertIn('设备', comparison(base, dict(base, original=False)))
        self.assertIn('基线', comparison(base, base))

    def test_wrong_device_before_directory_creation(self):
        from bench import run_trials

        with tempfile.TemporaryDirectory() as td:
            root = Path(td).resolve()
            paths = {'NTFS': root / 'a', 'APFS': root / 'b'}
            for d in paths.values():
                d.mkdir()
            expected = {k: d.stat().st_dev for k, d in paths.items()}
            bad = {**expected, 'APFS': expected['APFS'] + 1}
            with self.assertRaises(ValueError):
                run_trials(paths, root, lambda: None, lambda e: None, 4096, 1, expected_devices=bad)
            probes = []

            def disconnect():
                probes.append(1)
                if len(probes) == 2:
                    raise RuntimeError('disconnected after opening')

            with self.assertRaises(RuntimeError):
                run_trials(paths, root, disconnect, lambda e: None, 4096, 1, expected_devices=expected)
            for d in paths.values():
                self.assertFalse(list(d.iterdir()))

    def test_preserve_replaced_file(self):
        from bench import folder, identity

        with tempfile.TemporaryDirectory() as td:
            root = Path(td).resolve()
            f = root / 'own'
            f.write_bytes(b'abc')
            with folder(root) as d:
                stamp = identity(d.info('own'))
                f.rename(root / 'previous')
                f.write_bytes(b'abc')
                with self.assertRaises(ValueError):
                    d.remove('own', stamp)
            self.assertEqual(f.read_bytes(), b'abc')

    def test_check_complete_comparison_inputs(self):
        from bench import ORDER, LENGTH, N, BLOCK
        from report import summarize

        events = []
        for kind, seq in ORDER.items():
            for letter in seq:
                dst = 'NTFS' if letter == 'N' else 'APFS'
                number = 1 + sum(e['destination'] == dst and e['kind'] == kind for e in events)
                speed = N if kind == 'small' else LENGTH / 1e6
                e = dict(
                    kind=kind,
                    destination=dst,
                    round=number,
                    write=speed,
                    read=speed,
                    writeSeconds=1,
                    readSeconds=1,
                    fullSync='ok',
                )
                if kind == 'small':
                    e.update(verified=N, readNoCache=N)
                else:
                    e.update(
                        bytes=LENGTH,
                        sha256='7' * 64,
                        blockSize=BLOCK,
                        writeNoCache='ok',
                        readNoCache='ok',
                        source='LOCAL' if kind == 'direct' else ('NTFS' if dst == 'APFS' else 'APFS'),
                        sourceNoCache='ok',
                    )
                events.append(e)
        report = dict(events=events, clean=True, seedSHA256='7' * 64, scenario='cable')
        self.assertTrue(summarize(report)['flagsOK'])
        self.assertEqual(summarize(report)['rates']['NTFS']['smallWrite'], N)
        for change in [
            dict(sha256='8' * 64),
            dict(round=3),
            dict(source='APFS'),
            dict(writeSeconds=0.5),
            dict(write=float('nan')),
        ]:
            bad = copy.deepcopy(report)
            bad['events'][0].update(change)
            with self.assertRaises(ValueError):
                summarize(bad)
        for bad in [
            dict(report, clean=False),
            dict(report, events=events[:-1]),
            dict(report, events=events[::-1]),
        ]:
            with self.assertRaises(ValueError):
                summarize(bad)
        bad = copy.deepcopy(report)
        bad['seedSHA256'] = '?' * 64
        for e in bad['events']:
            if e['kind'] != 'small':
                e['sha256'] = bad['seedSHA256']
        with self.assertRaises(ValueError):
            summarize(bad)
        events[0]['fullSync'] = 'ENOTSUP'
        self.assertFalse(summarize(report)['flagsOK'])

    def test_disposable_round_trip(self):
        from bench import run_trials

        with tempfile.TemporaryDirectory() as td:
            root = Path(td).resolve()
            dirs = {which: root / which for which in ('NTFS', 'APFS')}
            for directory in dirs.values():
                directory.mkdir()
                (directory / 'keep').write_text('original')
            events = []
            report = run_trials(
                dirs,
                root,
                lambda: None,
                events.append,
                file_bytes=2**20,
                small_count=4,
                expected_devices={k: v.stat().st_dev for k, v in dirs.items()},
            )
            self.assertEqual(len(events), 20)
            self.assertTrue(report['clean'])
            self.assertEqual(sum(e.get('verified', 0) for e in events), 32)
            self.assertEqual(
                ''.join(e['destination'][0] for e in events if e['kind'] == 'direct'), 'NAANANNA'
            )
            self.assertEqual(''.join(e['destination'][0] for e in events if e['kind'] == 'cross'), 'ANNA')
            self.assertEqual(''.join(e['destination'][0] for e in events if e['kind'] == 'small'), 'ANNANAAN')
            self.assertEqual(len(set(e['sha256'] for e in events if e['kind'] != 'small')), 1)
            for directory in dirs.values():
                self.assertEqual(list(directory.iterdir()), [directory / 'keep'])
                self.assertEqual((directory / 'keep').read_text(), 'original')

    def test_refuse_link_swap_and_interruption(self):
        from bench import run_trials

        with tempfile.TemporaryDirectory() as td:
            root = Path(td).resolve()
            (root / 'a').mkdir()
            (root / 'b').mkdir()
            (root / 'bad').symlink_to(root / 'b', target_is_directory=True)
            with self.assertRaises((ValueError, OSError)):
                run_trials(
                    {'NTFS': root / 'bad', 'APFS': root / 'a'},
                    root,
                    lambda: None,
                    lambda e: None,
                    2**16,
                    2,
                    expected_devices={'NTFS': root.stat().st_dev, 'APFS': root.stat().st_dev},
                )
            self.assertFalse(list((root / 'b').iterdir()))

            def unplug():
                raise RuntimeError('disconnected')

            with self.assertRaises(RuntimeError):
                run_trials(
                    {'NTFS': root / 'b', 'APFS': root / 'a'},
                    root,
                    unplug,
                    lambda e: None,
                    2**16,
                    2,
                    expected_devices={'NTFS': root.stat().st_dev, 'APFS': root.stat().st_dev},
                )
            self.assertFalse(list((root / 'a').iterdir()))


if __name__ == '__main__':
    unittest.main()
