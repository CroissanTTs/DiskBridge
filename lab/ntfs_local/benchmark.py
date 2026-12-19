"""Private RPC timing. No macOS mount. This is a diagnostic, not the application result."""

import argparse
import hashlib
import json
import socket
import statistics
import sys
import time
from concurrent.futures import ThreadPoolExecutor

from check import Client, blob, finish, i, mounted, q, sample, seed, session
from durable import responses, write_frame
from live import prep, remove_fixture
from run import independent

M = 1 << 20


def measure(c, handle, threads, turn, size, depth):
    # Match the original 1 GiB series exactly. Keep preparation, validation and
    # disk image cleanup outside the wall time of WRITE through explicit COMMIT.
    blocks = []
    expected = hashlib.sha256()
    for off in range(0, size, depth):
        first = c.xid + 1
        count = min(depth, size - off)
        data = bytearray()
        for idx in range(off, off + count):
            payload = hashlib.shake_256(b"large private NTFS proof" + i(turn, idx)).digest(M)
            expected.update(payload)
            data.extend(write_frame(c, handle, idx * M, payload, 0))
        blocks.append((first, count, data))
    verifiers = []
    start = time.perf_counter()
    for xid, count, window in blocks:
        recv = threads.submit(responses, c, xid, [M] * count)
        c.sock.sendall(window)
        verifiers.append(recv.result(timeout=25))
    commit = c.call(21, blob(handle) + q(0) + i(0))
    elapsed = time.perf_counter() - start
    assert set(verifiers) == {commit[-8:]}
    del blocks, window, data
    assert c.lookup(c.root, f"trial-{size}") == handle
    h = hashlib.sha256()
    for j in range(size):
        b = c.read(handle, j * M, M)
        assert len(b) == M
        h.update(b)
    assert not c.read(handle, size * M, M) and h.digest() == expected.digest()
    rate = size * M / elapsed / 1e6
    print(
        json.dumps(
            dict(
                turn=turn,
                action="overwrite" if turn else "create",
                bytes=size * M,
                depth=depth,
                seconds=elapsed,
                MBs=rate,
                sha256=h.hexdigest(),
                readback=True,
            )
        ),
        flush=True,
    )
    return rate, h.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--full",
        action="store_true",
        help="Retain three sizes on one image for allocation pressure",
    )
    parser.add_argument("--depth", type=int, choices=[16, 32, 48, 64, 128], default=128)
    parser.add_argument(
        "--both", action="store_true", help="Request 1 MiB send and receive buffers in this client"
    )
    args = parser.parse_args(sys.argv[2:])
    root = prep()
    try:
        disk = sample(root)
        last = {}
        with session(root, "batch"), ThreadPoolExecutor(max_workers=1) as threads:
            c = Client(root)
            try:
                if args.both:
                    for field in (socket.SO_SNDBUF, socket.SO_RCVBUF):
                        c.sock.setsockopt(socket.SOL_SOCKET, field, M)
                        assert c.sock.getsockopt(socket.SOL_SOCKET, field) >= M
                    print("Client requests 1 MiB socket buffers", flush=True)
                for size in (1024, 2048, 3800) if args.full else (1024,):
                    handle = c.make(c.root, f"trial-{size}")
                    rates = []
                    for turn in range(4):
                        rate, last[size] = measure(c, handle, threads, turn, size, args.depth)
                        if turn:
                            rates.append(rate)
                    print(f"{size} MiB RPC overwrite median {statistics.median(rates):.1f} MB/s")
            finally:
                c.close()
        for size, digest in last.items():
            independent(disk, size, digest)
        finish(root, disk, {"old.bin": seed})
        print("PASS all private RPC transfers and independent final reads")
    finally:
        if not mounted(root):
            remove_fixture(root)


if __name__ == "__main__":
    main()
