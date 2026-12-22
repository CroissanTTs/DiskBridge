# SPDX-License-Identifier: MIT
"""Build sealed service-only packages. Never install or launch components here."""
import hashlib
import json
from pathlib import Path
import plistlib
import re
import shlex
import shutil

import direct as d
from macos import need, run

WORKER = d.ACCESS / "Contents/Helpers/DiskBridgeVolume"
RECEIPT = d.BUNDLE + ".service"
PAIR = Path("Library/PrivilegedHelperTools/app.diskbridge.direct.menu.cdhash")


def manifest(root, worker, build=d.BUILD):
    """Only the root-owned broker and launch definition leave the app."""
    expected = {d.BROKER, d.DAEMON}
    found = {}
    for entry in root.rglob("*"):
        name = entry.relative_to(root)
        need(not entry.is_symlink() and not entry.stat().st_mode & 0o6022, "Unsafe broker entry")
        if entry.is_dir():
            need(any(name in p.parents for p in expected), "Unexpected broker directory")
            continue
        need(name in expected and entry.is_file() and entry.stat().st_nlink == 1 and
             bool(entry.stat().st_mode & 0o111) == (name == d.BROKER), "Unexpected system executable")
        found[name] = hashlib.sha256(entry.read_bytes()).hexdigest()
    need(found.keys() == expected, "Missing disk service")
    d.account(root / d.BROKER, d.SERVICE)
    binary = (root / d.BROKER).read_bytes()
    need(re.fullmatch("[0-9a-f]{40}", worker) and worker.encode() in binary and
         all(("/" + str(path)).encode() in binary for path in (d.WORKER, d.MENU_BINARY, PAIR)),
         "Missing worker, parent or authorization pin")
    info = plistlib.loads(run("xcrun", "otool", "-X", "-P", root / d.BROKER, capture=True))
    need(info["CFBundleVersion"] == str(build) and info["CFBundleShortVersionString"] == d.VERSION
         and info["CFBundleIdentifier"] == d.SERVICE and info["CFBundleExecutable"] == d.BROKER.name
         and info["DiskBridgePrivateTrial"] is False, "Wrong broker identity")
    daemon = plistlib.loads((root / d.DAEMON).read_bytes())
    need(daemon == {"Label": d.SERVICE, "ProgramArguments": ["/" + str(d.BROKER)],
                    "AssociatedBundleIdentifiers": [d.BUNDLE], "MachServices": {d.SERVICE: True},
                    "UserName": "root", "ProcessType": "Interactive"}, "Unexpected service definition")
    return found


def helper_files():
    expected = {WORKER}
    expected.update(d.ACCESS / "Contents" / name for name in (
        "Info.plist", "Resources/DiskBridge.icns", "Resources/LICENSE.txt",
        "MacOS/DiskBridgeAccess", "_CodeSignature/CodeResources"))
    expected.update(p for p in d.privacy_paths() if d.ACCESS in p.parents)
    return expected


def known_orphans():
    """Only service file digests. Never take cleanup targets from a manifest."""
    data = json.loads(Path(__file__).with_name("known-service-orphans.json").read_text())
    found = []
    for version, hashes in data.items():
        need(re.fullmatch(r"0\.4\.0\.5[5-9]", version), "Unexpected orphan release")
        expected = {d.BROKER} if version.endswith(".59") else helper_files()
        fixed = {str(path.relative_to(d.BROKER.parent)): path for path in expected}
        need(fixed.keys() == hashes.keys() and all(re.fullmatch("[0-9a-f]{64}", h) for h in hashes.values()),
             "Orphan manifest must contain one exact service")
        found.append({path: hashes[name] for name, path in fixed.items()})
    return found


def legacy_manifest(root, build):
    expected = helper_files() | {d.DAEMON}
    found = {}
    for entry in root.rglob("*"):
        need(not entry.is_symlink(), "Link in service payload")
        name = entry.relative_to(root)
        if entry.is_dir():
            need(any(name in item.parents for item in expected), "Unexpected folder in payload")
            continue
        need(entry.is_file() and name in expected and not entry.stat().st_mode & 0o6022,
             "Unexpected service file or mode")
        need(bool(entry.stat().st_mode & 0o111) ==
             (name == WORKER or name == d.ACCESS / "Contents/MacOS/DiskBridgeAccess"),
             "Unexpected executable in service")
        found[name] = hashlib.sha256(entry.read_bytes()).hexdigest()
    need(found.keys() == expected and not (root / "Applications").exists(), "Service payload includes the menu")
    d.account(root / d.ACCESS, d.SERVICE)
    worker = d.account(root / WORKER, d.WORKER_ID)
    need(worker.encode() in (root / d.ACCESS / "Contents/MacOS/DiskBridgeAccess").read_bytes(),
         "Unbound service worker")
    info = plistlib.loads((root / d.ACCESS / "Contents/Info.plist").read_bytes())
    need(info["CFBundleVersion"] == str(build) and info["CFBundleShortVersionString"] == d.VERSION
         and info["DiskBridgePrivateTrial"] is False, "Wrong service version or scope")
    daemon = plistlib.loads((root / d.DAEMON).read_bytes())
    need(daemon["ProgramArguments"] == ["/" + str(d.ACCESS / "Contents/MacOS/DiskBridgeAccess")]
         and daemon["Label"] == d.SERVICE and daemon["UserName"] == "root"
         and daemon["MachServices"] == {d.SERVICE: True}, "Unexpected launchd definition")
    binary = (root / WORKER).read_bytes()
    need(("/" + str(PAIR)).encode() in binary and ("/" + str(WORKER)).encode() in binary,
         "Worker lacks the pinned parent or system path")
    need(all(k not in binary for k in [b"DBPROOF_", b"DBProof", b"Injecting a backing", b"trial subtree changed",
                                      b"trial-groups.log", b"db_trial_queue", b"TrialPolicy.hpp", b"OnlyHere"]),
         "Test code in service payload")
    return found


def legacy(stage, source):
    if not source:
        return {}, None, None
    if source.suffix == ".dmg":
        import drag
        need(source.is_file() and not source.is_symlink(), "Missing predecessor image")
        # Do not reuse or detach a user's open Finder volume.
        scratch = stage / "baseline.dmg"
        shutil.copyfile(source, scratch)
        need(drag.digest(source) == drag.digest(scratch), "Predecessor changed while copying")
        run("/usr/bin/hdiutil", "verify", "-quiet", scratch)
        with drag.mounted(scratch, stage / "predecessor", False) as mount:
            app = mount / drag.NAME
            seal = d.account(app, d.BUNDLE)
            info = plistlib.loads((app / "Contents/Info.plist").read_bytes())
            number = info.get("CFBundleVersion")
            need(isinstance(number, str) and re.fullmatch(r"[1-9][0-9]{0,8}", number)
                 and 54 <= int(number) < d.BUILD and info.get("CFBundleShortVersionString") == d.VERSION
                 and info.get("CFBundleIdentifier") == d.BUNDLE and info.get("CFBundleExecutable") == "Disk Bridge"
                 and info.get("LSUIElement") is True and info.get("DiskBridgePrivateTrial") is False,
                 "Invalid predecessor menu version or scope")
            part = app / "Contents/Resources/Install.pkg"
            need(part.is_file() and not part.is_symlink() and part.resolve() == part
                 and drag.digest(part).encode() in (app / "Contents/MacOS/Disk Bridge").read_bytes(),
                 "Predecessor did not pin the service")
            run("/usr/sbin/pkgutil", "--expand-full", part, stage / "prior")
            if int(number) >= 59:
                worker = d.account(app / d.WORKER.relative_to(d.MENU), d.WORKER_ID)
                files = manifest(stage / "prior/Payload", worker, int(number))
            else:
                files = legacy_manifest(stage / "prior/Payload", int(number))
        return files, d.VERSION + "." + number, seal
    files, version = d.previous(stage, source, False)
    need(int(version.rsplit(".", 1)[1]) >= 51 and d.AGENT not in files, "Need a recent menu-only predecessor")
    old = {k: v for k, v in files.items() if k == d.DAEMON or d.ACCESS in k.parents}
    need(len(old) == 9, "Unexpected legacy service files")
    return old, version, None


def guard(files):
    need(files and all(re.fullmatch("[0-9a-f]{64}", h) for h in files.values()), "Invalid payload manifest")
    checks, _, folders = d.owned_files(files)
    # Only accept one exact product. Unknown helper contents are never owned
    # by an update or removal, even when the receipt looks plausible.
    for p in sorted(folders | files.keys()):
        path = shlex.quote("/" + str(p))
        checks.append(f'[ "$(/usr/bin/stat -f %u {path})" -eq 0 ] || exit 1')
        if p in files:
            checks.append(f'[ "$(/usr/bin/stat -f %l {path})" -eq 1 ] || exit 1')
    if d.DAEMON in files:
        checks.append('[ "$(/usr/bin/stat -f %Lp "$daemon")" = 644 ] || exit 1')
    if d.BROKER in files:
        checks += ['[ "$(/usr/bin/stat -f %Lp "$broker")" = 755 ] || exit 1',
                   '/usr/bin/codesign --verify --strict "$broker"']
    else:
        count = len(folders) + len(files) - int(d.DAEMON in files)
        checks += [f'[ "$(/usr/bin/find "$access" -print | /usr/bin/wc -l)" -eq {count} ] || exit 1',
                   '[ -z "$(/usr/bin/find "$access" \\( -perm -002 -o -perm -020 \\) -print)" ] || exit 1',
                   '/usr/bin/codesign --verify --strict --deep "$access"']
    return "\n".join(checks)


HEADER = r"""#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
[ "$3" = / ] && [ "$(/usr/bin/id -u)" -eq 0 ] || exit 1
PATH=/usr/bin:/bin:/usr/sbin:/sbin
export PATH
access='/Library/PrivilegedHelperTools/DiskBridge Access.app'
broker='/Library/PrivilegedHelperTools/DiskBridge Access'
daemon='/Library/LaunchDaemons/app.diskbridge.direct.access.plist'
record='/Library/PrivilegedHelperTools/app.diskbridge.direct.menu.cdhash'
for base in /Library /Library/PrivilegedHelperTools /Library/LaunchDaemons; do
    [ -d "$base" ] && [ ! -L "$base" ] && [ "$(/usr/bin/stat -f %u "$base")" -eq 0 ] || exit 1
    [ "$(/usr/bin/find "$base" -maxdepth 0 ! -perm -002 ! -perm -020 -print)" = "$base" ] || exit 1
done
vacant() {
    [ ! -e "$1" ] && [ ! -L "$1" ] || exit 1
}
idle() {
    if /usr/bin/pgrep -x 'DiskBridgeVolume' >/dev/null; then exit 1; else [ "$?" -eq 1 ] || exit 1; fi
    if /usr/bin/pgrep -f '^(/Applications/Disk Bridge[.]app|/Library/PrivilegedHelperTools/DiskBridge Access[.]app)/Contents/Helpers/DiskBridgeVolume( |$)' >/dev/null; then exit 1; else [ "$?" -eq 1 ] || exit 1; fi
    mounts=$(/sbin/mount)
    case "$mounts" in *'/svc>:/DiskBridge-'*) exit 1 ;; esac
}
unloaded() {
    if /bin/launchctl print system/app.diskbridge.direct.access >/dev/null 2>&1; then exit 1
    else [ "$?" -eq 113 ] || exit 1; fi
}
stop_service() {
    idle
    if job=$(/bin/launchctl print system/app.diskbridge.direct.access 2>/dev/null); then
        program=$(printf '%s\n' "$job" | /usr/bin/sed -n 's/^[[:space:]]*program = //p')
        source=$(printf '%s\n' "$job" | /usr/bin/sed -n 's/^[[:space:]]*path = //p')
        [ "$program" = "$1" ] && [ "$source" = "$daemon" ] || exit 1
        /bin/launchctl bootout system/app.diskbridge.direct.access
    else
        [ "$?" -eq 113 ] || exit 1
    fi
    unloaded
    idle
}
absent() {
    if /usr/sbin/pkgutil --pkg-info "$1" >/dev/null 2>&1; then exit 1; else [ "$?" -eq 1 ] || exit 1; fi
}
idle
"""

APPROVAL = r"""
[ -f "$record" ] && [ ! -L "$record" ] && [ "$(/usr/bin/stat -f %u "$record")" -eq 0 ] || exit 1
[ "$(/usr/bin/stat -f %Lp "$record")" = 644 ] && [ "$(/usr/bin/stat -f %z "$record")" = 40 ] || exit 1
[ "$(/usr/bin/stat -f %l "$record")" -eq STAMP_LINKS ] || exit 1
pin=$(/bin/cat "$record")
printf '%s\n' "$pin" | /usr/bin/grep -Eq '^[0-9a-f]{40}$' || exit 1
"""

MENU_CHECK = r"""
# The Finder copy is only inspected. No code from it is ever run as root.
menu='/Applications/Disk Bridge.app'
[ -d "$menu" ] && [ ! -L "$menu" ] && [ ! -L /Applications ] || exit 1
[ ! -L "$menu/Contents" ] && [ ! -L "$menu/Contents/MacOS" ] && [ ! -L "$menu/Contents/MacOS/Disk Bridge" ] || exit 1
/usr/bin/codesign --verify --deep --strict -R="identifier \"app.diskbridge.direct\" and cdhash H\"$pin\"" "$menu"
[ "$(/usr/bin/plutil -extract CFBundleVersion raw -o - "$menu/Contents/Info.plist")" = 'BUILD_NUMBER' ] || exit 1
[ "$(/usr/bin/plutil -extract DiskBridgePrivateTrial raw -o - "$menu/Contents/Info.plist")" = false ] || exit 1
"""


def scripts(op, files, old, previous, previous_seal=None):
    def receipt(identifier, version):
        need(re.fullmatch(r"[0-9]+(?:\.[0-9]+){3}", version), "Invalid receipt version")
        return f"/usr/sbin/pkgutil --pkg-info {identifier} | /usr/bin/grep -Fxq 'version: {version}'\n"

    old_app = {k: v for k, v in old.items() if d.ACCESS in k.parents}
    legacy_program = '"$access/Contents/MacOS/DiskBridgeAccess"'
    if op == "clean":
        def remove_one(candidates, program):
            # A complete match must succeed in a single subshell. Every
            # candidate checks the same fixed paths before any mutation.
            choices = []
            for entry in candidates:
                need(entry.keys() == candidates[0].keys(), "Inconsistent orphan targets")
                if entry not in choices:
                    choices.append(entry)
            checks = "\n".join(("if" if i == 0 else "elif") + " (\n" + guard(entry) + "\n); then :"
                               for i, entry in enumerate(choices))
            return checks + "\nelse exit 1\nfi\nstop_service " + program + "\n" + \
                "\n".join(d.owned_files(choices[0])[1]) + "\n"

        orphans = known_orphans()
        brokers = [{d.BROKER: files[d.BROKER]}] + [entry for entry in orphans if d.BROKER in entry]
        if d.BROKER in old:
            brokers.append({d.BROKER: old[d.BROKER]})
        helpers = [entry for entry in orphans if WORKER in entry]
        if WORKER in old:
            helpers.append(old_app)
        # A third-party uninstaller can remove the receipt, job plist and
        # pairing stamp while leaving an exact, still-running service behind.
        before = HEADER + f'absent {RECEIPT}\nabsent {d.PKG}\nvacant "$daemon"\nvacant "$record"\n'
        before += 'if [ -e "$broker" ] || [ -L "$broker" ]; then\nvacant "$access"\n'
        before += remove_one(brokers, '"$broker"')
        before += 'else\nvacant "$broker"\n' + remove_one(helpers, legacy_program)
        return {"preinstall": before + 'fi\nvacant "$access"\nvacant "$broker"\nexit 0\n'}
    if op == "remove":
        _, remove, _ = d.owned_files(files)
        before = HEADER + APPROVAL.replace("STAMP_LINKS", "1")
        if previous_seal:
            need(re.fullmatch("[0-9a-f]{40}", previous_seal) and (WORKER in old or d.BROKER in old),
                 "Removal of an older service requires an exact DMG pairing")
            before += f'if [ "$pin" = "{previous_seal}" ]; then\nabsent {d.PKG}\n' + receipt(RECEIPT, previous)
            before += ('vacant "$broker"\n' if old_app else 'vacant "$access"\n') + guard(old)
            before += "\nstop_service " + (legacy_program if old_app else '"$broker"') + "\n"
            before += "\n".join(d.owned_files(old)[1]) + '\nvacant "$access"\nvacant "$broker"\n'
            before += f'/bin/rm "$record"\n/usr/sbin/pkgutil --forget {RECEIPT} >/dev/null\nexit 0\nfi\n'
        before += receipt(RECEIPT, d.VERSION + "." + str(d.BUILD))
        before += f'absent {d.PKG}\nvacant "$access"\n' + guard(files) + '\nstop_service "$broker"\n'
        before += "\n".join(remove) + '\n/bin/rm "$record"\n'
        before += f"/usr/sbin/pkgutil --forget {RECEIPT} >/dev/null\n"
        return {"preinstall": before + "exit 0\n"}
    # The staging transaction keeps a second link to roll the pairing
    # back on installer failure. It drops that link before returning.
    common = HEADER + APPROVAL.replace("STAMP_LINKS", "2") + MENU_CHECK.replace("BUILD_NUMBER", str(d.BUILD))
    before = common
    after = common + guard(files) + "\nidle\nunloaded\n"
    if op == "update":
        paired = WORKER in old or d.BROKER in old
        before += f"absent {d.PKG if paired else RECEIPT}\n" + receipt(RECEIPT if paired else d.PKG, previous)
        before += ('vacant "$broker"\n' if old_app else 'vacant "$access"\n') + guard(old)
        before += "\nstop_service " + (legacy_program if old_app else '"$broker"') + "\n"
        if old_app:
            # PackageKit may have retired the old bundle. If it remains,
            # check it again before removing only its manifest entries.
            after += 'if [ -e "$access" ] || [ -L "$access" ]; then\n' + guard(old_app) + "\n"
            after += "\n".join(d.owned_files(old_app)[1]) + "\nfi\n"
        if not paired:
            after += receipt(d.PKG, previous) + f"/usr/sbin/pkgutil --forget {d.PKG} >/dev/null\n"
    else:
        need(op == "install", "Unknown service operation")
        before += f'absent {RECEIPT}\nabsent {d.PKG}\nvacant "$access"\nvacant "$broker"\nvacant "$daemon"\nunloaded\n'
    after += 'vacant "$access"\n/bin/launchctl bootstrap system "$daemon"\n'
    return {"preinstall": before + "exit 0\n", "postinstall": after + "exit 0\n"}


def package(stage, op, root, files, old, previous, worker, previous_seal=None):
    target = stage / op
    directory = target / "scripts"
    directory.mkdir(parents=True)
    for name, body in scripts(op, files, old, previous, previous_seal).items():
        path = directory / name
        path.write_text(body)
        path.chmod(0o755)
        run("/bin/sh", "-n", path)
    removal = op in ("remove", "clean")
    if removal:
        identifier = RECEIPT + "." + op
        flags = ["--nopayload"]
    else:
        identifier = RECEIPT
        flags = ["--root", root, "--ownership", "recommended"]
    output = target / (op.capitalize() + ".pkg")
    d.build_component(output, [*flags, "--scripts", directory, "--identifier", identifier, "--version",
                                d.VERSION + "." + str(d.BUILD), "--install-location", "/"], payload=not removal)
    d.check_distribution_metadata(output)
    expanded = target / "expanded"
    run("/usr/sbin/pkgutil", "--expand-full", output, expanded)
    need({p.name: p.read_bytes() for p in (expanded / "Scripts").iterdir()} ==
         {p.name: p.read_bytes() for p in directory.iterdir()}, "Service scripts changed")
    if removal:
        need(not (expanded / "Payload").exists(), "Unexpected removal payload")
    else:
        need(manifest(expanded / "Payload", worker) == files, "Service package differs from sealed payload")
    return output


def prepare(stage, root, predecessor, worker):
    system = stage / "system"
    system.mkdir()
    shutil.move(root / "Library", system / "Library")
    files = manifest(system, worker)
    old, previous, previous_seal = legacy(stage, predecessor)
    operations = ["install", "remove", "clean"] + (["update"] if previous else [])
    parts = {op: package(stage, op, system, files, old, previous, worker, previous_seal) for op in operations}
    return parts, files, previous, old, previous_seal
