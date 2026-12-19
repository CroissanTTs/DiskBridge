# SPDX-License-Identifier: MIT
"""Synthetic records only. An incomplete or modified run cannot become a pass."""

import io
import json
import unittest
from copy import deepcopy
from wide_score import (
    PLANS,
    TOTALS,
    MIB,
    GIB,
    assess,
    report,
    layout,
    steps,
    final_layout,
    load,
)


def input_log(mode="smoke"):
    rows = [
        {"checking_access": True},
        {"run": "Run-11223344-1234-4201-8432-0123456789ab", "marker": True},
    ]
    for case, name in enumerate(PLANS[mode]):
        rows.append({"case": name})
        for op, version, count, n in steps(name, mode):
            header = dict(
                workload="project" if name in ("mini", "engineering") else "single",
                set_bytes=TOTALS[name],
            )
            rows.append(dict(header, start=op))
            if op not in ("in_place_edit", "atomic_save"):
                for _, _, length in layout(name):
                    if length > 4 * GIB:
                        for offset in range(4 * GIB, length + 1, 4 * GIB):
                            rows.append(dict(progress=offset, bytes=length))
            parts = [min(4 * GIB, n - at) for at in range(0, n, 4 * GIB)]
            rows.append(
                dict(
                    header,
                    operation=op,
                    version=version,
                    files=count,
                    bytes=n,
                    io_ns=n + 600,
                    wall_ns=n + 8000,
                    sync_ns=0 if op.startswith("read") else 173,
                    max_io_ns=31,
                    slices=[[part, part + 8004] for part in parts],
                )
            )
        for i, (_, _, n) in enumerate(final_layout(name), 1):
            rows.append(
                dict(file=i, length=n, proof=f"{i:064x}", inode=i + 113 + case * 1000)
            )
        rows.append({"passed": name})
    return rows + [{"verified": True}, {"done": True}]


class Score(unittest.TestCase):
    def test_layout(self):
        for name, count, n in (
            ("large", 1, 64 * GIB),
            ("engineering", 380, 64 * GIB),
            ("mini", 94, 64 * MIB),
        ):
            files = layout(name)
            self.assertEqual((len(files), sum(x[2] for x in files)), (count, n))
            self.assertEqual(len({(folder, file) for folder, file, _ in files}), count)
        self.assertEqual(
            sum(
                n != m
                for (_, _, n), (_, _, m) in zip(layout("mini"), final_layout("mini"))
            ),
            30,
        )
        self.assertEqual(list(steps("large", "single"))[-2][3], 65539)
        self.assertEqual(len(list(steps("one", "short"))), 8)
        self.assertEqual(list(steps("mini", "full"))[4][3], 6927057)

    def test_anonymous(self):
        rows = input_log()
        run = assess(rows, "smoke")
        self.assertEqual(len(run.metrics), 13)
        self.assertFalse(run.kept)
        output = io.StringIO()
        report(run, output)
        self.assertEqual(len(output.getvalue().splitlines()), 14)
        for word in ("Run-", "inode", "proof", "11223344"):
            self.assertNotIn(word, output.getvalue())

    def test_native_and_strict_speed(self):
        from wide_score import check_readback, failed_overwrites
        import hashlib

        events = input_log("full")
        trace = assess(events, "full")
        digest = hashlib.sha256(json.dumps(events).encode()).hexdigest()
        records = [
            dict(
                case=name,
                file=v["file"],
                bytes=v["length"],
                proof=v["proof"],
                mft_match=True,
                nocache=True,
            )
            for name, files in trace.kept.items()
            for v in files.values()
        ]
        native = dict(
            verified=True,
            read_only=True,
            native="ntfs",
            files=len(records),
            bytes=sum(r["bytes"] for r in records),
            seconds=135.0,
            records=records,
            trace_hash=digest,
        )
        self.assertEqual(len(records), 381)
        check_readback(trace, native, digest)
        for k, v in (
            ("verified", 1),
            ("read_only", False),
            ("native", "nfs"),
            ("trace_hash", "f" * 64),
            ("bytes", 128 * GIB),
            ("files", 380),
            ("records", records[:-1]),
            ("records", records[:1] + records[:-1]),
        ):
            with self.subTest(k=k), self.assertRaises(ValueError):
                check_readback(trace, dict(native, **{k: v}), digest)
        for key, value in (
            ("mft_match", 0),
            ("nocache", False),
            ("proof", "e" * 64),
            ("file", True),
            ("case", "other"),
            ("bytes", 64 * GIB - 1),
        ):
            bad = deepcopy(native)
            bad["records"][0][key] = value
            with self.subTest(k=key), self.assertRaises(ValueError):
                check_readback(trace, bad, digest)
        self.assertEqual(failed_overwrites(trace), [])
        # Exactly 800 MB/s is not above threshold, even if transfer-only time is faster.
        large = [
            r
            for r in trace.metrics
            if r["case"] in trace.kept and r["operation"] == "overwrite"
        ]
        self.assertEqual(len(large), 2)
        for r in large:
            r["wall_ns"] = r["bytes"] * 1000 // 800
        self.assertEqual(failed_overwrites(trace), ["large", "engineering"])
        large[0]["wall_ns"] -= 1
        self.assertEqual(failed_overwrites(trace), ["engineering"])
        self.assertEqual(failed_overwrites(trace, 700), [])
        for r in large:
            r["wall_ns"] = r["bytes"] * 1000 // 700
        self.assertEqual(failed_overwrites(trace, 700), [])
        # Both display as 700.0. One nanosecond changes the actual verdict.
        large[1]["wall_ns"] += 1
        self.assertEqual(failed_overwrites(trace, 700), ["engineering"])
        self.assertEqual(failed_overwrites(trace), ["large", "engineering"])
        with self.assertRaises(ValueError):
            failed_overwrites(trace, 0)
        with self.assertRaises(ValueError):
            failed_overwrites(assess(input_log(), "smoke"))

    def test_refuse(self):
        rows = input_log()
        for key, value in [
            ("files", 0),
            ("bytes", True),
            ("wall_ns", 0),
            ("version", 7),
            ("io_ns", 0),
            ("max_io_ns", 10**18),
            ("sync_ns", -1),
            ("slices", []),
            ("untrusted", ""),
        ]:
            bad = deepcopy(rows)
            bad[4][key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                assess(bad, "smoke")
        for corrupt in (
            rows[:-1],
            rows + [{"done": True}],
            rows[:4] + rows[5:],
            rows[:-2] + [{"verified": False}, {"done": True}],
            rows[:4] + [{"failure": "I/O error"}] + rows[4:],
        ):
            with self.assertRaises(ValueError):
                assess(corrupt, "smoke")
        for k, v in (("proof", "x" * 64), ("file", 15), ("length", 3), ("inode", 0)):
            bad = deepcopy(rows)
            bad[-4][k] = v
            with self.assertRaises(ValueError):
                assess(bad, "smoke")
        with self.assertRaises(ValueError):
            assess(rows, "full")
        with self.assertRaises(ValueError):
            load(io.StringIO('{"checked":true,"checked":false}\n'))
        self.assertEqual(
            load(io.StringIO("".join(json.dumps(r) + "\n" for r in rows))), rows
        )


if __name__ == "__main__":
    unittest.main()
