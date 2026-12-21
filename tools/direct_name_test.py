# SPDX-License-Identifier: MIT
"""Build-time policy checks. These tests never run an installer."""
import hashlib
import os
import html as html_tools
import re
import shlex
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path
import direct


class Naming(unittest.TestCase):
    def test_distributable_archive_omits_builder_account(self):
        # A script-only package is enough to reproduce pkgbuild embedding
        # the local account in the table of contents. No installer is run.
        with tempfile.TemporaryDirectory() as folder:
            stage = Path(folder).resolve()
            scripts = stage / "scripts"
            scripts.mkdir()
            hook = scripts / "preinstall"
            hook.write_text("#!/bin/sh\nexit 1\n")
            hook.chmod(0o755)
            output = stage / "sample.pkg"
            direct.package(stage, scripts, output, "test.diskbridge.metadata")
            toc = ET.fromstring(subprocess.check_output(
                ["/usr/bin/xar", "--dump-toc=/dev/stdout", "-f", output]))
            self.assertIsNotNone(toc.find(".//file"))
            for key, allowed in (("user", "root"), ("group", "wheel"), ("uid", "0"), ("gid", "0")):
                self.assertTrue(all(field.text == allowed for field in toc.iter(key)),
                                f"Local {key} leaked through package metadata")
            self.assertIsNone(toc.find(".//ea"))

    def test_consistent_destination(self):
        self.assertEqual(direct.MENU, Path("Applications/Disk Bridge.app"))
        self.assertIn(direct.MENU, direct.WORKER.parents)
        for name in ("Peer.hpp", "install/postinstall", "install/preinstall"):
            self.assertIn("/" + str(direct.MENU), (direct.HERE / name).read_text())
        for name in ("QuickPanel.swift", "Tray.swift", "Connection.swift"):
            text = (direct.HERE / name).read_text()
            self.assertNotIn("盘桥", text)
            self.assertNotIn("DiskBridge Direct", text)

    def test_login_managed_by_macos_without_a_second_launch_agent(self):
        source = (direct.HERE / "Startup.swift").read_text()
        post = (direct.HERE / "install/postinstall").read_text()
        remove = (direct.HERE / "install/remove").read_text()
        self.assertNotIn("/Library/LaunchAgents/", post)
        self.assertNotIn("app.diskbridge.direct.menu", remove)
        self.assertIn("SMAppService.mainApp", source)
        self.assertIn("--diskbridge-unregister-login", remove)
        self.assertIn("--diskbridge-unregister-login", source)
        for script in (post, remove):
            self.assertIn('launchctl asuser "$uid"', script)
            self.assertIn('sudo -n -H -u "#$uid"', script)
        self.assertIn("bootstrap system /Library/LaunchDaemons/app.diskbridge.direct.access.plist", post)
        for name in ("welcome.html", "conclusion.html"):
            info = (direct.HERE / "Resources/zh-Hans.lproj" / name).read_text()
            self.assertIn("登录时", info)
            self.assertIn("Spotlight", info)

    def test_removal_uses_the_verified_app_for_the_console_user(self):
        # Run only the control flow before deletion. Record launchctl arguments
        # instead of changing the real login item or launching an application.
        script = (direct.HERE / "install/remove").read_text().split("# REMOVE_CONTENTS", 1)[0]
        script = script.replace("/usr/bin/pgrep", "false").replace("/sbin/mount", "true")
        script = script.replace("/usr/bin/stat -f %u /dev/console", 'echo "$TEST_UID"')
        script = script.replace("/bin/launchctl", "record_launchctl")
        self.assertNotIn("/bin/rm", script)
        self.assertNotIn("/bin/launchctl", script)
        hook = """
record_launchctl() {
    case "$1" in
        print) [ "$2" = "gui/$TEST_UID" ] ;;
        asuser) printf '%s\\n' "$@"; return "$TEST_RESULT" ;;
        bootout) stopped=true ;;
        *) exit 90 ;;
    esac
}
"""
        expected = ["asuser", "501", "/usr/bin/sudo", "-n", "-H", "-u", "#501", "--",
                    "/" + str(direct.MENU_BINARY), "--diskbridge-unregister-login"]
        for uid, status, calls in [(501, 0, expected), (0, 0, []), (501, 23, expected)]:
            with self.subTest(uid=uid, status=status):
                r = subprocess.run(["/bin/sh", "-s", "--", "test.pkg", "/", "/"],
                                   input=hook + script + '\n[ "$stopped" = true ]\necho ready-to-remove\n', text=True,
                                   env={"TEST_UID": str(uid), "TEST_RESULT": str(status)},
                                   capture_output=True, timeout=10)
                self.assertEqual(r.returncode, status, r.stderr)
                after = [] if status else ["ready-to-remove"]
                self.assertEqual(r.stdout.splitlines(), calls + after)

    def test_retire_only_a_pinned_old_agent(self):
        for old in (direct.MENU, direct.LEGACY_MENU):
            agent = direct.AGENT
            files = {old / "Contents/Info.plist": "a" * 64, agent: "c" * 64, direct.DAEMON: "d" * 64}
            text = direct.postinstall(files)
            self.assertIn("c" * 64, text)
            remove = "/bin/rm -f /" + str(agent)
            self.assertEqual(text.count(remove), 1)
            self.assertLess(text.index("c" * 64), text.index(remove))
            self.assertLess(text.index(remove), text.index('/usr/bin/open'))
            self.assertNotIn('rm -f /' + str(direct.DAEMON), text)
            fresh = direct.postinstall({old / "Contents/Info.plist": "a" * 64})
            self.assertNotIn(str(agent), fresh)

    @unittest.skipUnless(os.uname().sysname == "Darwin", "uses the macOS stat syntax")
    def test_legacy_login_guard_on_disposable_files(self):
        data = b"legacy login fixture"
        digest = hashlib.sha256(data).hexdigest()
        with tempfile.TemporaryDirectory() as td:
            directory = Path(td) / direct.AGENT.parent
            directory.mkdir(parents=True)
            fixture = Path(td) / direct.AGENT
            # Evaluate just the generated guard. Both paths point into this
            # temporary directory and the removal is replaced with a marker.
            prefix = "agent=/" + str(direct.AGENT)
            block = direct.postinstall({direct.AGENT: digest}).split(prefix, 1)[1].split("\nfi\n", 1)[0]
            block = prefix + block + "\nfi\n"
            block = block.replace("/bin/rm -f /" + str(direct.AGENT), "echo retire")
            block = block.replace("/Library/LaunchAgents", shlex.quote(str(directory)))
            self.assertNotIn("rm -", block)
            self.assertNotIn("launchctl", block)
            self.assertNotIn("/usr/bin/open", block)
            self.assertIn('-eq 0 ]', block)

            def guard(owner=os.getuid()):
                script = block.replace("-eq 0 ]", f"-eq {owner} ]")
                outcome = subprocess.run(["/bin/sh", "-eu"], input=script, text=True, capture_output=True)
                return outcome.returncode, outcome.stdout.strip()

            self.assertEqual(guard(), (0, ""))  # PackageKit already cleaned it
            fixture.write_bytes(data)
            self.assertEqual(guard(), (0, "retire"))
            self.assertEqual(guard(os.getuid() + 1), (1, ""))
            fixture.write_bytes(b"foreign item")
            self.assertEqual(guard(), (1, ""))
            target = Path(td) / "unchanged"
            fixture.rename(target)
            target.write_bytes(data)
            fixture.symlink_to(target)
            self.assertEqual(guard(), (1, ""))
            self.assertEqual(target.read_bytes(), data)
            target.rename(target.with_suffix(".moved"))
            self.assertEqual(guard(), (1, ""))  # dangling symlink

    def test_old_menu_executable_maps_to_new_payload(self):
        new = direct.MENU / "Contents/MacOS/Disk Bridge"
        self.assertEqual(direct.MENU_BINARY, new)
        for menu in (direct.LEGACY_MENU, direct.MENU):
            self.assertEqual(direct.current_path(menu / "Contents/MacOS/DiskBridgeDirect"), new)
            self.assertEqual(direct.current_path(menu / "Contents/Info.plist"), direct.MENU / "Contents/Info.plist")
        self.assertEqual(direct.current_path(new), new)
        self.assertIn("/" + str(new), (direct.HERE / "Peer.hpp").read_text())
        for script in ("upgrade", "remove"):
            self.assertIn("(Disk Bridge|DiskBridgeDirect)", (direct.HERE / "install" / script).read_text())

    def test_explain_permissions_before_and_after_copy(self):
        labels = {
            "zh-Hans": ("完全磁盘访问", "验证权限", "完成并启用", "移除 Disk Bridge", "稍后设置"),
            "zh-Hant": ("完全取用磁碟", "驗證權限", "完成並啟用", "移除 Disk Bridge", "稍後設定"),
            "en": ("Full Disk Access", "Verify Access", "Finish & Enable", "Remove Disk Bridge", "Set Up Later"),
        }
        self.assertEqual(set(direct.LANGUAGES), set(labels))
        for locale, (access, verify, finish, title, later) in labels.items():
            folder = direct.HERE / "Resources" / (locale + ".lproj")
            for page in ("welcome", "conclusion", "remove", "removed"):
                body = html_tools.unescape((folder / (page + ".html")).read_text())
                self.assertIn(f'lang="{locale}"', body)
                for forbidden in ("<script", "https:", "href=", "PRIVATE", "Bench"):
                    self.assertNotIn(forbidden, body)
                for expected in ("Disk Bridge", "DiskBridge Access"):
                    self.assertIn(expected, body)
                if page in ("welcome", "conclusion"):
                    for phrase in (access, verify, finish, later, "Spotlight", "NTFS"):
                        self.assertIn(phrase, body)
                else:
                    self.assertNotIn(finish, body)
                if locale == "en":
                    self.assertNotRegex(body, r"[\u4e00-\u9fff]")
            self.assertEqual(direct.read_strings(folder / "Localizable.strings")["Remove Disk Bridge"], title)

    def test_system_permission_prompts_match_all_three_locales(self):
        prompts = set()
        for locale in direct.LANGUAGES:
            info = direct.privacy_text(locale)
            self.assertEqual(set(info), {"NSRemovableVolumesUsageDescription", "NSNetworkVolumesUsageDescription"})
            self.assertIn("NTFS", info["NSRemovableVolumesUsageDescription"])
            self.assertTrue(all(len(value.strip()) > 10 for value in info.values()))
            prompts.add(tuple(sorted(info.items())))
        self.assertEqual(len(prompts), 3)

    def test_only_localization_files_may_be_added_during_upgrade(self):
        base = {direct.MENU_BINARY, direct.WORKER, direct.DAEMON}
        languages = {a / "Contents/Resources" / (l + ".lproj") / "InfoPlist.strings"
                     for a in (direct.MENU, direct.ACCESS) for l in ("en", "zh-Hans", "zh-Hant")}
        current = base | languages
        for before, number in [(base | {direct.AGENT}, 49), (base, 50), (current, 51)]:
            self.assertTrue(direct.compatible_paths(before, current, number))
            for extra in (direct.MENU / "Contents/MacOS/other",
                          direct.ACCESS / "Contents/Resources/en.lproj/other.strings"):
                self.assertFalse(direct.compatible_paths(before | {extra}, current, number))
                self.assertFalse(direct.compatible_paths(before, current | {extra}, number))
            self.assertFalse(direct.compatible_paths(before, current - {next(iter(languages))}, number))
        self.assertFalse(direct.compatible_paths(current - {next(iter(languages))}, current, 51))
        self.assertFalse(direct.compatible_paths(current, current, 50))

    def test_user_facing_direct_code_keeps_translations_in_the_catalog(self):
        for path in direct.HERE.glob("*.swift"):
            if path.name in {"Strings.swift", "LanguagePicker.swift"}:
                continue
            with self.subTest(source=path):
                self.assertNotRegex(path.read_text(), r"[\u4e00-\u9fff]")
        for path in (direct.HERE / "Strings.swift", direct.ROOT / "macos/Menu/Language.swift"):
            rows = re.findall(r'static let (\w+) = Self\("([^"]+)", "([^"]+)", "([^"]+)"\)', path.read_text())
            self.assertGreater(len(rows), 20)
            for key, simplified, traditional, english in rows:
                with self.subTest(key=key):
                    self.assertNotRegex(english, r"[\u4e00-\u9fff]")
                    for word in ("NTFS", "DiskBridge Access", "Disk Bridge", "GiB", "Spotlight"):
                        self.assertEqual(word in simplified, word in english)
                        self.assertEqual(word in simplified, word in traditional)

    def test_expanding_scope_requires_a_private_local_migration(self):
        for private in (True, False):
            self.assertTrue(direct.allowed_update(private, private, "48", False))
            self.assertFalse(direct.allowed_update(private, private, "48", True))
        self.assertTrue(direct.allowed_update(True, False, "48", True))
        for old, new, number, flag in (
            (True, False, "48", False), (True, False, "47", True),
            (False, True, "48", True), (False, True, "48", False),
            (None, False, "48", True), (1, False, "48", True)
        ):
            self.assertFalse(direct.allowed_update(old, new, number, flag))

    def test_public_artifact_name_is_stable_for_downloads(self):
        name = direct.artifact_name(False, False, False)
        self.assertRegex(name, r"^DiskBridge-[0-9.]+-[0-9]+-mac-(arm64|x86_64)$")
        self.assertNotIn("PRIVATE", name)
        self.assertIn("PRIVATE", direct.artifact_name(False, True, True))
        self.assertIn("PRIVATE", direct.artifact_name(True, True, False))

    def test_pinned_migration(self):
        for menu in (direct.LEGACY_MENU, direct.MENU):
            files = {menu / "Contents/Info.plist": "a" * 64, direct.ACCESS / "Contents/Info.plist": "b" * 64,
                     direct.AGENT: "c" * 64, direct.DAEMON: "d" * 64}
            pre = direct.upgrade(files, "0.4.0.44")
            post = direct.postinstall(files)
            self.assertNotIn("rm -", pre)
            self.assertNotIn("rm -r", post)
            self.assertNotIn("unmount", post)
            self.assertEqual(pre.count("/usr/bin/shasum"), 4)
            for script in (pre, post):
                subprocess.run(["/bin/sh", "-n"], input=script.encode(), check=True)
            post = post.replace("/bin/rm -f /" + str(direct.AGENT), "")
            if menu == direct.MENU:
                self.assertNotIn("/bin/rm", post)
                continue
            self.assertIn("Disk Bridge.app", pre)
            self.assertIn("a" * 64, post)
            self.assertNotIn("b" * 64, post)
            removed = [s for s in post.splitlines() if s.startswith("/bin/rm")]
            self.assertTrue(removed)
            self.assertTrue(all(str(menu) in s for s in removed))
            self.assertLess(post.index("--verify"), post.index("/bin/rm"))
            self.assertLess(post.index("a" * 64), post.index("/bin/rm"))

    def test_bundle_inventory_works_before_and_after_login_migration(self):
        # The catalog counts two .app bundles, never the external plists.
        files = {direct.MENU / "Contents/Info.plist": "a" * 64,
                 direct.ACCESS / "Contents/Info.plist": "b" * 64, direct.DAEMON: "d" * 64}
        for legacy in (True, False):
            old = {**files, direct.AGENT: "c" * 64} if legacy else files
            pre = direct.upgrade(old, "0.4.0.49" if legacy else "0.4.0.50")
            self.assertIn('/usr/bin/wc -l)" -eq 6 ]', pre)
            self.assertEqual('"gui/$uid/app.diskbridge.direct.menu"' in pre, legacy)
            self.assertEqual("[ ! -e '/" + str(direct.AGENT) + "' ]" in pre, not legacy)
            subprocess.run(["/bin/sh", "-n"], input=pre.encode(), check=True)


if __name__ == "__main__":
    unittest.main()
