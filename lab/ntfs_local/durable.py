"""Pipelined private RPC on a disposable image. Nothing here mounts a volume."""

import hashlib
import os
import select
import signal
import stat
import subprocess
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager

from check import (
    Client,
    blob,
    finish,
    i,
    mounted,
    q,
    run,
    sample,
    seed,
    server,
    session,
    tools,
    word,
)
from live import prep, remove_fixture, storage
from outcome import MARKER


def write_frame(c, entry, off, data, stable=0):
    c.xid += 1
    body = blob(entry) + q(off) + i(len(data), stable) + blob(data)
    rpc = (
        i(c.xid, 0, 2, 100003, 3, 7, 1)
        + blob(i(5) + blob("client") + i(os.getuid(), os.getgid(), 0))
        + i(0, 0)
        + body
    )
    return i(0x80000000 | len(rpc)) + rpc


def responses(c, first, lengths, error=0):
    verifiers = []
    for xid, count in enumerate(lengths, first):
        head = word(c.input.read(4))
        assert head >> 31 and head < 0x80001000
        reply = c.input.read(head & 0x7FFFFFFF)
        assert reply.startswith(i(xid, 1, 0, 0, 0, 0, error)), (xid, error, reply[:28])
        if error:
            assert reply[28:] == i(0, 0)
        else:
            assert reply[-16:-8] == i(count, 2), "WRITE was acknowledged without FILE_SYNC"
            verifiers.append(reply[-8:])
    if not error:
        assert len(set(verifiers)) == 1
        return verifiers[0]


def send_group(c, entry, items, err=0):
    first = c.xid + 1
    frames = b"".join(write_frame(c, entry, off, data, policy) for off, data, policy in items)
    c.sock.sendall(frames)
    return responses(c, first, [len(data) for _, data, _ in items], err)


def edit(c, entry):
    patch = "DiskBridge · 局部写回成功".encode()
    send_group(c, entry, [(4093, patch, 0)])
    after = seed[:4093] + patch + seed[4093 + len(patch) :]
    assert c.read(entry, 0, 131072) == after
    return after


def verify(root, disk, expected, bulk=None):
    with session(root, "client"):
        c = Client(root)
        assert c.read(c.lookup(c.root, "old.bin"), 0, 131072) == expected
        files = {"old.bin": expected}
        if bulk is not None:
            handle = c.lookup(c.root, "existing.bin")
            for pos in range(0, len(bulk), 1 << 20):
                assert c.read(handle, pos, 1 << 20) == bulk[pos : pos + (1 << 20)]
            assert not c.read(handle, len(bulk), 1 << 20)
            files["existing.bin"] = bulk
        c.close()
    finish(root, disk, files)


def pipeline(root, disk):
    with session(root, "batch"):
        c = Client(root)
        old = edit(c, c.lookup(c.root, "old.bin"))
        handle = c.make(c.root, "stream.bin")
        lengths = [1 << 20] * 35 + [97]
        for turn in range(2):
            payload = hashlib.shake_256(b"grouped" + i(turn)).digest(sum(lengths))
            groups = [
                (j << 20, payload[j << 20 : (j << 20) + size], j % 3)
                for j, size in enumerate(lengths)
            ]
            v = send_group(c, handle, groups)
            assert c.call(21, blob(handle) + q(0) + i(0))[-8:] == v
            assert (
                b"".join(c.read(handle, j << 20, count) for j, count in enumerate(lengths))
                == payload
            )
        c.close()
    finish(root, disk, {"old.bin": old, "stream.bin": payload})
    print("PASS 73 durable WRITE replies, mixed stability requests, create and overwrite verified")


def failure(root, disk, mode, late=False):
    with session(root, mode):
        c = Client(root)
        rec = c.lookup(c.root, "old.bin")
        expected = edit(c, rec)
        group = [(16384, MARKER, 0), (16442, b"next", 1), (16479, b"again", 2)]
        send_group(c, rec, group[::-1] if late else group, 5)
        c.call(7, blob(rec) + q(1) + i(1, 0) + blob(b"x"), wants=5)
        c.call(21, blob(rec) + q(0) + i(0), wants=5)
        c.call(8, blob(c.root) + blob("discard") + i(1, 0, 0, 0, 0, 0, 0), wants=5)
        c.close()
    verify(root, disk, expected)
    print("PASS", mode, "failed group and later operations refused. Prior committed content exact.")


# Only the fresh, private test server is stopped. It never mounts a volume.
@contextmanager
def abrupt(root):
    assert (
        root.parent == storage()
        and root.name.startswith("db-ntproof-")
        and not mounted(root)
    )
    with subprocess.Popen(
        [server, "batch"], cwd=root, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True
    ) as child:
        try:
            assert (
                select.select([child.stdout], [], [], 15)[0]
                and child.stdout.readline().strip() == "ready"
            )
            node = (root / "svc").lstat()
            assert stat.S_ISSOCK(node.st_mode)
            c = Client(root)
            yield c
            assert child.poll() is None
        finally:
            if child.poll() is None:
                child.kill()
            child.wait(timeout=10)
        assert child.returncode == -signal.SIGKILL
        c.close()
    assert not mounted(root) and node.st_ino == (root / "svc").lstat().st_ino
    (root / "svc").unlink()


def interrupted(root, disk, bulk=False):
    chunk = 1 << 20
    count = 48
    after = None
    if bulk:
        # Prepare the original independently, before the C++ service opens it.
        before = disk.with_name("existing.bin")
        with before.open("xb") as f:
            original = os.fstat(f.fileno())
            assert original.st_dev == disk.stat().st_dev
            f.write(b"o" * (count * chunk))
        run(tools / "ntfscp", disk, before, "/existing.bin")
        assert run(tools / "ntfscat", disk, "/existing.bin") == before.read_bytes()
        assert os.path.samestat(original, before.lstat()) and before.lstat().st_nlink == 1
        before.unlink()
        after = hashlib.shake_256(b"committed before exit").digest(count * chunk)
    with abrupt(root) as c:
        rec = c.lookup(c.root, "old.bin")
        patch = b"accepted edit before abrupt exit"
        send_group(c, rec, [(9253, patch, 0)])
        expected = seed[:9253] + patch + seed[9253 + len(patch) :]
        if bulk:
            handle = c.lookup(c.root, "existing.bin")
            first = c.xid + 1
            frames = b"".join(
                write_frame(c, handle, off, after[off : off + chunk], 0)
                for off in range(0, len(after), chunk)
            )
            # Read acknowledgements concurrently, even for small socket buffers.
            with ThreadPoolExecutor(max_workers=1) as reader:
                ack = reader.submit(responses, c, first, [chunk] * count)
                c.sock.sendall(frames)
                ack.result(timeout=20)
        # Never send a COMMIT, read or close after the last FILE_SYNC reply.
    verify(root, disk, expected, after)
    print(
        "PASS",
        "48 MiB overwrite" if bulk else "partial edit",
        "retained after abrupt test server exit without COMMIT or clean close",
    )


def main():
    for case in ("pipeline", "safetest1", "safetest2", "late", "interrupted", "bulk-exit"):
        root = prep()
        try:
            disk = sample(root)
            if case == "pipeline":
                pipeline(root, disk)
            elif case in ("interrupted", "bulk-exit"):
                interrupted(root, disk, bulk=(case == "bulk-exit"))
            elif case == "late":
                failure(root, disk, "safetest2", late=True)
            else:
                failure(root, disk, case)
        finally:
            if not mounted(root):
                remove_fixture(root)


if __name__ == "__main__":
    main()
