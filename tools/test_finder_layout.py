# SPDX-License-Identifier: MIT
"""Unit tests for the narrow Finder layout writer. Does not mount anything."""
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from types import SimpleNamespace
from unittest.mock import patch

import finder_layout as layout


class InstallerLayout(unittest.TestCase):
    def test_round_trip_and_reject_bad_records(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            target = root / ".background/layout.tiff"
            with patch.object(Path, "stat", return_value=SimpleNamespace(
                    st_birthtime=1700000000, st_ino=81)), patch.object(Path, "is_symlink", return_value=False):
                alias = layout.alias_for(root, "Disk Bridge Setup", target)
            self.assertNotIn(str(root).encode(), alias)
            layout.check_alias(alias, "Disk Bridge Setup")
            for raw in (alias[:-1], alias + b"!", alias.replace(b"layout", b"secret"), b""):
                with self.assertRaises(ValueError):
                    layout.check_alias(raw, "Disk Bridge Setup")
            with self.assertRaises(ValueError):
                layout.check_alias(alias, "Another disk")
            points = {"Disk Bridge.app": (126, 135), "Applications": (340, 135), "隐私与安全性": (679, 80)}
            layout.write_layout(root, {"ShowToolbar": False}, {"backgroundImageAlias": alias}, points)
            store = layout.read_layout(root)
            self.assertEqual(store["."]["icvp"]["backgroundImageAlias"], alias)
            for name, pair in points.items():
                self.assertEqual(store[name]["Iloc"], pair)
            with self.assertRaises(FileExistsError):
                layout.write_layout(root, {}, {}, {})
            path = root / ".DS_Store"
            before = path.read_bytes()
            for change in (before[:-1], b"x" + before[1:], before.replace(b"DSDB", b"xxxx"),
                           before[:8204] + bytes([255] * 4) + before[8208:]):
                path.write_bytes(change)
                with self.assertRaises(ValueError):
                    layout.read_layout(root)


if __name__ == "__main__":
    unittest.main()
