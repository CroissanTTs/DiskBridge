#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run the macOS setup UI tests locally. No install or device access."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from direct import BUILD, VERSION
from macos import ROOT, WORK, make_icon, need

MAC = ROOT / "macos"
DIRECT = MAC / "Direct"
LAB = ROOT / "lab/ntfs_local"


def run(*args):
    subprocess.run(args, check=True, cwd=ROOT, timeout=120)


def main():
    need(sys.platform == "darwin" and os.getuid() != 0, "Requires a macOS user session")
    run(sys.executable, "-B", ROOT / "tools/direct_name_test.py")
    WORK.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="setup-tests-", dir=WORK) as location:
        temp = Path(location)
        icon = temp / "DiskBridge.icns"
        make_icon(temp, icon)
        common = ["xcrun", "swiftc", "-swift-version", "6", "-warnings-as-errors",
                  "-parse-as-library", "-D", "DISKBRIDGE_DIRECT", "-D", "DISKBRIDGE_SETUP_TESTS"]
        sources = [MAC / "Common/Access.swift", MAC / "HostShared/Selection.swift",
                   MAC / "HostShared/EventsNotice.swift", MAC / "Menu/Inventory.swift",
                   MAC / "Menu/MenuModel.swift", MAC / "Menu/StatusIcon.swift",
                   DIRECT / "Connection.swift", DIRECT / "QuickState.swift", DIRECT / "QuickPanel.swift"]
        setup = DIRECT / "AccessSetup.swift"
        startup = DIRECT / "Startup.swift"
        presence = DIRECT / "MenuPresence.swift"
        settings = DIRECT / "SettingsPanel.swift"
        for test, files, args in (
            ("login_entry", [startup], []),
            ("presence", [presence], []),
            ("settings", [startup, settings], [icon, temp, f"{VERSION} ({BUILD})"]),
            ("tray", [*sources, setup, DIRECT / "AccessPanel.swift", startup, presence, settings,
                      DIRECT / "Tray.swift"], []),
            ("setup", [setup], []),
            ("access_panel", [setup, DIRECT / "AccessPanel.swift"], [icon, temp]),
            ("connection", sources, []),
            ("panel", sources, []),
            ("render", sources, [icon, temp, f"{VERSION} ({BUILD})"]),
        ):
            exe = temp / test
            run(*common, *files, DIRECT / f"tests/{test}_case.swift", "-o", exe)
            run(exe, *args)
            if test == "tray":
                run(exe, "--pending-setup")
                # The isolated second run uses this same test binary as the
                # synthetic volume process. It cannot claim or open a device.
                helper = temp / "Contents/Helpers/DiskBridgeVolume"
                helper.parent.mkdir(parents=True)
                os.link(exe, helper)
                run(exe, temp)
        objc = ["xcrun", "clang++", "-std=c++20", "-fblocks", "-fobjc-arc",
                "-Wall", "-Wextra", "-Werror"]
        run(*objc, "-fsyntax-only", LAB / "Acceptance.mm")
        check = temp / "check-events"
        run(*objc, "-framework", "AppKit", LAB / "client_event_case.mm", "-o", check)
        run(check, temp)


if __name__ == "__main__":
    main()
