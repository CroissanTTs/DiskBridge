# SPDX-License-Identifier: MIT
"""Measure directory entries, NTFS allocation and service shutdown on fresh lab images."""
import argparse
from hashlib import shake_256
import json
import resource
import statistics
import time
from pathlib import Path

import check
from appledouble import PAYLOAD, apple_double, body, check_pair, connection, names, pair, stream
from check import Client, blob, run, sample, session, tools
from live import prep, remove_fixture


def allocated(disk):
    with disk.open("rb") as f:
        boot = f.read(512)
    assert boot[3:11] == b"NTFS    "
    cluster = int.from_bytes(boot[11:13], "little") * boot[13]
    bitmap = run(tools / "ntfscat", "-i", "6", disk)
    assert len(bitmap) * 8 * cluster == disk.stat().st_size
    return sum(bin(n).count("1") for n in bitmap) * cluster


def measure(server, packed, count, template):
    check.server = server.resolve(strict=True)
    assert check.server.is_file()
    root = prep()
    try:
        disk = sample(root)
        initial = allocated(disk)
        docs = ["test-%04d.pdf" % number for number in range(count)]
        data = b"test" * 3072
        # No other child is started until after this service has been reaped.
        cpu = resource.getrusage(resource.RUSAGE_CHILDREN)
        with session(root, "client") as job:
            c = Client(root)
            try:
                start = time.monotonic_ns()
                for name in docs:
                    pair(c, c.root, name, template, data)
                workflow = time.monotonic_ns() - start
            finally:
                c.close()
            start = time.monotonic_ns()
            job.stdin.close()
            while job.poll() is None:
                assert time.monotonic_ns() - start < 120 * 10**9
                time.sleep(0.001)
            shutdown = time.monotonic_ns() - start
        end = resource.getrusage(resource.RUSAGE_CHILDREN)
        worker = end.ru_utime - cpu.ru_utime + end.ru_stime - cpu.ru_stime
        listing = names(disk) - {"old.bin"}
        physical = set(docs)
        if not packed:
            physical.update("._" + name for name in docs)
        assert physical == listing, (len(physical), len(listing))
        extra = allocated(disk) - initial
        assert body(disk, docs[0]) == data and body(disk, docs[-1]) == data
        size = len(stream(disk, docs[0]) if packed else body(disk, "._" + docs[0]))
        before = disk.stat().st_mtime_ns
        with connection(root, "readonly") as c:
            for name in docs:
                check_pair(c, c.root, name, template, data)
        run(tools / "ntfsfix", "-n", disk)
        assert before == disk.stat().st_mtime_ns
        result = {"entries": len(listing), "metadataBytes": size, "allocatedBytes": extra,
                  "workflowMs": round(workflow / 1e6, 2), "shutdownMs": round(shutdown / 1e6, 2),
                  "workerCpuMs": round(worker * 1000, 2)}
        for field in job.summary.split():
            key, _, val = field.partition("=")
            if key in ("closeReads", "closeBytes", "deviceReads", "deviceBytes"):
                result[key] = int(val)
        return result
    finally:
        remove_fixture(root)


def repeated_reads(args, fork_size):
    """Compare two metadata services reading a single managed companion."""
    root = prep()
    try:
        disk = sample(root)
        raw = apple_double("read-test", shake_256(b"tag").digest(fork_size))
        check.server = args.prototype.resolve(strict=True)
        with connection(root) as c:
            pair(c, c.root, "media", raw)
        assert names(disk) == {"old.bin", "media"}
        before = disk.stat().st_mtime_ns
        samples = {"reference": [], "prototype": []}
        for n in range(args.rounds):
            for name in list(samples)[::1 if n % 2 == 0 else -1]:
                check.server = getattr(args, name).resolve(strict=True)
                with session(root, "readonly") as job:
                    c = Client(root)
                    try:
                        f = c.lookup(c.root, "._media")
                        start = time.monotonic_ns()
                        for count in range(args.count):
                            offset = count * 2113 % (len(raw) - 514)
                            c.call(1, blob(f))
                            assert c.read(f, offset, 514) == raw[offset:offset + 514]
                        ms = (time.monotonic_ns() - start) / 1e6
                    finally:
                        c.close()
                result = {"metadataBytes": len(raw), "readMs": round(ms, 3)}
                for field in job.summary.split():
                    key, _, value = field.partition("=")
                    if key in ("deviceReads", "deviceBytes"):
                        result[key] = int(value)
                samples[name].append(result)
                print("ROUND", n + 1, name, json.dumps(result), flush=True)
        assert disk.stat().st_mtime_ns == before and body(disk, "media") == PAYLOAD
        run(tools / "ntfsfix", "-n", disk)
        report(samples)
    finally:
        remove_fixture(root)


def report(samples):
    for name, rows in samples.items():
        print("MEDIAN", name, json.dumps({key: statistics.median(r[key] for r in rows)
                                         for key in rows[0]}))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prototype", type=Path)
    parser.add_argument("reference", type=Path)
    parser.add_argument("--count", type=int, default=128)
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--template", type=Path, help="optional generated AppleDouble fixture, up to 64 KiB")
    parser.add_argument("--portable", action="store_true", help="expect the optional fixture to stay separate")
    parser.add_argument("--repeat-reads", action="store_true",
                        help="compare two metadata builds on repeated GETATTR and 514-byte READ pairs")
    args = parser.parse_args()
    assert 1 <= args.count <= 512 and 1 <= args.rounds <= 10
    if args.repeat_reads:
        assert not args.portable and not args.template
        for size in (286, 32000):
            repeated_reads(args, size)
        return
    if args.template:
        assert args.template.is_file() and 120 <= args.template.stat().st_size <= 65536
        raw = args.template.read_bytes()
    else:
        assert not args.portable
        fragment = shake_256(b"metadata benchmark").digest(90)
        raw = apple_double("Sample", fragment[:64] + bytes(196) + fragment[64:])
    assert 120 <= len(raw) <= 65536 and raw[:8] == bytes.fromhex("0005160700020000")
    samples = {"reference": [], "prototype": []}
    for n in range(args.rounds):
        for name in list(samples)[::1 if n % 2 == 0 else -1]:
            result = measure(getattr(args, name), name == "prototype" and not args.portable, args.count, raw)
            samples[name].append(result)
            print("ROUND", n + 1, name, json.dumps(result), flush=True)
    report(samples)


if __name__ == "__main__":
    main()
