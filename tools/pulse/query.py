"""Read one explicitly selected local capture for the Workspace PULSE tools."""
import argparse
import hashlib
import io
import json
import math
import os
from pathlib import Path
import stat
import sys

# Workspace starts this trusted script with isolated Python (-I). Never import
# from the game, caller's current directory or a trace's parent.
sys.path.insert(0, str(Path(__file__).resolve().parent))
from analyze import analyze, VIEWS

MAX_BYTES = 16 * 1024 * 1024
MAX_ROWS = 32768


def selected(key):
    path = os.environ.get(key)
    if not path:
        raise ValueError("unset")
    file = Path(path)
    if not file.is_absolute() or file.is_symlink() or not file.is_file():
        raise ValueError("invalid input")
    with file.open("rb") as stream:
        if not stat.S_ISREG(os.fstat(stream.fileno()).st_mode):
            raise ValueError("invalid input")
        data = stream.read(MAX_BYTES + 1)
    if len(data) > MAX_BYTES or data.count(b"\n") + int(not data.endswith(b"\n")) > MAX_ROWS:
        raise ValueError("input too large")
    return io.BytesIO(data), hashlib.sha256(data).hexdigest()


def experiment_snapshot():
    # Project only the measured numeric fields. Never follow filenames in the
    # report or pass arbitrary strings back to a remote caller.
    from experiment import LEVELS, SETTINGS, DETAIL, _delta, observed
    stream, digest = selected("AIVERSE_PULSE_EXPERIMENT")
    data = json.load(stream)
    if (data["schema"] != 1 or data["order"] != "ABBA" or data["sameObservedRoute"] is not True
            or data["confidence"] != "descriptive" or data["setting"] not in SETTINGS
            or data["a"] not in LEVELS or data["b"] not in LEVELS or data["a"] == data["b"]
            or not isinstance(data["runs"], list) or len(data["runs"]) != 4):
        raise ValueError("invalid experiment")

    visual = {}
    if data["setting"] in DETAIL:
        for tier in ("a", "b"):
            observed(data["setting"], data[tier])
        source = data.get("visual", {})
        if not isinstance(source, dict) or source.get("threshold") != 16:
            raise ValueError("missing visual comparison")
        for key in ("pairRatios", "controlRatios"):
            values = source.get(key)
            if (not isinstance(values, list) or len(values) != 2 or
                    any(type(v) not in (int, float) or not 0 <= v <= 1 for v in values)):
                raise ValueError("invalid changed pixel ratio")
            visual[key] = values
    def duration(ms):
        if type(ms) not in (int, float) or not math.isfinite(ms) or ms < 0:
            raise ValueError("invalid duration")
        return ms

    runs = []
    for variant, run in zip("ABBA", data["runs"]):
        summary = run["summary"]
        count, samples = summary["frames"], summary["gpuSamples"]
        if (variant != run["variant"] or type(count) is not int or count < 30
                or type(samples) is not int or not 0 <= samples <= count
                or (runs and count != runs[0]["summary"]["frames"])):
            raise ValueError("inconsistent experiment")
        runs.append({"variant": variant, "summary": {
            "frames": count, "p95Ms": duration(summary["p95Ms"]), "gpuSamples": samples,
            "gpuP95Ms": duration(summary["gpuP95Ms"]) if samples else None}})
    summary = {"order": "ABBA", "setting": data["setting"], "a": data["a"], "b": data["b"],
               "confidence": "descriptive", "sameObservedRoute": True,
               "pairs": [_delta(runs, 1, 2), _delta(runs, 4, 3)],
               "control": {"aDeltaP95Ms": _delta(runs, 1, 4)["deltaP95Ms"],
                           "bDeltaP95Ms": _delta(runs, 2, 3)["deltaP95Ms"]}}
    if visual:
        summary["visual"] = visual
    return {"schema": 1, "view": "experiment", "summary": summary, "runs": runs,
            "snapshotOnly": True, "reportSha256": digest}


def reproduction_snapshot():
    """Reconstruct the ABBA verdict from numeric observations, never report paths."""
    import re
    from reproduce import verdict
    from survey import gpu_mode
    stream, digest = selected("AIVERSE_PULSE_REPRODUCTION")
    data = json.load(stream)
    source = data["summary"]
    if (type(data["schema"]) is not int or data["schema"] != 1 or data["view"] != "reproduction"
            or source["sameObservedRoute"] is not True or not isinstance(data["runs"], list)
            or len(data["runs"]) != 4):
        raise ValueError("invalid reproduction")

    def sha(v):
        if not isinstance(v, str) or not re.fullmatch("[0-9a-f]{64}", v):
            raise ValueError("invalid fingerprint")
        return v

    def integer(v, low, high):
        if type(v) is not int or not low <= v <= high:
            raise ValueError("invalid count")
        return v

    def duration(v):
        if type(v) not in (int, float) or not 0 <= v <= 1e12:
            raise ValueError("invalid duration")
        return v

    result = {key: sha(data[key]) for key in ("clientSha256", "candidateSha256", "routeSha256",
              "captureSha256", "gameJsonSha256", "profileSha256")}
    replay = data["replaySha256"]
    result["replaySha256"] = sha(replay) if replay is not None else None
    summary = dict(row=integer(source["row"], 0, 31), frame=integer(source["frame"], 1, 1800),
                   tick=integer(source["tick"], 0, 2**64-1), ms=duration(source["ms"]),
                   frames=integer(source["frames"], 60, 1501), budgetMs=duration(source["budgetMs"]),
                   sameBuild=result["clientSha256"] == result["candidateSha256"], sameObservedRoute=True,
                   mode="matchAndCamera" if replay else "camera", confidence="descriptive")
    if (not 1 <= summary["budgetMs"] <= 1000 or source["sameBuild"] is not summary["sameBuild"]
            or source["mode"] != summary["mode"]):
        raise ValueError("inconsistent conditions")
    runs = []
    for expected, run in zip("ABBA", data["runs"]):
        if run["variant"] != expected:
            raise ValueError("invalid order")
        values = {k: duration(run[k]) for k in ("ms", "p95Ms", "peakMs")}
        if values["peakMs"] < max(values["ms"], values["p95Ms"]):
            raise ValueError("invalid peak")
        runs.append(dict(variant=expected, frame=integer(run["frame"], 1, 1800),
                         captureSha256=sha(run["captureSha256"]), **values))
    summary["status"] = verdict(summary, runs)
    if source["status"] != summary["status"]:
        raise ValueError("inconsistent verdict")
    pairs = [dict(baseline=a+1, candidate=b+1, deltaMs=round(runs[b]["ms"] - runs[a]["ms"], 6),
                  deltaP95Ms=round(runs[b]["p95Ms"] - runs[a]["p95Ms"], 6)) for a, b in ((0, 1), (3, 2))]
    return dict(schema=1, view="reproduction", snapshotOnly=True, reportSha256=digest,
                summary=summary, pairs=pairs, runs=runs, gpuMode=gpu_mode(data), **result)


def query(args):
    if args.view == "reproduction":
        return reproduction_snapshot()
    if args.view == "survey":
        from survey import snapshot
        stream, digest = selected("AIVERSE_PULSE_SURVEY")
        result = snapshot(json.load(stream))
        result["reportSha256"] = digest
        return result
    if args.view == "experiment":
        return experiment_snapshot()
    trace, digest = selected("AIVERSE_PULSE_CAPTURE")
    baseline = None
    if args.view == "compare":
        baseline, previous = selected("AIVERSE_PULSE_BASELINE")
    result = analyze(trace, view=args.view, baseline=baseline, limit=args.limit,
                     budget_ms=1000 / args.fps, frame=args.frame, cell_size=args.cell)
    result["snapshotOnly"] = True
    result["captureSha256"] = digest
    if baseline:
        result["baselineSha256"] = previous
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("view", choices=VIEWS + ("experiment", "survey", "reproduction"))
    parser.add_argument("fps", type=int)
    parser.add_argument("cell", type=int)
    parser.add_argument("limit", type=int)
    parser.add_argument("frame", type=int, nargs="?")
    try:
        print(json.dumps(query(parser.parse_args()), allow_nan=False, separators=(",", ":")))
    except (OSError, ValueError, ArithmeticError, TypeError, KeyError, RecursionError, IndexError):
        # Keep trace contents and local paths out of MCP errors.
        sys.exit(2)
