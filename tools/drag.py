# SPDX-License-Identifier: MIT
"""Build a self-contained, ad hoc menu app and Finder disk image."""
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import time

from macos import ROOT, need, run
import direct

SOURCE = ROOT / "macos/Setup"
NAME = direct.MENU.name
IDENTIFIER = direct.BUNDLE
VOLUME = "Disk Bridge"
POSITIONS = {NAME: (167, 189), "Applications": (473, 189)}


def require_layout_tools():
    try:
        import ds_store
        import mac_alias
    except ImportError as error:
        raise RuntimeError("Install the build-only packages in tools/requirements-dmg.txt") from error


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write_plan(dest, parts, files, previous, old, previous_seal=None):
    need(set(parts) == ({"install", "remove", "update"} if previous else {"install", "remove"}),
         "Unexpected installer operations")
    def dictionary(items):
        entries = (f'{json.dumps(str(path))}: "{value}"' for path, value in sorted(items.items()))
        return "[" + ", ".join(entries) + "]" if items else "[:]"
    hashes = ", ".join(f'.{op}: "{digest(package)}"' for op, package in sorted(parts.items()))
    release = direct.VERSION + "." + str(direct.BUILD)
    dest.write_text(f"""// Generated from the verified payload. No source paths or user information.
let releasePlan = InstallPlan(version: "{release}", files: {dictionary(files)},
                              previous: {json.dumps(previous) if previous else "nil"},
                              previousSeal: {json.dumps(previous_seal) if previous_seal else "nil"}, old: {dictionary(old)},
                              packages: [{hashes}])
""")


def configure(stage, app, parts, files, previous, old, previous_seal=None):
    """Compile service digests and first-run UI into the actual menu executable."""
    plan = stage / "Release.swift"
    write_plan(plan, parts, files, previous, old, previous_seal)
    for op, path in parts.items():
        shutil.copyfile(path, app / "Contents/Resources" / (op.capitalize() + ".pkg"))
    return ["-D", "DISKBRIDGE_DRAG", plan,
            *(SOURCE / (name + ".swift") for name in ("InstallPlan", "Installer", "Copy", "Window", "Main"))]


def layout(mount, background):
    from ds_store import DSStore
    from mac_alias import Alias
    folder = mount / ".background"
    folder.mkdir()
    target = folder / "layout.tiff"
    shutil.copyfile(background, target)
    os.symlink("/Applications", mount / "Applications")
    alias = Alias.for_file(str(target))
    # Do not embed the builder's temporary mount path in Finder metadata.
    alias.volume.posix_path = ("/Volumes/" + VOLUME).encode()
    raw = alias.to_bytes()
    need(str(ROOT).encode() not in raw and b"/Users/" not in raw, "Private path in image layout")
    with DSStore.open(str(mount / ".DS_Store"), "w+") as table:
        table["."]["vSrn"] = ("long", 1)
        table["."]["vstl"] = ("type", b"icnv")
        table["."]["bwsp"] = {
            "WindowBounds": "{{180, 160}, {640, 458}}", "ShowToolbar": False, "ShowSidebar": False,
            "ShowStatusBar": False, "ShowPathbar": False, "ShowTabView": False, "ContainerShowSidebar": False,
            "SidebarWidth": 0,
        }
        table["."]["icvp"] = {
            "viewOptionsVersion": 1, "backgroundType": 2, "backgroundImageAlias": raw,
            "showIconPreview": True, "showItemInfo": False, "arrangeBy": "none",
            "gridOffsetX": 0, "gridOffsetY": 0, "gridSpacing": 100., "iconSize": 108.,
            "textSize": 13., "labelOnBottom": True, "scrollPositionX": 0., "scrollPositionY": 0.,
        }
        for item, point in POSITIONS.items():
            table[item]["Iloc"] = point


@contextmanager
def mounted(image, destination, writable):
    destination.mkdir()
    args = ["/usr/bin/hdiutil", "attach", image, "-plist", "-nobrowse", "-noautoopen",
            "-mountpoint", destination]
    if not writable:
        args.append("-readonly")
    response = plistlib.loads(run(*args, capture=True))
    try:
        need(any(Path(e.get("mount-point", "/")).resolve() == destination.resolve()
                 for e in response["system-entities"]) and os.path.ismount(destination),
             "Unexpected disk image mount point")
        yield destination
    finally:
        # Never force detach or target a volume by a reused name.
        for attempt in range(4):
            if not os.path.ismount(destination):
                break
            status = subprocess.run(["/usr/bin/hdiutil", "detach", destination, "-quiet"])
            if not status.returncode:
                break
            if attempt < 3:
                time.sleep(0.7)
        need(not os.path.ismount(destination), f"Close the test image at {destination} and detach it")


def verify_volume(mount, app, parts):
    from ds_store import DSStore
    from mac_alias import Alias
    need({p.name for p in mount.iterdir() if not p.name.startswith(".")} == set(POSITIONS),
         "Unexpected files in installer window")
    need(os.readlink(mount / "Applications") == "/Applications", "Invalid Applications shortcut")
    with DSStore.open(str(mount / ".DS_Store"), "r") as layout_store:
        for item, xy in POSITIONS.items():
            need(layout_store[item]["Iloc"] == xy, "Installer layout lost an icon")
        alias = Alias.from_bytes(layout_store["."]["icvp"]["backgroundImageAlias"])
        need(alias.target.filename == "layout.tiff" and alias.target.folder_name == ".background",
             "Installer layout lost its background")
    actual = mount / NAME
    direct.account(actual, IDENTIFIER)
    def inventory(bundle):
        return {str(p.relative_to(bundle)): digest(p) for p in bundle.rglob("*") if p.is_file()}
    need(inventory(actual) == inventory(app), "Disk image differs from the sealed menu app")
    for op, file in parts.items():
        embedded = actual / "Contents/Resources" / (op.capitalize() + ".pkg")
        need(digest(embedded) == digest(file), "Package changed in disk image")
    need(not any(p.is_symlink() for p in actual.rglob("*")), "Unexpected bundle symlink")


def build_image(stage, app, name, parts):
    direct.account(app, IDENTIFIER)
    info = plistlib.loads((app / "Contents/Info.plist").read_bytes())
    need(info["CFBundleExecutable"] == "Disk Bridge" and info["LSUIElement"] and
         info["CFBundleVersion"] == str(direct.BUILD) and info["DiskBridgePrivateTrial"] is False,
         "Finder must copy the production menu app")
    exe = (app / "Contents/MacOS/Disk Bridge").read_bytes()
    need(all(digest(path).encode() in exe for path in parts.values()) and
         b"app.diskbridge.setup" not in exe and b"DiskBridgeSetup" not in exe,
         "Service identity not bound to the menu")
    need(not any(p.is_symlink() or p.suffix in (".app", ".appex", ".p12", ".provisionprofile")
                 for p in app.rglob("*")), "Unexpected nested code or links")
    background = stage / "layout.tiff"
    run("xcrun", "swift", SOURCE / "Backdrop.swift", background, direct.VERSION, str(direct.BUILD))
    writable = stage / "editor.dmg"
    image = stage / (name + ".dmg")
    run("/usr/bin/hdiutil", "create", "-size", "48m", "-volname", VOLUME, "-fs", "HFS+", writable)
    with mounted(writable, stage / "author", True) as mount:
        run("/usr/bin/ditto", app, mount / NAME)
        layout(mount, background)
    run("/usr/bin/hdiutil", "convert", writable, "-format", "UDZO", "-imagekey", "zlib-level=9",
        "-o", image, "-quiet")
    run("/usr/bin/hdiutil", "verify", "-quiet", image)
    with mounted(image, stage / "inspect", False) as mount:
        verify_volume(mount, app, parts)
    return image
