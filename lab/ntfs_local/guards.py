"""Confirm the image-only and private-transport restrictions without any device path."""

import os
import socket
import stat
import subprocess

from check import mounted, run, sample, seed, server, session, tools
from live import prep, remove_fixture


def refuse(root, rule):
    def endpoint():
        return (root / "svc").lstat().st_ino if (root / "svc").exists() else None

    before = endpoint()
    r = subprocess.run([server, "client"], cwd=root, input=b"", capture_output=True, timeout=8)
    assert r.returncode == 1 and rule in r.stderr and endpoint() == before, (
        r.returncode,
        r.stderr[:80],
    )


def main():
    root = prep()
    try:
        disk = sample(root)
        orig = root / "original"
        disk.rename(orig)
        disk.symlink_to("original")
        refuse(root, b"regular local file")
        disk.unlink()
        print("PASS symlink refused")
        os.link(orig, disk)
        refuse(root, b"unexpected test file")
        disk.unlink()
        print("PASS hard link refused")
        disk.write_bytes(b"short sample")
        refuse(root, b"unexpected test file")
        disk.unlink()
        print("PASS unexpected size refused")
        orig.rename(disk)
        (root / "state").chmod(0o750)
        try:
            refuse(root, b"private unprivileged")
        finally:
            (root / "state").chmod(0o700)
        print("PASS non-private journal refused")
        with session(root, "client"):
            refuse(root, b"unexpected test file")
            print("PASS concurrent image writer refused")
        with session(root, "mount") as server_proc:
            assert stat.S_IMODE(root.stat().st_mode) == 0o700
            assert (root / "svc").is_socket() and not (root / "svc").stat().st_mode & 0o077
            r = subprocess.run(
                ["/usr/sbin/lsof", "-nP", "-a", "-p", str(server_proc.pid), "-i"],
                text=True,
                capture_output=True,
            )
            assert r.returncode == 1 and not r.stdout and not r.stderr, (
                r.returncode,
                r.stderr[:60],
            )
            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as cli:
                cli.settimeout(3)
                cli.connect(str(root / "svc"))
                try:
                    assert cli.recv(1) == b""
                except ConnectionResetError:
                    pass
            print("PASS no IP socket, kernel transport rejected a user process")
        assert run(tools / "ntfscat", disk, "/old.bin") == seed
    finally:
        if not mounted(root):
            remove_fixture(root)


if __name__ == "__main__":
    main()
