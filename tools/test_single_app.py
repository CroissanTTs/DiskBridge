# SPDX-License-Identifier: MIT
"""Check the executable boundary of the drag installation. Never run an installer."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import time

import direct
import drag
from macos import need, run


def check_identity(stage):
    """Compile the real parent and service checks against a disposable root."""
    need(os.getuid() > 0, "The fixture must run unprivileged")
    base = stage.resolve() / "live-pair"
    menu = base / direct.MENU_BINARY
    worker = base / direct.WORKER
    pin = base / "Library/PrivilegedHelperTools/app.diskbridge.direct.menu.cdhash"
    for path in (menu, worker, pin):
        path.parent.mkdir(parents=True, mode=0o755)
    for name in ("Peer.hpp", "MenuIdentity.hpp"):
        original = (direct.HERE / name).read_text()
        local = original.replace('"/Applications/', f'"{base}/Applications/')
        local = local.replace('"/Library/PrivilegedHelperTools/', f'"{base}/Library/PrivilegedHelperTools/')
        local = local.replace("approvedHash(menuSeal,0)", "approvedHash(menuSeal,getuid())")
        need(local != original and '"/Applications/' not in local and '"/Library/' not in local,
             "System paths in user-only fixture")
        (base / name).write_text(local)
    run("xcrun", "clang++", "-std=c++20", "-Wpedantic", "-Werror", "-Wall", "-Wextra", "-fblocks",
        "-DDISKBRIDGE_DRAG", "-I", base, drag.SOURCE / "tests/parent_case.cpp", "-framework", "Security", "-framework",
        "CoreFoundation", "-o", menu)
    shutil.copy2(menu, worker)
    direct.sign(worker, direct.WORKER_ID)
    direct.metadata(base / direct.MENU / "Contents/Info.plist",
                    {"CFBundleIdentifier": direct.BUNDLE, "CFBundleExecutable": menu.name,
                     "CFBundlePackageType": "APPL", "CFBundleVersion": "1"})
    seal = direct.sign(base / direct.MENU, direct.BUNDLE)
    run(menu, "denied")
    pin.write_text("0" * 40)
    run(menu, "denied")
    pin.write_text(seal)
    pin.chmod(0o644)
    run(menu, "ok")
    pin.chmod(0o666)
    run(menu, "denied")
    pin.unlink()
    run(menu, "denied")
    print("PASS live Finder-owned menu and worker, missing, mismatched, writable and revoked approval")


def check_idle(stage):
    """Keep a private XPC connection busy across the real 15-second timeout."""
    test = stage / "idle-test"
    run("xcrun", "clang++", "-std=c++20", "-fblocks", "-Wall", "-Wextra", "-Wpedantic", "-Werror",
        "-Wno-unused-function", "-DDISKBRIDGE_DRAG", '-DDB_WORKER_HASH="' + "0" * 40 + '"',
        "-I", direct.HERE, "-I", direct.ROOT / "native/public", drag.SOURCE / "tests/idle_case.cpp",
        "-framework", "DiskArbitration", "-framework", "CoreFoundation", "-framework", "IOKit",
        "-framework", "SystemConfiguration", "-framework", "Security", "-o", test)
    started = time.monotonic()
    output = subprocess.check_output([test], text=True, timeout=45)
    duration = time.monotonic() - started
    need("PASS anonymous peer denied" in output and duration >= 30, "Premature exit during an active lease")
    print(output.strip())
    print(f"PASS on-demand broker exited normally after the last XPC disconnect ({duration:.1f}s total)")


def check_menu(app):
    need(app.name == direct.MENU.name and not list(app.rglob("*.app")), "Expected one Disk Bridge.app")
    worker = app / direct.WORKER.relative_to(direct.MENU)
    need(worker.is_file() and not worker.is_symlink(), "Volume worker must travel with the Finder app")
    executables = {p for p in app.rglob("*") if p.is_file() and p.stat().st_mode & 0o111}
    need(executables == {worker, app / direct.MENU_BINARY.relative_to(direct.MENU)}, "Unexpected app executable")
    seal = direct.account(worker, direct.WORKER_ID)
    need(("/" + str(direct.WORKER)).encode() in worker.read_bytes(), "Worker must check its installed path")
    need(b"/Library/PrivilegedHelperTools/DiskBridge Access.app/" not in worker.read_bytes(),
         "Worker still depends on a second app")
    need(all(marker not in worker.read_bytes() for marker in
             [b"DBPROOF_", b"DBProof", b"trial subtree changed", b"trial-groups.log", b"db_trial_queue",
              b"TrialPolicy.hpp", b"OnlyHere", b"Injecting a backing"]), "Test-only code in volume worker")
    return seal


def check_package(payload, seal):
    need(not list(payload.rglob("*.app")), "An installer still creates a second .app")
    programs = [p for p in payload.rglob("*") if p.is_file() and p.stat().st_mode & 0o111]
    need(len(programs) == 1 and programs[0].name != "DiskBridgeVolume", "Extra system program")
    direct.account(programs[0], direct.SERVICE)
    need(seal.encode() in programs[0].read_bytes(), "Broker is not paired with the bundled worker")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="single-", dir=direct.ROOT / ".work") as folder:
        stage = Path(folder)
        source = Path(sys.argv[1])
        scratch = stage / "test.dmg"
        shutil.copyfile(source, scratch)
        drag.verify_single_window(scratch)
        with drag.mounted(scratch, stage / "image", False) as mount:
            app = mount / drag.NAME
            direct.account(app, direct.BUNDLE)
            seal = check_menu(app)
            need((app / "Contents/Resources/Install.pkg").is_file(), "Missing disk service installer")
            for package in (app / "Contents/Resources").glob("*.pkg"):
                part = stage / package.stem
                run("/usr/sbin/pkgutil", "--expand-full", package, part)
                if (part / "Payload").exists():
                    check_package(part / "Payload", seal)
        print("PASS one app, embedded volume engine, no secondary app in any package")
