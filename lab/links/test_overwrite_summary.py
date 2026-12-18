from pathlib import Path
import json
import unittest

import overwrite_summary


class OverwriteSummary(unittest.TestCase):
    def setUp(self):
        source = Path(__file__).resolve().parents[2] / "docs/bench/overwrite-36.json"
        self.record = json.loads(source.read_text(encoding="utf-8"))

    def test_original_measurements(self):
        values = overwrite_summary.summary(self.record)
        self.assertEqual(sum(r["runs"] * 2 for r in values), 34)
        self.assertEqual([r["meetsTarget"] for r in values], [True, True, False, False])
        self.assertAlmostEqual(values[0]["NTFSwrite"], 1244.7085, places=3)
        self.assertAlmostEqual(values[0]["APFSwrite"], 1243.7434, places=3)

    def test_reject_missing_pair_or_missing_sync(self):
        with self.assertRaises(ValueError):
            overwrite_summary.summary({**self.record, "pairs": self.record["pairs"][:-1]})
        self.record["pairs"][0]["NTFS"][0]["fsyncMs"] = 0
        with self.assertRaises(ValueError):
            overwrite_summary.summary(self.record)
