"""Verify stream grouping, read/COMMIT fences, record boundaries and error propagation."""

import os

from check import (
    Client,
    blob,
    finish,
    i,
    mounted,
    opaque,
    q,
    sample,
    seed,
    session,
    word,
)
from durable import responses, write_frame
from live import prep, remove_fixture
from outcome import MARKER


def other(c, op, body):
    c.xid += 1
    arg = (
        i(c.xid, 0, 2, 100003, 3, op, 1)
        + blob(i(7) + blob("probe") + i(os.getuid(), os.getgid(), 0))
        + i(0, 0)
        + body
    )
    return i(len(arg) | (1 << 31)) + arg


def read_reply(c, xid, err=0):
    marker = word(c.input.read(4))
    assert marker >> 31 and marker < 0x80210000
    raw = c.input.read(marker & 0x7FFFFFFF)
    assert raw.startswith(i(xid, 1, 0, 0, 0, 0, err)), (xid, raw[:28])
    return raw[28:]


def records(root, disk):
    patch = b"patch A"
    new = b"patch B"
    offset = 8189
    expected = seed[:offset] + new + seed[offset + len(new) :]
    with session(root, "client"):
        c = Client(root)
        handle = c.lookup(c.root, "old.bin")
        first = c.xid + 1
        write = write_frame(c, handle, offset, patch, 0)
        # Split the first RPC in the middle of its header. Follow it with a
        # conflicting overwrite, with reads and explicit sync in the same send.
        fragment = i(7) + write[4:11] + i((len(write) - 11) | (1 << 31)) + write[11:]
        c.sock.sendall(
            fragment
            + other(c, 6, blob(handle) + q(offset) + i(len(patch)))
            + write_frame(c, handle, offset, new, 2)
            + other(c, 21, blob(handle) + q(offset) + i(len(new)))
            + other(c, 6, blob(handle) + q(offset) + i(len(new)))
        )
        verifier = responses(c, first, [len(patch)])
        a = read_reply(c, first + 1)
        assert opaque(a[96:]) == patch
        assert responses(c, first + 2, [len(new)]) == verifier
        assert read_reply(c, first + 3)[-8:] == verifier
        b = read_reply(c, first + 4)
        assert opaque(b[96:]) == new
        c.close()
    finish(root, disk, {"old.bin": expected})
    print("PASS fragmented RPC and adjacent WRITE, READ, WRITE, COMMIT, READ preserve order")


def refused(root, disk):
    with session(root, "safetest2"):
        c = Client(root)
        handle = c.lookup(c.root, "old.bin")
        first = c.xid + 1
        c.sock.sendall(
            write_frame(c, handle, 16384, MARKER, 0)
            + other(c, 21, blob(handle) + q(0) + i(0))
            + write_frame(c, handle, 16384, b"cannot continue", 2)
        )
        responses(c, first, [len(MARKER)], 5)
        read_reply(c, first + 1, 5)
        responses(c, first + 2, [15], 5)
        c.close()
    with session(root, "client"):
        c = Client(root)
        assert c.read(c.lookup(c.root, "old.bin"), 0, len(seed)) == seed
        c.close()
    finish(root, disk, {"old.bin": seed})
    print("PASS sync failure fences later COMMIT and WRITE on one stream")


def readonly(root, disk):
    before = disk.stat().st_mtime_ns
    with session(root, "readonly"):
        c = Client(root)
        handle = c.lookup(c.root, "old.bin")
        first = c.xid + 1
        c.sock.sendall(write_frame(c, handle, 0, b"no", 2))
        responses(c, first, [2], 30)
        assert c.read(handle, 0, len(seed)) == seed
        c.close()
    assert disk.stat().st_mtime_ns == before
    finish(root, disk, {"old.bin": seed})
    print("PASS read-only image rejected WRITE without changes")


if __name__ == "__main__":
    for case in (records, refused, readonly):
        root = prep()
        try:
            case(root, sample(root))
        finally:
            if not mounted(root):
                remove_fixture(root)
