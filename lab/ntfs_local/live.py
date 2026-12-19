"""Normal user macOS mount. No physical drive, third-party driver or system setting."""

import os
import shutil
import stat
import subprocess
import tempfile
import time
from contextlib import contextmanager
from pathlib import Path

from check import finish, mounted, run, sample, seed, session


def run_timeout(*cmd):
    r = subprocess.run(cmd, text=True, capture_output=True, timeout=30)
    if r.returncode:
        raise RuntimeError(f"{cmd[0]} failed: {r.returncode} {r.stderr[:220]}")


def storage():
    # Optional test workspace on a private mounted image. No fallback to a
    # different disk if it is disconnected or replaced by an ordinary folder.
    path = os.environ.get("DBPROOF_STORAGE_ROOT")
    if path is None:
        return Path("/private/tmp")
    p = Path(path)
    s = p.lstat()
    assert p.is_absolute() and p.resolve() == p and stat.S_ISDIR(s.st_mode)
    assert s.st_uid == os.getuid() and not s.st_mode & 0o077
    assert p.parent.is_mount() and s.st_dev == p.parent.stat().st_dev
    assert s.st_dev != p.parent.parent.stat().st_dev
    assert len(os.fsencode(p)) < 68
    return p


def prep():
    base = storage()
    minimum = (640 << 20) if os.environ.get("DBPROOF_STORAGE_ROOT") else (16 << 30)
    assert shutil.disk_usage(base).free >= minimum
    return Path(tempfile.mkdtemp(prefix="db-ntproof-", dir=base))


@contextmanager
def volume(root, fault=False):
    dest = root / "Test"
    assert dest.is_dir() and not any(dest.iterdir()) and not mounted(root)
    assert root.parent == storage() and root.name.startswith("db-ntproof-")
    mode = "mount-safe" if fault else "mount"
    with session(root, mode) as job:
        s = root / "svc"
        assert stat.S_ISSOCK(s.stat().st_mode) and s.stat().st_uid == os.getuid()
        flags = f"vers=3,proto=ticotsord,port={s},mountport={s},timeo=50,retrans=2,retrycnt=0,locallocks,deadtimeout=20,noexec,nosuid,nodev,nobrowse,rwsize=1048576"
        if fault:
            flags += ",soft"
        run_timeout("/sbin/mount_nfs", "-o", flags, ":/DBProof", dest)
        assert mounted(root) and job.poll() is None
        rows = [r for r in run("/sbin/mount").decode().splitlines() if f" on {dest} (nfs" in r]
        assert len(rows) == 1 and all(key in rows[0] for key in ("nodev", "nosuid", "noexec"))
        dev = dest.stat().st_dev
        assert dev != root.stat().st_dev and dest.stat().st_uid == os.getuid()
        print(
            "PASS macOS private socket, kernel mount, network port disabled, nodev nosuid noexec",
            flush=True,
        )
        yield dest, dev
        assert mounted(root) and dest.stat().st_dev == dev
    assert not mounted(root) and dest.stat().st_dev == root.stat().st_dev
    print("PASS normal unmount", flush=True)


def remove_fixture(root):
    assert root.parent == storage() and root.name.startswith("db-ntproof-")
    assert root.is_dir() and root.resolve() == root and root.stat().st_uid == os.getuid()
    assert not mounted(root) and not any(
        str(root) in r for r in run("/sbin/mount").decode().splitlines()
    )
    d = root / "Test"
    if os.path.lexists(d):
        original = d.lstat()
        parent = root.lstat()
        assert stat.S_ISDIR(original.st_mode) and original.st_dev == parent.st_dev
        assert original.st_uid == parent.st_uid == os.getuid()
        # A cancelled chooser can leave EPERM on a detached empty mount
        # directory for about a minute. Keep checking its original identity.
        delays = (0, 0.1, 0.2, 0.4, 0.8, 1.6, 3.2, 6.4) + (8,) * 8
        for retry, delay in enumerate(delays):
            if delay:
                time.sleep(delay)
                assert not mounted(root) and not any(
                    str(root) in r for r in run("/sbin/mount").decode().splitlines()
                )
            if not os.path.samestat(original, d.lstat()) or not os.path.samestat(
                parent, root.lstat()
            ):
                raise RuntimeError("test directory identity changed")
            try:
                d.rmdir()
                break
            except PermissionError:
                if retry + 1 == len(delays):
                    raise
    assert not os.path.lexists(d) and not mounted(root)
    shutil.rmtree(root)


def smoke():
    root = prep()
    try:
        disk = sample(root)
        with volume(root):
            pass
        finish(root, disk, {"old.bin": seed})
    finally:
        if not mounted(root):
            remove_fixture(root)


if __name__ == "__main__":
    smoke()
