# SPDX-License-Identifier: MIT
"""Exercise only temporary copies, without installer, launchd, a disk, or privilege."""
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import tempfile

import direct
import drag_service
from macos import need


def transactions(app, payload, components, previous=None, prior_seal=None, orphans=()):
    with tempfile.TemporaryDirectory(prefix="db-service-") as folder:
        base = Path(folder).resolve()
        need(os.getuid() > 0 and re.fullmatch(r"/[0-9A-Za-z/_.-]+", str(base)), "Expected an isolated user-owned folder")
        menu = base / direct.MENU
        helper = base / direct.ACCESS
        broker = base / direct.BROKER
        daemon = base / direct.DAEMON
        pairing = base / drag_service.PAIR
        pairing.parent.mkdir(parents=True)
        daemon.parent.mkdir(parents=True)
        shutil.copytree(app, menu)
        seal = direct.account(menu, direct.BUNDLE)
        pairing.write_text(seal)
        pairing.chmod(0o644)

        # All observations and mutable system commands are redirected to
        # private fixtures. Preserve actual shasum, codesign, stat and plutil.
        binary = base / "test-command"
        binary.write_text("""#!/bin/sh
set -eu
case "$1" in
  pkgutil)
    case "$3" in app.diskbridge.direct.install|app.diskbridge.direct.service) ;; *) exit 7 ;; esac
    case "$2" in
      --pkg-info) [ -f "$3" ] || exit 1; printf 'version: '; /bin/cat "$3" ;;
      --forget) /bin/rm "$3" ;;
      *) exit 7 ;;
    esac ;;
  mount) [ ! -f mounted ] || echo '</private/tmp/db-svc-example/svc>:/DiskBridge-Test' ;;
  pgrep) [ -e worker ] ;;
  launchctl)
    case "$2" in
      print)
        [ ! -e unreadable ] || exit 5
        [ -e loaded ] || exit 113
        echo "path = $PWD/Library/LaunchDaemons/app.diskbridge.direct.access.plist"
        if [ -e foreign-job ]; then echo "program = /different/service"
        elif [ -d "$PWD/Library/PrivilegedHelperTools/DiskBridge Access.app" ]; then
          echo "program = $PWD/Library/PrivilegedHelperTools/DiskBridge Access.app/Contents/MacOS/DiskBridgeAccess"
        else echo "program = $PWD/Library/PrivilegedHelperTools/DiskBridge Access"; fi ;;
      bootout) /bin/rm loaded ;;
      bootstrap) [ -f "$4" ] && : > loaded ;;
      *) exit 7 ;;
    esac ;;
  *) exit 7 ;;
esac
""")
        binary.chmod(0o755)
        commands = ["/bin/launchctl", "/usr/sbin/pkgutil", "/sbin/mount", "/usr/bin/pgrep"]
        def run(op, phase, allowed):
            script = (components / op / "Scripts" / phase).read_text()
            for original in commands:
                script = script.replace(original, shlex.quote(str(binary)) + " " + Path(original).name)
            for top in ["/Applications", "/Library"]:
                script = script.replace(top, str(base) + top)
            script = script.replace(" -eq 0 ]", f" -eq {os.getuid()} ]")
            need(not any(command in script for command in commands + ["/usr/sbin/installer", "/usr/bin/sudo"]),
                 "Simulated script contains system changes")
            for line in script.splitlines():
                if line.startswith("/bin/rm") or line.startswith("/bin/rmdir"):
                    need(str(base) in line or line == '/bin/rm "$record"', "Unexpected removal target")
            result = subprocess.run(["/bin/sh", "-e", "-s", "--", "fixture", "fixture", "/"], input=script, text=True,
                                    cwd=base, capture_output=True, timeout=20)
            need((result.returncode == 0) == allowed, f"{op} {phase} expected {allowed}, got {result.returncode}: {result.stderr}")
        def install(source):
            if (source / direct.ACCESS).exists():
                shutil.copytree(source / direct.ACCESS, helper)
            else:
                shutil.copy2(source / direct.BROKER, broker)
            shutil.copyfile(source / direct.DAEMON, daemon)
        old = base / direct.PKG
        receipt = base / drag_service.RECEIPT
        loaded = base / "loaded"
        version = f"{direct.VERSION}.{direct.BUILD}\n"
        # The privileged staging script temporarily retains its own hard
        # link until PackageKit has completed both installation phases.
        stage_pin = base / "staged-pin"
        run("install", "preinstall", False)
        os.link(pairing, stage_pin)
        run("install", "preinstall", True)
        for name in ["mounted", "worker", "loaded", "unreadable", direct.PKG, drag_service.RECEIPT]:
            (base / name).touch()
            run("install", "preinstall", False)
            (base / name).unlink()
        pairing.write_text("0" * 40)
        run("install", "preinstall", False)
        pairing.write_text(seal)
        helper.mkdir()
        run("install", "preinstall", False)
        helper.rmdir()
        install(payload)
        run("install", "postinstall", True)
        stage_pin.unlink()
        need(loaded.exists(), "Missing bootstrap")
        receipt.write_text(version)
        helper.mkdir()
        marker = helper / "foreign"
        marker.write_text("leave alone")
        run("remove", "preinstall", False)
        need(marker.is_file() and loaded.is_file(), "Removed unknown content")
        marker.unlink()
        helper.rmdir()
        (base / "foreign-job").touch()
        run("remove", "preinstall", False)
        (base / "foreign-job").unlink()
        need(loaded.exists(), "Unexpected system job stopped")
        (base / "worker").touch()
        run("remove", "preinstall", False)
        (base / "worker").unlink()
        daemon.write_bytes(b"foreign")
        run("remove", "preinstall", False)
        shutil.copyfile(payload / direct.DAEMON, daemon)
        run("remove", "preinstall", True)
        need(not any(p.exists() for p in (loaded, receipt, pairing, helper, daemon, broker)), "Service not removed")
        need(direct.account(menu, direct.BUNDLE) == seal, "Service uninstall modified the menu")
        shutil.copy2(payload / direct.BROKER, broker)
        loaded.touch()
        for name in ("foreign-job", "mounted", "worker", "unreadable", direct.PKG, drag_service.RECEIPT):
            (base / name).touch()
            run("clean", "preinstall", False)
            (base / name).unlink()
            need(loaded.exists() and broker.is_file(), "Unverified cleanup changed the system")
        broker.chmod(0o777)
        run("clean", "preinstall", False)
        broker.chmod(0o755)
        run("clean", "preinstall", True)
        need(not (loaded.exists() or broker.exists()), "Did not remove a known orphan")
        for old_root in orphans:
            if (old_root / direct.ACCESS).is_dir():
                shutil.copytree(old_root / direct.ACCESS, helper)
                entry = helper / "Contents/Resources/LICENSE.txt"
            else:
                shutil.copy2(old_root / direct.BROKER, broker)
                entry = broker
            original = entry.read_bytes()
            loaded.touch()
            entry.write_bytes(original + b"changed")
            run("clean", "preinstall", False)
            need(loaded.exists() and entry.exists(), "Matched a modified orphan")
            entry.write_bytes(original)
            run("clean", "preinstall", True)
            need(not any(p.exists() for p in (loaded, helper, broker)), "Historical orphan remains")
        if previous:
            root, legacy_version = previous
            prior_receipt = receipt if (root / drag_service.WORKER).is_file() or (root / direct.BROKER).is_file() else old
            if (root / drag_service.WORKER).is_file():
                shutil.copytree(root / direct.ACCESS, helper)
                loaded.touch()
                marker.write_text("third-party document")
                run("clean", "preinstall", False)
                need(marker.exists() and loaded.exists(), "Unknown helper content was removed")
                marker.unlink()
                run("clean", "preinstall", True)
                need(not loaded.exists() and not helper.exists(), "Legacy orphan remains")
            if prior_seal:
                install(root)
                pairing.write_text("0" * 40)
                pairing.chmod(0o644)
                loaded.touch()
                prior_receipt.write_text(legacy_version + "\n")
                run("remove", "preinstall", False)
                need(loaded.exists() and pairing.exists(), "Wrong pairing was accepted")
                pairing.write_text(prior_seal)
                parked = base / "saved-app"
                menu.rename(parked)
                run("remove", "preinstall", True)
                need(not any(p.exists() for p in (loaded, prior_receipt, pairing, helper, daemon, broker)),
                     "Failed to remove fully matched previous service without the prior menu")
                parked.rename(menu)
            install(root)
            pairing.write_text(seal)
            pairing.chmod(0o644)
            os.link(pairing, stage_pin)
            loaded.touch()
            prior_receipt.write_text("0.4.0.00\n")
            run("update", "preinstall", False)
            need(loaded.exists(), "Stopped a mismatched service")
            prior_receipt.write_text(legacy_version + "\n")
            (base / "worker").touch()
            run("update", "preinstall", False)
            (base / "worker").unlink()
            run("update", "preinstall", True)
            need(not loaded.exists(), "Old service is still active")
            install(payload)
            run("update", "postinstall", True)
            stage_pin.unlink()
            need(loaded.is_file() and not old.exists() and not helper.exists(), "Legacy installation remains")
            receipt.write_text(version)
            shutil.rmtree(menu)
            run("remove", "preinstall", True)
            need(not any(p.exists() for p in (loaded, receipt, pairing, helper, daemon, broker)), "Orphaned service")
        print("PASS service-only scripts with synthetic launchd and receipts, refusal, installation, removal and retained app")
