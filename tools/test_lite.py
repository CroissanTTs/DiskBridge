"""No signing identity, real device, or Electron dependency needed for these tests."""

import json
from pathlib import Path
import plistlib
import tempfile
import unittest
from unittest.mock import patch

import macos


class NativeLite(unittest.TestCase):
    def test_host_manifest_and_native_contents(self):
        pkg = json.loads((macos.ROOT / 'package.json').read_text())
        with tempfile.TemporaryDirectory() as temp:
            stage = Path(temp)
            with patch.object(macos, 'make_icon', side_effect=lambda _, icon: icon.write_bytes(b'fixture')):
                app = macos.lite_host(stage)
            info = plistlib.loads((app / 'Contents/Info.plist').read_bytes())
            self.assertEqual(info['CFBundleIdentifier'], 'app.diskbridge.desktop')
            self.assertEqual(info['CFBundleVersion'], pkg['macOSBuild'])
            self.assertEqual(info['CFBundleShortVersionString'], pkg['version'])
            self.assertTrue(info['LSUIElement'])
            self.assertFalse((app.parent / 'DiskBridgeTools.app').exists())
            self.assertEqual(
                {p.name for p in (app / 'Contents/Resources').iterdir()},
                {'DiskBridge.icns', '开始使用.txt', 'LICENSE.txt'},
            )
            self.assertFalse((app / 'Contents/Frameworks').exists())
            with self.assertRaises(FileExistsError):
                macos.lite_host(stage)

    def test_only_expected_native_payload(self):
        with tempfile.TemporaryDirectory() as temp:
            stage = Path(temp)
            with patch.object(macos, 'make_icon', side_effect=lambda _, icon: icon.write_bytes(b'fixture')):
                app = macos.lite_host(stage)
            with self.assertRaises(RuntimeError):
                macos.verify_lite(app, signed=False)
            with patch.object(macos, 'OUT', stage):
                for name in ('DiskBridge', 'DiskBridgeControl', 'DiskBridgeNTFS'):
                    (stage / name).write_bytes(b'test executable')
                with patch.object(macos, 'definition', return_value={'CFBundleVersion': 'test'}):
                    macos.native_payload(app, None)
            macos.verify_lite(app, signed=False)
            unexpected = app / 'Contents/Resources/app.asar'
            unexpected.write_bytes(b'unexpected payload')
            with self.assertRaises(RuntimeError):
                macos.verify_lite(app, signed=False)
            unexpected.unlink()
            unexpected.symlink_to(app / 'Contents/Resources/LICENSE.txt')
            with self.assertRaises(RuntimeError):
                macos.verify_lite(app, signed=False)


if __name__ == '__main__':
    unittest.main()
