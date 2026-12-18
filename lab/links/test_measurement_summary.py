"""Verify the published CSV without access to benchmark devices."""

import unittest

import measurement_summary as data


class PublicMeasurements(unittest.TestCase):
    def setUp(self):
        self.rows = data.read_rows()

    def test_all_series_and_paired_records(self):
        result = data.summarize(self.rows)
        self.assertEqual((len(self.rows), len(result)), (100, 30))
        usb = result[("U", "create", 2**30, "NTFS", "unspecified", "main")]
        self.assertAlmostEqual(usb[0], 904.5365, places=4)
        self.assertAlmostEqual(usb[1], 930.5430, places=4)
        self.assertEqual(
            [r["passed"] for r in data.comparisons(result)], [True, True, True, False, False]
        )

    def test_missing_duplicate_and_mislabelled(self):
        bad = [self.rows[:-1], self.rows + [self.rows[-1]], self.rows[1:] + [self.rows[1]]]
        for field, value in [
            ("filesystem", "APFS"),
            ("build", "36"),
            ("link_gbps", "40"),
            ("write_seconds", "nan"),
            ("read_seconds", "0"),
            ("write_rate", "2000"),
            ("trial", "0"),
            ("unit", "files/s"),
            ("sha256_passed", "0"),
        ]:
            bad.append([{**self.rows[0], field: value}] + self.rows[1:])
        for rows in bad:
            with self.assertRaises(ValueError):
                data.summarize(rows)

    def test_wrong_timing_despite_consistent_rounded_speed(self):
        # The independent per-round overwrite report must agree too.
        row = next(r for r in self.rows if r["workload"] == "save")
        row["read_seconds"] = "1"
        row["read_rate"] = str(int(row["bytes_per_file"]) / 1e6)
        with self.assertRaises(ValueError):
            data.summarize(self.rows)


if __name__ == "__main__":
    unittest.main()
