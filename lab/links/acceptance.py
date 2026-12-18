#!/usr/bin/env python3
"""File-only throughput acceptance on the two named test partitions.
Default is inspection. Never grants permissions, changes partitions or accepts a device path.
"""

import argparse
from contextlib import contextmanager
from datetime import datetime, timezone
import hashlib
import json
import mmap
import os
from pathlib import Path
import plistlib
import re
import secrets
import subprocess
import sys
import time

import bench as b
import hardware as h
from hardware import require
from stream import aggregate, read_stream, write_stream

MIB = 2**20
LENGTH = 1024 * MIB
DU = "/usr/sbin/diskutil"
APP = h.PROJECT / "dist/DiskBridge.app"
TOOL = APP / "Contents/Helpers/DiskBridgeControl"
ALLOWED = {
    ".Spotlight-V100",
    ".fseventsd",
    ".Trashes",
    ".TemporaryItems",
    ".DocumentRevisions-V100",
}


def now():
    return datetime.now(timezone.utc).isoformat()


def admit(state, confirmation, different):
    h.check_run(state, "driver", confirmation, different)
    require(
        state["bus"] == "USB"
        and state["link"].get("mbps") == 10000
        and state["driver"] == "diskbridgentfs"
        and state["driverVersion"],
        "需要盘桥接管和 10 Gb/s USB 连接",
    )
    require(
        all(x["freeBytes"] > 8 * LENGTH for x in state["volumes"].values()),
        "每卷需超过 8 GiB 可用空间",
    )


def match_reopen(before, after):
    require(
        after["ready"]
        and all(
            before[k] == after[k]
            for k in (
                "disk",
                "layoutHash",
                "link",
                "driver",
                "driverVersion",
                "partitionBytes",
                "os",
                "model",
                "bus",
                "original",
            )
        ),
        "重挂后设备、系统或驱动变化",
    )
    for key in b.FILESYSTEMS:
        require(
            all(
                before["volumes"][key][k] == after["volumes"][key][k]
                for k in ("path", "device")
            ),
            "卷已变化",
        )
    require(
        before["token"] != after["token"]
        and before["volumes"]["NTFS"]["sessionSHA256"]
        != after["volumes"]["NTFS"]["sessionSHA256"],
        "未进入新的挂载会话",
    )


def guard(state):
    live = h.probe()
    require(live["token"] == state["token"] and live["ready"], "挂载会话有变，停止操作")


def pair(state):
    disk, volumes, size, _, fingerprint = h.disk_pair()
    require(
        disk["DeviceIdentifier"] == state["disk"]
        and size == state["partitionBytes"]
        and h.du("list", "-plist", "external", "physical")["WholeDisks"]
        == [state["disk"]]
        and fingerprint == state["layoutHash"]
        and all(
            v["DeviceIdentifier"] == state["volumes"][k]["device"]
            for k, v in volumes.items()
        ),
        "测试盘分区或外接设备变化",
    )
    rows = plistlib.loads(
        h.command("/usr/sbin/ioreg", "-r", "-c", "IOMedia", "-d", "1", "-a")
    )
    ids = []
    for name in [
        state["disk"],
        *(volumes[k]["DeviceIdentifier"] for k in b.FILESYSTEMS),
    ]:
        matches = [
            e.get("IORegistryEntryID") for e in rows if e.get("BSD Name") == name
        ]
        require(len(matches) == 1 and type(matches[0]) is int, "连接来源不明")
        ids.append(matches[0])
    return volumes, ids


def remount(state, ids):
    guard(state)
    nt = state["volumes"]["NTFS"]
    # A freshly mounted volume may be waiting for a normal metadata sync.
    for _ in range(120):
        status = json.loads(h.command(TOOL, "volume", nt["device"], nt["path"]))
        require(
            h.sha(status["token"]) == nt["sessionSHA256"]
            and not status.get("recovery")
            and status["mode"] == "read-write"
            and status["nextWrite"],
            "NTFS 驱动会话异常",
        )
        if not status["writing"]:
            break
        time.sleep(0.5)
    else:
        raise ValueError("卷正在写入，停止重挂")
    for key in b.FILESYSTEMS:
        volume = state["volumes"][key]
        for action, expected in [("unmount", volume["path"]), ("mount", "")]:
            observed, actual = pair(state)
            require(
                ids == actual and observed[key].get("MountPoint") == expected,
                "连接变化，停止重挂",
            )
            h.command(DU, action, volume["device"])
        observed, actual = pair(state)
        require(
            ids == actual and observed[key].get("MountPoint") == volume["path"],
            "重挂后路径有变",
        )
    after = h.probe()
    match_reopen(state, after)
    return after


@contextmanager
def owned(state, fs, tag, create=False):
    require(
        re.fullmatch(r"DiskBridge-Speed-[0-9a-f]{24}\.noindex", tag), "测速目录名错误"
    )
    guard(state)
    current = state["volumes"][fs]
    with b.folder(current["path"]) as parent:
        require(parent.device == current["stDev"], "挂载点变化")
        if create:
            os.mkdir(tag, 0o700, dir_fd=parent.fd)
        entry = parent.info(tag)
        fd = os.open(tag, b.DIR, dir_fd=parent.fd)
        try:
            d = b.Directory(parent.path / tag, fd)
            require(
                d.device == parent.device and os.path.samestat(entry, os.fstat(fd)),
                "目录已被更换",
            )
            d.guard()
            yield d, parent, entry
        finally:
            os.close(fd)


def metrics(state, fs):
    if fs != "NTFS":
        return {}
    raw = h.command(
        "/usr/bin/xattr",
        "-p",
        "app.diskbridge.native.metrics",
        state["volumes"][fs]["path"],
    )
    data = json.loads(raw)
    require(
        {
            "deviceReadBytes",
            "deviceWriteBytes",
            "hits",
            "barriers",
            "stored",
            "streamed",
        }
        <= set(data)
        and all(type(n) is int and n >= 0 for n in data.values()),
        "无效的驱动计数器",
    )
    return data


def delta(state, fs, before):
    return {
        k: v - before.get(k, 0)
        for k, v in metrics(state, fs).items()
        if v != before.get(k, 0)
    }


def persist(file, result):
    text = json.dumps(result, indent=2, ensure_ascii=False, allow_nan=False) + "\n"
    stage = file.with_suffix(".part")
    with stage.open("x") as out:
        out.write(text)
        out.flush()
        os.fsync(out.fileno())
    os.replace(stage, file)


def measure(state):
    h.command("/usr/bin/codesign", "--verify", "--strict", "--deep", APP)
    volumes, ids = pair(state)
    guard(state)
    require(
        all(set(os.listdir(v["MountPoint"])) <= ALLOWED for v in volumes.values()),
        "测试分区有其他文件，停止",
    )
    home = h.PROJECT / "本地留存/连续读写"
    require(
        home.resolve() == home
        and not str(home).startswith("/Volumes/")
        and h.PROJECT.stat().st_dev == Path.home().stat().st_dev,
        "记录目录必须在本机",
    )
    home.mkdir(parents=True, exist_ok=True, mode=0o700)
    require(
        home.resolve() == home and home.stat().st_dev == h.PROJECT.stat().st_dev,
        "记录目录异常",
    )
    tag = "DiskBridge-Speed-" + secrets.token_hex(12) + ".noindex"
    local = home / tag[:-8]
    local.mkdir(mode=0o700)
    file = local / "result.json"
    rows = []
    evidence = dict(
        version=state["driverVersion"],
        link=state["link"]["mbps"],
        device=state["model"],
        os=state["os"],
        started=now(),
        length=LENGTH,
        rounds=4,
        block=b.BLOCK,
        sets=list(b.FILESYSTEMS),
        trials=rows,
        clean=False,
    )
    persist(file, evidence)
    print("本地报告", file, flush=True)
    print("两卷专用测试目录", tag, flush=True)
    metrics(state, "NTFS")
    for fs in b.FILESYSTEMS:
        with owned(state, fs, tag, True):
            pass

    # ABBA order and a new incompressible input shared by each pair.
    with mmap.mmap(-1, LENGTH) as raw, memoryview(raw) as data:
        for i in range(1, 5):
            for pos in range(0, LENGTH, b.BLOCK):
                data[pos : pos + b.BLOCK] = os.urandom(b.BLOCK)
            sha = hashlib.sha256(data).hexdigest()
            for fs in b.FILESYSTEMS[:: 1 if i % 2 else -1]:
                with owned(state, fs, tag) as (d, _, __):
                    before = metrics(state, fs)
                    row = write_stream(d, f"trial-{i}.bin", data)
                    row.update(
                        fs=fs, round=i, sha256=sha, writeStats=delta(state, fs, before)
                    )
                    rows.append(row)
                    persist(file, evidence)
                    print(fs, i, "写入", row["write"], "MB/s", flush=True)
    evidence["written"] = now()
    persist(file, evidence)
    state = remount(state, ids)
    evidence["remount"] = now()
    persist(file, evidence)
    stamps = {fs: {} for fs in b.FILESYSTEMS}
    with mmap.mmap(-1, LENGTH) as raw, memoryview(raw) as target:
        for row in rows:
            fs, i = row["fs"], row["round"]
            name = f"trial-{i}.bin"
            fill = bytes([i if fs == "NTFS" else i + 8]) * b.BLOCK
            for pos in range(0, LENGTH, b.BLOCK):
                target[pos : pos + b.BLOCK] = fill
            with owned(state, fs, tag) as (d, _, __):
                before = metrics(state, fs)
                result, stamp = read_stream(d, name, target, b.BLOCK, row["sha256"])
                row.update(result, readStats=delta(state, fs, before))
                stamps[fs][name] = stamp
                persist(file, evidence)
                print(fs, i, "重挂首读", row["read"], "MB/s，SHA-256 通过", flush=True)

    evidence["summary"] = aggregate(rows)
    evidence["verified"] = now()
    persist(file, evidence)
    for fs, items in stamps.items():
        with owned(state, fs, tag) as (d, parent, entry):
            require(
                len(items) == 4
                and set(os.listdir(d.fd)) == set(items)
                and all(b.identity(d.info(k)) == v for k, v in items.items()),
                "样本变化，保留现场",
            )
            for name, stamp in items.items():
                d.remove(name, stamp)
            d.guard()
            parent.guard()
            require(
                not os.listdir(d.fd) and os.path.samestat(parent.info(tag), entry),
                "目录发生变化",
            )
            os.rmdir(tag, dir_fd=parent.fd)
    guard(state)
    require(
        all(
            not os.path.lexists(Path(v["path"]) / tag)
            for v in state["volumes"].values()
        ),
        "清理未完成",
    )
    evidence.update(clean=True, ended=now())
    persist(file, evidence)
    (local / "SHA256SUMS.txt").write_text(
        hashlib.sha256(file.read_bytes()).hexdigest() + "  result.json\n"
    )
    print(json.dumps(evidence["summary"], indent=2))
    return evidence


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--confirm")
    parser.add_argument("--remount", action="store_true")
    parser.add_argument("--different-device", action="store_true")
    args = parser.parse_args(argv)
    require(sys.platform == "darwin" and os.geteuid() != 0, "仅限 Mac 普通用户")
    state = h.probe()
    if not args.confirm:
        print(
            "仅读取设备信息。驱动",
            state["driver"],
            state["driverVersion"],
            "USB",
            state["link"]["mbps"],
            "Mb/s",
        )
        if state["ready"]:
            print("本次连接确认码", state["token"])
        return
    require(args.remount, "本轮需正常卸载并重新挂载两个分区，请明确指定 --remount")
    admit(state, args.confirm, args.different_device)
    result = measure(state)
    if not result["summary"]["pass"]:
        raise SystemExit("未达到双向验收要求")


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as e:
        raise SystemExit(
            f"{Path(e.cmd[0]).name} 操作失败，未清理的样本会保留"
        ) from None
    except (OSError, ValueError, KeyError) as e:
        raise SystemExit(str(e))
