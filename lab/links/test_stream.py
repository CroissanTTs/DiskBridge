"""File-only tests for the sustained sequential benchmark and release criteria."""

import hashlib
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import bench as b
from stream import aggregate, write_stream, read_stream


class Sequencing(unittest.TestCase):
    def test_distinct_limits_and_evidence(self):
        def pair(write, read, apwrite=1000, apread=1000):
            return [
                dict(
                    fs=fs,
                    round=index,
                    write=w,
                    read=r,
                    verified=True,
                    fullSync="ok",
                    readNoCache="ok",
                    writeNoCache="ok",
                    bytes=1073741824,
                    sha256=hashlib.sha256(str(index).encode()).hexdigest(),
                    writeSeconds=1073741824 / 1e6 / w,
                    readSeconds=1073741824 / 1e6 / r,
                )
                for index in range(1, 5)
                for fs, w, r in [("NTFS", write, read), ("APFS", apwrite, apread)]
            ]

        for args, expected in [
            ((800, 930), False),
            ((801, 800), False),
            ((805, 810), True),
            ((830, 830, 1050, 1050), False),
            ((840, 840, 1050, 1050), False),
            ((841, 841, 1050, 1050), True),
            ((790, 790, 790, 790), False),
        ]:
            self.assertEqual(aggregate(pair(*args))["pass"], expected)
        for key, value in [
            ("verified", False),
            ("fullSync", "ENOTSUP"),
            ("readNoCache", "EINVAL"),
            ("writeNoCache", "ENOTTY"),
            ("sha256", "0" * 64),
            ("writeSeconds", 1.0),
            ("read", float("nan")),
            ("round", 5),
            ("bytes", 0),
        ]:
            events = pair(930, 920)
            events[0][key] = value
            with self.assertRaises(ValueError):
                aggregate(events)
        with self.assertRaises(ValueError):
            aggregate(pair(930, 940)[:-2])

    def test_short_tail_and_tampering(self):
        with tempfile.TemporaryDirectory() as folder, b.folder(Path(folder).resolve()) as d:
            data = os.urandom(2**20 + 43)
            digest = hashlib.sha256(data).hexdigest()
            row = write_stream(d, "source.bin", memoryview(data), 65536)
            self.assertEqual(row["bytes"], len(data))
            self.assertTrue(0 <= row["flushSeconds"] <= row["writeSeconds"])
            with self.assertRaises(FileExistsError):
                write_stream(d, "source.bin", memoryview(data), 65536)
            out = memoryview(bytearray(len(data)))
            read, stamp = read_stream(d, "source.bin", out, 65536, digest)
            self.assertTrue(read["verified"])
            self.assertEqual(out, data)
            self.assertEqual(read["sha256"], digest)
            with (d.path / "source.bin").open("r+b") as f:
                f.write(bytes([data[0] ^ 1]))
            with self.assertRaises(ValueError):
                read_stream(d, "source.bin", out, 65536, digest)
            with self.assertRaises(ValueError):
                d.remove("source.bin", stamp)
            self.assertTrue((d.path / "source.bin").is_file())

    def test_no_ack_on_sync_failure(self):
        with tempfile.TemporaryDirectory() as folder, b.folder(Path(folder).resolve()) as d:
            with patch("stream.os.fsync", side_effect=OSError("full")):
                with self.assertRaises(OSError):
                    write_stream(d, "failure.bin", memoryview(b"x" * 4096), 4096)
            with self.assertRaises(ValueError):
                write_stream(d, "../bad", memoryview(b"xx"), 4096)
            self.assertTrue((d.path / "failure.bin").exists())


if __name__ == "__main__":
    unittest.main()
