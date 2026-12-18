"""Regression checks for the 512 GB same-volume measurements."""

import copy
import unittest

import paired_summary as pairs


class PairedSummary(unittest.TestCase):
    def setUp(self):
        self.rows = pairs.read_rows()

    def test_complete_measured_series(self):
        data = pairs.summary(self.rows)
        self.assertEqual(len(self.rows), 450)
        self.assertEqual(len(data["files"]), 13)
        self.assertEqual(len(data["edits"]), 8)
        size = 2048 * pairs.MIB
        self.assertAlmostEqual(
            data["files"][size]["APFS"]["overwrite"], 964.7, places=1
        )
        self.assertAlmostEqual(
            data["files"][size]["NTFS38"]["overwrite"], 448.2, places=1
        )
        self.assertAlmostEqual(
            data["files"][size]["NTFS39"]["overwrite"], 963.3, places=1
        )
        self.assertLess(
            data["files"][pairs.MIB]["NTFS39"]["read"],
            0.95 * data["files"][pairs.MIB]["APFS"]["read"],
        )
        self.assertEqual(pairs.summary(list(reversed(self.rows))), data)

    def test_reject_missing_duplicate_and_mismatched_operation(self):
        with self.assertRaises(ValueError):
            pairs.summary(self.rows[:-1])
        with self.assertRaises(ValueError):
            pairs.summary(self.rows[:-1] + [self.rows[0]])
        row = next(v for v in self.rows if v["operation"] == "edit")
        row["offset"] = str(int(row["offset"]) + 1)
        with self.assertRaises(ValueError):
            pairs.summary(self.rows)

    def test_reject_unverified_cached_or_incomplete_write(self):
        for field, bad in (
            ("verified", "no"),
            ("same_id", "no"),
            ("barriers", "1"),
            ("physical_read_while_reading", "0"),
            ("physical_write_bytes", "0"),
            ("read_ms", "nan"),
            ("write_ms", "0"),
            ("write_MB_s", "-1"),
            ("fsync_ms", "0"),
            ("fullsync_close_ms", "0"),
        ):
            with self.subTest(field=field):
                sample = copy.deepcopy(self.rows)
                row = next(
                    v
                    for v in sample
                    if v["format"] == "NTFS39" and v["operation"] == "overwrite"
                )
                row[field] = bad
                with self.assertRaises(ValueError):
                    pairs.summary(sample)
