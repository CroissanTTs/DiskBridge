"""Recompute the 0.3.0 benchmark tables offline using only Python's standard library."""

import csv
import json
import math
from collections import defaultdict
from pathlib import Path
from statistics import median

import overwrite_summary

REPORTS = Path(__file__).resolve().parents[2] / "docs" / "bench"
MIB = 2**20
GIB = 2**30
LONG = 8 * GIB + 4 * MIB
COLUMNS = (
    "link_gbps cable filesystem build workload series trial files bytes_per_file block_bytes "
    "write_seconds read_seconds write_rate read_rate unit sha256_passed"
).split()
# A pair shares a device, cable, request size, file count and remount policy.
PAIRS = [
    ("U", "create", GIB, "unspecified"),
    ("B", "save", GIB, "36"),
    ("B", "overwrite", GIB, "36"),
    ("B", "save", 32 * MIB, "36"),
    ("B", "overwrite", 32 * MIB, "36"),
]


def read_rows():
    with (REPORTS / "measurements-0.3.0.csv").open(encoding="ascii", newline="") as src:
        data = csv.DictReader(src)
        if data.fieldnames != COLUMNS:
            raise ValueError("Unexpected CSV columns")
        return list(data)


def expected_series():
    result = {}

    def add(cable, job, size, count, builds):
        for value in builds.split():
            build, _, suffix = value.partition("/")
            fs = "APFS" if build == "native" else "NTFS"
            result[(cable, job, size, fs, build, suffix or "main")] = count

    add("U", "create", GIB, 4, "native unspecified")
    add("A", "create", GIB, 4, "native 33 34/higher-load 34/repeat")
    add("B", "create", GIB, 4, "34 35 36")
    add("A", "sustained", LONG, 1, "native 34")
    add("B", "sustained", LONG, 1, "34 35 36")
    add("A", "small", 4096, 3, "native 34")
    add("B", "small", 4096, 3, "36")
    add("A", "overwrite", 32 * MIB, 3, "native 34")
    add("B", "overwrite", 32 * MIB, 3, "native 34 35 36")
    add("B", "overwrite", GIB, 4, "native 35 36")
    add("B", "save", 32 * MIB, 6, "native 36")
    add("B", "save", GIB, 4, "native 36")
    return result


def crosscheck(times):
    reference = json.loads((REPORTS / "overwrite-36.json").read_text(encoding="utf-8"))
    overwrite_summary.summary(reference)
    for pair in reference["pairs"]:
        job = "overwrite" if pair["remount"] else "save"
        for fs, build in (("NTFS", "36"), ("APFS", "native")):
            key = ("B", job, pair["bytes"], fs, build, "main")
            for trial, record in enumerate(pair[fs], 1):
                for value, field in zip(times[key][trial], ("writeSeconds", "readSeconds")):
                    if abs(value - record[field]) > 1e-9:
                        raise ValueError(f"Timing differs from overwrite report at {key} #{trial}")


def summarize(rows):
    expected = expected_series()
    times = defaultdict(dict)
    for row in rows:
        if set(row) != set(COLUMNS) or any(v is None for v in row.values()):
            raise ValueError("Incomplete row")
        cable, job, size = row["cable"], row["workload"], int(row["bytes_per_file"])
        key = cable, job, size, row["filesystem"], row["build"], row["series"]
        i = int(row["trial"])
        if key not in expected or not 1 <= i <= expected[key] or i in times[key]:
            raise ValueError(f"Unknown or duplicate trial {key} #{i}")
        small = job == "small"
        files = 256 if small else 1
        checks = 129 if job == "sustained" else files
        if (
            int(row["link_gbps"]) != (10 if cable == "U" else 40)
            or int(row["files"]) != files
            or int(row["sha256_passed"]) != checks
            or int(row["block_bytes"]) != (4096 if small else 4 * MIB)
            or row["unit"] != ("files/s" if small else "MB/s")
        ):
            raise ValueError(f"Invalid workload or verification count {key}")
        seconds = tuple(float(row[t + "_seconds"]) for t in ("write", "read"))
        for sec, field in zip(seconds, ("write_rate", "read_rate")):
            if not math.isfinite(sec) or sec <= 0:
                raise ValueError("Invalid elapsed time")
            rate = (files if small else size / 1e6) / sec
            if not math.isfinite(rate) or not math.isclose(
                float(row[field]), rate, rel_tol=0, abs_tol=0.000050001
            ):
                raise ValueError(f"Inconsistent rate {key} #{i}")
        times[key][i] = seconds
    if {k: len(v) for k, v in times.items()} != expected:
        raise ValueError("Missing trials")
    crosscheck(times)
    result = {}
    for key, trials in times.items():
        units = 256 if key[1] == "small" else key[2] / 1e6
        result[key] = tuple(median(units / t for t in d) for d in zip(*trials.values()))
    return result


def comparisons(result):
    for cable, job, size, build in PAIRS:
        n = result[cable, job, size, "NTFS", build, "main"]
        a = result[cable, job, size, "APFS", "native", "main"]
        yield {
            "case": (cable, job, size // MIB),
            "ntfs": n,
            "apfs": a,
            "passed": all(x > max(800, 0.8 * y) for x, y in zip(n, a)),
        }


def main():
    rows = read_rows()
    groups = summarize(rows)
    print(
        f"{len(rows)} trials, {len(groups)} groups. Write/read medians in MB/s except small (files/s)."
    )
    for key, (write, read) in sorted(groups.items()):
        print(*key, f"{write:.1f} / {read:.1f}")
    print("Paired speed goals (both directions > 800 MB/s and > 80% of APFS)")
    for row in comparisons(groups):
        print(*row["case"], "MiB", "PASS" if row["passed"] else "MISS")


if __name__ == "__main__":
    main()
