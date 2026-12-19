"""An empty private test directory may be transiently unavailable after unmount."""

import errno
import os
import time
from pathlib import Path
from unittest.mock import patch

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


if __name__ == "__main__":
    attempt()
    delayed(False)
    delayed(True)
    replaced()
