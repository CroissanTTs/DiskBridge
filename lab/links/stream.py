"""Sequential file timing. Measurement excludes data generation and integrity checks.
Callers own fresh directories, perform real remounts and retain failed files.
"""

import fcntl
import hashlib
import math
import os
import re
from statistics import median
from time import perf_counter

import bench as b
from hardware import require


def _check_args(directory, name, view, block):
    directory.guard()
    require(re.fullmatch(r"[a-zA-Z0-9_-]{1,64}\.bin", name) is not None, "无效测速文件名")
    require(
        0 < len(view) and view.contiguous and view.itemsize == 1 and 4096 <= block <= 16 * 2**20,
        "无效测速缓冲区",
    )


def write_stream(directory, name, source, block=b.BLOCK):
    _check_args(directory, name, source, block)
    fd = os.open(name, b.CREATE, 0o600, dir_fd=directory.fd)
    try:
        created = os.fstat(fd)
        b.check_file(created, directory.device, 0)
        caching = b.syncflag(fd, fcntl.F_NOCACHE)
        require(caching == "ok", "本卷不支持请求绕过缓存")
        start = perf_counter()
        for pos in range(0, len(source), block):
            b.write_all(fd, source[pos : pos + block])
        data_end = perf_counter()
        os.fsync(fd)
        full = b.syncflag(fd, fcntl.F_FULLFSYNC)
        require(full == "ok", "未完成完整同步")
    finally:
        os.close(fd)
    end = perf_counter()
    directory.guard()
    current = directory.info(name)
    b.check_file(current, directory.device, len(source))
    require(os.path.samestat(created, current), "写入期间文件已被替换")
    return dict(
        bytes=len(source),
        blockSize=block,
        writeNoCache=caching,
        fullSync=full,
        writeSeconds=end - start,
        flushSeconds=end - data_end,
        write=b.rate(len(source), end - start),
    )


def read_stream(directory, name, target, block, expected):
    _check_args(directory, name, target, block)
    require(not target.readonly and re.fullmatch("[0-9a-f]{64}", expected), "无效目标缓冲区或参考摘要")
    st = directory.info(name)
    b.check_file(st, directory.device, len(target))
    fd = os.open(name, b.READ, dir_fd=directory.fd)
    try:
        require(b.identity(os.fstat(fd)) == b.identity(st), "回读前文件已变更")
        caching = b.syncflag(fd, fcntl.F_NOCACHE)
        require(caching == "ok", "回读无法请求绕过缓存")
        at = 0
        start = perf_counter()
        while at < len(target):
            n = os.readv(fd, [target[at : at + block]])
            require(n > 0, "回读未完成")
            at += n
        require(not os.read(fd, 1), "回读出现多余文件内容")
        end = perf_counter()
        require(b.identity(os.fstat(fd)) == b.identity(st), "回读期间文件已变更")
    finally:
        os.close(fd)
    # Hash the exact first pass. A second, cached pass could hide a broken first read.
    actual = hashlib.sha256(target).hexdigest()
    require(actual == expected, "首读完整性校验失败，请保留样本")
    directory.guard()
    require(b.identity(directory.info(name)) == b.identity(st), "校验时文件已变更")
    return dict(
        readNoCache=caching,
        readSeconds=end - start,
        read=b.rate(at, end - start),
        sha256=actual,
        verified=True,
    ), b.identity(st)


def aggregate(rows):
    """Four matched pairs. Compute the strict thresholds with unrounded rates."""
    table = {}
    for row in rows:
        key = (row["fs"], row["round"])
        require(
            key not in table
            and row["verified"] is True
            and row["fullSync"] == row["writeNoCache"] == row["readNoCache"] == "ok"
            and type(row["bytes"]) is int
            and row["bytes"] >= 2**30
            and re.fullmatch("[0-9a-f]{64}", row["sha256"]),
            "测试不完整，禁止作为性能验收",
        )
        table[key] = {}
        for field in ("read", "write"):
            seconds = row[field + "Seconds"]
            require(
                math.isfinite(seconds)
                and 0 < seconds < 86400
                and math.isclose(b.rate(row["bytes"], seconds), row[field], abs_tol=0.00005),
                "计时证据与速度不一致",
            )
            table[key][field] = row["bytes"] / 1e6 / seconds
    require(set(table) == {(fs, i) for fs in b.FILESYSTEMS for i in range(1, 5)}, "需要四轮双分区数据")
    require(
        len({row["bytes"] for row in rows}) == 1
        and len({row.get("blockSize", b.BLOCK) for row in rows}) == 1,
        "负载不一致",
    )
    require(len({row["sha256"] for row in rows}) == 4, "每对测试需要独立随机数据")
    for i in range(1, 5):
        require(len({row["sha256"] for row in rows if row["round"] == i}) == 1, "同轮两个分区样本不同")
    summary = {}
    for field in ("write", "read"):
        values = {fs: median(table[(fs, i)][field] for i in range(1, 5)) for fs in b.FILESYSTEMS}
        ratio = values["NTFS"] / values["APFS"]
        gate = max(800, 0.8 * values["APFS"])
        summary[field] = {
            **values,
            "relative": ratio,
            "threshold": gate,
            "pass": values["NTFS"] > gate and not math.isclose(values["NTFS"], gate, rel_tol=1e-12),
        }
    summary["pass"] = all(summary[k]["pass"] for k in ("read", "write"))
    return summary
