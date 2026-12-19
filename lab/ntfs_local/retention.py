"""Run the synthetic large-journal case on a disposable, read-only base."""

import os
import subprocess

from check import mounted, sample, server
from live import prep, remove_fixture


def main():
    root = prep()
    try:
        disk = sample(root)
        snapshot = disk.stat()
        subprocess.run(
            [server, disk], check=True, timeout=70, env={**os.environ, "TMPDIR": str(root)}
        )
        assert disk.stat().st_mtime_ns == snapshot.st_mtime_ns
    finally:
        if not mounted(root):
            remove_fixture(root)


if __name__ == "__main__":
    main()
