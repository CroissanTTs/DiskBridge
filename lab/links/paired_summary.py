"""Recompute the 512 GB APFS/NTFS comparisons offline. No device access."""

import csv
import math
from collections import defaultdict
from pathlib import Path
from statistics import median

SOURCE = Path(__file__).resolve().parents[2] / "docs/bench/paired-39.csv"
KIB, MIB = 1024, 2**20
FORMATS = ("APFS", "NTFS38", "NTFS39")
SIZES = (4096, 65536) + tuple(
    n * MIB for n in (1, 4, 16, 32, 64, 128, 256, 512, 1024, 2048, 3800)
)
EDITS = (
    (4096, 4096),
    (256 * KIB, 256 * KIB),
    (MIB, MIB),
    (4 * MIB, 4 * MIB),
    (16 * MIB, 4 * MIB),
) + tuple((32 * MIB, block) for block in (4096, 256 * KIB, 4 * MIB))
TARGETS = {"read": 0.95, "create": 0.90, "overwrite": 0.80}


def read_rows():
    with SOURCE.open(encoding="utf-8", newline="") as data:
        return list(csv.DictReader(data))


def require(ok):
    if not ok:
        raise ValueError("Incomplete or inconsistent paired measurements")


def rate(row, prefix, length):
    ms, speed = float(row[prefix + "_ms"]), float(row[prefix + "_MB_s"])
    require(math.isfinite(ms) and math.isfinite(speed) and ms > 0 and speed > 0)
    # Source rows round time to 5 decimals (ms), throughput to 4 decimals.
    require(abs(length / 1000 - ms * speed) <= ms * 0.000051 + speed * 0.0000051)
    return speed


def summary(rows):
    # The full series has 55 exclusive creates, 55 reopens and 40 edits
    # per format. Match cases by size, operation and trial, never by order.
    expected = {
        (fmt, op, size, size, 4 * MIB, t)
        for fmt in FORMATS
        for size in SIZES
        for op in ("create", "overwrite")
        for t in range(1, 6 if size <= 128 * MIB else 4)
    }
    expected.update(
        (fmt, "edit", 32 * MIB, length, block, t)
        for fmt in FORMATS
        for length, block in EDITS
        for t in range(1, 6)
    )
    files, edits = defaultdict(list), defaultdict(list)
    for row in rows:
        fmt, op = row["format"], row["operation"]
        size, length, block, trial = (
            int(row[k]) for k in ("file_bytes", "changed_bytes", "block_bytes", "trial")
        )
        key = (fmt, op, size, length, block, trial)
        require(key in expected and None not in row)
        expected.remove(key)
        require(
            row["verified"] == "yes"
            and row["same_id"] == ("" if op == "create" else "yes")
        )
        require(int(row["offset"]) == (size - length) // 2)
        require(
            int(row["physical_write_bytes"]) >= length
            and int(row["physical_read_while_writing"]) >= 0
        )
        read = rate(row, "read", size)
        write = rate(row, "write", length)
        phases = [float(row[k]) for k in ("submit_ms", "fsync_ms", "fullsync_close_ms")]
        require(all(x > 0 and math.isfinite(x) for x in phases))
        require(abs(sum(phases) - float(row["write_ms"])) <= 0.000021)
        if fmt == "APFS":
            require(row["barriers"] == row["stream_bytes"] == "")
        else:
            barriers = int(row["barriers"])
            require(
                barriers >= 2 and barriers % 2 == 0 and int(row["stream_bytes"]) >= 0
            )
        if op == "edit":
            require(row["physical_read_while_reading"] == "")
            edits[length, block, fmt].append(float(row["write_ms"]))
        else:
            require(int(row["physical_read_while_reading"]) >= size)
            files[size, fmt, op].append(write)
            files[size, fmt, "read"].append(read)
    require(not expected)
    return {
        "files": {
            size: {
                fmt: {op: median(files[size, fmt, op]) for op in TARGETS}
                for fmt in FORMATS
            }
            for size in SIZES
        },
        "edits": {
            (length, block): {fmt: median(edits[length, block, fmt]) for fmt in FORMATS}
            for length, block in EDITS
        },
    }


def main():
    result = summary(read_rows())
    print(
        "File bytes | APFS / NTFS38 / NTFS39 in MB/s (read, create, overwrite) | NTFS39 under target"
    )
    for size, stats in result["files"].items():
        rates = [" ".join(f"{v:.1f}" for v in stats[fmt].values()) for fmt in FORMATS]
        missed = [
            op
            for op, goal in TARGETS.items()
            if stats["NTFS39"][op] < goal * stats["APFS"][op]
        ]
        print(size, " / ".join(rates), ", ".join(missed) or "-", sep=" | ")
    print("Changed bytes, block bytes | median ms APFS / NTFS38 / NTFS39")
    for key, stats in result["edits"].items():
        print(*key, "|", " / ".join(f"{stats[fmt]:.2f}" for fmt in FORMATS))


if __name__ == "__main__":
    main()
