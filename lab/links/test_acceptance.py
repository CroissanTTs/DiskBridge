"""No physical devices. Test admission and evidence validation on synthetic records."""

import copy
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import acceptance as a


class Admission(unittest.TestCase):
    def setUp(self):
        self.state = {
            "bus": "USB",
            "driver": "diskbridgentfs",
            "driverVersion": "0.3.0",
            "ready": True,
            "link": {"mbps": 10000},
            "original": True,
            "layoutHash": "layout",
            "model": "Mac",
            "os": "26",
            "disk": "disk88",
            "token": "bound",
            "partitionBytes": 255693160448,
            "volumes": {
                key: {
                    "device": "disk88s3" if key == "NTFS" else "disk89s1",
                    "path": "/Volumes/DB-" + key,
                    "stDev": i,
                    "freeBytes": 100 * 2**30,
                }
                for i, key in enumerate(("NTFS", "APFS"))
            },
        }
        self.state["volumes"]["NTFS"]["sessionSHA256"] = "old-session"

    def test_identity_and_approval(self):
        a.admit(self.state, "bound", False)
        for field, value in [
            ("bus", "Unknown"),
            ("driver", "ntfs"),
            ("ready", False),
            ("original", False),
            ("link", {"mbps": 480}),
            ("token", "other"),
        ]:
            with self.assertRaises(ValueError):
                a.admit({**self.state, field: value}, "bound", False)
        s = copy.deepcopy(self.state)
        s["volumes"]["NTFS"]["freeBytes"] = 2**30
        with self.assertRaises(ValueError):
            a.admit(s, "bound", False)
        with self.assertRaises(ValueError):
            a.match_reopen(self.state, self.state)
        s = copy.deepcopy(self.state)
        s["volumes"]["NTFS"]["sessionSHA256"] = "new-session"
        s["token"] = "new"
        a.match_reopen(self.state, s)
        for field, value in [
            ("driverVersion", "changed"),
            ("layoutHash", "another"),
            ("ready", False),
            ("disk", "disk1"),
        ]:
            with self.assertRaises(ValueError):
                a.match_reopen(self.state, {**s, field: value})

    def test_read_only_default(self):
        with (
            patch.object(a.h, "probe", return_value=self.state),
            patch.object(a, "measure") as start,
            patch.object(a, "remount") as change,
        ):
            a.main([])
            start.assert_not_called()
            change.assert_not_called()

    def test_isolation(self):
        with tempfile.TemporaryDirectory() as work:
            path = Path(work).resolve()
            state = copy.deepcopy(self.state)
            state["volumes"]["NTFS"].update(path=str(path), stDev=path.stat().st_dev)
            with patch.object(a, "guard") as guard:
                with self.assertRaises(ValueError):
                    with a.owned(state, "NTFS", "../other", True):
                        pass
                tag = "DiskBridge-Speed-" + "a" * 24 + ".noindex"
                (path / tag).symlink_to(path)
                with self.assertRaises(OSError):
                    with a.owned(state, "NTFS", tag):
                        pass
                with self.assertRaises(FileExistsError):
                    with a.owned(state, "NTFS", tag, True):
                        pass
                self.assertTrue((path / tag).is_symlink())
                guard.assert_called()


if __name__ == "__main__":
    unittest.main()
