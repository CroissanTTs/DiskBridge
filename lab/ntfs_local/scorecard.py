"""Recompute both physical runs from anonymized records, with no device access."""

import csv
import math
import re
from pathlib import Path
from statistics import median
from typing import NamedTuple

from outcome import SIZES

BENCH = Path(__file__).resolve().parents[2] / "docs" / "bench"
RUNS = (("initial", "8"), ("revised", "10"))
FIELDS = set(
    "run profile operation trial file_bytes write_ns write_MB_s read_ns read_MB_s max_pwrite_ms "
    "commits commit_ms write_nocache_errno read_nocache_errno fullsync_errno same_file verified "
    "sha256 remounted_sha256".split()
)
STEPS = (("new", "1"), ("overwrite", "1"), ("overwrite", "2"), ("overwrite", "3"))


class Score(NamedTuple):
    name: str
    faster: int
    low: float
    median: float
    peak: float


def load():
    with (BENCH / "local-ntfs-20261219.csv").open(newline="", encoding="utf-8") as source:
        reader = csv.DictReader(source)
        if (
            not reader.fieldnames
            or len(reader.fieldnames) != len(FIELDS)
            or set(reader.fieldnames) != FIELDS
        ):
            raise ValueError("unexpected CSV header")
        return list(reader)


def rate(row, kind):
    ns = int(row[kind + "_ns"])
    if ns <= 0:
        raise ValueError("invalid elapsed time")
    value = int(row["file_bytes"]) * 1000 / ns
    if not math.isclose(value, float(row[kind + "_MB_s"]), rel_tol=0, abs_tol=0.000002):
        raise ValueError(f"inconsistent {kind} rate")
    return value


def summarize(records):
    if len(records) != len(RUNS) * len(SIZES) * len(STEPS):
        raise ValueError("incomplete or extra measurements")
    results, reference = [], {}
    stream = iter(records)
    for run, profile in RUNS:
        speeds, delays = [], []
        for size in SIZES:
            hashes = []
            for operation, trial in STEPS:
                row = next(stream)
                if row.keys() != FIELDS or None in row.values():
                    raise ValueError("malformed record")
                if (
                    row["run"],
                    row["profile"],
                    row["file_bytes"],
                    row["operation"],
                    row["trial"],
                ) != (run, profile, str(size * 2**20), operation, trial):
                    raise ValueError("unexpected or out-of-order trial")
                if (
                    row["verified"] != "1"
                    or row["same_file"] != "1"
                    or any(
                        row[k] != "0"
                        for k in ("write_nocache_errno", "read_nocache_errno", "fullsync_errno")
                    )
                ):
                    raise ValueError("unverified write, identity change or I/O error")
                digest = row["sha256"]
                if not re.fullmatch("[0-9a-f]{64}", digest) or digest in hashes:
                    raise ValueError("missing or reused payload")
                if row["remounted_sha256"] != (digest if trial == "3" else ""):
                    raise ValueError("unexpected remount result")
                hashes.append(digest)
                write = rate(row, "write")
                rate(row, "read")
                limit = int(row["write_ns"]) / 1e6 + 0.001
                delay = float(row["max_pwrite_ms"])
                if int(row["commits"]) <= 0 or not (
                    0 < delay <= limit and 0 < float(row["commit_ms"]) <= limit
                ):
                    raise ValueError("invalid trace accounting")
                if operation == "overwrite":
                    speeds.append(write)
                    delays.append(delay)
            if reference.setdefault(size, hashes) != hashes:
                raise ValueError("payloads differ between runs")
        results.append(
            Score(run, sum(x > 800 for x in speeds), min(speeds), median(speeds), max(delays))
        )
    return results


def historical_overwrites():
    """Prior-day references only. Exclude these measurements from pass/fail."""
    result = {fmt: {size: [] for size in SIZES} for fmt in ("APFS", "NTFS38", "NTFS39")}
    sizes = {str(size * 2**20): size for size in SIZES}
    with (BENCH / "paired-39.csv").open(newline="", encoding="utf-8") as source:
        for row in csv.DictReader(source):
            if row["operation"] != "overwrite" or row["file_bytes"] not in sizes:
                continue
            size = sizes[row["file_bytes"]]
            trials = result[row["format"]][size]
            speed = float(row["write_MB_s"])
            elapsed = float(row["write_ms"])
            if not 0 < elapsed < math.inf:
                raise ValueError("invalid historical elapsed time")
            measured = int(row["file_bytes"]) / (1000 * elapsed)
            if not (
                row["trial"] == str(len(trials) + 1)
                and row["same_id"] == row["verified"] == "yes"
                and row["offset"] == "0"
                and row["changed_bytes"] == row["file_bytes"]
                and row["block_bytes"] == "4194304"
                and 0 < speed < math.inf
                and math.isclose(speed, measured, abs_tol=0.00006, rel_tol=0)
            ):
                raise ValueError("invalid historical overwrite")
            trials.append(speed)
    if any(len(t) != 3 for groups in result.values() for t in groups.values()):
        raise ValueError("missing or duplicate historical results")
    return result


def main():
    records = load()
    scores = summarize(records)
    history = historical_overwrites()
    print("Decimal MB/s. Historical references from 2026-12-18, unpaired.")
    driver = median(v for trials in history["NTFS39"].values() for v in trials)
    print(
        f"0.3.0 build 39 median {driver:.1f}, revised vs build 39 {scores[1].median / driver - 1:+.1%}"
    )
    for score in scores:
        print(
            f"{score.name}  >800 MB/s {score.faster}/9  min {score.low:.1f}  "
            f"median {score.median:.1f}  longest pwrite {score.peak:.1f} ms"
        )
        overwrites = [
            r for r in records if r["run"] == score.name and r["operation"] == "overwrite"
        ]
        print(
            f"  {sum(int(r['commits']) for r in overwrites)} groups  "
            f"commit {sum(float(r['commit_ms']) for r in overwrites) / 1000:.3f} s  "
            f"total {sum(int(r['write_ns']) for r in overwrites) / 1e9:.3f} s"
        )
        for size in SIZES:
            group = [
                r
                for r in records
                if r["run"] == score.name and int(r["file_bytes"]) == size * 2**20
            ]
            writes = [rate(r, "write") for r in group]
            reads = [rate(r, "read") for r in group]
            speed = median(writes[1:])
            apfs = median(history["APFS"][size])
            old = median(history["NTFS39"][size])
            early = median(history["NTFS38"][size])
            print(
                f"  {size:4} MiB  new {writes[0]:.1f}  overwrite {speed:.1f}  read {median(reads):.1f}  "
                f"APFS {apfs:.1f}  ratio {speed / apfs:.1%}  "
                f"v38 {early:.1f} ({speed / early - 1:+.1%})  v39 {old:.1f} ({speed / old - 1:+.1%})"
            )


if __name__ == "__main__":
    main()
