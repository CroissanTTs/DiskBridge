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
VOLUME = "Disk Bridge Setup"
PRIVACY = "Privacy & Security"
PRIVACY_URL = "x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension"
PRIVACY_DATA = plistlib.dumps({"URL": PRIVACY_URL})
# Finder's window bounds include the title, tab, path and status bars. Budget
# up to 124 pt of chrome even when Finder overrides the hidden-bar settings.
WINDOW = "{{110, 165}, {912, 488}}"
# Finder uses one square icon size for every item in this view.
ICON_SIZE = 128
POSITIONS = {NAME: (126, 135), "Applications": (340, 135), PRIVACY: (679, 80)}


def require_layout_tools():
    try:
        import ds_store
        import mac_alias
    except ImportError as error:
        raise RuntimeError("Install the build-only packages in tools/requirements-dmg.txt") from error


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write_plan(dest, parts, files, previous, old, previous_seal=None):
    import drag_service
    need(set(parts) == ({"install", "remove", "clean", "update"} if previous else {"install", "remove", "clean"}),
         "Unexpected installer operations")
    def dictionary(items):
        entries = (f'{json.dumps(str(path))}: "{value}"' for path, value in sorted(items.items()))
        return "[" + ", ".join(entries) + "]" if items else "[:]"
    hashes = ", ".join(f'.{op}: "{digest(package)}"' for op, package in sorted(parts.items()))
    orphans = ", ".join(dictionary(item) for item in drag_service.known_orphans())
    release = direct.VERSION + "." + str(direct.BUILD)
    dest.write_text(f"""// Generated from the verified payload. No source paths or user information.
let releasePlan = InstallPlan(version: "{release}", files: {dictionary(files)},
                              previous: {json.dumps(previous) if previous else "nil"},
                              previousSeal: {json.dumps(previous_seal) if previous_seal else "nil"}, old: {dictionary(old)},
                              packages: [{hashes}], orphans: [{orphans}])
""")


def configure(stage, app, parts, files, previous, old, previous_seal=None):
    """Compile service digests and first-run UI into the actual menu executable."""
    plan = stage / "Release.swift"
    write_plan(plan, parts, files, previous, old, previous_seal)
    for op, path in parts.items():
        shutil.copyfile(path, app / "Contents/Resources" / (op.capitalize() + ".pkg"))
    return ["-D", "DISKBRIDGE_DRAG", plan,
            *(SOURCE / (name + ".swift") for name in ("InstallPlan", "Installer", "Uninstall", "Copy", "Window", "Main"))]


def layout(mount, background):
    from ds_store import DSStore
    from mac_alias import Alias
    folder = mount / ".background"
    folder.mkdir()
    target = folder / "layout.tiff"
    shutil.copyfile(background, target)
    os.symlink("/Applications", mount / "Applications")
    # Keep the clickable surface on the actual Finder item. A fixed local
    # URL opens the settings page without granting access or running our app.
    link = mount / PRIVACY
    with link.open("xb") as stream:
        stream.write(PRIVACY_DATA)
    run("xcrun", "swift", SOURCE / "LinkIcon.swift", link)
    alias = Alias.for_file(str(target))
    # Do not embed the builder's temporary mount path in Finder metadata.
    alias.volume.posix_path = ("/Volumes/" + VOLUME).encode()
    raw = alias.to_bytes()
    need(str(ROOT).encode() not in raw and b"/Users/" not in raw, "Private path in image layout")
    with DSStore.open(str(mount / ".DS_Store"), "w+") as table:
        table["."]["vSrn"] = ("long", 1)
        table["."]["vstl"] = ("type", b"icnv")
        table["."]["bwsp"] = {
            "WindowBounds": WINDOW, "ShowToolbar": False, "ShowSidebar": False,
            "ShowStatusBar": False, "ShowPathbar": False, "ShowTabView": False, "ContainerShowSidebar": False,
            "SidebarWidth": 0,
        }
        table["."]["icvp"] = {
            "viewOptionsVersion": 1, "backgroundType": 2, "backgroundImageAlias": raw,
            # Without complete numeric view defaults Finder can silently fall
            # back to a blank background and 48 pt icons on macOS 26.
            "backgroundColorRed": 1., "backgroundColorGreen": 1., "backgroundColorBlue": 1.,
            "showIconPreview": True, "showItemInfo": False, "arrangeBy": "none",
            "gridOffsetX": 0., "gridOffsetY": 0., "gridSpacing": 100., "iconSize": float(ICON_SIZE),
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


def verify_single_window(image):
    run("/usr/bin/hdiutil", "verify", "-quiet", image)
    info = plistlib.loads(run("/usr/bin/hdiutil", "imageinfo", "-plist", image, capture=True))
    need(info["Properties"].get("Software License Agreement") is False,
         "Unexpected pre-mount dialog in the drag-and-drop image")


def verify_volume(mount, app, parts, *, variant="link"):
    from ds_store import DSStore
    from mac_alias import Alias
    need(variant in ("legacy", "visual", "quick", "two", "compact", "classic", "inline", "link"), "Unknown Finder layout")
    legacy = variant == "legacy"
    positions = POSITIONS
    expected_size = WINDOW if variant == "link" else "{{110, 165}, {912, 436}}"
    if legacy:
        positions = {NAME: (167, 189), "Applications": (473, 189)}
        expected_size = "{{180, 160}, {640, 458}}"
    elif variant == "visual":
        positions = {NAME: (202, 380), "Applications": (542, 380)}
        expected_size = "{{150, 65}, {744, 632}}"
    elif variant == "quick":
        positions = {NAME: (248, 380), "Applications": (640, 380), "隐私与安全性": (402, 164)}
        expected_size = "{{110, 65}, {888, 632}}"
    elif variant == "compact":
        positions = {NAME: (138, 139), "Applications": (328, 139), PRIVACY: (679, 101)}
    need({p.name for p in mount.iterdir() if not p.name.startswith(".")} == set(positions),
         "Unexpected files in installer window")
    need(os.readlink(mount / "Applications") == "/Applications", "Invalid Applications shortcut")
    if variant in ("quick", "two", "compact", "classic", "inline", "link"):
        link = mount / ("隐私与安全性" if variant == "quick" else PRIVACY)
        if variant == "quick":
            need(link.is_symlink() and os.readlink(link) == "/System/Library/PreferencePanes/Security.prefPane",
                 "Invalid preference pane shortcut")
        else:
            need(not link.is_symlink() and link.is_file() and not link.stat().st_mode & 0o111
                 and link.stat().st_size == len(PRIVACY_DATA) and link.read_bytes() == PRIVACY_DATA,
                 "Invalid Privacy & Security shortcut")
    with DSStore.open(str(mount / ".DS_Store"), "r") as layout_store:
        window = layout_store["."]["bwsp"]
        view = layout_store["."]["icvp"]
        need(window["WindowBounds"] == expected_size, "Unexpected Finder window size")
        if not legacy:
            need(all(type(view[k]) is float for k in ("backgroundColorRed", "backgroundColorGreen",
                     "backgroundColorBlue", "gridOffsetX", "gridOffsetY")), "Incomplete icon view defaults")
            need(not any(window[key] for key in ("ShowSidebar", "ShowToolbar", "ShowStatusBar", "ShowPathbar"))
                 and layout_store["."]["vstl"] == (b"type", b"icnv") and view["arrangeBy"] == "none"
                 and view["iconSize"] == {"link": ICON_SIZE, "inline": 128, "classic": 128, "compact": 88, "two": 128}.get(variant, 108)
                 and view["textSize"] == 13 and view["labelOnBottom"]
                 and view["backgroundType"] == 2
                 and view["scrollPositionX"] == view["scrollPositionY"] == 0, "Unexpected Finder view settings")
        for item, xy in positions.items():
            need(layout_store[item]["Iloc"] == xy, "Installer layout lost an icon")
        alias = Alias.from_bytes(view["backgroundImageAlias"])
        need(alias.target.filename == "layout.tiff" and alias.target.folder_name == ".background",
             "Installer layout lost its background")
        if not legacy:
            expected_volume = {"visual": "Disk Bridge Setup", "quick": "Disk Bridge Install"}.get(variant, VOLUME)
            need(alias.volume.name == expected_volume, "Background linked to a different volume")
            run("xcrun", "swift", SOURCE / "tests/layout.swift", mount / ".background/layout.tiff",
                mount / PRIVACY, variant)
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
    direct.account(app / direct.WORKER.relative_to(direct.MENU), direct.WORKER_ID)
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
    verify_single_window(image)
    with mounted(image, stage / "inspect", False) as mount:
        verify_volume(mount, app, parts)
        need(digest(mount / ".background/layout.tiff") == digest(background), "Finder guide not preserved")
    return image
