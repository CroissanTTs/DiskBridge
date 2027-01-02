#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Wrap PNGs rendered from the project's existing vector icon in a Windows ICO."""
from pathlib import Path
from struct import pack
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SIZES = (16, 24, 32, 48, 64, 128, 256)


def render():
    with tempfile.TemporaryDirectory() as tmp:
        offsets = bytearray(pack("<HHH", 0, 1, len(SIZES)))
        data = bytearray()
        for size in SIZES:
            target = Path(tmp) / f"app-{size}.png"
            subprocess.run(["/usr/bin/sips", "-s", "format", "png", "-z", str(size), str(size),
                            ROOT / "assets/icon.svg", "--out", target], check=True, stdout=subprocess.DEVNULL)
            blob = target.read_bytes()
            if not blob.startswith(b"\x89PNG\r\n\x1a\n") or blob[16:24] != pack(">II", size, size):
                raise ValueError("Unexpected Windows icon dimensions")
            offsets.extend(pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(blob),
                                6 + 16 * len(SIZES) + len(data)))
            data.extend(blob)
        return bytes(offsets + data)


if __name__ == "__main__":
    with (ROOT / "assets/DiskBridge.ico").open("xb") as target:
        target.write(render())
