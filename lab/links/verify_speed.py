#!/usr/bin/env python3
"""Recompute release criteria from a completed 10 Gb/s paired file test, offline."""

import argparse
from datetime import datetime
import hashlib
import json
import math
from pathlib import Path
import re

import bench as b
from hardware import require
from stream import aggregate


def validate_telemetry(row):
    write = row["writeStats"]
    read = row["readStats"]
    size = row["bytes"]
    for obj in (write, read):
        require(
            isinstance(obj, dict)
            and all(type(v) is int and v >= 0 for v in obj.values()),
            "驱动计数器需要非负整数",
        )
    if row["fs"] == "APFS":
        require(not write and not read, "APFS 不应有盘桥计数器")
        return
    require(
        write.get("writeBytes", 0) >= size
        and write.get("streamed", 0) > 0
        and write.get("stored", 0) > 0
        and write.get("deviceWriteBytes", 0) >= size
        and write.get("deviceWriteBytes", 0)
        == write.get("streamed", 0) + write.get("stored", 0)
        and all(
            write.get(k, 0) > 0 for k in ("writeRequests", "deviceWrites", "barriers")
        ),
        "NTFS 写入量、日志、同步或设备提交证据不足",
    )
    require(
        read.get("readRequests", 0) > 0
        and read.get("readBytes", 0) >= size
        and read.get("deviceReads", 0) > 0
        and read.get("deviceReadBytes", 0) >= size
        and read.get("speculative", 0) >= read.get("hits", 0) > 0
        and read.get("hits", 0) + read.get("directBytes", 0) >= size
        and read.get("retries", 0) == 0,
        "NTFS 首读计数不足或出现预读错误",
    )


def review(evidence):
    e = evidence
    require(
        e.get("clean") is True
        and e.get("link") == 10000
        and e.get("rounds") == 4
        and e.get("sets") == list(b.FILESYSTEMS)
        and e.get("length") == b.LENGTH
        and e.get("block") == b.BLOCK,
        "需要完成清理的 USB 10 Gb/s 同盘四轮 1 GiB 测试",
    )
    require(
        re.fullmatch(r"\d+\.\d+\.\d+", e["version"]) and e["device"] and e["os"],
        "缺少平台或版本",
    )
    times = [
        datetime.fromisoformat(e[k])
        for k in ("started", "written", "remount", "verified", "ended")
    ]
    require(
        all(t.tzinfo is not None for t in times)
        and all(a < b for a, b in zip(times, times[1:])),
        "写入、重挂、回读和清理的时间顺序异常",
    )
    rows = e["trials"]
    order = [
        (i, fs) for i in range(1, 5) for fs in b.FILESYSTEMS[:: 1 if i % 2 else -1]
    ]
    require(
        [(row["round"], row["fs"]) for row in rows] == order, "数据轮次或交替顺序不完整"
    )
    for row in rows:
        require(
            type(row["round"]) is int
            and row["bytes"] == b.LENGTH
            and row.get("blockSize") == b.BLOCK,
            "每轮必须使用相同的文件长度和块大小",
        )
        for field in ("writeSeconds", "readSeconds", "flushSeconds"):
            t = row[field]
            require(type(t) in (int, float) and math.isfinite(t) and t > 0, "计时无效")
        require(
            row["flushSeconds"] < row["writeSeconds"]
            and min(row["readSeconds"], row["writeSeconds"]) > b.LENGTH * 8 / 10**10,
            "同步耗时或传输速度与 10 Gb/s 物理上限不符",
        )
        validate_telemetry(row)
    for interval, field in (
        (times[1] - times[0], "writeSeconds"),
        (times[3] - times[2], "readSeconds"),
    ):
        require(
            interval.total_seconds() >= sum(row[field] for row in rows),
            "总时长小于各次顺序传输之和",
        )
    result = aggregate(rows)
    require(e.get("summary") == result, "报告结果与原始计时不一致")
    return result


def _unique(pairs):
    obj = dict(pairs)
    require(len(pairs) == len(obj), "报告中有重复字段")
    return obj


def load(path, checksum=None):
    raw = path.read_bytes()
    if checksum is not None:
        require(hashlib.sha256(raw).hexdigest() == checksum, "报告 SHA-256 不匹配")
    return review(json.loads(raw, object_pairs_hook=_unique))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("--sha256")
    args = parser.parse_args()
    try:
        result = load(args.report, args.sha256)
    except (OSError, KeyError, TypeError, ValueError, OverflowError) as exc:
        raise SystemExit(f"报告无效，{exc}") from None
    print(json.dumps(result, indent=2, allow_nan=False))
    if not result["pass"]:
        raise SystemExit("读写未同时达到门槛")


if __name__ == "__main__":
    main()
