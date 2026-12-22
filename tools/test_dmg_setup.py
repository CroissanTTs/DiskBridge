#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the GUI bootstrap with synthetic data. No admin prompts or installs."""
import argparse
import os
import plistlib
from pathlib import Path
import shutil
import subprocess
import tempfile

import direct
import drag
import drag_service as service
from test_drag_service import transactions
from macos import ROOT, WORK, need, run


def test(stage, image, source, expected):
    setup = drag.SOURCE
    flags = ["xcrun", "swiftc", "-swift-version", "6", "-parse-as-library", "-warnings-as-errors"]
    policy = [setup / "InstallPlan.swift"]
    logic = [*policy, setup / "Installer.swift"]
    gui = [*logic, ROOT / "macos/Menu/Language.swift", direct.HERE / "Strings.swift",
           direct.HERE / "LanguagePicker.swift", setup / "Copy.swift", setup / "Window.swift"]

    def check(case, modules, *args):
        exe = stage / (case + "-case")
        run(*flags, *modules, setup / "tests" / (case + "_case.swift"), "-o", exe)
        if case == "authorize":
            direct.sign(exe, direct.BUNDLE)
        result = subprocess.run([exe, *args], cwd=ROOT, timeout=60, stdout=subprocess.PIPE, text=True)
        print(result.stdout, end="", flush=True)
        result.check_returncode()
        need("PASS " in result.stdout, case + " ended early")
        if case == "lifecycle":
            need("PASS idle Finder launch" in result.stdout, "Lifecycle run ended before the final mount checks")

    check("plan", policy)
    check("authorize", logic)
    check("lifecycle", ["-D", "DISKBRIDGE_SETUP_TESTS", "-D", "DISKBRIDGE_DRAG", "-D", "DISKBRIDGE_DIRECT",
                        *policy, *gui[len(logic):], setup / "Main.swift", ROOT / "macos/Common/Access.swift",
                        ROOT / "macos/HostShared/Selection.swift", ROOT / "macos/HostShared/EventsNotice.swift",
                        *(ROOT / "macos/Menu" / (name + ".swift") for name in ["Inventory", "MenuModel", "StatusIcon"]),
                        *(direct.HERE / (name + ".swift") for name in
                          ["Connection", "QuickState", "QuickPanel", "EjectReport", "OpenApplications",
                           "EjectNotifications", "EjectDiagnostics", "AccessSetup", "AccessPanel", "Startup",
                           "MenuPresence", "SettingsPanel", "Tray"])])
    caller = stage / "caller"
    run("xcrun", "clang++", "-std=c++20", "-Wpedantic", "-Werror", "-Wextra", "-Wall",
        "-fblocks", "-DDISKBRIDGE_DRAG", "-I", direct.HERE, setup / "tests/menu_identity.cpp",
        "-framework", "Security", "-framework", "CoreFoundation", "-o", caller)
    pin = direct.sign(caller, direct.BUNDLE)
    record = stage / "approval"
    record.write_text(pin)
    record.chmod(0o644)
    reject = stage / "invalid-approval"
    reject.symlink_to(record)
    run(caller, record, pin, reject)
    reject.unlink()
    reject.write_text(pin)
    reject.chmod(0o666)
    run(caller, record, pin, reject)
    reject.write_text(pin + "\n")
    reject.chmod(0o644)
    run(caller, record, pin, reject)
    preview = stage / "previews"
    preview.mkdir()
    icon = stage / "DiskBridge.icns"
    if image is None:
        direct.make_icon(stage, icon)
    else:
        need(image.is_file() and not image.is_symlink(), "Supply a local build image")
        # Finder can already be showing the same DMG during a manual test.
        scratch = stage / "under-test.dmg"
        shutil.copyfile(image, scratch)
        need(drag.digest(scratch) == drag.digest(image), "Image changed during preflight")
        drag.verify_single_window(scratch)
        # Only the exact archived images may use earlier Finder layouts.
        variant = {
            "8e18fcbf9092d87174201e65404aa707dfc9a9285ec31566448ace3147fc8a02": "legacy",
            "f23cbb835d53d8a32c4fb2d817a4af88ca9a8e242d7c69fed597816fdd53701c": "visual",
            "1da05ce26e44588f7a54ffce38a8f66a9b6e8649c216c4c09734ae3bdc2f712f": "quick",
            "2f3bf1e4e5b1b047f96c6c4718d459aaf0f838da57292f43c389e2d2597a1f40": "two",
            "0e9cd3db4f167afd6bf1d0732495b4d67480e437235522251c1ceed2a4d2b7e0": "compact",
            "1b20b1af9971fe4140c1ad5970b21c2a427ee495b4961936c4a9dc9558d26e45": "classic",
            "7bd32887d4079f3d3a8dc04dac173e6ef7ed033f9551425214d7db0c605646f1": "inline",
        }.get(drag.digest(scratch), "link")
        with drag.mounted(scratch, stage / "mounted", False) as mount:
            app = mount / drag.NAME
            seal = direct.account(app, direct.BUNDLE)
            info = plistlib.loads((app / "Contents/Info.plist").read_bytes())
            need(app.name == "Disk Bridge.app" and info["CFBundleExecutable"] == "Disk Bridge"
                 and info["CFBundleIdentifier"] == direct.BUNDLE and info["LSUIElement"]
                 and info["CFBundleVersion"] == str(direct.BUILD) and not list(app.rglob("*.app")),
                 "Image must contain the actual menu app")
            resources = app / "Contents/Resources"
            icon.write_bytes((resources / icon.name).read_bytes())
            parts = {p.stem.lower(): p for p in resources.glob("*.pkg")}
            drag.verify_volume(mount, app, parts, variant=variant)
            need(("update" in parts) == bool(source), "Supply the same --upgrade-from as in the build")
            old, previous, prior_seal = service.legacy(stage, source)
            prior = stage / "prior/Payload" if prior_seal else stage / "prior" / (direct.PKG + ".pkg") / "Payload"
            current = None
            for op in ("install", "update", "remove"):
                if op not in parts:
                    continue
                run("/usr/sbin/pkgutil", "--expand-full", parts[op], stage / op)
                scripts = stage / op / "Scripts"
                if op == "remove":
                    need(not list((stage / op).rglob("Payload")), "Remover must have no payload")
                    need({f.name: f.read_text() for f in scripts.iterdir()} ==
                         service.scripts(op, current, old, previous), "Removal script changed")
                    continue
                post = (scripts / "postinstall").read_text()
                need("/usr/bin/open" not in post and "/usr/bin/sudo" not in post
                     and "/bin/launchctl bootstrap system" in post,
                     "Setup must verify the installed files before registering the service")
                root = stage / op / "Payload"
                files = service.manifest(root)
                need({f.name: f.read_text() for f in scripts.iterdir()} ==
                     service.scripts(op, files, old, previous), "Service script changed")
                if current is None:
                    current = files
                else:
                    need(files == current, "Update and new install must produce identical files")
            plan = stage / "Release.swift"
            drag.write_plan(plan, parts, current, previous, old, prior_seal)
            exe = (app / "Contents/MacOS/Disk Bridge").read_bytes()
            need(all(drag.digest(pkg).encode() in exe for pkg in parts.values()), "Unpinned installer")
            transactions(app, stage / "install" / "Payload", stage, (prior, previous) if source else None)
            check("distribution", [*logic, plan], app, stage / direct.MENU, stage / "install" / "Payload",
                  prior, expected, seal)
    check("window", gui, preview, icon)
    need(len(list(preview.glob("*.png"))) == 102, "Missing previews")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path)
    parser.add_argument("--upgrade-from", type=Path)
    parser.add_argument("--expect-host", default="any", choices=["any", "fresh", "previous", "current", "conflict"])
    args = parser.parse_args()
    need(os.getuid() != 0, "Run from a non-root Mac user account")
    need(args.image or (args.expect_host == "any" and not args.upgrade_from), "Provide --image to inspect a build")
    WORK.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="setup-image-", dir=WORK) as folder:
        test(Path(folder), args.image, args.upgrade_from, args.expect_host)
