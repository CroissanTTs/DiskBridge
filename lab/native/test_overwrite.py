"""Exercise the overwrite guard using only a private regular file."""

import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch


class OverwriteTests(unittest.TestCase):
    def test_reject_no_fast_path_and_inconsistent_counters(self):
        from stream_io import check_overwrite

        length = 32 << 20
        before = {"streamed": 1, "barriers": 2, "writeBytes": 8}
        after = {"streamed": length + 1, "barriers": 4, "writeBytes": length + 8}
        self.assertEqual(check_overwrite(before, after, length)["fastBytes"], length)
        for bad in [dict(after, streamed=1), dict(after, streamed=0),
                    dict(after, writeBytes=length), dict(after, barriers=2),
                    dict(after, streamed=False), {}]:
            with self.assertRaises(ValueError):
                check_overwrite(before, bad, length)

    @unittest.skipUnless(os.uname().sysname == "Darwin", "macOS sync flags required")
    def test_existing_regular_file_retains_identity_and_suffix(self):
        from stream_io import FILE, overwrite, digest

        original = bytearray(b"old!" * 262144 + b"untouched")
        change = b"NEW!" * 262144
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp).resolve()
            name = folder / FILE
            name.write_bytes(original)
            number = name.stat().st_ino
            with self.assertRaises(ValueError):
                overwrite(folder, FILE, number + 1, original, change)
            with self.assertRaises(ValueError):
                overwrite(folder, FILE, number, b"z" * len(original), change)
            self.assertEqual(name.read_bytes(), original)
            real = os.pwrite
            with patch("os.pwrite", side_effect=lambda fd, b, at: real(fd, b[:65536], at)):
                report = overwrite(folder, FILE, number, original, change)
            self.assertEqual(name.read_bytes(), change + b"untouched")
            self.assertEqual(name.stat().st_ino, number)
            self.assertEqual(report["after"], digest(name.read_bytes()))
            self.assertEqual(report["before"], digest(original))
            self.assertNotEqual(report["before"], report["after"])
            self.assertEqual(report["bytes"], len(change))

    def test_link_is_never_a_target(self):
        from stream_io import FILE, overwrite

        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp).resolve()
            real = folder / "sample"
            old = bytes(1024 * 1024)
            real.write_bytes(old)
            link = folder / FILE
            link.symlink_to(real)
            with self.assertRaises(ValueError):
                overwrite(folder, FILE, real.stat().st_ino, old, bytes([1]) * len(old))
            self.assertEqual(real.read_bytes(), old)
