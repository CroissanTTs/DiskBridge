#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run the macOS setup UI tests locally. No install or device access."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from direct import ARCH, BUILD, LANGUAGES, MIN_OS, VERSION, privacy_text, sidebar_sources, write_localized_info
from macos import ROOT, WORK, make_icon, need

MAC = ROOT / "macos"
DIRECT = MAC / "Direct"
LAB = ROOT / "lab/ntfs_local"


def run(*args):
    subprocess.run(args, check=True, cwd=ROOT, timeout=120)


def test_bundle(temp, compiler):
    # Only the test process receives these arguments. User preferences and
    # the real login item are untouched.
    contents = temp / "LanguageTest.app/Contents"
    executable = contents / "MacOS/LanguageTest"
    executable.parent.mkdir(parents=True)
    write_localized_info(contents, {
        "CFBundleIdentifier": "test.diskbridge.language",
        "CFBundleExecutable": executable.name,
        "CFBundlePackageType": "APPL",
        "LSBackgroundOnly": True,
    }, {lang: privacy_text(lang) for lang in LANGUAGES})
    run(*compiler, MAC / "Menu/Language.swift", DIRECT / "tests/bundle_case.swift", "-o", executable)
    for tag, language in [
        ("en-GB", "en"), ("zh-CN", "zh-Hans"), ("zh-SG", "zh-Hans"),
        ("zh-TW", "zh-Hant"), ("zh-HK", "zh-Hant"), ("zh-MO", "zh-Hant"),
        ("ja-JP,zh-TW", "zh-Hant"), ("ja-JP", "en"),
    ]:
        run(executable, language, "-AppleLanguages", f"({tag})")
    print("PASS unique bundle languages and macOS privacy text for eight preference lists", flush=True)


def main():
    need(sys.platform == "darwin" and os.getuid() != 0, "Requires a macOS user session")
    run(sys.executable, "-B", ROOT / "tools/direct_name_test.py")
    WORK.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="setup-tests-", dir=WORK) as location:
        temp = Path(location)
        icon = temp / "DiskBridge.icns"
        make_icon(temp, icon)
        common = ["xcrun", "swiftc", "-swift-version", "6", "-warnings-as-errors",
                  "-target", ARCH + "-apple-macosx" + MIN_OS,
                  "-parse-as-library", "-D", "DISKBRIDGE_DIRECT", "-D", "DISKBRIDGE_SETUP_TESTS"]
        test_bundle(temp, common)
        strings = [MAC / "Menu/Language.swift", DIRECT / "Strings.swift"]
        picker = DIRECT / "LanguagePicker.swift"
        sources = [*strings, MAC / "Common/Access.swift", MAC / "HostShared/Selection.swift",
                   MAC / "HostShared/EventsNotice.swift", MAC / "Menu/Inventory.swift",
                   MAC / "Menu/MenuModel.swift", MAC / "Menu/StatusIcon.swift",
                   DIRECT / "Connection.swift", DIRECT / "QuickState.swift", DIRECT / "QuickPanel.swift",
                   DIRECT / "EjectReport.swift", DIRECT / "OpenApplications.swift",
                   DIRECT / "EjectNotifications.swift", DIRECT / "EjectDiagnostics.swift"]
        setup = DIRECT / "AccessSetup.swift"
        startup = DIRECT / "Startup.swift"
        presence = DIRECT / "MenuPresence.swift"
        settings = DIRECT / "SettingsPanel.swift"
        for test, files, args in (
            ("language", strings, []),
            ("translation", sources, []),
            ("login_entry", [startup], []),
            ("presence", [presence], []),
            ("settings", [*strings, picker, startup, settings], [f"{VERSION} ({BUILD})"]),
            ("tray", [*sources, picker, setup, DIRECT / "AccessPanel.swift", startup, presence, settings,
                      *sidebar_sources(temp), DIRECT / "RenamePanel.swift", DIRECT / "Tray.swift"], []),
            ("sidebar", [DIRECT / "VolumeSidebar.swift"], []),
            ("setup", [*strings, setup], []),
            ("access_panel", [*strings, picker, setup, DIRECT / "AccessPanel.swift"], []),
            ("connection", sources, []),
            ("rename", [*sources, DIRECT / "RenamePanel.swift"], []),
            ("eject", sources, []),
            ("panel", sources, []),
            ("render", sources, [f"{VERSION} ({BUILD})"]),
        ):
            exe = temp / test
            run(*common, *files, DIRECT / f"tests/{test}_case.swift", "-o", exe)
            if test == "settings":
                dmg = temp / "dmg-settings"
                run(*common, "-D", "DISKBRIDGE_DRAG", *files, DIRECT / "tests/settings_case.swift", "-o", dmg)
                for language in LANGUAGES:
                    preview = temp / language / "dmg-settings"
                    preview.mkdir(parents=True)
                    run(dmg, icon, preview, *args, language)
                    need(len(list(preview.glob("*.png"))) == 18, "Missing localized DMG settings")
            if test in ("settings", "access_panel", "render", "rename"):
                for language in LANGUAGES:
                    output = temp / language / test
                    output.mkdir(parents=True)
                    run(exe, icon, output, *args, language)
                    count = {"access_panel": 18, "settings": 18, "render": 24, "rename": 12}[test]
                    need(len(list(output.glob("*.png"))) == count, "Missing or duplicate localized render")
            else:
                run(exe, *args)
            if test == "tray":
                # The isolated worker run uses this same test binary as the
                # synthetic volume process. It cannot claim or open a device.
                helper = temp / "Contents/Helpers/DiskBridgeVolume"
                helper.parent.mkdir(parents=True)
                os.link(exe, helper)
                # A stopped AppKit run loop can end an async test with status
                # zero before the final assertion. Require the success marker.
                pending = subprocess.run([exe, temp, "--pending-setup"], cwd=ROOT,
                                         stdout=subprocess.PIPE, text=True, timeout=45)
                print(pending.stdout, end="", flush=True)
                pending.check_returncode()
                need("PASS empty inventory" in pending.stdout, "First-run test exited early")
                run(exe, temp, "--eject")
                run(exe, temp, "--mixed-eject")
                run(exe, temp, "--failed-eject")
                for flag in ("--rename", "--rename-offline", "--rename-stale", "--rename-failed"):
                    rename = subprocess.run([exe, temp, flag], stdout=subprocess.PIPE, text=True, timeout=35)
                    print(rename.stdout, end="", flush=True)
                    rename.check_returncode()
                    need("PASS rename menu" in rename.stdout, "Rename test exited early")
                run(exe, "--native-eject")
                run(exe, temp)
        objc = ["xcrun", "clang++", "-std=c++20", "-fblocks", "-fobjc-arc",
                "-Wall", "-Wextra", "-Werror"]
        run(*objc, "-fsyntax-only", LAB / "Acceptance.mm")
        check = temp / "check-events"
        run(*objc, "-framework", "AppKit", LAB / "client_event_case.mm", "-o", check)
        run(check, temp)


if __name__ == "__main__":
    main()
