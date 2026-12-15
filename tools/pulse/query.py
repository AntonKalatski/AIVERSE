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
    from experiment import LEVELS, SETTINGS, _delta
    stream, digest = selected("AIVERSE_PULSE_EXPERIMENT")
    data = json.load(stream)
    if (data["schema"] != 1 or data["order"] != "ABBA" or data["sameObservedRoute"] is not True
            or data["confidence"] != "descriptive" or data["setting"] not in SETTINGS
            or data["a"] not in LEVELS or data["b"] not in LEVELS or data["a"] == data["b"]
            or not isinstance(data["runs"], list) or len(data["runs"]) != 4):
        raise ValueError("invalid experiment")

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
    return {"schema": 1, "view": "experiment", "summary": summary, "runs": runs,
            "snapshotOnly": True, "reportSha256": digest}


def query(args):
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
    parser.add_argument("view", choices=VIEWS + ("experiment", "survey"))
    parser.add_argument("fps", type=int)
    parser.add_argument("cell", type=int)
    parser.add_argument("limit", type=int)
    parser.add_argument("frame", type=int, nargs="?")
    try:
        print(json.dumps(query(parser.parse_args()), allow_nan=False, separators=(",", ":")))
    except (OSError, ValueError, ArithmeticError, TypeError, KeyError, RecursionError, IndexError):
        # Keep trace contents and local paths out of MCP errors.
        sys.exit(2)
