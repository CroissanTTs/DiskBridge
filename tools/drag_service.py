# SPDX-License-Identifier: MIT
"""Build sealed service-only packages. Never install or launch components here."""
import hashlib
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


def manifest(root, build=d.BUILD):
    expected = {d.DAEMON, WORKER}
    expected.update(d.ACCESS / "Contents" / name for name in (
        "Info.plist", "Resources/DiskBridge.icns", "Resources/LICENSE.txt",
        "MacOS/DiskBridgeAccess", "_CodeSignature/CodeResources"))
    expected.update(p for p in d.privacy_paths() if d.ACCESS in p.parents)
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
        return manifest(stage / "prior/Payload", build=int(number)), d.VERSION + "." + number, seal
    files, version = d.previous(stage, source, False)
    need(int(version.rsplit(".", 1)[1]) >= 51 and d.AGENT not in files, "Need a recent menu-only predecessor")
    old = {k: v for k, v in files.items() if k == d.DAEMON or d.ACCESS in k.parents}
    need(len(old) == 9, "Unexpected legacy service files")
    return old, version, None


def guard(files):
    checks, _, folders = d.owned_files(files)
    # Only accept one exact product. Unknown helper contents are never owned
    # by an update or removal, even when the receipt looks plausible.
    for p in sorted(folders | files.keys()):
        path = shlex.quote("/" + str(p))
        checks.append(f'[ "$(/usr/bin/stat -f %u {path})" -eq 0 ] || exit 1')
        if p in files:
            checks.append(f'[ "$(/usr/bin/stat -f %l {path})" -eq 1 ] || exit 1')
    checks += [f'[ "$(/usr/bin/find "$access" -print | /usr/bin/wc -l)" -eq {len(folders)+len(files)-1} ] || exit 1',
               '[ -z "$(/usr/bin/find "$access" "$daemon" \\( -perm -002 -o -perm -020 \\) -print)" ] || exit 1',
               '/usr/bin/codesign --verify --strict --deep "$access"']
    return "\n".join(checks)


HEADER = r"""#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
[ "$3" = / ] && [ "$(/usr/bin/id -u)" -eq 0 ] || exit 1
PATH=/usr/bin:/bin:/usr/sbin:/sbin
export PATH
access='/Library/PrivilegedHelperTools/DiskBridge Access.app'
daemon='/Library/LaunchDaemons/app.diskbridge.direct.access.plist'
record='/Library/PrivilegedHelperTools/app.diskbridge.direct.menu.cdhash'
for base in /Library /Library/PrivilegedHelperTools /Library/LaunchDaemons; do
    [ -d "$base" ] && [ ! -L "$base" ] && [ "$(/usr/bin/stat -f %u "$base")" -eq 0 ] || exit 1
    [ "$(/usr/bin/find "$base" -maxdepth 0 ! -perm -002 ! -perm -020 -print)" = "$base" ] || exit 1
done
[ -f "$record" ] && [ ! -L "$record" ] && [ "$(/usr/bin/stat -f %u "$record")" -eq 0 ] || exit 1
[ "$(/usr/bin/stat -f %Lp "$record")" = 644 ] && [ "$(/usr/bin/stat -f %z "$record")" = 40 ] || exit 1
pin=$(/bin/cat "$record")
printf '%s\n' "$pin" | /usr/bin/grep -Eq '^[0-9a-f]{40}$' || exit 1
idle() {
    if /usr/bin/pgrep -x 'DiskBridgeVolume' >/dev/null; then exit 1; else [ "$?" -eq 1 ] || exit 1; fi
    if /usr/bin/pgrep -f '^(/Applications/Disk Bridge[.]app|/Library/PrivilegedHelperTools/DiskBridge Access[.]app)/Contents/Helpers/DiskBridgeVolume( |$)' >/dev/null; then exit 1; else [ "$?" -eq 1 ] || exit 1; fi
    mounts=$(/sbin/mount)
    case "$mounts" in *'/svc>:/DiskBridge-'*) exit 1 ;; esac
}
stop_service() {
    idle
    if /bin/launchctl print system/app.diskbridge.direct.access >/dev/null 2>&1; then
        /bin/launchctl bootout system/app.diskbridge.direct.access
    fi
    if /bin/launchctl print system/app.diskbridge.direct.access >/dev/null 2>&1; then exit 1; fi
    idle
}
absent() {
    if /usr/sbin/pkgutil --pkg-info "$1" >/dev/null 2>&1; then exit 1; else [ "$?" -eq 1 ] || exit 1; fi
}
idle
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


def scripts(op, files, old, previous):
    def receipt(identifier, version):
        need(re.fullmatch(r"[0-9]+(?:\.[0-9]+){3}", version), "Invalid receipt version")
        return f"/usr/sbin/pkgutil --pkg-info {identifier} | /usr/bin/grep -Fxq 'version: {version}'\n"

    if op == "remove":
        _, remove, _ = d.owned_files(files)
        before = HEADER + receipt(RECEIPT, d.VERSION + "." + str(d.BUILD))
        before += guard(files) + "\nstop_service\n"
        before += "\n".join(remove) + '\n/bin/rm "$record"\n'
        before += f"/usr/sbin/pkgutil --forget {RECEIPT} >/dev/null\n"
        return {"preinstall": before + "exit 0\n"}
    common = HEADER + MENU_CHECK.replace("BUILD_NUMBER", str(d.BUILD))
    before = common + f"absent {RECEIPT}\n"
    after = common + guard(files) + "\nidle\n/bin/launchctl bootstrap system \"$daemon\"\n"
    if op == "update" and WORKER in old:
        before = common + f"absent {d.PKG}\n" + receipt(RECEIPT, previous) + guard(old) + "\nstop_service\n"
    elif op == "update":
        before += receipt(d.PKG, previous) + guard(old) + "\nstop_service\n"
        after += receipt(d.PKG, previous) + f"/usr/sbin/pkgutil --forget {d.PKG} >/dev/null\n"
    else:
        before += f"absent {d.PKG}\n"
        before += """for path in "$access" "$daemon"; do [ ! -e "$path" ] && [ ! -L "$path" ] || exit 1; done
if /bin/launchctl print system/app.diskbridge.direct.access >/dev/null 2>&1; then exit 1; fi
"""
    return {"preinstall": before + "exit 0\n", "postinstall": after + "exit 0\n"}


def package(stage, op, root, files, old, previous):
    target = stage / op
    directory = target / "scripts"
    directory.mkdir(parents=True)
    for name, body in scripts(op, files, old, previous).items():
        path = directory / name
        path.write_text(body)
        path.chmod(0o755)
        run("/bin/sh", "-n", path)
    if op == "remove":
        identifier = RECEIPT + ".remove"
        flags = ["--nopayload"]
    else:
        identifier = RECEIPT
        plist = target / "service.plist"
        run("pkgbuild", "--analyze", "--root", root, plist)
        items = plistlib.loads(plist.read_bytes())
        need(len(items) == 1 and items[0]["RootRelativeBundlePath"] == str(d.ACCESS), "Expected the service only")
        items[0].update(BundleIsRelocatable=False, BundleHasStrictIdentifier=True, BundleOverwriteAction="upgrade")
        d.metadata(plist, items)
        flags = ["--root", root, "--component-plist", plist, "--ownership", "recommended"]
    output = target / (op.capitalize() + ".pkg")
    d.build_component(output, [*flags, "--scripts", directory, "--identifier", identifier, "--version",
                                d.VERSION + "." + str(d.BUILD), "--install-location", "/"], payload=op != "remove")
    d.check_distribution_metadata(output)
    expanded = target / "expanded"
    run("/usr/sbin/pkgutil", "--expand-full", output, expanded)
    need({p.name: p.read_bytes() for p in (expanded / "Scripts").iterdir()} ==
         {p.name: p.read_bytes() for p in directory.iterdir()}, "Service scripts changed")
    if op == "remove":
        need(not (expanded / "Payload").exists(), "Unexpected removal payload")
    else:
        need(manifest(expanded / "Payload") == files, "Service package differs from sealed payload")
    return output


def prepare(stage, root, predecessor):
    system = stage / "system"
    system.mkdir()
    shutil.move(root / "Library", system / "Library")
    files = manifest(system)
    old, previous, previous_seal = legacy(stage, predecessor)
    parts = {op: package(stage, op, system, files, old, previous)
             for op in (["install", "remove", "update"] if previous else ["install", "remove"])}
    return parts, files, previous, old, previous_seal
