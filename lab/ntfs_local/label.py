# SPDX-License-Identifier: MIT
"""Rename on disposable images. Check both records and every other byte independently."""
from pathlib import Path
from tempfile import TemporaryDirectory

from check import run, server, tools
from live import storage


def compare(original, renamed):
    boot = original[:512]
    cluster = int.from_bytes(boot[11:13], 'little') * boot[13]
    count = int.from_bytes(boot[64:65], 'little', signed=True)
    record = 1 << -count if count < 0 else count * cluster
    assert 1024 <= record <= 4096 and len(original) == len(renamed) == 64 << 20
    a, b = sorted(int.from_bytes(boot[i:i + 8], 'little') * cluster + 3 * record for i in (48, 56))
    assert 0 < a < a + record < b < b + record <= len(original)
    assert renamed[a:a+record] != original[a:a+record]
    assert renamed[a:a+record] == renamed[b:b+record]
    assert original[:a] == renamed[:a]
    assert original[a+record:b] == renamed[a+record:b]
    assert original[b+record:] == renamed[b+record:]


def exercise(root):
    data = bytes(range(256)) * 16 + b'proof'
    source = root / "seed"
    source.write_bytes(data)
    for size, label in ((512, "LabSource"), (4096, "LabSource"), (512, "")):
        sample = root / f"label-{size}-{label}"
        sample.mkdir(mode=0o700)
        base, out = sample / "base.img", sample / "renamed.img"
        with base.open("xb") as f:
            f.truncate(64 << 20)
        run(tools / "mkntfs", "-F", "-Q", "-T", "-s", str(size), "-c", "4096",
            *(["-L", label] if label else []), base)
        run(tools / "ntfscp", base, source, "/payload.bin")
        expected = base.read_bytes()
        print(run(server, str(size), label, cwd=sample).decode().strip())
        assert expected == base.read_bytes()
        compare(expected, out.read_bytes())
        before = out.stat().st_mtime_ns
        assert run(tools / "ntfscat", out, "/payload.bin") == data
        assert "资料备份 2026" in run(tools / "ntfsinfo", "-m", out).decode()
        run(tools / "ntfsfix", "-n", out)
        assert out.stat().st_mtime_ns == before
        print("PASS independent volume label, payload, mirror and unchanged surrounding bytes", size, label or "(empty)")


if __name__ == "__main__":
    with TemporaryDirectory(dir=storage(), prefix="db-label-") as name:
        exercise(Path(name))
