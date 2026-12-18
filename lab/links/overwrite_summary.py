"""Recompute the public overwrite table offline. Never opens a device."""
from pathlib import Path
import json
import math
from statistics import median


def summary(evidence):
    if (evidence["build"], evidence["blockBytes"]) != (36, 4194304):
        raise ValueError("Unexpected driver or request size")
    expected = {(1024, False): 4, (1024, True): 4, (32, False): 6, (32, True): 3}
    result = []
    for row in evidence["pairs"]:
        size, remount = row["bytes"], row["remount"]
        key = (size // 2**20, remount)
        if type(remount) is not bool or key not in expected or size % 2**20:
            raise ValueError("Unexpected or duplicate workload")
        count = expected.pop(key)
        output = {"sizeMiB": key[0], "remount": remount, "runs": count}
        for fs in ("NTFS", "APFS"):
            trials = row[fs]
            if len(trials) != count:
                raise ValueError("Missing repetitions")
            for sample in trials:
                if not all(math.isfinite(t) and t >= 0 for t in sample.values()):
                    raise ValueError("Invalid duration")
                if not remount:
                    total = sum(sample[k] for k in ("submitMs", "fsyncMs", "fullSyncAndCloseMs"))
                    if abs(total - sample["writeSeconds"] * 1000) > 0.001:
                        raise ValueError("Sync time not accounted for")
            for op in ("write", "read"):
                times = [t[op + "Seconds"] for t in trials]
                if min(times) <= 0:
                    raise ValueError("Nonpositive duration")
                output[fs + op] = median(size / seconds / 1e6 for seconds in times)
        output["meetsTarget"] = all(
            output["NTFS" + op] > max(800, 0.8 * output["APFS" + op]) for op in ("write", "read")
        )
        result.append(output)
    if expected:
        raise ValueError("Incomplete results")
    return result


if __name__ == "__main__":
    report = Path(__file__).resolve().parents[2] / "docs/bench/overwrite-36.json"
    print("MiB  remount  runs  NTFS-write  APFS-write  NTFS-read  APFS-read   target")
    for row in summary(json.loads(report.read_text(encoding="utf-8"))):
        print(("{sizeMiB:4}  {remount!s:7}  {runs:4}  {NTFSwrite:10.1f}  {APFSwrite:10.1f}  "
               "{NTFSread:9.1f}  {APFSread:9.1f}   {meetsTarget!s}").format(**row))
