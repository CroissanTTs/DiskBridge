"""Run only on the local, anonymous measurement file, never a mounted drive."""

from statistics import median

from scorecard import historical_overwrites, load, summarize


def main():
    if not __debug__:
        raise RuntimeError("enable assertions to test the scorecard")
    records = load()
    historic = historical_overwrites()
    medians = {
        fmt: [median(trials) for trials in groups.values()] for fmt, groups in historic.items()
    }
    assert medians["APFS"] == [954.3012, 964.7171, 969.8592]
    assert medians["NTFS39"] == [971.3087, 963.331, 969.1422]
    assert medians["NTFS38"] == [938.1614, 448.2077, 456.2233]
    assert median(v for group in historic["NTFS39"].values() for v in group) == 967.5061
    scores = summarize(records)
    assert [(s.name, s.faster) for s in scores] == [("initial", 7), ("revised", 9)]
    assert [round(s.low, 1) for s in scores] == [763.8, 841.9]
    assert round(scores[1].median, 1) == 871.5
    assert round(scores[1].peak, 1) == 201.3
    bad = [records[:-1], records + [records[0]]]
    bad.append([*records[:-1], {k: v for k, v in records[-1].items() if k != "verified"}])
    for edit in [
        {"unexpected": "extra"},
        {"operation": None},
        {"sha256": records[-2]["sha256"], "remounted_sha256": records[-2]["sha256"]},
        {"verified": "0"},
        {"same_file": "0"},
        {"fullsync_errno": "5"},
        {"write_nocache_errno": "22"},
        {"read_nocache_errno": "22"},
        {"operation": "new"},
        {"trial": "1"},
        {"write_ns": "0"},
        {"read_MB_s": "nan"},
        {"write_MB_s": "9999"},
        {"remounted_sha256": ""},
        {"sha256": "0" * 64, "remounted_sha256": "0" * 64},
        {"commits": "0"},
        {"profile": "9"},
        {"max_pwrite_ms": "nan"},
        {"commit_ms": "inf"},
    ]:
        bad.append([*records[:-1], {**records[-1], **edit}])
    for corrupt in bad:
        try:
            summarize(corrupt)
        except ValueError:
            continue
        raise AssertionError("inconsistent benchmark accepted")
    boundary = records[-1].copy()
    boundary.update(write_MB_s="800", write_ns=str(int(boundary["file_bytes"]) * 5 // 4))
    assert summarize([*records[:-1], boundary])[1].faster == 8
    print("PASS both runs, invalid summaries refused and 800.0 excluded from passes")


if __name__ == "__main__":
    main()
