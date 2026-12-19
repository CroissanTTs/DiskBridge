"""Exercise the exact root handle and both ways of obtaining a parent handle."""

from check import Client, blob, finish, i, mounted, opaque, q, sample, seed, session, word
from live import prep, remove_fixture


def scope(root, disk):
    with session(root, "client"):
        c = Client(root)
        c.call(9, blob(c.root) + blob("OnlyHere") + i(0, 0, 0, 0, 0, 0))
        c.close()
    with session(root, "subtree"):
        c = Client(root)
        assert c.lookup(c.root, ".") == c.root
        assert c.lookup(c.root, "..") == c.root, (
            "LOOKUP returned a parent above the exported directory"
        )
        c.call(3, blob(c.root) + blob("old.bin"), wants=2)
        c.call(3, blob(c.root) + blob("../old.bin"), wants=22)
        data = c.call(17, blob(c.root) + q(0, 0) + i(32768, 32768))
        assert word(data)
        pos = 88 + 8
        for name in (b".", b".."):
            assert word(data[pos:])
            pos += 4 + 8
            assert opaque(data[pos:]) == name
            pos += len(blob(name)) + 8
            assert word(data[pos:]) and word(data[pos + 88 :])
            pos += 88 + 4
            assert opaque(data[pos:]) == c.root, "READDIRPLUS returned an out-of-scope handle"
            pos += len(blob(c.root))
        assert data[pos:] == i(0, 1)
        child = opaque(c.call(9, blob(c.root) + blob("sub") + i(0, 0, 0, 0, 0, 0))[4:])
        assert c.lookup(child, "..") == c.root
        inner = c.make(child, "ok.txt")
        c.write(inner, 0, b"only here")
        assert c.read(inner, 0, 100) == b"only here"
        c.close()
    finish(root, disk, {"old.bin": seed, "OnlyHere/sub/ok.txt": b"only here"})
    print(
        "PASS LOOKUP and READDIRPLUS stay within exported subtree, writes confined, sibling intact"
    )


if __name__ == "__main__":
    root = prep()
    try:
        scope(root, sample(root))
    finally:
        if not mounted(root):
            remove_fixture(root)
