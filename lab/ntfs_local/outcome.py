"""Check the application-visible result independently of throughput and old-file recovery."""

import errno
import math
import re

SIZES = (1024, 2048, 3800)

MARKER = b"DBProof-synthetic-sync-failure-end"


def fault_verdict(rows):
    hits = [r for r in rows if "fault" in r]
    if len(hits) != 1:
        return False, "missing or duplicate error injection result"
    row = hits[0]
    if row.get("fault") != "synthetic commit at last edit":
        return False, "unexpected error injection marker"
    ops = ("writeError", "fsyncError", "fullSyncError", "closeError")
    if any(type(row.get(k)) is not int for k in ("written", *ops)):
        return False, "incomplete error injection result"
    if row["written"] == len(MARKER) and not any(row[k] for k in ops):
        return False, "silent success despite a failed commit"
    if row["written"] == -1 and row["writeError"] == errno.EIO:
        return True, "pwrite returned EIO"
    if row["written"] == len(MARKER) and not row["writeError"] and row["fsyncError"] == errno.EIO:
        return True, "fsync returned EIO"
    return False, "pwrite and ordinary fsync must expose the injected I/O error"


def verified_trials(rows):
    """Require the complete mounted run, including the untimed file checks."""
    if not __debug__:
        raise RuntimeError("enable Python assertions for validation")
    assert not any("abort" in r or "failed" in r for r in rows)
    assert fault_verdict(rows)[0] and "fault" in rows[-2] and rows[-1] == {"ok": "end"}
    return file_trials(rows)


def file_trials(rows):
    if not __debug__:
        raise RuntimeError("enable Python assertions for validation")
    assert not any("abort" in r or "failed" in r for r in rows)
    assert rows[-1] == {"ok": "end"}
    assert [r.get("ok") for r in rows[:7]] == [
        "selected exact test directory",
        "mount identity verified",
        "original file modified across a 4 KiB boundary",
        "Foundation atomic save",
        "POSIX rename replacement",
        "enumeration and remove",
        "second open excluded by local flock",
    ]
    formal = [r for r in rows if "operation" in r and not r.get("pilot")]
    assert len(formal) == len(SIZES) * 4 and len({r["profile"] for r in formal}) == 1
    result = {}
    previous_end = 0
    for n, size in enumerate(SIZES):
        series = formal[4 * n : 4 * n + 4]
        assert [(r["operation"], r["trial"]) for r in series] == [
            ("new", 1),
            ("overwrite", 1),
            ("overwrite", 2),
            ("overwrite", 3),
        ]
        assert len({r["inode"] for r in series}) == 1 and series[0]["inode"] > 0
        assert len({r["sha256"] for r in series}) == 4
        for r in series:
            assert r["MiB"] == size and r["verified"] is True and r["sameFile"] is True
            assert r["fullSync"] == r["readNoCache"] == r["writeNoCache"] == 0
            assert re.fullmatch("[a-f0-9]{64}", r["sha256"])
            start, end = r["writeStart"], r["writeEnd"]
            assert previous_end < start < end and r["readSec"] > 0
            previous_end = end
            assert math.isclose(r["writeSec"], (end - start) / 1e9)
            assert math.isclose(r["writeMBs"], size * 2**20 * 1000 / (end - start))
            assert math.isclose(r["readMBs"], size * 2**20 / 1e6 / r["readSec"])
        result[size] = series
    assert len({series[0]["inode"] for series in result.values()}) == len(SIZES)
    return result


def target_met(trials):
    return tuple(trials) == SIZES and all(
        len(series) == 4 and min(r["writeMBs"] for r in series[1:]) > 800
        for series in trials.values()
    )


def verify_archive(rows, service):
    """Cross-check the saved app data, independent reader and reported threshold."""
    trials = verified_trials(rows)
    assert recovery_evidence(rows, service)
    lines = service.splitlines()
    for size, series in trials.items():
        assert lines.count(f"PASS independent {size} MiB final file " + series[-1]["sha256"]) == 1
    verdict = "PASS" if target_met(trials) else "FAIL"
    assert lines.count("PASS mounted integrity and fault handling") == 1
    assert [line for line in lines if line.startswith("Every mounted overwrite")] == [
        "Every mounted overwrite >800 MB/s " + verdict
    ]
    return trials


def verify_external_archive(rows, controller, backend):
    """Validate physical-drive records. Fault injection belongs on a separate fixture."""
    trials = file_trials(rows)
    assert not any("fault" in r for r in rows)
    assert rows[-2] == {"ok": "external subtree finished"}
    assert not any(
        x in controller + backend
        for x in ("Traceback", "Injecting ", "error 5", "Stopped safely:", "Data left unmounted")
    )
    lines = controller.splitlines()
    milestones = [
        "PASS Data safety checks, including real application error delivery on the disposable external file",
        "PASS bound operator, ad hoc only, no signing identity, exact programs",
        "Worker claimed",
        "Worker ready",
        "PASS normal unmount of private test export",
        "PASS clean close and fresh read-only NTFS audit. ",
        "PASS restored normal Data mount and independently rechecked identity",
        *[
            f"PASS remounted {size} MiB {series[-1]['sha256']} overwrite "
            for size, series in trials.items()
        ],
        "PASS rechecked all remounted files, folder and scope marker",
    ]
    cursor = -1
    for prefix in milestones:
        matches = [i for i, line in enumerate(lines) if line.startswith(prefix)]
        assert len(matches) == 1 and matches[0] > cursor, prefix
        cursor = matches[0]
    assert (
        backend.count(
            "PASS read-only admission, matched binding and new Bench subtree, no device writes so far"
        )
        == 1
    )
    assert re.findall(r"\brefused=(\d+)\b", controller + "\n" + backend) == ["0"]
    verdict = "PASS" if target_met(trials) else "FAIL"
    assert lines[cursor + 1 :] == ["Every mounted external overwrite >800 MB/s " + verdict]
    return trials


def recovery_evidence(rows, service):
    files = {r.get("ok"): r["sha256"] for r in rows if "ok" in r and "sha256" in r}
    old = files.get("original file modified across a 4 KiB boundary")
    doc = files.get("Foundation atomic save")
    if not old or not doc:
        return False
    checks = [
        "Injecting a backing image sync error on the controlled edit.",
        "Simulated error reported at barrier 2.",
        "PASS normal unmount",
        "After recovery, old.bin SHA-256 " + old,
        "Independent reader old.bin: 65539 bytes, SHA-256 " + old,
        "Independent reader 工程/文稿.txt: 27 bytes, SHA-256 " + doc,
        "Independent no-action NTFS check passed",
    ]
    return (
        all(service.count(needle) == 1 for needle in checks)
        and ("op 7 error 5" in service or "op 21 error 5" in service)
        and "Traceback" not in service
    )


def test_external_archive(rows):
    # This synthetic transcript never opens the device. A fixture that can
    # inject faults is deliberately distinct from the physical trial.
    app = rows[:-2] + [{"ok": "external subtree finished"}, {"ok": "end"}]
    trials = file_trials(app)
    checks = [
        "PASS Data safety checks, including real application error delivery on the disposable external file",
        "PASS bound operator, ad hoc only, no signing identity, exact programs",
        "Worker claimed",
        "Worker ready",
        "PASS normal unmount of private test export",
        "readBytes=1 confirmed=1 refused=0 largest=1",
        "PASS clean close and fresh read-only NTFS audit. mediaRead=1",
        "PASS restored normal Data mount and independently rechecked identity",
        *[f"PASS remounted {n} MiB {trials[n][-1]['sha256']} overwrite []" for n in SIZES],
        "PASS rechecked all remounted files, folder and scope marker",
        "Every mounted external overwrite >800 MB/s PASS",
    ]
    controller = "\n".join(checks)
    backend = (
        "PASS read-only admission, matched binding and new Bench subtree, no device writes so far\n"
    )
    assert verify_external_archive(app, controller, backend) == trials
    for client, log, trace in [
        *((app, controller.replace(c, ""), backend) for c in checks),
        (app, controller.replace("refused=0", "refused=1"), backend),
        (app, controller.replace(trials[1024][-1]["sha256"], "0" * 64), backend),
        (app, controller + "\nTraceback", backend),
        (app, controller, backend + "op 7 error 5"),
        (rows, controller, backend),
    ]:
        try:
            verify_external_archive(client, log, trace)
        except AssertionError:
            continue
        raise AssertionError("incomplete or contradictory external evidence accepted")
    print(
        "PASS external scorer requires real-drive scope, no injected faults and all remount hashes"
    )


def test_trials(fault):
    # Synthetic logs exercise the validator only. They are never performance data.
    rows = [
        {"ok": name}
        for name in (
            "selected exact test directory",
            "mount identity verified",
            "original file modified across a 4 KiB boundary",
            "Foundation atomic save",
            "POSIX rename replacement",
            "enumeration and remove",
            "second open excluded by local flock",
        )
    ]
    t = 0
    for size in SIZES:
        for j in range(4):
            elapsed = size * 2**20
            rows.append(
                dict(
                    MiB=size,
                    trial=max(1, j),
                    operation="overwrite" if j else "new",
                    verified=True,
                    sameFile=True,
                    profile=2,
                    inode=size,
                    sha256=f"{size + j:064x}",
                    fullSync=0,
                    writeNoCache=0,
                    readNoCache=0,
                    writeStart=t + 1,
                    writeEnd=t + 1 + elapsed,
                    writeSec=elapsed / 1e9,
                    writeMBs=1000.0,
                    readSec=elapsed / 1e9,
                    readMBs=1000.0,
                )
            )
            t += elapsed + 2
    rows.extend([fault, {"ok": "end"}])
    assert target_met(verified_trials(rows))
    test_external_archive(rows)
    last = rows[-3]
    for change in (
        {"inode": 1},
        {"sameFile": False},
        {"verified": False},
        {"fullSync": 5},
        {"pilot": True},
        {"writeStart": 1},
        {"writeMBs": 1001},
        {"trial": 4},
        {"sha256": rows[-4]["sha256"]},
    ):
        try:
            verified_trials([*rows[:-3], {**last, **change}, *rows[-2:]])
        except AssertionError:
            continue
        raise AssertionError("invalid trial accepted")
    # Eight fast overwrites and a single 800.00 MB/s result must fail.
    elapsed = last["MiB"] * 2**20 * 5 // 4
    last.update(writeEnd=last["writeStart"] + elapsed, writeSec=elapsed / 1e9, writeMBs=800.0)
    assert not target_met(verified_trials(rows))
    print("PASS mounted scorer checks all records, stable identity and the strict speed threshold")


if __name__ == "__main__":
    row = dict(
        fault="synthetic commit at last edit",
        written=len(MARKER),
        writeError=0,
        fsyncError=0,
        fullSyncError=0,
        closeError=0,
    )
    assert not fault_verdict([row])[0]
    assert not fault_verdict([row, row])[0] and not fault_verdict([])[0]
    assert not fault_verdict([{**row, "fullSyncError": errno.EIO}])[0]
    assert not fault_verdict([{**row, "closeError": errno.EIO}])[0]
    assert not fault_verdict([{**row, "written": 0}])[0]
    assert fault_verdict([{**row, "fsyncError": errno.EIO}])[0]
    assert fault_verdict([{**row, "written": -1, "writeError": errno.EIO}])[0]
    print("PASS safety scorer rejects false success, absent or late-only errors")
    test_trials({**row, "fsyncError": errno.EIO})
