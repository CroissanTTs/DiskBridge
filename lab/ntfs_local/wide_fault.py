"""Whole-batch error and last-good-revision verification on a local file."""

import hashlib
import os
from concurrent.futures import ThreadPoolExecutor

from check import Client, blob, finish, i, mounted, q, sample, session
from durable import edit, responses, send_group, write_frame
from live import prep, remove_fixture
from outcome import MARKER

MIB = 1 << 20


def wide_fault(root, disk, mode):
    name = "revision.bin"
    initial = hashlib.shake_256(b"last known revision").digest(MIB + 243)
    after = bytes()
    with session(root, mode):
        c = Client(root)
        old = c.lookup(c.root, "old.bin")
        after = edit(c, old)
        handle = c.make(c.root, name)
        send_group(c, handle, [(0, initial[:MIB], 0), (MIB, initial[MIB:], 0)])
        # The first write in a single burst arms the failure on this temporary
        # image. The rest overwrite and extend a separate previously saved file.
        xid = c.xid + 1
        frames = [write_frame(c, old, 16384, MARKER, 0)]
        counts = [len(MARKER)]
        for j in range(127):
            data = bytes([j + 1]) * MIB
            frames.append(write_frame(c, handle, j * MIB, data, j % 3))
            counts.append(MIB)
        send = b"".join(frames)
        del frames
        with ThreadPoolExecutor(max_workers=1) as reader:
            result = reader.submit(responses, c, xid, counts, 5)
            c.sock.sendall(send)
            result.result(timeout=20)
        c.call(7, blob(handle) + q(0) + i(1, 2) + blob(b"x"), wants=5)
        c.call(21, blob(handle) + q(0) + i(0), wants=5)
        c.close()
    with session(root, "client"):
        c = Client(root)
        assert c.read(c.lookup(c.root, "old.bin"), 0, 131072) == after
        rec = c.lookup(c.root, name)
        assert c.read(rec, 0, MIB) + c.read(rec, MIB, MIB) == initial
        assert not c.read(rec, len(initial), MIB)
        c.close()
    finish(root, disk, {"old.bin": after, name: initial})
    print(
        "PASS",
        mode,
        "128 matching I/O errors, no false success, both previously confirmed revisions exact",
    )


if __name__ == "__main__":
    os.environ["DBPROOF_TEST_WIDE"] = "1"
    for mode in ("safetest1", "safetest2"):
        root = prep()
        try:
            wide_fault(root, sample(root), mode)
        finally:
            if not mounted(root):
                remove_fixture(root)
