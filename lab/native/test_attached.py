"""No device access. Verify that the Finder lab only accepts its own virtual disk."""

import unittest
from pathlib import Path


class AttachmentTests(unittest.TestCase):
    def test_ownership_is_strict(self):
        from attached import require_bound

        image = Path('/private/tmp/volume-lab-X/fixture.ntfs')
        entity = {'dev-entry': '/dev/disk5'}
        row = {'image-path': str(image), 'system-entities': [entity]}
        disk = {
            'DeviceIdentifier': 'disk5',
            'VirtualOrPhysical': 'Virtual',
            'Size': 268435456,
            'BusProtocol': 'Disk Image',
            'WholeDisk': True,
        }
        require_bound(image, '/dev/disk5', [row], disk)
        large = 10 * 1024**3
        require_bound(image, '/dev/disk5', [row], dict(disk, Size=large), large)
        for wrong in [0, 4096, large + 1]:
            with self.assertRaises(ValueError):
                require_bound(image, '/dev/disk5', [row], dict(disk, Size=wrong), wrong)
        with self.assertRaises(ValueError):
            require_bound(image, '/dev/disk5', [row], disk, large)
        for rows in [
            [],
            [row, row],
            [{**row, 'image-path': '/another.img'}],
            [{**row, 'system-entities': [entity, entity]}],
            [{**row, 'system-entities': [{'dev-entry': '/dev/disk4'}]}],
        ]:
            with self.assertRaises(ValueError):
                require_bound(image, '/dev/disk5', rows, disk)
        for change in [
            {'VirtualOrPhysical': 'Physical'},
            {'BusProtocol': 'USB'},
            {'DeviceIdentifier': 'disk6'},
            {'WholeDisk': False},
            {'Size': 4096},
        ]:
            with self.assertRaises(ValueError):
                require_bound(image, '/dev/disk5', [row], dict(disk, **change))

    def test_idle_original_only(self):
        from attached import require_idle

        media = {
            'DeviceIdentifier': 'disk42',
            'BusProtocol': 'USB',
            'MountPoint': '',
            'WholeDisk': True,
            'VirtualOrPhysical': 'Physical',
            'Internal': False,
        }
        ntfs = {
            'DeviceIdentifier': 'disk42s3',
            'ParentWholeDisk': 'disk42',
            'MountPoint': '',
            'WritableVolume': False,
        }
        apfs = dict(ntfs, DeviceIdentifier='disk52s1', ParentWholeDisk='disk52')
        pair = (media, {'NTFS': ntfs, 'APFS': apfs}, 255693160448, True, 'hash')
        require_idle(['disk42'], pair, '/dev/disk421s1 on /Volumes/mock (apfs, local)')
        for physical in (['disk42', 'disk43'], ['disk43'], []):
            with self.assertRaises(ValueError):
                require_idle(physical, pair, '')
        for name in ('disk42', 'disk42s1', 'disk42s3', 'disk52s1', 'disk52s2s1'):
            with self.assertRaises(ValueError):
                require_idle(['disk42'], pair, '/dev/' + name + ' on /Volumes/DB (apfs)')
        for key in ['NTFS', 'APFS']:
            for change in [dict(MountPoint='/Volumes/other'), dict(WritableVolume=True)]:
                wrong = {**pair[1], key: {**pair[1][key], **change}}
                with self.assertRaises(ValueError):
                    require_idle(['disk42'], (media, wrong, *pair[2:]), '')
        with self.assertRaises(ValueError):
            require_idle(['disk42'], (*pair[:3], False, 'other'), '')
        with self.assertRaises(ValueError):
            require_idle(['disk42'], ({**media, 'Internal': True}, *pair[1:]), '')

    def test_fault_target_must_be_the_private_detached_file(self):
        import tempfile
        from faults import require_private

        with tempfile.TemporaryDirectory() as td:
            base = Path(td).resolve()
            work = base / 'finder-lab-local'
            work.mkdir()
            path = work / 'test.ntfs'
            with path.open('xb') as f:
                f.truncate(268435456)
            held = path.stat()
            require_private(base, path, held, [])
            for bad in [base / 'test.ntfs', base / 'wrong/test.ntfs', work / 'data', work / 'duplicate.ntfs']:
                with self.assertRaises(ValueError):
                    require_private(base, bad, held, [])
            with self.assertRaises(ValueError):
                require_private(base, path, held, [{'image-path': str(path)}])
            saved = work / 'saved'
            path.rename(saved)
            path.symlink_to(saved)
            with self.assertRaises(ValueError):
                require_private(base, path, held, [])
            path.unlink()
            with path.open('xb') as f:
                f.truncate(268435456)
            with self.assertRaises(ValueError):
                require_private(base, path, held, [])
            with path.open('wb') as f:
                f.truncate(4096)
            with self.assertRaises(ValueError):
                require_private(base, path, path.stat(), [])

    def test_apfs_bystanders(self):
        from attached import apfs_only
        disk = {
            'DeviceIdentifier': 'disk8', 'Content': 'GUID_partition_scheme', 'OSInternal': False,
            'Partitions': [
                {'Content': 'Microsoft Reserved', 'DeviceIdentifier': 'disk8s1'},
                {'Content': 'Apple_APFS', 'DeviceIdentifier': 'disk8s2'},
                {'Content': 'Apple_APFS', 'DeviceIdentifier': 'disk8s3'},
            ]
        }
        self.assertTrue(apfs_only(['disk8'], [disk]))
        repeated = dict(disk, Partitions=disk['Partitions'] + disk['Partitions'][:1])
        self.assertFalse(apfs_only(['disk8'], [repeated]))
        self.assertFalse(apfs_only(['disk9'], [disk]))
        self.assertFalse(apfs_only(['disk8'], []))
        self.assertFalse(apfs_only(['disk8'], [dict(disk, OSInternal=True)]))
        self.assertFalse(apfs_only(['disk8'], [dict(disk, Partitions=[])]))
        for other in ('Windows_NTFS', 'Microsoft Basic Data', 'Unknown', ''):
            p = [*disk['Partitions'], {'Content': other, 'DeviceIdentifier': 'disk8s4'}]
            self.assertFalse(apfs_only(['disk8'], [dict(disk, Partitions=p)]))

    def test_automatic_mount_rejects_unsafe_state(self):
        from attached import automatic_state
        ready = {'mode':'read-write','nextWrite':True,'writing':False,'canGrant':False}
        self.assertTrue(automatic_state(ready))
        for diff in ({'nextWrite':False},{'mode':'read-only'},{'writing':True},
                     {'reason':'check:dirty'},{'canGrant':True},{'recovery':'interrupted'}):
            self.assertFalse(automatic_state({**ready,**diff}))

    def test_first_mount_flushes_private_pending_events_only(self):
        from tempfile import TemporaryDirectory
        from unittest.mock import Mock, patch
        from attached import require_auto

        idle = dict(mode="read-write", nextWrite=True, writing=False, canGrant=False,
                    bsd="disk7", identity="a" * 64, token="session")
        busy = dict(idle, writing=True)
        with TemporaryDirectory() as root, patch("attached.os.fsync") as flush:
            access = Mock(side_effect=[busy, busy, idle])
            self.assertEqual(require_auto(Path(root), access), idle)
            flush.assert_called_once()
            flush.reset_mock()
            self.assertEqual(require_auto(Path(root), Mock(return_value=idle)), idle)
            for changed in (dict(busy, token="another"), dict(busy, identity="b" * 64),
                            dict(busy, bsd="disk8"), dict(busy, reason="check:dirty"),
                            dict(busy, nextWrite=False), dict(busy, recovery="interrupted")):
                with self.assertRaises(ValueError):
                    require_auto(Path(root), Mock(side_effect=[busy, changed]))
            flush.assert_not_called()

    def test_partitioned_image_requires_both_children_and_same_parent(self):
        from attached import require_bound
        from partitioned import devices

        image = Path('/private/tmp/finder-lab-EXAMPLE/test.ntfs')
        root = '/dev/disk9'
        both = [root + 's2', root + 's1', root]
        disk = dict(DeviceIdentifier='disk9', VirtualOrPhysical='Virtual', WholeDisk=True,
                    Size=268435456, BusProtocol='Disk Image')
        for scheme in ('GUID_partition_scheme', 'FDisk_partition_scheme'):
            expected = dict(disk, Content=scheme)
            rows = [{'image-path': str(image), 'system-entities': [{'dev-entry': d} for d in both]}]
            self.assertEqual(devices(rows[0]), sorted(both))
            require_bound(image, root, rows, expected, scheme=scheme)
            with self.assertRaises(ValueError):
                require_bound(image, root, rows, expected)
            with self.assertRaises(ValueError):
                require_bound(image, root, rows, dict(expected, VirtualOrPhysical='Physical'), scheme=scheme)
            with self.assertRaises(ValueError):
                require_bound(image, root, rows, disk, scheme=scheme)
            for wrong in (both[1:], [root, root+'s1', '/dev/disk8s2'], both+[root+'s2']):
                report = {'image-path': str(image), 'system-entities': [{'dev-entry': d} for d in wrong]}
                with self.assertRaises(ValueError):
                    devices(report)
                with self.assertRaises(ValueError):
                    require_bound(image, root, [report], expected, scheme=scheme)

    def test_driver_identity(self):
        from attached import require_driver

        clean = {
            'installed': True,
            'groupAvailable': True,
            'locationMatches': True,
            'enabled': True,
            'otherNTFS': False,
        }
        require_driver(clean, [])
        for k in clean:
            with self.assertRaises(ValueError):
                require_driver(dict(clean, **{k: not clean[k]}), [])
        with self.assertRaises(ValueError):
            require_driver(clean, ['disk42'])


if __name__ == '__main__':
    unittest.main()
