#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Recompute the published macOS NTFS figures from anonymized CSV files only."""
import csv
from pathlib import Path
import sys


DATA = Path(__file__).resolve().parents[1] / "docs/bench"
OPERATIONS = ("read", "create", "overwrite", "read_after_overwrite")
GIB = 1 << 30


def check(ok, detail):
    if not ok:
        raise ValueError(detail)


def rows(folder, name, count, date="20261219"):
    path = folder / f"direct-{name}-{date}.csv"
    with path.open(encoding="utf-8-sig", newline="") as src:
        items = list(csv.DictReader(src))
    check(len(items) == count, f"Unexpected row count in {path.name}")
    check(all(None not in r and None not in r.values() for r in items), f"Invalid row in {path.name}")
    return items


def rate(size, ns):
    check(int(ns) > 0 and int(size) > 0, "Missing duration or byte count")
    return int(size) * 1000 / int(ns)


def series(folder, build):
    items = rows(folder, str(build), 38)
    index = {(r["case"], r["operation"]): r for r in items}
    check(len(index) == len(items), "Duplicate case and operation")
    for r in items:
        for field in ("wall", "io"):
            expected = rate(r["bytes"], r[field + "_ns"])
            check(abs(expected - float(r[field + "_MB_s"])) <= 0.000051, (build, field, r["case"]))
        check(int(r["io_ns"]) <= int(r["wall_ns"]), "Invalid I/O time")
    for name, files in [("large", 1), ("engineering", 380)]:
        for op in OPERATIONS:
            r = index[name, op]
            check(int(r["bytes"]) == int(r["set_bytes"]) == 64 * GIB, (name, op))
            check(int(r["files"]) == files, "Incorrect file count")
        if build == 47:
            speed = float(index[name, "overwrite"]["wall_MB_s"])
            check(700 < speed < 800, "Published 64 GiB gate changed")
    return index


def validate(folder):
    builds = {build: series(folder, build) for build in [42, 43, 44, 47]}
    segments = rows(folder, "44-47-slices", 64)
    for build in (44, 47):
        for case in ("large", "engineering"):
            group = [r for r in segments if int(r["build"]) == build and r["case"] == case]
            check([int(r["segment"]) for r in group] == list(range(1, 17)), "Missing segment")
            check(sum(int(r["bytes"]) for r in group) == 64 * GIB, "Missing data")
            check(sum(int(r["elapsed_ns"]) for r in group) ==
                  int(builds[build][case, "overwrite"]["wall_ns"]), "Incorrect elapsed time")
            for r in group:
                check(abs(rate(r["bytes"], r["elapsed_ns"]) - float(r["MB_s"])) < 0.000006, "Segment speed")

    compare = rows(folder, "44-apfs", 24)
    paired = {(r["case"], r["operation"]): r for r in compare}
    check(len(paired) == len(compare), "Duplicate pair")
    for r in compare:
        check(int(r["bytes"]) == int(r["GiB"]) * GIB, "Wrong paired size")
        for fs in ("NTFS", "APFS"):
            expected = int(r["bytes"]) / float(r[fs + "_s"]) / 1e6
            check(abs(expected - float(r[fs + "_MB_s"])) < 0.000006, "Paired speed")
        percent = float(r["NTFS_MB_s"]) * 100 / float(r["APFS_MB_s"])
        check(abs(percent - float(r["NTFS_pct_APFS"])) < 0.00002, "APFS comparison")
    repeat = rows(folder, "44-apfs-repeat", 4)
    again = {r["operation"]: rate(r["bytes"], r["wall_ns"]) for r in repeat}
    for r in repeat:
        check(r["case"] == "single8" and int(r["bytes"]) == 8 * GIB and
              abs(again[r["operation"]] - float(r["wall_MB_s"])) <= 0.000051, "8 GiB repeat")

    # Validate the spreadsheet-friendly public table without treating
    # a repeat on APFS alone as a second NTFS measurement.
    table = [list(item.values()) for item in rows(folder, "comparison", 14)]
    cases = ("control", "one", "two", "before4", "large", "mini", "engineering")
    for cells, case in zip(table, cases):
        r = builds[47][case, "overwrite"]
        mib = int(r["bytes"]) >> 20
        size = f"{mib // 1024} GiB" if mib % 1024 == 0 else f"{mib} MiB"
        check(cells[:4] == [size, "单文件" if r["files"] == "1" else "混合工程", r["files"], "47"], case)
        speeds = [rate(builds[47][case, op]["bytes"], builds[47][case, op]["wall_ns"]) for op in OPERATIONS]
        old = rate(r["bytes"], builds[44][case, "overwrite"]["wall_ns"])
        check(cells[4:8] == [f"{v:.1f}" for v in speeds], case)
        check(cells[8:11] == [f"{int(r['wall_ns'])/1e9:.3f}", f"{old:.1f}", f"{(speeds[2]/old-1):.1%}"], case)
        check(not any(cells[11:16]), "No paired APFS run for build 47")
    cases = ("single8", "single8", "single16", "single32", "project8", "project16", "project32")
    for i, (cells, case) in enumerate(zip(table[7:], cases)):
        r = paired[case, "overwrite"]
        check(cells[:4] == [r["GiB"] + " GiB", "单文件" if r["files"] == "1" else "混合工程",
                            r["files"], "44"], case)
        ntfs = [float(paired[case, op]["NTFS_MB_s"]) for op in OPERATIONS]
        apfs = [again[op] if i == 1 else float(paired[case, op]["APFS_MB_s"]) for op in OPERATIONS]
        check(cells[4:8] == [f"{v:.1f}" for v in ntfs] and cells[8] == f"{float(r['NTFS_s']):.3f}", case)
        check(cells[11:15] == [f"{v:.1f}" for v in apfs] and cells[15] == f"{ntfs[2]/apfs[2]:.1%}", case)

    chosen = [r for r in rows(folder, "47-queue", 10) if r["selected"] == "1"]
    check([(r["workers"], r["block_KiB"], r["aligned"]) for r in chosen] == [("6", "1024", "0")],
          "Unexpected queue result")
    models = rows(folder, "48-49-simulation", 8)
    latest = rows(folder, "51-simulation", 4, "20261220")
    check(all(r["build"] == "51" for r in latest), "Unexpected build in the build 51 simulation")
    models.extend(latest)

    def signature(build):
        return {tuple(sorted((k, v) for k, v in r.items() if k != "build"))
                for r in models if r["build"] == str(build)}

    check(len(signature(48)) == 4 and signature(48) == signature(49) == signature(51),
          "Simulation counters changed")
    print("PASS 152 application timings, 64 overwrite segments, 24 paired results, 4 APFS repeats")
    print("PASS 14 summary rows, selected queue and 4 matched model workloads in builds 48, 49 and 51 (no device speed inferred)")
    for case in ("large", "engineering"):
        rates = [float(builds[47][case, op]["wall_MB_s"]) for op in OPERATIONS]
        print("Build 47", case, "read / create / overwrite / read back (MB/s)", *(f"{x:.1f}" for x in rates))


if __name__ == "__main__":
    if len(sys.argv) > 2:
        raise SystemExit("Usage: check_direct_results.py [bench-directory]")
    validate(Path(sys.argv[1]) if len(sys.argv) == 2 else DATA)
