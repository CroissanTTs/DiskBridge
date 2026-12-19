"""Rename-over-existing when the device cannot complete synchronization."""

from check import Client, blob, finish, mounted, sample, session
from durable import edit, send_group
from live import prep, remove_fixture
from outcome import MARKER


def case(root, disk, mode):
    with session(root, mode):
        c = Client(root)
        prior = edit(c, c.lookup(c.root, "old.bin"))
        version = prior[:16384] + MARKER + prior[16384 + len(MARKER) :]
        for name in ("new.bin", "backup-test.bin"):
            tmp = c.make(c.root, name)
            send_group(c, tmp, [(0, version, 0)])
            assert c.read(tmp, 0, 131072) == version
        # Another rename must not arm the simulated error.
        c.call(14, blob(c.root) + blob("backup-test.bin") + blob(c.root) + blob("renamed.bin"))
        c.call(14, blob(c.root) + blob("new.bin") + blob(c.root) + blob("old.bin"), wants=5)
        c.call(12, blob(c.root) + blob("old.bin"), wants=5)
        c.close()
    with session(root, "client"):
        c = Client(root)
        assert c.read(c.lookup(c.root, "old.bin"), 0, 131072) == prior
        c.close()
    finish(root, disk, {"old.bin": prior, "new.bin": version, "renamed.bin": version})
    print("PASS", mode, "failed RENAME reported, original and separate draft preserved")


if __name__ == "__main__":
    for test in ("replace1", "replace2"):
        root = prep()
        try:
            case(root, sample(root), test)
        finally:
            if not mounted(root):
                remove_fixture(root)
