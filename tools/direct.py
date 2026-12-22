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
BROKER = Path("Library/PrivilegedHelperTools/DiskBridge Access")
AGENT = Path("Library/LaunchAgents/app.diskbridge.direct.menu.plist")
DAEMON = Path("Library/LaunchDaemons/app.diskbridge.direct.access.plist")
MENU_BINARY = MENU / "Contents/MacOS/Disk Bridge"
WORKER = MENU / "Contents/Helpers/DiskBridgeVolume"
SERVICE = "app.diskbridge.direct.access"
BUNDLE = "app.diskbridge.direct"
WORKER_ID = BUNDLE + ".volume"
PKG = BUNDLE + ".install"
VERSION = "0.4.0"
BUILD = 60
LANGUAGES = ("en", "zh-Hans", "zh-Hant")
RESOURCES = HERE / "Resources"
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


def read_strings(path):
    return plistlib.loads(run("/usr/bin/plutil", "-convert", "binary1", "-o", "-", path, capture=True))


def privacy_text(language):
    values = read_strings(RESOURCES / (language + ".lproj") / "InfoPlist.strings")
    need(set(values) == {"NSRemovableVolumesUsageDescription", "NSNetworkVolumesUsageDescription"}
         and all(isinstance(text, str) and text.strip() for text in values.values()),
         "Incomplete or unexpected privacy descriptions")
    return values


def privacy_paths(menu=MENU):
    return {app / "Contents/Resources" / (lang + ".lproj") / "InfoPlist.strings"
            for app in (menu, ACCESS) for lang in LANGUAGES}


def write_localized_info(contents, info, prompts):
    # Foundation discovers languages from the .lproj folders. Repeating them
    # in CFBundleLocalizations makes every language appear twice in Bundle.
    metadata(contents / "Info.plist", {**info, "CFBundleDevelopmentRegion": "en", **prompts["en"]})
    for language, descriptions in prompts.items():
        path = contents / "Resources" / (language + ".lproj") / "InfoPlist.strings"
        path.parent.mkdir(parents=True)
        path.write_bytes(plistlib.dumps(descriptions, fmt=plistlib.FMT_BINARY))


def sidebar_sources(work):
    bridge = work / "SidebarList.o"
    run("xcrun", "clang", "-fobjc-arc", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Werror",
        "-mmacosx-version-min=" + MIN_OS, "-c", HERE / "SidebarList.m", "-o", bridge)
    return ["-import-objc-header", HERE / "SidebarList.h", "-framework", "CoreServices", bridge,
            HERE / "VolumeSidebar.swift", HERE / "FinderSidebar.swift"]


def build(root, work, trial, *, image=None):
    prompts = {language: privacy_text(language) for language in LANGUAGES}
    for app, binary, identifier, title, kind in (
        (MENU, MENU_BINARY.name, BUNDLE, "Disk Bridge", "LSUIElement"),
        (ACCESS, "DiskBridgeAccess", SERVICE, "DiskBridge Access", "LSBackgroundOnly"),
    ):
        if app == ACCESS and image is not None:
            continue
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
            kind: True,
        }
        info["DiskBridgePrivateTrial"] = bool(trial)
        if app == MENU:
            info["LSMultipleInstancesProhibited"] = True
        write_localized_info(path, info, prompts)
        shutil.copyfile(ROOT / "LICENSE", path / "Resources/LICENSE.txt")
    icon = root / MENU / "Contents/Resources/DiskBridge.icns"
    make_icon(work, icon)
    if image is None:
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
    parts = {}
    if image is not None:
        import drag_service
        common.append("-DDISKBRIDGE_DRAG")
        libs.extend(["-framework", "Security"])
    worker = root / WORKER
    worker.parent.mkdir()
    flags = ["-DDISKBRIDGE_DIRECT_TRIAL", "-DDISKBRIDGE_QUEUE_TRIAL", "-I", trial] if trial else []
    run(*common, *flags, HERE / "Volume.cpp", output / "native/libbridgefs.a", *libs, "-o", worker)
    seal = sign(worker, WORKER_ID)
    broker = ACCESS / "Contents/MacOS/DiskBridgeAccess" if image is None else BROKER
    linker = []
    if image is not None:
        (root / broker).parent.mkdir(parents=True)
        # A plain, independently sealed Mach-O. The privileged service must
        # never execute a path that a Finder user can replace.
        embedded = work / "AccessInfo.plist"
        metadata(embedded, {"CFBundleIdentifier": SERVICE, "CFBundleName": broker.name,
                            "CFBundleDisplayName": broker.name, "CFBundleExecutable": broker.name,
                            "CFBundleVersion": str(BUILD), "CFBundleShortVersionString": VERSION,
                            "DiskBridgePrivateTrial": False, **prompts["en"]})
        for arg in ("-sectcreate", "__TEXT", "__info_plist", embedded):
            linker.extend(("-Xlinker", arg))
    run(*common, '-DDB_WORKER_HASH="' + seal + '"', HERE / "Access.cpp", *libs, *linker, "-o", root / broker)
    sign(root / (ACCESS if image is None else broker), SERVICE)
    metadata(root / DAEMON, {
        "Label": SERVICE,
        "ProgramArguments": [str(Path("/") / broker)],
        "AssociatedBundleIdentifiers": [BUNDLE],
        "MachServices": {SERVICE: True}, "UserName": "root", "ProcessType": "Interactive",
    })
    swift = ["-D", "DISKBRIDGE_DIRECT_TRIAL"] if trial else []
    if image is not None:
        import drag
        for entry in (root / "Library").rglob("*"):
            entry.chmod(0o755 if entry.is_dir() or entry == root / broker else 0o644)
        parts, files, prior, old, prior_seal = drag_service.prepare(work, root, image.upgrade_from, seal)
        swift.extend(drag.configure(work, root / MENU, parts, files, prior, old, prior_seal))
    run("xcrun", "swiftc", "-swift-version", "6", "-parse-as-library", "-O", "-warnings-as-errors",
        "-module-name", "DiskBridgeMenu", "-target", ARCH + "-apple-macosx" + MIN_OS, "-D", "DISKBRIDGE_DIRECT", *swift,
        ROOT / "macos/Common/Access.swift", ROOT / "macos/HostShared/Selection.swift",
        ROOT / "macos/HostShared/EventsNotice.swift",
        *(ROOT / "macos/Menu" / (n + ".swift") for n in ("Language", "Inventory", "MenuModel", "StatusIcon", "Application")),
        HERE / "Strings.swift", HERE / "LanguagePicker.swift",
        HERE / "Connection.swift", HERE / "QuickState.swift", HERE / "QuickPanel.swift",
        HERE / "EjectReport.swift", HERE / "OpenApplications.swift",
        HERE / "EjectNotifications.swift", HERE / "EjectDiagnostics.swift",
        HERE / "AccessSetup.swift", HERE / "AccessPanel.swift", HERE / "RenamePanel.swift",
        HERE / "Startup.swift", HERE / "MenuPresence.swift", HERE / "SettingsPanel.swift",
        *sidebar_sources(work), HERE / "Tray.swift", "-o", root / MENU_BINARY)
    sign(root / MENU, BUNDLE)
    for entry in root.rglob("*"):
        need(not entry.is_symlink(), "Unexpected symlink")
        entry.chmod(0o755 if entry.is_dir() or entry.parent.name in ("MacOS", "Helpers") else 0o644)
    return parts if image is not None else seal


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
    expected = privacy_paths(menu)
    localized = result.keys() & expected
    need(localized == expected or (predecessor and not localized), "Incomplete localization set")
    need(len(result) == 12 + int(AGENT in result) + len(localized), f"Unexpected file count {len(result)}")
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


def compatible_paths(old, current, build):
    # Builds 49 and earlier also installed a LaunchAgent. The only other
    # change in 51 is the complete set of privacy strings in both bundles.
    before = {current_path(p) for p in old if p != AGENT}
    after = set(current)
    additions = privacy_paths()
    required = additions if build >= 51 else set()
    return before & additions == required and before | additions == after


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

def installer_resources(directory, installing):
    # Do not let removal instructions or unrelated files leak into an installer.
    mapping = {"welcome.html": "welcome.html" if installing else "remove.html",
               "conclusion.html": "conclusion.html" if installing else "removed.html"}
    if not installing:
        mapping["Localizable.strings"] = "Localizable.strings"
    for language in LANGUAGES:
        folder = language + ".lproj"
        dest = directory / folder
        dest.mkdir(parents=True)
        for target, source in mapping.items():
            original = RESOURCES / folder / source
            need(original.is_file() and not original.is_symlink(), "Missing installer localization")
            if source.endswith(".html"):
                page = original.read_text()
                need(f'lang="{language}"' in page and "DiskBridge Access" in page and
                     "<script" not in page.lower(), "Unexpected installer page")
            shutil.copyfile(original, dest / target)


def build_component(receipt, arguments, *, payload):
    # pkgbuild's --ownership applies to installed files only. Its outer
    # archive also records the build account, which productbuild retains.
    # Use distribution metadata on our own unsigned intermediate only.
    with tempfile.TemporaryDirectory(dir=receipt.parent) as folder:
        original = Path(folder) / "component.pkg"
        run("pkgbuild", *arguments, original)
        entries = Path(folder) / "entries"
        entries.mkdir()
        run("/usr/bin/xar", "-xf", original, "-C", entries)
        expected = {"PackageInfo", "Scripts"}
        if payload:
            expected.update({"Bom", "Payload"})
        need({p.name for p in entries.iterdir()} == expected and
             all(p.is_file() and not p.is_symlink() for p in entries.iterdir()),
             "Unexpected component files")
        subprocess.run(["/usr/bin/xar", "-cf", receipt.absolute(), "--distribution",
                        "--toc-cksum=sha256", "--file-cksum=sha256", "--no-compress=^Payload$",
                        "--no-compress=^Scripts$", *sorted(expected)], cwd=entries, check=True)


def check_distribution_metadata(output):
    toc = ET.fromstring(run("/usr/bin/xar", "--dump-toc=/dev/stdout", "-f", output, capture=True))
    need(toc.find("toc/file") is not None and toc.find(".//ea") is None, "Unexpected archive metadata")
    for field, allowed in (("user", "root"), ("uid", "0"), ("group", "wheel"), ("gid", "0")):
        need(all(item.text == allowed for item in toc.iter(field)), "Local account in installer metadata")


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
    build_component(receipt, [*flags, "--scripts", scripts, "--identifier", identifier,
                              "--version", VERSION + "." + str(BUILD), "--install-location", "/"],
                    payload=root is not None)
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
    ET.SubElement(xml.getroot(), "title").text = "Disk Bridge" if root else "Remove Disk Bridge"
    resources = stage / (identifier + ".resources")
    installer_resources(resources, root is not None)
    for page in ("welcome", "conclusion"):
        ET.SubElement(xml.getroot(), page, {"file": page + ".html", "mime-type": "text/html"})
    xml.write(spec, encoding="utf-8", xml_declaration=True)
    run("productbuild", "--distribution", spec, "--package-path", stage, "--resources", resources, output)
    extract = stage / (identifier + ".expanded")
    check_distribution_metadata(output)
    run("/usr/sbin/pkgutil", "--expand-full", output, extract)
    extracted = extract / "Resources"
    expected_files = {p.relative_to(resources) for p in resources.rglob("*") if p.is_file()}
    need(expected_files == {p.relative_to(extracted) for p in extracted.rglob("*") if p.is_file()},
         "Missing or extra installer resources")
    for name in expected_files:
        need((extracted / name).read_bytes() == (resources / name).read_bytes(),
             "Modified installer resource")
    part = extract / receipt.name
    for script in scripts.iterdir():
        need((part / "Scripts" / script.name).read_bytes() == script.read_bytes(), "Script changed")
    return part / "Payload"


def save_artifacts(artifacts, location, name, args):
    checks = []
    for file in artifacts:
        digest = hashlib.sha256(file.read_bytes()).hexdigest()
        checks.append(digest + "  " + file.name)
        if not args.verify_only:
            shutil.copyfile(file, location / file.name)
        print(f"Verified {file.name} ({file.stat().st_size} bytes)")
    if args.verify_only:
        return
    suffix = ".dmg.sha256" if args.dmg else ".sha256"
    (location / (name + suffix)).write_text("\n".join(checks) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--verify-only", action="store_true",
                        help="Validate the full installer and uninstaller without saving any packages")
    parser.add_argument("--trial", type=Path, help="Local test policy directory, never distributed")
    parser.add_argument("--upgrade-from", type=Path, help="Target one exact earlier .pkg or, with --dmg, .dmg")
    parser.add_argument("--dmg", action="store_true",
                        help="Build a drag-to-Applications image with on-demand NTFS service setup.")
    parser.add_argument("--migrate-trial", action="store_true",
                        help="Local only. Update a pinned private build 48 and require new whole-volume consent")
    args = parser.parse_args()
    if args.dmg:
        need(not args.trial and not args.migrate_trial, "Disk images are for public builds only")
        import drag
        drag.require_layout_tools()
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
    name = artifact_name(bool(trial), bool(args.upgrade_from) and not args.dmg, args.migrate_trial)
    (ROOT / ".work").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="direct-", dir=ROOT / ".work") as temp:
        stage = Path(temp)
        root = stage / "root"
        if args.dmg:
            name += "-ThreeStep"
            parts = build(root, stage, None, image=args)
            artifact = drag.build_image(stage, root / MENU, name, parts)
            save_artifacts([artifact], location, name, args)
            return
        seal = build(root, stage, trial)
        files = manifest(root)
        update = None
        if args.upgrade_from:
            old, version = previous(stage, args.upgrade_from, trial is not None, args.migrate_trial)
            need(compatible_paths(old, files, int(version.split(".")[-1])), "Unexpected predecessor paths")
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
        for bundle, info in ((MENU, menu_info), (ACCESS, access_info)):
            need(info.get("CFBundleDevelopmentRegion") == "en" and "CFBundleLocalizations" not in info,
                 "Expected one language per localization folder")
            for lang in LANGUAGES:
                item = payload / bundle / "Contents/Resources" / (lang + ".lproj") / "InfoPlist.strings"
                need(plistlib.loads(item.read_bytes()) == privacy_text(lang), "Modified privacy description")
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
        artifacts = [installer, uninstaller]
        save_artifacts(artifacts, location, name, args)


if __name__ == "__main__":
    main()
