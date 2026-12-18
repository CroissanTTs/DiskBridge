"""The public sample source is local, bounded, hashed and independent of Mac signing."""

import hashlib
import io
from pathlib import Path, PurePosixPath
from tempfile import TemporaryDirectory
from unittest import TestCase, main
from zipfile import ZipFile

import fixtures


def archive(extra=None):
    data = io.BytesIO()
    with ZipFile(data, "w") as z:
        z.writestr("data/", b"")
        z.writestr("data/空目录/", b"")
        for i in range(52):
            suffix = [".jpg", ".mov", ".docx", ".xlsx", ".sqlite3"][i] if i < 5 else ".bin"
            z.writestr(f"data/file-{i}{suffix}", bytes(10000))
        if extra:
            z.writestr(extra, b"test")
    return data.getvalue()


class FixtureTests(TestCase):
    def test_archive_and_bad_paths(self):
        blob = archive()
        dirs, files = fixtures.read(blob, hashlib.sha256(blob).hexdigest())
        self.assertIn(PurePosixPath("data/空目录"), dirs)
        self.assertEqual(len(files), 52)
        with self.assertRaises(ValueError):
            fixtures.read(blob, "0" * 64)
        for key in ("metadata", "data/../../escape", "data/a\\b", "data/b//c", "data/./f", "data/../d"):
            bad = archive(key)
            with self.subTest(key=key), self.assertRaises(ValueError):
                fixtures.read(bad, hashlib.sha256(bad).hexdigest())

    def test_archive_selection_is_fail_closed(self):
        with TemporaryDirectory() as tmp:
            project = Path(tmp).resolve()
            with self.assertRaisesRegex(ValueError, "generate_media"):
                fixtures.select(project)
            target = project / ".runtime/fixtures"
            target.mkdir(parents=True)
            data = archive()
            path = target / "media.zip"
            path.write_bytes(data)
            with self.assertRaises(ValueError):
                fixtures.select(project)
            digest = hashlib.sha256(data).hexdigest()
            (target / "media.sha256").write_text(digest + "\n")
            self.assertEqual(fixtures.select(project), (path, digest, False))
            local = project / fixtures.ORIGINAL
            local.parent.mkdir(parents=True)
            local.write_bytes(data)
            self.assertEqual(fixtures.select(project), (local, fixtures.HISTORIC_SHA, True))
            with self.assertRaises(ValueError):
                fixtures.originals(project)


if __name__ == "__main__":
    main()
