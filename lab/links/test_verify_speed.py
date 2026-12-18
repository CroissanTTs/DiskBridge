"""Regression checks for integrity, timing and driver telemetry."""

import copy
import hashlib
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
import json

import bench
import stream
import verify_speed as verify


def example():
    times = {
        name: f"2026-12-17T02:0{index}:00+00:00"
        for index, name in enumerate(
            ("started", "written", "remount", "verified", "ended")
        )
    }
    rows = []
    n = bench.LENGTH
    for i in range(1, 5):
        for fs in bench.FILESYSTEMS[:: 1 if i % 2 else -1]:
            t = 1.2 if fs == "NTFS" else 1.1
            w = dict(
                writeRequests=1024,
                writeBytes=n,
                streamed=n,
                stored=4096,
                barriers=8,
                deviceWrites=1025,
                deviceWriteBytes=n + 4096,
            )
            r = dict(
                readRequests=1024,
                readBytes=n,
                speculative=n - 65536,
                directBytes=65536,
                hits=n - 65536,
                deviceReads=1025,
                deviceReadBytes=n,
            )
            rows.append(
                dict(
                    fs=fs,
                    round=i,
                    bytes=n,
                    blockSize=bench.BLOCK,
                    verified=True,
                    fullSync="ok",
                    writeNoCache="ok",
                    readNoCache="ok",
                    sha256=hashlib.sha256(str(i).encode()).hexdigest(),
                    readSeconds=t,
                    writeSeconds=t,
                    flushSeconds=0.01,
                    read=bench.rate(n, t),
                    write=bench.rate(n, t),
                    writeStats=w if fs == "NTFS" else {},
                    readStats=r if fs == "NTFS" else {},
                )
            )
    return dict(
        version="0.3.0",
        device="Mac",
        os="26",
        link=10000,
        rounds=4,
        block=bench.BLOCK,
        length=n,
        sets=list(bench.FILESYSTEMS),
        trials=rows,
        clean=True,
        summary=stream.aggregate(rows),
        **times,
    )


class Review(unittest.TestCase):
    def test_accepts_measured_pass_and_reports_honest_failure(self):
        e = example()
        self.assertTrue(verify.review(e)["pass"])
        for row in e["trials"]:
            if row["fs"] == "NTFS":
                row.update(writeSeconds=1.75, write=bench.rate(bench.LENGTH, 1.75))
        with self.assertRaises(ValueError):
            verify.review(e)
        e["summary"] = stream.aggregate(e["trials"])
        self.assertFalse(verify.review(e)["pass"])

    def test_refuses_incomplete_or_impossible_measurements(self):
        e = example()
        for k, x in [
            ("clean", False),
            ("link", 480),
            ("rounds", 3),
            ("length", 1),
            ("remount", e["started"]),
            ("started", e["written"]),
            ("block", 1024),
        ]:
            with self.subTest(k=k), self.assertRaises(ValueError):
                verify.review({**e, k: x})
        for k, x in [
            ("readStats", {}),
            ("writeStats", {}),
            ("blockSize", 1024),
            ("flushSeconds", 1.21),
            ("readSeconds", float("inf")),
            ("readNoCache", "failed"),
            ("round", True),
        ]:
            changed = copy.deepcopy(e)
            changed["trials"][0][k] = x
            with self.subTest(k=k), self.assertRaises(ValueError):
                verify.review(changed)
        for phase, k, x in [
            ("read", "retries", 1),
            ("read", "readBytes", 0),
            ("read", "directBytes", -1),
            ("read", "deviceReadBytes", 0),
            ("read", "deviceReads", 0),
            ("read", "speculative", 0),
            ("read", "hits", 0),
            ("write", "deviceWrites", 0),
            ("write", "stored", 0),
            ("write", "deviceWriteBytes", 1),
            ("write", "streamed", 0),
            ("write", "writeBytes", 0),
            ("write", "barriers", 0),
            ("write", "deviceWriteBytes", False),
        ]:
            changed = copy.deepcopy(e)
            changed["trials"][0][phase + "Stats"][k] = x
            with self.subTest(k=k), self.assertRaises(ValueError):
                verify.review(changed)
        e["trials"][0].update(read=bench.rate(bench.LENGTH, 0.5), readSeconds=0.5)
        e["summary"] = stream.aggregate(e["trials"])
        with self.assertRaises(ValueError):
            verify.review(e)

    def test_rejects_duplicate_json_keys_and_wrong_checksum(self):
        with TemporaryDirectory() as tmp:
            p = Path(tmp) / "result.json"
            p.write_text(json.dumps(example()))
            checksum = hashlib.sha256(p.read_bytes()).hexdigest()
            self.assertTrue(verify.load(p, checksum)["pass"])
            with self.assertRaises(ValueError):
                verify.load(p, "0" * 64)
            p.write_text('{"link":480,' + p.read_text()[1:])
            with self.assertRaises(ValueError):
                verify.load(p)


if __name__ == "__main__":
    unittest.main()
