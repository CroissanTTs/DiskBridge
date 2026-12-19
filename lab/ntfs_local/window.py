"""A full write window, a partial next frame and a fence in a single byte stream."""

import hashlib
import os
from concurrent.futures import ThreadPoolExecutor

from check import Client, blob, finish, i, mounted, q, sample, seed, session
from durable import responses, write_frame
from live import prep, remove_fixture


def run(root, disk):
    payload = hashlib.shake_256(b"active-receive").digest((129 << 20) + 53)
    if os.environ.get("DBPROOF_CALIBRATE"):
        (root / "tuning").write_bytes(bytes([1]))
    with session(root, "batch") as job:
        c = Client(root)
        entry = c.make(c.root, "active")
        first = c.xid + 1
        blocks = [payload[k : k + (1 << 20)] for k in range(0, len(payload), 1 << 20)]
        # A busy sender must still hit the safe 72-request reply ceiling.
        data = b"".join(write_frame(c, entry, n << 20, b, n % 3) for n, b in enumerate(blocks))
        with ThreadPoolExecutor(max_workers=1) as reader:
            ack = reader.submit(responses, c, first, list(map(len, blocks)))
            c.sock.sendall(data[:-11])
            c.sock.sendall(data[-11:])
            assert ack.result(timeout=15) == c.call(21, blob(entry) + q(0) + i(0))[-8:]
        for n, block in enumerate(blocks):
            assert c.read(entry, n << 20, 1 << 20) == block
        c.close()
    assert "confirmed=130 " in job.summary and "refused=0 " in job.summary
    assert int(job.summary.split("largest=")[1].split()[0]) <= (
        32 if os.environ.get("DBPROOF_CALIBRATE") else 72
    )
    finish(root, disk, {"old.bin": seed, "active": payload})
    print("PASS window bound, unaligned tail, ordered acknowledgements and offline readback")


if __name__ == "__main__":
    root = prep()
    try:
        run(root, sample(root))
    finally:
        if not mounted(root):
            remove_fixture(root)
