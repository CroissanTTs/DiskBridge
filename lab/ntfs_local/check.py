#!/usr/bin/python3
"""Disposable macOS experiment. Only works with a new 10 GiB local regular file."""

import hashlib
import os
import plistlib
import socket
import struct
import subprocess
import sys
import time
from contextlib import contextmanager
from pathlib import Path
from secrets import token_bytes

# Usage from the native repo: /usr/bin/python3 -B /path/to/check.py /path/to/test-binary
if sys.platform != "darwin" or os.getuid() == 0 or not __debug__:
    raise SystemExit("Use unprivileged macOS Python with assertions enabled")
os.umask(0o077)
tools = Path(os.environ.get("DBPROOF_TOOLS", Path(__file__).resolve().parents[2] / ".runtime/driver")).resolve(strict=True)
server = Path(sys.argv[1]).resolve(strict=True)
seed = hashlib.shake_256(b"foreign-filesystem-created").digest(65539)


def run(*args, **kw):
    r = subprocess.run(args, check=True, capture_output=True, timeout=30, **kw)
    return r.stdout


def mounted(root):
    return f" on {root}/Test (nfs" in run("/sbin/mount").decode()


def sample(root):
    disk = root / "test.img"
    with disk.open("xb") as f:
        f.truncate(10 * 2**30)
    (root / "state").mkdir()
    (root / "Test").mkdir()
    (root / "fixture").write_bytes(seed)
    run(tools / "mkntfs", "-F", "-Q", "-T", "-s", "512", "-c", "4096", "-L", "DBProof", disk)
    run(tools / "ntfscp", disk, root / "fixture", "/old.bin")
    assert run(tools / "ntfscat", disk, "/old.bin") == seed
    return disk


def i(*a):
    return struct.pack(">" + "I" * len(a), *a)


def q(*a):
    return struct.pack(">" + "Q" * len(a), *a)


def blob(b):
    if isinstance(b, str):
        b = b.encode()
    return i(len(b)) + b + bytes(-len(b) % 4)


def word(a):
    return struct.unpack_from(">I", a)[0]


def opaque(a):
    return a[4 : 4 + word(a)]


def sha(b):
    return hashlib.sha256(b).hexdigest()


class Client:
    def __init__(self, d):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(10)
        self.sock.connect(str(d / "svc"))
        self.input = self.sock.makefile("rb")
        self.xid = 10
        self.root = opaque(self.call(1, blob("/DBProof"), 100005))
        assert 8 <= len(self.root) <= 64

    def close(self):
        self.input.close()
        self.sock.close()

    def call(self, op, msg, prog=100003, wants=0):
        self.xid += 1
        req = (
            i(self.xid, 0, 2, prog, 3, op, 1)
            + blob(i(5) + blob("client") + i(os.getuid(), os.getgid(), 0))
            + i(0, 0)
            + msg
        )
        self.sock.sendall(i(0x80000000 | len(req)) + req)
        head = word(self.input.read(4))
        assert head >> 31 and head < 0x80210000
        out = self.input.read(head & 0x7FFFFFFF)
        assert out.startswith(i(self.xid, 1, 0, 0, 0, 0)), (op, out[:28])
        assert word(out[24:]) == wants, (op, word(out[24:]), wants)
        return out[28:]

    def lookup(self, parent, name):
        return opaque(self.call(3, blob(parent) + blob(name)))

    def write(self, entry, off, data, stable=2):
        a = self.call(7, blob(entry) + q(off) + i(len(data), stable) + blob(data))
        assert word(a[-16:]) == len(data) and word(a[-12:]) == 2, (
            "safe mode must answer FILE_SYNC for every write"
        )
        return a[-8:]

    def read(self, entry, off, n):
        a = self.call(6, blob(entry) + q(off) + i(n))
        p = 88 if word(a) else 4
        assert word(a[p:]) == word(a[p + 8 :])
        return opaque(a[p + 8 :])

    def make(self, d, name):
        r = self.call(8, blob(d) + blob(name) + i(1, 0, 0, 0, 0, 0, 0))
        assert word(r)
        return opaque(r[4:])


def disconnect_fixture(root):
    # A permission prompt can hold open(2) even before the client obtains
    # its first descriptor. Keep serving until this specific export is gone.
    target = root / "Test"
    prefix = f"<{root}/svc>:/DBProof on {target} (nfs"

    def still_attached():
        return any(line.startswith(prefix + ",") or line == prefix + ")"
                   for line in run("/sbin/mount").decode().splitlines())

    def interactive():
        # Used only to time one retry. Never use session state as proof of
        # permission or to choose a target for an unmount request.
        try:
            data = run("/usr/sbin/ioreg", "-a", "-n", "Root", "-r", "-d1")
            sessions = plistlib.loads(data)[0]["IOConsoleUsers"]
            return any(s.get("kCGSSessionUserIDKey") == os.getuid()
                       and s.get("kCGSSessionOnConsoleKey") is True
                       and not s.get("CGSSessionScreenIsLocked") for s in sessions)
        except (OSError, subprocess.SubprocessError, plistlib.InvalidFileException,
                ValueError, TypeError, IndexError, KeyError, AttributeError):
            return False

    def request(command, timeout):
        if not still_attached():
            return False
        try:
            subprocess.run([*command, target], timeout=timeout)
        except subprocess.TimeoutExpired:
            print("Normal unmount timed out. Rechecking the private test export.", flush=True)
            return True
        return False

    # This mount was created by this user. A direct normal unmount can
    # finish while Disk Arbitration is waiting for an interactive session.
    request(["/sbin/umount"], 20)
    fallback = ["/usr/sbin/diskutil", "unmount"]
    retry = request(fallback, 25)
    if still_attached():
        print("Waiting for normal eject of the test mount.", flush=True)
        # A locked session may leave a system prompt pending. Avoid launching
        # a new mount-list process every second while waiting for the user.
        delay = 1
        while still_attached():
            time.sleep(delay)
            if retry and delay == 15 and still_attached() and interactive():
                retry = False
                request(fallback, 25)
            delay = min(15, 2 * delay)


@contextmanager
def session(root, mode):
    # No privileged launch. The service accepts a fixed file name in this private sandbox.
    job = subprocess.Popen(
        [server, mode], cwd=root, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True
    )
    try:
        import select

        assert (
            select.select([job.stdout], [], [], 120)[0] and job.stdout.readline().strip() == "ready"
        )
        yield job
    finally:
        if mode in ("mount", "mount-safe", "mount-replace"):
            disconnect_fixture(root)
        if job.poll() is None:
            job.stdin.close()
        job.wait(timeout=120)
        job.summary = job.stdout.read().strip()
        print(job.summary, flush=True)
        assert job.returncode == 0, job.returncode


def finish(root, disk, results):
    for key, val in results.items():
        readback = run(tools / "ntfscat", disk, "/" + key)
        assert readback == val, key
        print(f"Independent reader {key}: {len(val)} bytes, SHA-256 {sha(val)}")
    installed = run(tools / "ntfsls", "-a", disk)
    assert b"discard" not in installed and b"staging" not in installed
    before = (disk.stat().st_size, disk.stat().st_mtime_ns)
    run(tools / "ntfsfix", "-n", disk)
    assert (disk.stat().st_size, disk.stat().st_mtime_ns) == before
    print("Independent no-action NTFS check passed; image size and mtime unchanged.", flush=True)


def direct(root, disk):
    with session(root, "client"):
        c = Client(root)
        old = c.lookup(c.root, "old.bin")
        assert c.read(old, 0, 131072) == seed
        patch = b"changed inside original file: " + token_bytes(283)
        c.write(old, 4093, patch)
        new = seed[:4093] + patch + seed[4093 + len(patch) :]
        assert c.read(old, 0, 131072) == new
        for bad in ("..", ".", b"one/two", b"a\0b", b""):
            c.call(8, blob(c.root) + blob(bad) + i(1, 0, 0, 0, 0, 0, 0), wants=22)
        c.call(1, blob(token_bytes(len(old))), wants=70)
        c.call(7, blob(old) + q(5) + i(12, 2) + blob(b"bad"), wants=22)
        assert c.read(old, 0, 131072) == new
        d = opaque(c.call(9, blob(c.root) + blob("工程") + i(0, 0, 0, 0, 0, 0))[4:])
        x = c.make(d, "discard")
        c.call(12, blob(d) + blob("discard"))
        c.call(1, blob(x), wants=70)
        prev = c.make(d, "文稿.txt")
        c.write(prev, 0, b"prior revision")
        nextfile = c.make(d, "staging")
        contents = "工程文稿 ✅\n第二版\n".encode()
        c.write(nextfile, 0, contents)
        c.call(14, blob(d) + blob("staging") + blob(d) + blob("文稿.txt"))
        assert c.read(c.lookup(d, "文稿.txt"), 0, 128) == contents
        stream = c.make(c.root, "stream.bin")
        end = 8 * 2**20 + 173
        data = hashlib.shake_256(b"overwrite").digest(end)
        for start in (b"first", b"second"):
            chunks = data if start == b"second" else hashlib.shake_256(start).digest(end)
            for o in range(0, end, 2**20):
                verifier = c.write(stream, o, chunks[o : o + 2**20], 0)
            a = c.call(21, blob(stream) + q(0) + i(0))
            assert a[-8:] == verifier
            assert b"".join(c.read(stream, o, 2**20) for o in range(0, end, 2**20)) == chunks
        expect = {"old.bin": new, "工程/文稿.txt": contents, "stream.bin": data}
        c.close()
        print(
            "PASS private RPC edits, replacement, Unicode, deletion, whole overwrite and invalid requests"
        )
    with session(root, "client"):
        c = Client(root)
        c.call(1, blob(old), wants=70)
        assert c.read(c.lookup(c.root, "old.bin"), 0, 131072) == new
        c.close()
        print("PASS reopened, stale handle rejected")
    finish(root, disk, expect)


def main():
    from live import prep, remove_fixture

    root = prep()
    try:
        disk = sample(root)
        direct(root, disk)
    finally:
        if not mounted(root):
            remove_fixture(root)


if __name__ == "__main__":
    main()
