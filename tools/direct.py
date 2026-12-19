#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build and inspect the ad hoc macOS menu and its on-demand access broker.

Only the staging area is changed. No installer, launchctl, device, signing
identity, login setting or Apple account is used by this command.
"""
import argparse
import hashlib
import os
from pathlib import Path
import platform
import plistlib
import re
import shlex
import shutil
import subprocess
import tempfile
import xml.etree.ElementTree as ET

from macos import ROOT, make_icon, need, run

HERE = ROOT / "macos/Direct"
MENU = Path("Applications/Disk Bridge.app")
LEGACY_MENU = Path("Applications/DiskBridge Direct.app")
ACCESS = Path("Library/PrivilegedHelperTools/DiskBridge Access.app")
AGENT = Path("Library/LaunchAgents/app.diskbridge.direct.menu.plist")
DAEMON = Path("Library/LaunchDaemons/app.diskbridge.direct.access.plist")
MENU_BINARY = MENU / "Contents/MacOS/Disk Bridge"
WORKER = MENU / "Contents/Helpers/DiskBridgeVolume"
SERVICE = "app.diskbridge.direct.access"
BUNDLE = "app.diskbridge.direct"
WORKER_ID = BUNDLE + ".volume"
PKG = BUNDLE + ".install"
VERSION = "0.4.0"
BUILD = 50
MIN_OS = "26.4"
ARCH = platform.machine()


def metadata(dest, data):
    dest.parent.mkdir(parents=True, exist_ok=True)
    dest.write_bytes(plistlib.dumps(data))


def account(path, target):
    """Check the embedded seal after signing and again after package expansion."""
    run("/usr/bin/codesign", "--verify", "--deep", "--strict", path)
    result = subprocess.run(
        ["/usr/bin/codesign", "-dvvv", path], capture_output=True, check=True, text=True
    ).stderr
    pairs = dict(s.split("=", 1) for s in result.splitlines() if "=" in s)
    cdhash = pairs["CDHash"]
    need(pairs["Identifier"] == target and pairs["Signature"] == "adhoc", "Unexpected signature")
    need(pairs.get("TeamIdentifier") == "not set" and "adhoc,runtime" in result, "Invalid seal")
    need(re.fullmatch("[0-9a-f]{40}", cdhash), "No CDHash")
    return cdhash


def sign(path, target):
    run("/usr/bin/codesign", "--force", "-s", "-", "--timestamp=none", "--options", "runtime",
        "--identifier", target, path)
    return account(path, target)


def build(root, work, trial):
    for app, binary, identifier, title, kind in (
        (MENU, MENU_BINARY.name, BUNDLE, "Disk Bridge", "LSUIElement"),
        (ACCESS, "DiskBridgeAccess", SERVICE, "DiskBridge Access", "LSBackgroundOnly"),
    ):
        path = root / app / "Contents"
        for child in ("MacOS", "Resources"):
            (path / child).mkdir(parents=True)
        info = {
            "CFBundleIdentifier": identifier,
            "CFBundleDisplayName": title,
            "CFBundleName": title,
            "CFBundlePackageType": "APPL",
            "CFBundleShortVersionString": VERSION,
            "CFBundleVersion": str(BUILD),
            "CFBundleInfoDictionaryVersion": "6.0",
            "CFBundleExecutable": binary,
            "CFBundleIconFile": "DiskBridge.icns",
            "LSMinimumSystemVersion": MIN_OS,
            "NSHighResolutionCapable": True,
            "NSRemovableVolumesUsageDescription": "识别外接 NTFS 数据分区，并在检查通过后读写。",
            "NSNetworkVolumesUsageDescription": "核对本机的访达挂载入口并安全卸载。此入口使用本机通信，不连接远程服务器。",
            kind: True,
        }
        info["DiskBridgePrivateTrial"] = bool(trial)
        if app == MENU:
            info["LSMultipleInstancesProhibited"] = True
        metadata(path / "Info.plist", info)
        shutil.copyfile(ROOT / "LICENSE", path / "Resources/LICENSE.txt")
    icon = root / MENU / "Contents/Resources/DiskBridge.icns"
    make_icon(work, icon)
    shutil.copyfile(icon, root / ACCESS / "Contents/Resources/DiskBridge.icns")
    common = ["xcrun", "clang++", "-std=c++20", "-fblocks", "-O3",
              "-mmacosx-version-min=" + MIN_OS, "-Wall", "-Wextra", "-Werror", "-Wpedantic",
              "-Wno-unused-function", "-Wl,-dead_strip", "-I", ROOT / "native/public"]
    libs = ["-framework", "DiskArbitration", "-framework", "CoreFoundation",
            "-framework", "IOKit", "-framework", "SystemConfiguration"]
    # Keep restricted experiments in a separate build tree. Explicitly
    # disable them even when reusing a previous general CMake cache.
    output = ROOT / (".work/direct-queue-trial" if trial else ".work/direct-native")
    run("cmake", "-S", ROOT, "-B", output, "-DBUILD_TESTING=OFF", "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_OSX_DEPLOYMENT_TARGET=" + MIN_OS, "-DCMAKE_OSX_ARCHITECTURES=" + ARCH,
        "-DDISKBRIDGE_NTFS_LOCAL_LAB=OFF", "-DDISKBRIDGE_DIRECT_IO=ON",
        "-DDISKBRIDGE_QUEUE_TRIAL=" + ("ON" if trial else "OFF"))
    run("cmake", "--build", output, "--parallel", "4", "--target", "bridgefs")
    worker = root / WORKER
    worker.parent.mkdir()
    flags = ["-DDISKBRIDGE_DIRECT_TRIAL", "-DDISKBRIDGE_QUEUE_TRIAL", "-I", trial] if trial else []
    run(*common, *flags, HERE / "Volume.cpp", output / "native/libbridgefs.a", *libs, "-o", worker)
    seal = sign(worker, WORKER_ID)
    run(*common, '-DDB_WORKER_HASH="' + seal + '"', HERE / "Access.cpp", *libs,
        "-o", root / ACCESS / "Contents/MacOS/DiskBridgeAccess")
    sign(root / ACCESS, SERVICE)
    swift = ["-D", "DISKBRIDGE_DIRECT_TRIAL"] if trial else []
    run("xcrun", "swiftc", "-swift-version", "6", "-parse-as-library", "-O", "-warnings-as-errors",
        "-module-name", "DiskBridgeMenu", "-target", ARCH + "-apple-macosx" + MIN_OS, "-D", "DISKBRIDGE_DIRECT", *swift,
        ROOT / "macos/Common/Access.swift", ROOT / "macos/HostShared/Selection.swift",
        ROOT / "macos/HostShared/EventsNotice.swift",
        *(ROOT / "macos/Menu" / (n + ".swift") for n in ("Inventory", "MenuModel", "StatusIcon", "Application")),
        HERE / "Connection.swift", HERE / "QuickState.swift", HERE / "QuickPanel.swift",
        HERE / "AccessSetup.swift", HERE / "AccessPanel.swift",
        HERE / "Startup.swift", HERE / "MenuPresence.swift", HERE / "SettingsPanel.swift",
        HERE / "Tray.swift", "-o", root / MENU_BINARY)
    sign(root / MENU, BUNDLE)
    metadata(root / DAEMON, {
        "Label": SERVICE,
        "ProgramArguments": [str(Path("/") / ACCESS / "Contents/MacOS/DiskBridgeAccess")],
        "AssociatedBundleIdentifiers": [BUNDLE],
        "MachServices": {SERVICE: True}, "UserName": "root", "ProcessType": "Interactive",
    })
    for entry in root.rglob("*"):
        need(not entry.is_symlink(), "Unexpected symlink")
        entry.chmod(0o755 if entry.is_dir() or entry.parent.name in ("MacOS", "Helpers") else 0o644)
    return seal


def manifest(root, menu=MENU, *, predecessor=False):
    result = {}
    for p in root.rglob("*"):
        rel = p.relative_to(root)
        need(not p.is_symlink(), "Link in package")
        if p.is_dir():
            continue
        need(rel in (DAEMON, AGENT) or menu in rel.parents or ACCESS in rel.parents, "Unexpected payload")
        need(p.suffix not in (".provisionprofile", ".mobileprovision", ".pem", ".p12", ".appex"), "Private file")
        need(not p.stat().st_mode & 0o6022, "Untrusted permissions")
        result[rel] = hashlib.sha256(p.read_bytes()).hexdigest()
    need(DAEMON in result and (predecessor or AGENT not in result), "Wrong service layout")
    need(len(result) == 12 + int(AGENT in result), f"Unexpected file count {len(result)}")
    return result


def owned_files(files, menu=MENU):
    checks, deletes = [], []
    owned_dirs = set()
    for path in files:
        for parent in path.parents:
            if parent in (menu, ACCESS) or menu in parent.parents or ACCESS in parent.parents:
                owned_dirs.add(parent)
    for parent in sorted(owned_dirs):
        checks.append("[ ! -L " + shlex.quote("/" + str(parent)) + " ] || exit 1")
    for path, digest in sorted(files.items()):
        target = shlex.quote("/" + str(path))
        checks += [f"p={target}", '[ ! -L "$p" ] && [ -f "$p" ] || exit 1',
                   '[ "$(/usr/bin/shasum -a 256 "$p" | /usr/bin/cut -d " " -f 1)" = "' + digest + '" ] || exit 1']
        deletes.append("/bin/rm -f " + target)
    for directory in sorted(owned_dirs, key=lambda p: (-len(p.parts), str(p))):
        deletes.append("/bin/rmdir " + shlex.quote("/" + str(directory)) + " 2>/dev/null || true")
    return checks, deletes, owned_dirs


def allowed_update(previous_trial, trial, number, migrate):
    # Only a deliberately requested, private build can replace the last
    # restricted trial. The menu uses a separate opt-in for whole volumes.
    if migrate:
        return previous_trial is True and trial is False and number == "48"
    return previous_trial is trial


def artifact_name(trial, update, migrate):
    name = (f"Disk Bridge-{VERSION}-{BUILD}-{ARCH}-PRIVATE-TRIAL" if trial
            else f"DiskBridge-{VERSION}-{BUILD}-mac-{ARCH}")
    if migrate:
        name += "-PRIVATE-MIGRATION"
    if update:
        name += "-UPDATE"
    return name


def previous(stage, source, trial, migrate=False):
    """Inspect a specific earlier build without running its installer scripts."""
    need(source.is_file() and source.suffix == ".pkg" and not source.is_symlink(), "Missing prior installer")
    extracted = stage / "prior"
    run("/usr/sbin/pkgutil", "--expand-full", source, extracted)
    root = extracted / (PKG + ".pkg") / "Payload"
    need(root.is_dir() and root.resolve() == root, "Unknown package structure")
    menu = LEGACY_MENU if (root / LEGACY_MENU).is_dir() else MENU
    worker = menu / WORKER.relative_to(MENU)
    files = manifest(root, menu, predecessor=True)
    account(root / menu, BUNDLE)
    account(root / ACCESS, SERVICE)
    seal = account(root / worker, WORKER_ID)
    need(seal.encode() in (root / ACCESS / "Contents/MacOS/DiskBridgeAccess").read_bytes(), "Invalid sealing")
    info = plistlib.loads((root / menu / "Contents/Info.plist").read_bytes())
    tag = info.get("DiskBridgePrivateTrial")
    number = info["CFBundleVersion"]
    need(info["CFBundleShortVersionString"] == VERSION and re.fullmatch("[1-9][0-9]*", number)
         and int(number) < BUILD, "Only an earlier build of this version can be upgraded")
    need((AGENT in files) == (int(number) < 50), "Unexpected predecessor login mechanism")
    if tag is None and number == "41":
        tag = b"trial subtree changed" in (root / worker).read_bytes()
    helper = plistlib.loads((root / ACCESS / "Contents/Info.plist").read_bytes())
    need(helper.get("CFBundleVersion") == number and helper.get("CFBundleShortVersionString") == VERSION
         and (number == "41" or helper.get("DiskBridgePrivateTrial") is tag),
         "Predecessor menu and access service disagree")
    need(allowed_update(tag, trial, number, migrate),
         "Do not switch between private and general access during an ordinary update")
    if migrate:
        need(menu == MENU and b"trial subtree changed" in (root / worker).read_bytes(),
             "Unknown private predecessor")
    return files, VERSION + "." + number


def current_path(path):
    if LEGACY_MENU in path.parents:
        path = MENU / path.relative_to(LEGACY_MENU)
    if path == MENU / "Contents/MacOS/DiskBridgeDirect":
        return MENU_BINARY
    return path


def upgrade(files, version):
    legacy = any(LEGACY_MENU in path.parents for path in files)
    checks, _, dirs = owned_files(files, LEGACY_MENU if legacy else MENU)
    # Reject extra content instead of implicitly removing it during a bundle upgrade.
    total = len(dirs) + len(files.keys() - {DAEMON, AGENT})
    checks.append(f'[ "$(/usr/bin/find "$menu" "$access" -print | /usr/bin/wc -l)" -eq {total} ] || exit 1')
    for path in sorted(dirs | files.keys()):
        p = shlex.quote("/" + str(path))
        checks.append(f'[ "$(/usr/bin/stat -f %u {p})" -eq 0 ] || exit 1')
    need(re.fullmatch(r"[0-9]+(?:\.[0-9]+){3}", version), "Invalid predecessor")
    template = (HERE / "install/upgrade").read_text()
    if AGENT not in files:
        checks.insert(0, f"[ ! -L '/{AGENT}' ] && [ ! -e '/{AGENT}' ] || exit 1")
        template = template.replace('"gui/$uid/app.diskbridge.direct.menu" ', '')
    if legacy:
        # Require the old sealed bundle and a vacant new location. The old
        # menu stays intact until the replacement has passed verification.
        template = template.replace(f"menu='/{MENU}'", f"menu='/{LEGACY_MENU}'")
        checks.insert(0, f"[ ! -L '/{MENU}' ] && [ ! -e '/{MENU}' ] || exit 1")
    return template.replace("# CHECK_CONTENTS", "\n".join(checks)).replace("PREVIOUS_VERSION", version)


def postinstall(files):
    template = (HERE / "install/postinstall").read_text()
    if AGENT in files:
        # The old, idle job was stopped during preinstall. PackageKit may
        # already have removed its plist. Never retire an unrecognized file.
        checks, deletes, _ = owned_files({AGENT: files[AGENT]})
        template = template.replace("# RETIRE_AGENT", "\n".join([
            f"agent=/{AGENT}",
            '[ ! -L /Library/LaunchAgents ] && [ ! -L "$agent" ] || exit 1',
            'if [ -e "$agent" ]; then',
            *checks,
            '[ "$(/usr/bin/stat -f %u "$agent")" -eq 0 ] || exit 1',
            *deletes,
            'fi',
        ]))
    old = {p: sha for p, sha in files.items() if LEGACY_MENU in p.parents}
    if not old:
        return template
    # Only a verified predecessor can reach this script. If PackageKit
    # retired it already there is nothing to do. The access service, launch
    # jobs, preferences and recovery directory never belong to this list.
    checks, deletes, dirs = owned_files(old, LEGACY_MENU)
    legacy = shlex.quote("/" + str(LEGACY_MENU))
    actions = [
        f"previous={legacy}",
        '[ ! -L "$previous" ] || exit 1',
        'if [ -e "$previous" ]; then',
        "! /usr/bin/pgrep -x '(Disk Bridge|DiskBridgeDirect)' >/dev/null || exit 1",
        '[ -d "$previous" ] && [ ! -L /Applications ] || exit 1',
        '/usr/bin/codesign --verify --strict --deep "$previous"',
        f'[ "$(/usr/bin/find "$previous" -print | /usr/bin/wc -l)" -eq {len(dirs)+len(old)} ] || exit 1',
        *checks,
        *[f'[ "$(/usr/bin/stat -f %u {shlex.quote("/"+str(p))})" -eq 0 ] || exit 1'
          for p in sorted(dirs | old.keys())],
        *deletes,
        '[ ! -e "$previous" ] || exit 1',
        'fi',
    ]
    return template.replace("# RETIRE_PREDECESSOR", "\n".join(actions))


def removal(root, files):
    checks, deletes, _ = owned_files(files)
    text = (HERE / "install/remove").read_text()
    text = text.replace("# CHECK_CONTENTS", "\n".join(checks)).replace("# REMOVE_CONTENTS", "\n".join(deletes))
    root.mkdir()
    script = root / "preinstall"
    script.write_text(text)
    script.chmod(0o755)
    run("/bin/sh", "-n", script)

def package(stage, scripts, output, identifier, root=None):
    receipt = stage / (identifier + ".pkg")
    if root:
        plist = stage / "components.plist"
        run("pkgbuild", "--analyze", "--root", root, plist)
        items = plistlib.loads(plist.read_bytes())
        need({v["RootRelativeBundlePath"] for v in items} == {str(MENU), str(ACCESS)}, "Unknown app paths")
        for item in items:
            item["BundleIsRelocatable"] = False
            item["BundleHasStrictIdentifier"] = True
            item["BundleOverwriteAction"] = "upgrade"
        metadata(plist, items)
        flags = ["--root", root, "--component-plist", plist, "--ownership", "recommended"]
    else:
        flags = ["--nopayload"]
    run("pkgbuild", *flags, "--scripts", scripts, "--identifier", identifier,
        "--version", VERSION + "." + str(BUILD), "--install-location", "/", receipt)
    spec = stage / (identifier + ".xml")
    run("productbuild", "--synthesize", "--package", receipt, spec)
    xml = ET.parse(spec)
    options = xml.find("options")
    options.set("hostArchitectures", ARCH)
    options.set("customize", "never")
    ET.SubElement(xml.getroot(), "domains", {"enable_anywhere": "false", "enable_currentUserHome": "false",
                                             "enable_localSystem": "true"})
    version = ET.SubElement(ET.SubElement(xml.getroot(), "volume-check"), "allowed-os-versions")
    ET.SubElement(version, "os-version", {"min": MIN_OS})
    ET.SubElement(xml.getroot(), "title").text = "Disk Bridge" if root else "移除 Disk Bridge"
    pages = ("welcome", "conclusion") if root else ()
    resources = HERE / "installer"
    for page in pages:
        ET.SubElement(xml.getroot(), page, {"file": page + ".html", "mime-type": "text/html"})
    xml.write(spec, encoding="utf-8", xml_declaration=True)
    resource_flags = ["--resources", resources] if pages else []
    run("productbuild", "--distribution", spec, "--package-path", stage, *resource_flags, output)
    extract = stage / (identifier + ".expanded")
    run("/usr/sbin/pkgutil", "--expand-full", output, extract)
    for page in pages:
        name = page + ".html"
        need((extract / "Resources" / name).read_bytes() == (resources / name).read_bytes(),
             "Missing or modified permissions instructions")
    part = extract / receipt.name
    for script in scripts.iterdir():
        need((part / "Scripts" / script.name).read_bytes() == script.read_bytes(), "Script changed")
    return part / "Payload"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--verify-only", action="store_true",
                        help="Validate the full installer and uninstaller without saving any packages")
    parser.add_argument("--trial", type=Path, help="Local test policy directory, never distributed")
    parser.add_argument("--upgrade-from", type=Path, help="Produce an update for one exact, verified earlier package")
    parser.add_argument("--migrate-trial", action="store_true",
                        help="Local only. Update a pinned private build 48 and require new whole-volume consent")
    args = parser.parse_args()
    if args.migrate_trial:
        need(args.upgrade_from and not args.trial and
             ROOT / ".scratch" in args.upgrade_from.resolve(strict=True).parents,
             "A migration needs a private, local --upgrade-from installer")
    trial = args.trial.resolve(strict=True) if args.trial else None
    need(ARCH in ("arm64", "x86_64") and platform.system() == "Darwin" and os.getuid(), "Build on a Mac as user")
    if trial:
        need((trial / "TrialPolicy.hpp").is_file() and ROOT / ".scratch" in trial.parents,
             "Private builds require an explicit local restriction policy")
    location = trial if trial else ROOT / "dist"
    if args.migrate_trial:
        location = ROOT / ".scratch" / "direct-private-migration"
    if not args.verify_only:
        location.mkdir(parents=True, exist_ok=True)
    name = artifact_name(bool(trial), bool(args.upgrade_from), args.migrate_trial)
    (ROOT / ".work").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="direct-", dir=ROOT / ".work") as temp:
        stage = Path(temp)
        root = stage / "root"
        seal = build(root, stage, trial)
        files = manifest(root)
        update = None
        if args.upgrade_from:
            old, version = previous(stage, args.upgrade_from, trial is not None, args.migrate_trial)
            need({current_path(p) for p in old if p != AGENT} == files.keys(), "Unexpected predecessor paths")
            update = upgrade(old, version)
        installer, uninstaller = stage / (name + ".pkg"), stage / (name + "-Remove.pkg")
        scripts = stage / "install"
        scripts.mkdir()
        for script in ("preinstall", "postinstall"):
            dest = scripts / script
            if update and script == "preinstall":
                dest.write_text(update)
            elif update and script == "postinstall":
                dest.write_text(postinstall(old))
            else:
                shutil.copyfile(HERE / "install" / script, dest)
            dest.chmod(0o755)
            run("/bin/sh", "-n", dest)
        payload = package(stage, scripts, installer, PKG, root)
        need(manifest(payload) == files, "Installer differs from signed payload")
        menu_info = plistlib.loads((payload / MENU / "Contents/Info.plist").read_bytes())
        access_info = plistlib.loads((payload / ACCESS / "Contents/Info.plist").read_bytes())
        for info in (menu_info, access_info):
            need(info["DiskBridgePrivateTrial"] is bool(trial) and info["CFBundleVersion"] == str(BUILD)
                 and info["CFBundleShortVersionString"] == VERSION, "Incorrect build version or scope")
        need(menu_info["CFBundleDisplayName"] == menu_info["CFBundleName"] == MENU_BINARY.name
             and menu_info["CFBundleExecutable"] == MENU_BINARY.name
             and menu_info["LSUIElement"] is True and (payload / MENU_BINARY).is_file()
             and not (payload / AGENT).exists(),
             "Menu name or launch path mismatch")
        executables = {p for p in files if os.access(payload / p, os.X_OK)}
        need(executables == {MENU_BINARY, WORKER, ACCESS / "Contents/MacOS/DiskBridgeAccess"},
             "Unexpected installer executable")
        account(payload / MENU, BUNDLE)
        account(payload / ACCESS, SERVICE)
        need(account(payload / WORKER, WORKER_ID) == seal, "Worker identity changed")
        need(seal.encode() in (payload / ACCESS / "Contents/MacOS/DiskBridgeAccess").read_bytes(), "Unbound worker")
        obj = (payload / WORKER).read_bytes()
        need(all(k not in obj for k in [b"DBPROOF_", b"DBProof-synthetic", b"Injecting a backing"]),
             "Test hooks in the worker")
        need((b"queue %llu %u %u %d %d" in obj) == bool(trial), "Queue diagnostics outside trial scope")
        if not trial:
            menu_bytes = (payload / MENU_BINARY).read_bytes()
            need(b"automaticExternalNTFS.fullVolume.v1" in menu_bytes and
                 all(k not in menu_bytes for k in (b"trialExternalNTFS", b"Bench", b"DiskBridgeCheck")),
                 "Wrong authorization scope or private test UI in the public menu")
            need(all(k not in obj for k in (b"trial subtree changed", b"trial-groups.log", b"db_trial_queue",
                                              b"TrialPolicy.hpp", b"DBProof", b"OnlyHere")),
                 "Unexpected test, timing or scope code in the public worker")
        removal(stage / "remove", files)
        package(stage, stage / "remove", uninstaller, BUNDLE + ".remove")
        checks = []
        for file in (installer, uninstaller):
            digest = hashlib.sha256(file.read_bytes()).hexdigest()
            checks.append(digest + "  " + file.name)
            if not args.verify_only:
                shutil.copyfile(file, location / file.name)
            print(f"Verified {file.name} ({file.stat().st_size} bytes)")
        if args.verify_only:
            return
        (location / (name + ".sha256")).write_text("\n".join(checks) + "\n")


if __name__ == "__main__":
    main()
