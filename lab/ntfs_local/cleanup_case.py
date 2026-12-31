"""An empty private test directory may be transiently unavailable after unmount."""

import errno
import os
import plistlib
import subprocess
import time
from pathlib import Path
from unittest.mock import MagicMock, patch

import check
from live import prep, remove_fixture


def attempt():
    root = prep()
    d = root / "Test"
    d.mkdir()
    calls = []
    original = Path.rmdir

    def deny_once(path):
        assert path == d
        calls.append(path.lstat().st_ino)
        if len(calls) == 1:
            raise PermissionError(errno.EPERM, "simulated temporary denial")
        return original(path)

    try:
        with patch.object(Path, "rmdir", deny_once):
            remove_fixture(root)
        assert not root.exists() and len(calls) == 2 and len(set(calls)) == 1
        print("PASS retry only the same empty directory after temporary denial")
    finally:
        if root.exists():
            remove_fixture(root)


def delayed(permanent):
    root = prep()
    d = root / "Test"
    d.mkdir()
    before = d.lstat()
    original = Path.rmdir
    delays = []

    def unready(path):
        assert path == d and os.path.samestat(before, d.lstat())
        if permanent or sum(delays) < 65:
            raise PermissionError(errno.EPERM, "simulated delayed access")
        return original(path)

    try:
        with patch.object(Path, "rmdir", unready), patch.object(time, "sleep", delays.append):
            try:
                remove_fixture(root)
            except PermissionError:
                assert permanent and os.path.samestat(before, d.lstat())
            else:
                assert not permanent and not root.exists()
        assert 65 <= sum(delays) <= 90
        print("PASS bounded delays and same-target checks, persistent denial:", permanent)
    finally:
        if root.exists():
            remove_fixture(root)


def replaced():
    root = prep()
    d = root / "Test"
    d.mkdir()
    marker = root / "previous"

    def substitute(path):
        assert path == d
        d.rename(marker)
        d.mkdir()
        raise PermissionError(errno.EPERM, "simulated target change")

    try:
        with patch.object(Path, "rmdir", substitute):
            try:
                remove_fixture(root)
            except (AssertionError, RuntimeError, PermissionError):
                pass
            else:
                raise AssertionError("substitution accepted")
        assert d.is_dir() and marker.is_dir()
        print("PASS no retry on a substituted target")
    finally:
        if marker.is_dir():
            marker.rmdir()
        if root.exists():
            remove_fixture(root)


def delayed_unmount(fallback, substituted=False, resumed=False, replaced_on_wake=False):
    """Simulate a pending privacy prompt blocking a regular unmount. No real mount."""
    root = prep()
    (root / "Test").mkdir()
    server = MagicMock()
    server.stdout.readline.return_value = "ready\n"
    server.stdout.read.return_value = "closed"
    server.poll.return_value = None
    server.returncode = 0
    commands, waits = [], []
    attached = True

    awake = False

    def listing(program, *args):
        nonlocal awake
        if program == "/usr/sbin/ioreg":
            awake = resumed and len(waits) >= 5
            assert not server.stdin.close.called
            return plistlib.dumps([{"IOConsoleUsers": [
                {"kCGSSessionUserIDKey": os.getuid() + 1, "kCGSSessionOnConsoleKey": True},
                {"kCGSSessionUserIDKey": os.getuid(), "kCGSSessionOnConsoleKey": True,
                 "CGSSessionScreenIsLocked": not awake},
            ]}])
        assert program == "/sbin/mount"
        changed = (substituted and commands) or (replaced_on_wake and awake)
        socket = root / ("other" if changed else "svc")
        line = f"<{socket}>:/DBProof on {root}/Test (nfs, nodev, noexec, nosuid, nobrowse)"
        return line.encode() if attached else b""

    def unmount(command, timeout):
        nonlocal attached
        assert command[-1] == root / "Test" and not server.stdin.close.called
        assert "-f" not in command and "force" not in command
        commands.append(command[0])
        if len(commands) == 1:
            attached = fallback
        if len(commands) == 3:
            assert awake and not replaced_on_wake and command[:2] == ["/usr/sbin/diskutil", "unmount"]
            attached = False
            return subprocess.CompletedProcess(command, 0)
        raise subprocess.TimeoutExpired(command, timeout)

    def detach(delay):
        nonlocal attached
        assert attached and not server.stdin.close.called
        waits.append(delay)
        assert len(waits) <= 7
        attached = len(waits) < 7

    try:
        with patch.object(check, "run", listing), patch("select.select", return_value=([1], [], [])), \
                patch.object(subprocess, "Popen", return_value=server), \
                patch.object(subprocess, "run", unmount), patch.object(time, "sleep", detach):
            with check.session(root, "mount"):
                pass
        expected = ["/sbin/umount"] + (["/usr/sbin/diskutil"] if fallback and not substituted else [])
        if resumed and not replaced_on_wake:
            expected.append("/usr/sbin/diskutil")
        assert commands == expected, (commands, expected)
        assert bool(waits) == (fallback and not substituted)
        if waits:
            assert waits == ([1, 2, 4, 8, 15] if resumed else [1, 2, 4, 8, 15, 15, 15]), waits
        server.stdin.close.assert_called_once()
        server.wait.assert_called_once()
        print("PASS unmount timeout, fallback", fallback, "changed export", substituted)
    finally:
        remove_fixture(root)


if __name__ == "__main__":
    attempt()
    delayed(False)
    delayed(True)
    replaced()
    delayed_unmount(False)
    delayed_unmount(True)
    delayed_unmount(True, substituted=True)
    delayed_unmount(True, resumed=True)
    delayed_unmount(True, resumed=True, replaced_on_wake=True)
