"""Join monotonic-clock write calls to actual NTFS commit groups, including short tails."""

import json
import math
import statistics
import sys
from collections import Counter
from pathlib import Path
from typing import NamedTuple

from outcome import verify_archive


class Group(NamedTuple):
    start: int
    end: int
    count: int
    size: int
    incoming: int
    engine: int
    sync: int
    cause: str
    success: int
    device_bytes: int
    barriers: int
    buffered: int = 0
    profile: int = 0
    waits: int = 0
    wait_ns: int = 0


def groups(service):
    result = []
    for row in service.splitlines():
        if not row.startswith("group "):
            continue
        _, *fields = row.split()
        g = Group(*(x if n == 7 else int(x) for n, x in enumerate(fields)))
        assert 1 <= g.count <= 128 and 0 <= g.size <= 128 << 20
        assert g.start < g.end and (not result or g.start >= result[-1].end)
        assert g.incoming + g.engine + g.sync <= g.end - g.start
        result.append(g)
    return result


def measurements(rows, batches):
    for row in rows:
        if "operation" not in row or row.get("pilot"):
            continue
        start, end = row["writeStart"], row["writeEnd"]
        chunks = [g for g in batches if start <= g.start < end and g.size]
        assert chunks and all(g.success == 1 for g in chunks)
        n = sum(g.size for g in chunks)
        assert n == row["MiB"] * 2**20, (n, row)
        assert all(g.profile == row["profile"] and g.buffered <= 24 << 20 for g in chunks)
        assert math.isclose(row["writeMBs"], n * 1000 / (end - start), rel_tol=1e-7)
        yield dict(
            MiB=row["MiB"],
            profile=row["profile"],
            action=row["operation"],
            trial=row["trial"],
            MBs=round(row["writeMBs"], 2),
            groups=len(chunks),
            meanMiB=round(row["MiB"] / len(chunks), 2),
            largest=max(g.count for g in chunks),
            calls=sum(g.count for g in chunks),
            total_ms=round((end - start) / 1e6, 3),
            receive_ms=round(sum(g.incoming for g in chunks) / 1e6, 3),
            wait_ms=round(sum(g.wait_ns for g in chunks) / 1e6, 3),
            gap_count=sum(g.waits for g in chunks),
            engine_ms=round(sum(g.engine for g in chunks) / 1e6, 3),
            sync_ms=round(sum(g.sync for g in chunks) / 1e6, 3),
            ends=dict(Counter(g.cause for g in chunks)),
        )


def main():
    prefix = Path(sys.argv[1])
    traces = groups(prefix.with_suffix(".log").read_text())
    app = [json.loads(line) for line in prefix.with_suffix(".jsonl").read_text().splitlines()]
    results = list(measurements(app, traces))
    verify_archive(app, prefix.with_suffix(".log").read_text())
    assert len(results) == 12
    for size in (1024, 2048, 3800):
        values = [r["MBs"] for r in results if r["MiB"] == size and r["action"] == "overwrite"]
        assert len(values) == 3
        print(size, "MiB, median", statistics.median(values), "MB/s", file=sys.stderr)
    for row in results:
        print(json.dumps(row, sort_keys=True))


if __name__ == "__main__":
    main()
