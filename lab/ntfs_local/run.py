"""Require an explicit selection of the temporary image mount before exercise."""

import hashlib
import json
import os
import plistlib
import re
import stat
import statistics
import subprocess
import sys
from pathlib import Path

from check import Client, finish, mounted, sample, seed, server, session, sha, tools
from live import prep, remove_fixture, volume
from outcome import fault_verdict, target_met, verified_trials

logs = server.parent
app = logs / "DiskBridgeVolumeCheck.app"


def build():
    binary = app / "Contents/MacOS/VolumeCheck"
    binary.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    subprocess.run(
        [
            "/usr/bin/xcrun",
            "swiftc",
            "-parse-as-library",
            "-swift-version",
            "6",
            "-O",
            "-target",
            "arm64-apple-macos26.4",
            Path(__file__).with_name("VolumeCheck.swift"),
            "-o",
            binary,
        ],
        check=True,
        timeout=120,
    )
    props = dict(
        CFBundleIdentifier="local.diskbridge.proof.safewrites",
        CFBundlePackageType="APPL",
        CFBundleDisplayName="盘桥临时验证",
        CFBundleName="盘桥临时验证",
        CFBundleExecutable="VolumeCheck",
        CFBundleVersion="1",
        CFBundleShortVersionString="0.1",
        NSPrincipalClass="NSApplication",
        LSMinimumSystemVersion="26.4",
        NSNetworkVolumesUsageDescription="仅访问你在选取框确认的盘桥 Test 目录，验证工程保存和读写性能。",
    )
    (app / "Contents/Info.plist").write_bytes(plistlib.dumps(props))
    # The linker signs the Mach-O only. Seal the entire local fixture after
    # creating Info.plist, with the throwaway ad hoc identity and no timestamp.
    subprocess.run(
        ["/usr/bin/codesign", "--force", "--sign", "-", "--timestamp=none", app],
        check=True,
        timeout=30,
    )
    verify_programs(verbose=True)
    print("Temporary volume chooser built, no developer profile.")


def verify_programs(verbose=False):
    for path in (server, app):
        subprocess.run(
            ["/usr/bin/codesign", "--verify", "--strict", path],
            check=True,
            timeout=30,
        )
        s = subprocess.run(
            ["/usr/bin/codesign", "-dvv", path], capture_output=True, text=True, check=True
        ).stderr
        assert "Signature=adhoc" in s and "TeamIdentifier=not set" in s and "Authority=" not in s
        if path == app:
            assert "Identifier=local.diskbridge.proof.safewrites\n" in s
        if verbose:
            print(path.name, "strict verification passed, ad hoc only, no signing identity")


def independent(disk, size, expected):
    digest = hashlib.sha256()
    length = 0
    with subprocess.Popen([tools / "ntfscat", disk, f"/trial-{size}"], stdout=subprocess.PIPE) as p:
        for data in iter(lambda: p.stdout.read(1 << 20), b""):
            digest.update(data)
            length += len(data)
        assert p.wait(timeout=20) == 0
    assert length == size * 2**20 and digest.hexdigest() == expected
    print(f"PASS independent {size} MiB final file", digest.hexdigest())


def evaluate(root, disk, rows):
    patch = "DiskBridge · 局部写回成功".encode()
    expected = seed[:4093] + patch + seed[4093 + len(patch) :]
    with session(root, "client"):
        c = Client(root)
        try:
            old = c.read(c.lookup(c.root, "old.bin"), 0, 131072)
        finally:
            c.close()
        assert old == expected
        print("After recovery, old.bin SHA-256", sha(old))
    finish(root, disk, {"old.bin": expected, "工程/文稿.txt": "工程文稿 ✅\n第二版\n".encode()})
    ok, reason = fault_verdict(rows)
    print("Application error delivery", "PASS" if ok else "FAIL", reason)
    assert ok
    trials = verified_trials(rows)
    for size, series in trials.items():
        independent(disk, size, series[-1]["sha256"])
        rates = [r["writeMBs"] for r in series[1:]]
        print(
            size,
            "MiB, overwrite MB/s",
            *(round(x, 1) for x in rates),
            "median",
            round(statistics.median(rates), 1),
        )
    passed = target_met(trials)
    print("PASS mounted integrity and fault handling")
    print("Every mounted overwrite >800 MB/s", "PASS" if passed else "FAIL")
    return passed


def run_trial(tag):
    verify_programs()
    root = prep()
    print("Created scratch directory", root)
    dest = logs / (tag + ".jsonl")
    assert not dest.exists() and not dest.is_symlink()
    try:
        disk = sample(root)
        pilot = os.getenv("DBPROOF_CALIBRATE") == "1"
        if pilot:
            with (root / "tuning").open("xb") as control:
                control.write(bytes([0]))
        with volume(root, fault=True) as (mount, dev):
            entry = mount.stat()
            print("Choose this test directory", mount, flush=True)
            subprocess.run(
                [
                    "/usr/bin/open",
                    "-n",
                    "-W",
                    app,
                    "--args",
                    root,
                    mount,
                    str(dev),
                    str(entry.st_ino),
                    *(["pilot"] if pilot else []),
                ],
                check=True,
            )
        file = root / "result.jsonl"
        assert stat.S_ISREG(file.lstat().st_mode) and file.stat().st_nlink == 1
        with dest.open("xb") as sink:
            sink.write(file.read_bytes())
        rows = [json.loads(line) for line in dest.read_text().splitlines()]
        if not rows or any("abort" in row for row in rows):
            print("INCOMPLETE", rows[-1:] or "no results")
            raise SystemExit(2)
        if not evaluate(root, disk, rows):
            raise SystemExit(3)
    finally:
        if not mounted(root):
            remove_fixture(root)


if __name__ == "__main__":
    assert len(sys.argv) == 3 and re.fullmatch("[a-z][a-z0-9-]+", sys.argv[2])
    if sys.argv[2] == "build":
        build()
    else:
        run_trial(sys.argv[2])
