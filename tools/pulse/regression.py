"""Fail CI on a material per-lane regression. Exit 2 means the runs are incomparable."""
import argparse
import json
import math
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from analyze import _unique
from survey import gpu_mode, snapshot


def document(path):
    if path.is_symlink() or not path.is_file():
        raise ValueError("missing survey")
    with path.open("rb") as stream:
        raw = stream.read(1024 * 1024 + 1)
    if len(raw) > 1024 * 1024:
        raise ValueError("oversized survey")
    return json.loads(raw, object_pairs_hook=_unique), raw


def read(path):
    return document(path)[0]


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
            or not re.fullmatch(r"[1-9][0-9]{0,19}", data["seed"]) or int(data["seed"]) >= 2**64
            or ("replaySha256" in data and not re.fullmatch("[a-f0-9]{64}", data["replaySha256"]))):
        raise ValueError("invalid configuration")
    for lane in data["lanes"]:
        if not re.fullmatch("[0-9a-f]{64}", lane["routeSha256"]):
            raise ValueError("invalid route digest")
        if "firstFrame" in lane or "intervalsUs" in lane:
            start, times = lane.get("firstFrame"), lane.get("intervalsUs")
            if (type(start) is not int or not 1 <= start <= 1801 - lane["frames"]
                    or not isinstance(times, list) or len(times) != lane["frames"]
                    or any(type(t) is not int or not 0 <= t <= 10**15 for t in times)
                    or not start <= lane["worstFrame"] < start + len(times)
                    or times[lane["worstFrame"] - start] != max(times)
                    or round(lane["peakMs"] * 1000) != max(times)
                    or round(lane["p95Ms"] * 1000) != sorted(times)[-1 - len(times) // 20]):
                raise ValueError("invalid per-frame intervals")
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


def compatible(base, other):
    if (any(base.get(k) != other.get(k) for k in
            ("profileSha256", "gameJsonSha256", "fps", "map", "size", "seed", "replaySha256"))
            or gpu_mode(base) != gpu_mode(other) or len(base["lanes"]) != len(other["lanes"])):
        raise ValueError("different device profile, project or capture settings")
    for a, b in zip(base["lanes"], other["lanes"]):
        if (any(a[k] != b[k] for k in ("row", "startX", "endX", "z", "frames", "routeSha256"))
                or ("firstFrame" in a and "firstFrame" in b and a["firstFrame"] != b["firstFrame"])):
            raise ValueError("different camera route, ticks, quality or events")


def spike(before, after, again, budget, percent, ms):
    # Older surveys only provide the peak, so they cannot localize the
    # baseline at each frame. Retain the conservative peak-to-peak fallback.
    matched = "firstFrame" in before and "firstFrame" in after
    frames = (range(after["firstFrame"], after["firstFrame"] + after["frames"])
              if matched else [after["worstFrame"]])

    def interval(lane, frame):
        if "intervalsUs" in lane:
            return lane["intervalsUs"][frame - lane["firstFrame"]] / 1000
        return lane["peakMs"] if frame == lane["worstFrame"] else None

    hits = []
    for frame in frames:
        a = interval(before, frame) if matched else before["peakMs"]
        b = interval(after, frame)
        floor = max(budget, a + max(ms, a * percent / 100))
        if b <= max(floor, round(after["p95Ms"], 3)):
            continue
        c = interval(again, frame) if again else None
        repeated = c is not None and c > max(floor, round(again["p95Ms"], 3))
        hits.append((repeated, b - a, -frame, a, b, c))
    if not hits:
        return None
    repeated, delta, negative, a, b, c = max(hits)
    return dict(row=after["row"], frame=-negative, beforeMs=a, afterMs=b, deltaMs=round(delta, 6),
                count=len(hits), repeatMs=c, matchedFrame=matched,
                classification="repeated" if repeated else "multiple" if len(hits) > 1 else "isolated")


# GPU-TWIN: exempt — bounded offline CI comparison of at most 32 x 1501 intervals.
def compare(baseline, candidate, percent=10, ms=1, mib=32, *, repeat=None, fail_spikes="repeated"):
    for threshold in (percent, ms, mib):
        checked(threshold)
    validate(baseline)
    validate(candidate)
    compatible(baseline, candidate)
    if fail_spikes not in ("none", "repeated", "all"):
        raise ValueError("invalid spike policy")
    if repeat is not None:
        validate(repeat)
        compatible(candidate, repeat)
        compatible(baseline, repeat)
        if repeat["clientSha256"] != candidate["clientSha256"]:
            raise ValueError("repeat uses a different client")
    findings, unavailable, spikes = [], [], []
    for before, after in zip(baseline["lanes"], candidate["lanes"]):
        again = repeat["lanes"][after["row"]] if repeat is not None else None
        if again and again["captureSha256"] == after["captureSha256"]:
            raise ValueError("duplicate candidate capture")
        item = spike(before, after, again, 1000 / candidate["fps"], percent, ms)
        if item:
            spikes.append(item)
            if fail_spikes == "all" or (fail_spikes == "repeated" and item["classification"] == "repeated"):
                findings.append(dict(row=item["row"], metric="spikeMs", before=item["beforeMs"],
                                     after=item["afterMs"], delta=item["deltaMs"], worstFrame=item["frame"]))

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
            "spikes": spikes, "repeated": repeat is not None,
            "unavailable": unavailable, "status": "regression" if findings else "pass"}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--percent", type=float, default=10)
    parser.add_argument("--ms", type=float, default=1)
    parser.add_argument("--mib", type=float, default=32)
    parser.add_argument("--repeat", type=Path, help="independent second survey of candidate for spike confirmation")
    parser.add_argument("--fail-spikes", choices=("none", "repeated", "all"), default="repeated")
    args = parser.parse_args()
    try:
        result = compare(read(args.baseline), read(args.candidate), args.percent, args.ms, args.mib,
                         repeat=read(args.repeat) if args.repeat else None, fail_spikes=args.fail_spikes)
    except (OSError, KeyError, ValueError, TypeError, RecursionError, ArithmeticError):
        print(json.dumps({"schema": 1, "status": "incomparable"}))
        return 2
    print(json.dumps(result, allow_nan=False))
    return int(bool(result["regressions"]))


if __name__ == "__main__":
    sys.exit(main())
