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


def transactions(app, payload, components, previous=None):
    with tempfile.TemporaryDirectory(prefix="db-service-") as folder:
        base = Path(folder).resolve()
        need(os.getuid() > 0 and re.fullmatch(r"/[0-9A-Za-z/_.-]+", str(base)), "Expected an isolated user-owned folder")
        menu = base / direct.MENU
        helper = base / direct.ACCESS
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
      print) [ -e loaded ] ;;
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
            shutil.copytree(source / direct.ACCESS, helper)
            shutil.copyfile(source / direct.DAEMON, daemon)
        old = base / direct.PKG
        receipt = base / drag_service.RECEIPT
        loaded = base / "loaded"
        version = f"{direct.VERSION}.{direct.BUILD}\n"
        run("install", "preinstall", True)
        for name in ["mounted", "worker", "loaded", direct.PKG, drag_service.RECEIPT]:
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
        need(loaded.exists(), "Missing bootstrap")
        receipt.write_text(version)
        marker = helper / "foreign"
        marker.write_text("leave alone")
        run("remove", "preinstall", False)
        need(marker.is_file() and loaded.is_file(), "Removed unknown content")
        marker.unlink()
        (base / "worker").touch()
        run("remove", "preinstall", False)
        (base / "worker").unlink()
        daemon.write_bytes(b"foreign")
        run("remove", "preinstall", False)
        shutil.copyfile(payload / direct.DAEMON, daemon)
        run("remove", "preinstall", True)
        need(not any(p.exists() for p in (loaded, receipt, pairing, helper, daemon)), "Service not removed")
        need(direct.account(menu, direct.BUNDLE) == seal, "Service uninstall modified the menu")
        if previous:
            root, legacy_version = previous
            prior_receipt = receipt if (root / drag_service.WORKER).is_file() else old
            install(root)
            pairing.write_text(seal)
            pairing.chmod(0o644)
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
            shutil.rmtree(helper)
            install(payload)
            run("update", "postinstall", True)
            need(loaded.is_file() and not old.exists(), "Upgrade did not retire the old receipt")
            receipt.write_text(version)
            shutil.rmtree(menu)
            run("remove", "preinstall", True)
            need(not any(p.exists() for p in (loaded, receipt, pairing, helper, daemon)), "Orphaned service")
        print("PASS service-only scripts with synthetic launchd and receipts, refusal, installation, removal and retained app")
