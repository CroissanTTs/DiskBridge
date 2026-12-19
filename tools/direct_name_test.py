# SPDX-License-Identifier: MIT
"""Build-time policy checks. These tests never run an installer."""
import subprocess
import unittest
from pathlib import Path
import direct


class Naming(unittest.TestCase):
    def test_consistent_destination(self):
        self.assertEqual(direct.MENU, Path("Applications/Disk Bridge.app"))
        self.assertIn(direct.MENU, direct.WORKER.parents)
        for name in ("Peer.hpp", "install/postinstall", "install/preinstall"):
            self.assertIn("/" + str(direct.MENU), (direct.HERE / name).read_text())
        for name in ("QuickPanel.swift", "Tray.swift", "Connection.swift"):
            text = (direct.HERE / name).read_text()
            self.assertNotIn("盘桥", text)
            self.assertNotIn("DiskBridge Direct", text)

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
        for page in ("welcome.html", "conclusion.html"):
            html = (direct.HERE / "installer" / page).read_text()
            for expected in ("Disk Bridge", "DiskBridge Access", "完全磁盘访问", "验证权限", "完成并启用"):
                self.assertIn(expected, html)
            self.assertNotIn("<script", html)
            self.assertNotIn("https:", html)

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


if __name__ == "__main__":
    unittest.main()
