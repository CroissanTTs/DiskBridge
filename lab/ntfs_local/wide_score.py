# SPDX-License-Identifier: MIT
"""Check the acceptance client's complete trace. Output only anonymous metrics."""

import argparse
import csv
import hashlib
import io
import json
import re
import sys
from dataclasses import dataclass
from pathlib import Path

MIB, GIB = 1 << 20, 1 << 30
TOTALS = dict(
    control=64 * MIB,
    mini=64 * MIB,
    one=GIB,
    two=2 * GIB,
    before4=3800 * MIB,
    large=64 * GIB,
    engineering=64 * GIB,
)
PLANS = dict(
    full=list(TOTALS),
    smoke=["control", "mini"],
    short=["control", "one", "two", "before4"],
    single=["control", "large"],
    project=["control", "engineering"],
)
KEPT = {"large", "engineering"}


def require(ok, detail):
    if not ok:
        raise ValueError(detail)


def unique(items):
    d = dict(items)
    require(len(items) == len(d), "repeated key")
    return d


def load(stream):
    result = []
    for line in stream:
        require(len(line) < 16384 and len(result) < 5000, "oversize log")
        item = json.loads(line, object_pairs_hook=unique)
        require(isinstance(item, dict), "invalid item")
        result.append(item)
    return result


def layout(name):
    total = TOTALS[name]
    if name not in ("mini", "engineering"):
        return [("单文件", "连续数据.bin", total)]
    big = name == "engineering"
    out = []
    for folder, count, base, factor, modulus in [
        ("配置与源文件", 160 if big else 48, 1253, 9317, 32768),
        ("文档", 96 if big else 24, 40971, 187977, 928000 if big else 158000),
        ("图像", 64 if big else 12, 153115, 333779, 7750194 if big else 511811),
        ("模型", 32 if big else 6, 334287, 5888311, 63200327 if big else 3110014),
    ]:
        for i in range(count):
            n = base + i * factor % modulus
            out.append((folder, f"asset-{len(out) + 1}.bin", n))
            total -= n
    for left in range(28 if big else 4, 0, -1):
        n = total // left
        if left > 1:
            n -= n // 16 * (left * 7 % 6)
        out.append(
            ("视频素材" if left % 2 else "缓存数据", f"asset-{len(out) + 1}.bin", n)
        )
        total -= n
    require(not total, "bad layout")
    return out


def replacement(i, n):
    return i % 3 == 0 and n < 4 * MIB


def final_layout(name):
    return [
        (d, f, n + (913 if i % 2 else -509) if replacement(i, n) else n)
        for i, (d, f, n) in enumerate(layout(name), 1)
    ]


def patch_bytes(n):
    block = 4 * MIB
    index = 4 * GIB // block if n > 4 * GIB + block else (n - 1) // block // 2
    size = min(block, n - index * block)
    return min(65539, size - min(8191, size // 5))


def steps(name, mode):
    files = layout(name)
    n = TOTALS[name]
    repeats = 3 if mode == "short" and name != "control" else 1
    for v in range(repeats + 1):
        yield "overwrite" if v else "create", v, len(files), n
        yield "read_after_overwrite" if v else "read", v, len(files), n
    if name in ("one", "two", "before4"):
        return
    replace = []
    edits = []
    final = final_layout(name)
    for (_, _, length), (_, _, new_length) in zip(files, final):
        if length != new_length:
            replace.append(new_length)
        else:
            edits.append(patch_bytes(length))
    if replace:
        yield "atomic_save", repeats + 1, len(replace), sum(replace)
    yield "in_place_edit", repeats + 2, len(edits), sum(edits)
    yield "read_after_edit", repeats + 2, len(files), sum(x[2] for x in final)


@dataclass
class Trace:
    name: str
    metrics: list
    kept: dict


def assess(rows, mode):
    require(mode in PLANS, "unknown plan")
    it = iter(rows)

    def take():
        row = next(it, None)
        require(type(row) is dict, "truncated run")
        return row

    def exact(expected):
        row = take()
        require(
            row == expected
            and all(type(row[k]) is type(v) for k, v in expected.items()),
            "unexpected event",
        )

    exact({"checking_access": True})
    run = take()
    if run == {"access_dialog": True} and run["access_dialog"] is True:
        run = take()
    require(
        run.keys() == {"run", "marker"}
        and run["marker"] is True
        and isinstance(run["run"], str)
        and re.fullmatch(
            r"Run-[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}",
            run["run"],
        ),
        "missing test marker",
    )
    result = Trace(run["run"], [], {})
    kept_ids = set()
    for name in PLANS[mode]:
        exact({"case": name})
        profile = "project" if name in ("mini", "engineering") else "single"
        header = dict(workload=profile, set_bytes=TOTALS[name])
        for op, version, count, n in steps(name, mode):
            exact(dict(header, start=op))
            if op not in ("in_place_edit", "atomic_save"):
                for _, _, length in layout(name):
                    if length > 4 * GIB:
                        for step in range(4 * GIB, length + 1, 4 * GIB):
                            exact(dict(progress=step, bytes=length))
            row = take()
            expected = dict(header, operation=op, version=version, files=count, bytes=n)
            times = {"io_ns", "wall_ns", "sync_ns", "max_io_ns"}
            require(
                row.keys() == expected.keys() | times | {"slices"}
                and all(
                    row[k] == v and type(row[k]) is type(v) for k, v in expected.items()
                ),
                f"invalid {name}/{op}",
            )
            require(
                all(type(row[t]) is int for t in times)
                and 0 < row["max_io_ns"] <= row["io_ns"] <= row["wall_ns"]
                and 0 <= row["sync_ns"] <= row["io_ns"]
                and (row["sync_ns"] == 0) == op.startswith("read"),
                "invalid elapsed time",
            )
            pieces = row["slices"]
            require(
                type(pieces) is list
                and all(
                    type(pair) is list
                    and len(pair) == 2
                    and all(type(x) is int and x > 0 for x in pair)
                    for pair in pieces
                )
                and sum(p[0] for p in pieces) == n,
                "incomplete slices",
            )
            require(
                all(4 * GIB <= p[0] < 4 * GIB + 4 * MIB for p in pieces[:-1])
                and pieces[-1][0] < 4 * GIB + 4 * MIB,
                "invalid split",
            )
            result.metrics.append(dict(row, case=name))
        proofs = {}
        ids = set()
        for i, (folder, file, n) in enumerate(final_layout(name), 1):
            row = take()
            require(
                row.keys() == {"proof", "file", "length", "inode"}
                and type(row["file"]) is int
                and row["file"] == i
                and type(row["length"]) is int
                and row["length"] == n
                and type(row["inode"]) is int
                and 0 < row["inode"] < 2**64
                and row["inode"] not in ids
                and type(row["proof"]) is str
                and re.fullmatch("[a-f0-9]{64}", row["proof"])
                and row["proof"] != "0" * 64,
                "invalid proof",
            )
            ids.add(row["inode"])
            proofs[(folder, file)] = row
        exact({"passed": name})
        if name in KEPT:
            require(not ids & kept_ids, "reused retained file")
            kept_ids.update(ids)
            result.kept[name] = proofs
    exact({"verified": True})
    exact({"done": True})
    require(next(it, False) is False, "unexpected trailing record")
    return result


def check_readback(trace, evidence, digest):
    """Cross-check an independent read-only run. Never publish file IDs."""
    require(
        trace.kept
        and type(evidence) is dict
        and evidence.keys()
        == {
            "native",
            "verified",
            "read_only",
            "trace_hash",
            "files",
            "bytes",
            "seconds",
            "records",
        }
        and evidence["verified"] is True
        and evidence["read_only"] is True
        and evidence["native"] == "ntfs"
        and evidence["trace_hash"] == digest
        and type(evidence["seconds"]) in (int, float)
        and 0 < evidence["seconds"] < float("inf"),
        "requires independent read-only NTFS verification of this exact run",
    )
    records = evidence["records"]
    expected = [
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
    require(
        type(records) is list
        and type(evidence["files"]) is int
        and len(expected) == len(records) == evidence["files"]
        and type(evidence["bytes"]) is int
        and evidence["bytes"] == sum(row["bytes"] for row in expected),
        "readback file count or total size mismatch",
    )
    for found, row in zip(records, expected):
        require(
            type(found) is dict
            and found == row
            and all(type(found[k]) is type(v) for k, v in row.items()),
            f"readback mismatch in {row['case']} file {row['file']}",
        )


def failed_overwrites(trace, threshold=800):
    """Compare elapsed time using integers. Never round a near miss up."""
    require(threshold in (700, 800), "unknown overwrite threshold")
    require(set(trace.kept) == KEPT, "requires both 64 GiB sets")
    jobs = [
        r for r in trace.metrics if r["case"] in KEPT and r["operation"] == "overwrite"
    ]
    require(
        len(jobs) == 2
        and {r["case"] for r in jobs} == KEPT
        and all(r["bytes"] == 64 * GIB for r in jobs),
        "two complete 64 GiB overwrites required",
    )
    return [r["case"] for r in jobs if r["bytes"] * 1000 <= threshold * r["wall_ns"]]


def report(trace, stream):
    keys = [
        "case",
        "workload",
        "set_bytes",
        "operation",
        "version",
        "files",
        "bytes",
        "wall_ns",
        "io_ns",
        "sync_ns",
        "max_io_ns",
    ]
    out = csv.writer(stream, lineterminator="\n")
    out.writerow(keys + ["wall_MB_s", "io_MB_s"])
    for row in trace.metrics:
        out.writerow(
            [row[k] for k in keys]
            + [f"{row['bytes'] * 1000 / row[t]:.4f}" for t in ("wall_ns", "io_ns")]
        )


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("mode", choices=PLANS)
    p.add_argument("log", type=Path)
    p.add_argument(
        "--native", type=Path, help="independent Apple NTFS read-only manifest"
    )
    gates = p.add_mutually_exclusive_group()
    for target in (700, 800):
        gates.add_argument(
            f"--gate-{target}", dest="threshold", action="store_const", const=target,
            help=f"require full independent verification and both overwrites strictly above {target} MB/s",
        )
    args = p.parse_args()
    if args.threshold and (args.mode != "full" or args.native is None):
        p.error(f"--gate-{args.threshold} requires full and --native")
    try:
        require(args.log.stat().st_size <= 4 * 1024 * 1024, "oversize log")
        body = args.log.read_bytes()
        trace = assess(load(io.StringIO(body.decode("utf-8"))), args.mode)
        if args.native:
            require(args.native.stat().st_size <= 1024 * 1024, "oversize manifest")
            expected = json.loads(args.native.read_bytes(), object_pairs_hook=unique)
            check_readback(trace, expected, hashlib.sha256(body).hexdigest())
        if args.threshold:
            failed = failed_overwrites(trace, args.threshold)
            require(
                not failed, f"overwrite did not exceed {args.threshold} MB/s for " + ", ".join(failed)
            )
    except (ValueError, OSError) as error:
        p.error(str(error))
    report(trace, sys.stdout)


if __name__ == "__main__":
    main()
