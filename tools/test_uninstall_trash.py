#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the macOS Trash API inside an isolated, newly created APFS image."""
import os
from pathlib import Path
import tempfile

import direct
import drag
from macos import need, run


def test():
    need(os.getuid() != 0, "Run without administrator privileges")
    base = Path(tempfile.mkdtemp(dir="/private/tmp", prefix="db-trash-"))
    image = base / "scratch.sparseimage"
    mount = base / "fixture"
    try:
        run("/usr/bin/hdiutil", "create", "-quiet", "-type", "SPARSE", "-size", "256m",
            "-fs", "APFS", "-volname", "DiskBridgeTrashFixture", image)
        with drag.mounted(image, mount, True):
            need(mount.stat().st_dev != base.stat().st_dev, "Need an isolated volume")
            app = mount / direct.MENU
            binary = mount / direct.MENU_BINARY
            binary.parent.mkdir(parents=True)
            run("xcrun", "swiftc", "-swift-version", "6", "-parse-as-library", "-warnings-as-errors",
                *(drag.SOURCE / (name + ".swift") for name in ("InstallPlan", "Installer", "Uninstall")),
                drag.SOURCE / "tests/trash_case.swift", "-o", binary)
            identifier = "test.diskbridge.synthetic-removal"
            direct.metadata(app / "Contents/Info.plist", {"CFBundleIdentifier": identifier,
                            "CFBundlePackageType": "APPL", "CFBundleVersion": "1", "CFBundleExecutable": binary.name})
            direct.sign(app, identifier)
            run(binary)
            need(not app.exists(), "The original application is still present")
    finally:
        # Never walk a volume after an unsuccessful detach.
        if not mount.is_mount():
            if mount.exists():
                mount.rmdir()
            if image.is_file():
                image.unlink()
            base.rmdir()


if __name__ == "__main__":
    test()
