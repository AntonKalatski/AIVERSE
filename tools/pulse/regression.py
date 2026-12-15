"""Fail CI on a material per-lane regression. Exit 2 means the runs are incomparable."""
import argparse
import json
import math
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from survey import snapshot


def read(path):
    if path.is_symlink() or not path.is_file():
        raise ValueError("missing survey")
    with path.open("rb") as stream:
        raw = stream.read(1024 * 1024 + 1)
    if len(raw) > 1024 * 1024:
        raise ValueError("oversized survey")
    return json.loads(raw)


def checked(value):
    if type(value) not in (int, float) or not math.isfinite(value) or value < 0:
        raise ValueError("expected finite nonnegative measurement")
    return value


def validate(data):
    snapshot(data)
    for digest in (data["profileSha256"], data["gameJsonSha256"], data["clientSha256"]):
        if not isinstance(digest, str) or not re.fullmatch("[0-9a-f]{64}", digest):
            raise ValueError("invalid or absent profile, client or project digest")
    if (type(data["map"]) is not int or not 0 <= data["map"] <= 65535
            or not re.fullmatch(r"[1-9][0-9]{0,3}x[1-9][0-9]{0,3}", data["size"])
            or not re.fullmatch(r"[1-9][0-9]{0,19}", data["seed"])):
        raise ValueError("invalid configuration")
    for lane in data["lanes"]:
        if not re.fullmatch("[0-9a-f]{64}", lane["routeSha256"]):
            raise ValueError("invalid route digest")
        for key in ("gpu", "body"):
            count = lane[key + "Samples"]
            if type(count) is not int or not 0 <= count <= lane["frames"]:
                raise ValueError("invalid coverage")
            if count:
                checked(lane[key + "P95Ms"])
        if not isinstance(lane["memoryPeak"], dict):
            raise ValueError("invalid memory report")
        for name, value in lane["memoryPeak"].items():
            if name not in ("rssBytes", "footprintBytes", "workingSetBytes", "wasmHeapBytes"):
                raise ValueError("unknown memory metric")
            checked(value)


# GPU-TWIN: exempt — offline CI comparison of at most 32 summary rows.
def compare(baseline, candidate, percent=10, ms=1, mib=32):
    for threshold in (percent, ms, mib):
        checked(threshold)
    validate(baseline)
    validate(candidate)
    if (any(baseline[k] != candidate[k] for k in ("profileSha256", "gameJsonSha256", "fps", "map", "size", "seed"))
            or len(baseline["lanes"]) != len(candidate["lanes"])):
        raise ValueError("different device profile, project or capture settings")
    findings, unavailable = [], []
    for before, after in zip(baseline["lanes"], candidate["lanes"]):
        if any(before[k] != after[k] for k in ("row", "startX", "endX", "z", "frames", "routeSha256")):
            raise ValueError("different camera route, ticks, quality or events")
        def check(metric, a, b, floor):
            delta = b - a
            if delta > max(floor, a * percent / 100):
                findings.append({"row": after["row"], "metric": metric, "before": a, "after": b,
                                 "delta": round(delta, 6), "worstFrame": after["worstFrame"]})
        check("p95Ms", before["p95Ms"], after["p95Ms"], ms)
        for key in ("body", "gpu"):
            name = key + "P95Ms"
            full = [lane[key + "Samples"] == lane["frames"] for lane in (before, after)]
            if full[0] and not full[1]:
                raise ValueError("lost timing coverage")
            if all(full):
                check(name, before[name], after[name], ms)
            else:
                unavailable.append({"row": after["row"], "metric": name})
        if before["memoryPeak"].keys() != after["memoryPeak"].keys():
            raise ValueError("different memory coverage")
        if not before["memoryPeak"]:
            unavailable.append({"row": after["row"], "metric": "memoryPeak"})
        for name, value in before["memoryPeak"].items():
            check(name, value, after["memoryPeak"][name], mib * 1024 * 1024)
    return {"schema": 1, "rows": len(candidate["lanes"]), "regressions": findings,
            "unavailable": unavailable, "status": "regression" if findings else "pass"}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--percent", type=float, default=10)
    parser.add_argument("--ms", type=float, default=1)
    parser.add_argument("--mib", type=float, default=32)
    args = parser.parse_args()
    try:
        result = compare(read(args.baseline), read(args.candidate), args.percent, args.ms, args.mib)
    except (OSError, KeyError, ValueError, TypeError, RecursionError, ArithmeticError):
        print(json.dumps({"schema": 1, "status": "incomparable"}))
        return 2
    print(json.dumps(result, allow_nan=False))
    return int(bool(result["regressions"]))


if __name__ == "__main__":
    sys.exit(main())
