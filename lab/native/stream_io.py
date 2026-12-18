"""Exercise the real FSKit data path exclusively on an owned disk image."""

from concurrent.futures import ThreadPoolExecutor
import fcntl
import hashlib
import json
import os
from pathlib import Path
import secrets
import shutil
import sys
import tempfile
from time import time

from attached import OUT, PROJECT, SIZE, ready, require, session, run, read_only_barrier

sys.path.insert(0, str(PROJECT / "lab/links"))
import bench as b
from stream import write_stream, read_stream

M = 2**20
FILE = "sequential.bin"
ATTRIBUTE = "app.diskbridge.native.metrics"


def metrics(path):
    return json.loads(run("/usr/bin/xattr", "-p", ATTRIBUTE, path))


def digest(data):
    return hashlib.sha256(data).hexdigest()


def verify(path, expected):
    with b.folder(path) as d:
        target = bytearray(len(expected))
        row, _ = read_stream(d, FILE, memoryview(target), b.BLOCK, digest(expected))
        require(target == expected and row["verified"], "内容有差异")


def independent(image, expected):
    require(run(OUT / "ntfscat", image, "/" + FILE) == expected, "独立读取与预期不符")


def check_overwrite(before, after, size):
    """Do not count bytes from the preceding create or from a prior mount."""
    delta = {}
    for name in ("streamed", "barriers", "writeBytes"):
        a, z = before.get(name, 0), after.get(name, 0)
        require(type(a) is int and type(z) is int and 0 <= a <= z, "驱动计数器不连续")
        delta[name] = z - a
    require(0 < size <= delta["streamed"] <= delta["writeBytes"], "覆盖未走连续写入路径")
    require(delta["barriers"] >= 2, "缺少同步屏障")
    return dict(fastBytes=delta["streamed"], barriers=delta["barriers"])


def overwrite(path, name, number, original, change):
    """Replace an aligned prefix after remount, without truncation or replacement."""
    require(name in (FILE, "media.bin"), "非测试样本")
    require(0 < len(change) <= len(original) <= 64 * M and len(change) % M == 0, "数据长度错误")
    require(original[:len(change)] != change, "内容没有变化")
    expected = digest(change + original[len(change):])
    with b.folder(path) as d:
        before = d.info(name)
        b.check_file(before, d.device, len(original))
        require(before.st_ino == number, "重挂后文件身份不符")
        fd = os.open(name, os.O_RDWR | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=d.fd)
        try:
            require(b.identity(os.fstat(fd)) == b.identity(before), "测试文件已替换")
            require(b.syncflag(fd, fcntl.F_NOCACHE) == "ok", "无法禁用文件缓存")
            for pos in range(0, len(original), b.BLOCK):
                block = original[pos:pos+b.BLOCK]
                require(os.pread(fd, len(block), pos) == block, "原文件与已知内容不符")
            d.guard()
            require(b.identity(d.info(name)) == b.identity(before) == b.identity(os.fstat(fd)),
                    "核对期间文件变化")
            at = 0
            view = memoryview(change)
            while at < len(change):
                n = os.pwrite(fd, view[at:at+b.BLOCK], at)
                require(n > 0, "覆盖写入提前中断")
                at += n
            os.fsync(fd)
            require(b.syncflag(fd, fcntl.F_FULLFSYNC) == "ok", "完整同步失败")
            require(os.path.samestat(before, os.fstat(fd)), "写入时文件已替换")
        finally:
            os.close(fd)
        d.guard()
        require(os.path.samestat(before, d.info(name)), "保存后文件已替换")
        row, _ = read_stream(d, name, memoryview(bytearray(len(original))), b.BLOCK, expected)
        require(row["verified"], "覆盖后存在错误")
    return dict(fileID=number, bytes=len(change), before=digest(original), after=expected)


def edit(path, data):
    with b.folder(path) as d:
        before = d.info(FILE)
        b.check_file(before, d.device, len(data))
        fd = os.open(FILE, os.O_RDWR | os.O_NOFOLLOW, dir_fd=d.fd)
        try:
            require(os.path.samestat(before, os.fstat(fd)), "测试文件被替换")
            require(b.syncflag(fd, fcntl.F_NOCACHE) == "ok", "不能请求无缓存")
            # Leave prefetched data outstanding, then touch the next part of the file.
            for i in [0, 1, 2]:
                require(os.pread(fd, M, i * M) == data[i * M : (i + 1) * M], "初读错误")
            for at, n in [
                (4 * M - 9, 37),
                (65536 - 7, 8307),
                (8 * M - 3, 2 * M + 23),
                (511, 513),
                (25 * M + 123, 10 * M + 976),
                (len(data) - 1025, 1025),
            ]:
                value = os.urandom(n)
                require(os.pwrite(fd, value, at) == n, "短写")
                data[at : at + n] = value
                left, right = max(0, at - 8192), min(len(data), at + n + 8192)
                require(
                    os.pread(fd, right - left, left) == data[left:right],
                    "写后回读或相邻内容不一致",
                )
            os.fsync(fd)
            require(b.syncflag(fd, fcntl.F_FULLFSYNC) == "ok", "完整同步失败")

            # Deliberately request adjacent megabytes out of order.
            def check(index):
                start = index * M
                require(
                    os.pread(fd, M, start) == data[start : start + M], "并发读取不一致"
                )

            with ThreadPoolExecutor(max_workers=6) as pool:
                list(
                    pool.map(
                        check, [j + k for j in range(0, 48, 4) for k in [0, 2, 1, 3]]
                    )
                )
            os.ftruncate(fd, 39 * M + 73)
            del data[39 * M + 73 :]
            os.fsync(fd)
        finally:
            os.close(fd)


def exercise():
    require(
        sys.platform == "darwin"
        and len(sys.argv) == 1
        and __debug__
        and os.geteuid() != 0,
        "仅限本机镜像",
    )
    ready()
    work = Path(tempfile.mkdtemp(prefix="finder-lab-", dir=OUT))
    image = work / "test.ntfs"
    label = "DBS" + secrets.token_hex(4).upper()
    content = bytearray(os.urandom(48 * M + 437))
    result = {"physical": False, "size": len(content), "initial": digest(content)}
    try:
        with image.open("xb") as file:
            file.truncate(SIZE)
        run(OUT / "mkntfs", "-F", "-Q", "-s", "512", "-L", label, image)
        with session(image, label, automatic=True) as (path, access, guard):
            state = access()
            read_only_barrier(path)
            require(state["canGrant"] and not state["nextWrite"], "授权初始状态异常")
            require(access("allow", state["token"])["nextWrite"], "镜像授权失败")
        with session(image, label, automatic=True) as (path, access, guard):
            state = access()
            require(
                state["mode"] == "read-write" and not state.get("recovery"),
                "无法读写镜像",
            )
            with b.folder(path) as d:
                write_stream(d, FILE, memoryview(content), b.BLOCK)
                original_id = d.info(FILE).st_ino
            result["written"] = metrics(path)
            require(
                result["written"].get("streamed", 0) >= 32 * M, "未实际覆盖批量数据路径"
            )
            verify(path, content)
        independent(image, content)
        # A previous session occupied the allocator's old 32 MiB search window.
        # The next mount must still stream the overwrite and preserve the tail.
        with session(image, label, automatic=True) as (path, access, guard):
            state = access()
            require(state["mode"] == "read-write" and not state.get("recovery"), "重挂无法写入")
            change = os.urandom(32 * M)
            prior = metrics(path)
            result["overwrite"] = overwrite(path, FILE, original_id, content, change)
            result["overwrite"].update(check_overwrite(prior, metrics(path), len(change)))
            content[:len(change)] = change
            verify(path, content)
        independent(image, content)
        with session(image, label, automatic=True) as (path, access, guard):
            state = access()
            require(state["mode"] == "read-write" and not state.get("recovery"), "重挂无法编辑")
            verify(path, content)
            edit(path, content)
            verify(path, content)
            result["edited"] = metrics(path)
            require(
                result["edited"]["stored"] > result["written"]["stored"],
                "没有覆盖前镜像保护",
            )
            require(access("revoke", state["token"])["nextWrite"] is False, "撤权失败")
        independent(image, content)
        print(
            "PASS bulk transfer, post-remount overwrite, neighbors, interleaved reads, truncate and offline check",
            flush=True,
        )
        before = digest(image.read_bytes())
        with session(image, label, automatic=True) as (path, access, guard):
            read_only_barrier(path)
            verify(path, content)
            result["read"] = metrics(path)
            require(result["read"].get("hits", 0) > 0, "未实际覆盖连续预读")
            require(not access()["nextWrite"], "撤权未生效")
        require(before == digest(image.read_bytes()), "只读挂载改写了镜像")
        result.update(final=digest(content), finalSize=len(content), checked=time())
        (OUT / "stream-mounted.json").write_text(json.dumps(result, indent=2) + "\n")
        print(
            "PASS revoked mount and fresh read",
            result["written"]["streamed"],
            result["read"]["hits"],
            flush=True,
        )
    except BaseException:
        print("保留本轮测试镜像", work, file=sys.stderr)
        raise
    else:
        shutil.rmtree(work)


if __name__ == "__main__":
    exercise()
