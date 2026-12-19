# SPDX-License-Identifier: MIT
"""Synthetic traces exercise the independent decision check without a device."""

import unittest

from queue_score import audit, rows


def trace(speed=90_000_000, target=5, peak=None, expected=5):
    events = []
    order = [*range(10), *range(9, -1, -1), *range(5, 10), *range(5)]
    count = 0

    def append(ns, size=72):
        nonlocal count
        begin = count * 600_000_000
        count += 1
        kind = "limit" if size == 72 else "idle"
        events.append(
            f"group {begin} {begin+ns+42} {size} {size<<20} 200000 100000 {ns-300000} "
            f"{kind} 1 {count*(72<<20)} {count*2} 0 10 1 2\n"
        )
        events.append(f"io {count} {count*73} {count*8192} {count*(72<<20)} {count} {count}\n")

    for _ in range(192):
        append(550_000_000)
    for i, slot in enumerate(order):
        append(490_000_000)  # switch overhead, not part of the seven measurements
        append(101_000_000, 13)  # short tail must never count
        for sample in range(7):
            duration = speed if slot == target else 100_000_000
            if sample == 3 and slot == target and peak:
                duration = peak
            append(duration)
        finished = int(i == len(order)-1)
        next_slot = expected if finished else order[i+1]
        if finished or next_slot != slot:
            events.append(f"queue {count} {slot} {next_slot} {finished} 0\n")
    append(8_000_000)
    return "".join(events)


class TestAudit(unittest.TestCase):
    def test_selected(self):
        trial = audit(trace())
        self.assertEqual(trial.choice, 5)
        table = list(rows(trial))
        self.assertEqual(len(table), 10)
        self.assertEqual(sum(v["selected"] for v in table), 1)
        self.assertEqual(table[5]["round_3_ns"], 90_000_000)
        self.assertEqual(table[5]["peak_ns"], 90_000_000)
        self.assertEqual(table[5]["workers"], 12)
        self.assertEqual(table[5]["block_KiB"], 1024)

    def test_alignment_pairs(self):
        trial = audit(trace())
        table = list(rows(trial, study="alignment"))
        self.assertEqual(len(table), 10)
        self.assertEqual(sum(v["selected"] for v in table), 1)
        for i, label in enumerate([(6, 1024), (4, 1024), (8, 1024), (6, 512), (6, 256)]):
            for aligned in (0, 1):
                row = table[2*i+aligned]
                self.assertEqual((row["workers"], row["block_KiB"]), label)
                self.assertEqual(row["aligned"], aligned)
        self.assertEqual(table[5]["selected"], 1)
        with self.assertRaises(ValueError):
            list(rows(trial, study="guess"))

    def test_cutoffs(self):
        self.assertEqual(audit(trace(speed=97_000_000, expected=0)).choice, 0)
        self.assertEqual(audit(trace(peak=125_000_001, expected=0)).choice, 0)
        self.assertEqual(audit(trace(peak=125_000_000)).choice, 5)
        self.assertEqual(audit(trace(peak=400_000_000, expected=0)).choice, 0)

    def test_rejects(self):
        data = trace()
        change = next(s for s in data.splitlines(True) if s.startswith("queue "))
        for bad in (
            "",
            data[:-1],
            data.split(change)[0],
            data.replace(change, ""),
            data.replace(change, change*2),
            data.replace(change, change.replace(" 0 1 0 0", " 0 6 0 0")),
            data.replace(" 5 1 0\n", " 6 1 0\n"),
            data.replace(" 5 1 0\n", " 5 1 16\n"),
            data.replace("limit 1 ", "limit 0 ", 1),
            data.replace("io 1 ", "io -1 ", 1),
            data.replace("io 3 ", "io 0 ", 1),
            data.replace(" 72 ", " 73 ", 1),
            data.replace("io ", "extra ", 1),
            data.replace("io ", "io 500 ", 1),
            data.replace("limit", "xxxx", 1),
            data.replace("200000", "9999999999999999999999", 1),
            data + change,
            data + "\n",
        ):
            with self.subTest(size=len(bad)):
                with self.assertRaises(ValueError):
                    audit(bad)


if __name__ == "__main__":
    unittest.main()
