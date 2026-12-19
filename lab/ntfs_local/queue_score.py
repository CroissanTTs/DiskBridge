# SPDX-License-Identifier: MIT
"""Replay the private trial's queue selection. Emit no paths, timestamps or device IDs."""

import argparse
import csv
import sys
from pathlib import Path
from statistics import median
from typing import NamedTuple

from measure import Group

CHOICES = ((6, 1024), (1, 1024), (2, 1024), (4, 1024), (8, 1024),
           (12, 1024), (4, 512), (8, 512), (6, 256), (12, 256))
# Build 46 uses the same switch schedule, with paired alignment controls.
# An old log has no build ID, so its original labels remain the default.
ALIGNMENT = tuple((depth, size, aligned)
                  for depth, size in ((6, 1024), (4, 1024), (8, 1024), (6, 512), (6, 256))
                  for aligned in (0, 1))
ORDER = (*range(10), *range(9, -1, -1), *range(5, 10), *range(5))
MAX_BYTES = 16 << 20


class Audit(NamedTuple):
    choice: int
    medians: list
    peaks: list


def require(ok):
    if not ok:
        raise ValueError("incomplete, inconsistent or unsuccessful queue trial")


def number(field):
    require(0 < len(field) <= 20 and field.isascii() and field.isdecimal())
    n = int(field)
    require(n < 1 << 64)
    return n


def parse(text):
    require(0 < len(text) <= MAX_BYTES and text.isascii() and text.endswith("\n"))
    require(text.count("\n") <= 2 * 16384 + len(ORDER))
    records = iter(text[:-1].split("\n"))
    groups, events = [], {}
    last = None
    for record in records:
        fields = record.split()
        if len(fields) == 6 and fields[0] == "queue":
            index, before, after, finished, error = map(number, fields[1:])
            require(index == len(groups) and index > 0 and index not in events and not error)
            events[index] = (before, after, finished)
            continue
        require(len(fields) == 16 and fields[0] == "group" and len(groups) < 16384)
        g = Group(*(s if i == 7 else number(s) for i, s in enumerate(fields[1:])))
        require(g.success == 1 and g.profile == 10 and 1 <= g.count <= 72)
        require(g.size <= g.count << 20 and g.start < g.end)
        require(g.cause in ("limit", "idle", "budget", "fence", "other", "eof"))
        require((g.count == 72) == (g.cause == "limit"))
        require(g.wait_ns <= g.incoming and g.incoming + g.engine + g.sync <= g.end - g.start)
        io = next(records, "").split()
        require(len(io) == 7 and io[0] == "io")
        totals = (g.device_bytes, g.barriers, *map(number, io[1:]))
        if groups:
            require(groups[-1].end <= g.start and all(a <= b for a, b in zip(last, totals)))
        groups.append(g)
        last = totals
    return groups, events


def audit(text):
    """Reconstruct all 30 windows independently, then check every recorded switch."""
    groups, events = parse(text)
    samples = [(i, g.incoming + g.engine + g.sync) for i, g in enumerate(groups, 1)
               if g.count == 72 and g.size == 72 << 20][192:432]
    # The worker abandons a sweep on a long stall. Never rank an incomplete run.
    require(len(samples) == 240 and all(0 < t <= 500_000_000 for _, t in samples))
    medians = [[] for _ in CHOICES]
    peaks = [0] * len(CHOICES)
    switches = {}
    for leg, slot in enumerate(ORDER):
        selected = samples[leg * 8 + 1:(leg + 1) * 8]
        times = [v for _, v in selected]
        medians[slot].append(median(times))
        peaks[slot] = max(peaks[slot], *times)
        if leg + 1 < len(ORDER) and slot != ORDER[leg + 1]:
            switches[selected[-1][0]] = (slot, ORDER[leg + 1], 0)

    base = medians[0]
    valid = [0]
    for i in range(1, len(CHOICES)):
        faster = sum(100 * t < 97 * b for t, b in zip(medians[i], base))
        if faster >= 2 and 100 * sum(medians[i]) < 97 * sum(base) and 4 * peaks[i] <= 5 * peaks[0]:
            valid.append(i)
    winner = min(valid, key=lambda i: sum(medians[i]))
    switches[samples[-1][0]] = (ORDER[-1], winner, 1)
    require(switches == events)
    return Audit(winner, medians, peaks)


def rows(result, study="queue"):
    require(study in ("queue", "alignment"))
    choices = ALIGNMENT if study == "alignment" else CHOICES
    for i, (workers, block, *aligned) in enumerate(choices):
        a, b, c = result.medians[i]
        yield dict(workers=workers, block_KiB=block, **({"aligned": aligned[0]} if aligned else {}),
                   round_1_ns=a, round_2_ns=b, round_3_ns=c,
                   peak_ns=result.peaks[i], selected=int(result.choice == i))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("log", type=Path)
    p.add_argument("--study", choices=("queue", "alignment"), default="queue",
                   help="queue for builds 44–45, alignment for build 46")
    args = p.parse_args()
    try:
        with args.log.open("rb") as f:
            result = audit(f.read(MAX_BYTES + 1).decode("ascii"))
    except (OSError, ValueError) as e:
        p.error(str(e))
    table = list(rows(result, study=args.study))
    out = csv.DictWriter(sys.stdout, fieldnames=table[0], lineterminator="\n")
    out.writeheader()
    out.writerows(table)


if __name__ == "__main__":
    main()
