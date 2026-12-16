"""Find the highest measured quality between --a (ceiling) and --b (floor).

Run locally on a trusted game. Each comparison uses experiment.py's ABBA runner.
"""
import argparse
import json
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import experiment
from analyze import PROCESS_BYTES, _memory
from reproduce import verdict


def parser():
    cli = experiment.parser()
    cli.description = __doc__
    cli.add_argument("--memory-mib", type=int, help="optional cap on sampled process memory")
    cli.add_argument("--max-changed-ratio", type=float, help="limit changed pixels in both LOD or texture comparisons (0..1)")
    return cli


def evaluate(rows, limits):
    # Reuse PULSE's paired noise test for every binding budget. A single
    # crossing or an ambiguous baseline cannot justify reducing quality.
    decisions = {}
    for key, limit in limits.items():
        values = [row[key] for row in rows]
        if max(values[0], values[3]) <= limit:
            decisions[key] = "withinBudget"
        else:
            # The PULSE verdict has a 1 ms floor. For bytes use percentage
            # points of the budget, with a 1 percentage point floor.
            factor = 100 / limit if key == "memoryBytes" else 1
            info = dict(ms=max(values) * factor, budgetMs=limit * factor, sameBuild=False)
            decisions[key] = verdict(info, [dict(ms=x * factor) for x in values])
    if all(v == "withinBudget" for v in decisions.values()):
        return "keep", decisions
    if all(v in ("withinBudget", "improved") for v in decisions.values()) and all(
            row[k] <= limit for row in rows[1:3] for k, limit in limits.items()):
        return "candidate", decisions
    return "unresolved", decisions


# GPU-TWIN: exempt — bounded offline orchestration of local PULSE experiments.
def tune(args):
    experiment.observed(args.setting, args.b)
    tolerance = getattr(args, "max_changed_ratio", None)
    if tolerance is not None and (args.setting not in experiment.DETAIL or not 0 <= tolerance <= 1):
        raise ValueError("expected an LOD or texture screen change limit in [0,1]")
    levels = experiment.LEVELS
    lo, hi = levels.index(args.b), levels.index(args.a)
    if lo >= hi:
        raise ValueError("--a must be higher quality than --b")
    if not 1 <= args.fps <= 1000:
        raise ValueError("invalid fps")
    limits = {"p95Ms": 1000 / args.fps}
    if args.memory_mib is not None:
        if not 1 <= args.memory_mib <= 1048576:
            raise ValueError("invalid memory limit")
        limits["memoryBytes"] = args.memory_mib * 1048576
    args.out.mkdir(mode=0o700, exist_ok=False)
    result = dict(schema=1, setting=args.setting, ceiling=args.a, floor=args.b, limits=limits,
                  trials=[], recommendation=None, requiresVisualReview=True)
    reference = identity = metric = None
    for level in reversed(levels[lo:hi]):
        options = argparse.Namespace(**vars(args))
        options.out, options.b = args.out / level, level
        report = experiment.run(options)
        current = [report.get(k) for k in ("clientSha256", "gameJsonSha256", "captureSha256", "fixedQuality")]
        if identity is not None and current != identity:
            raise ValueError("client, project, route or fixed quality changed between trials")
        identity = current
        rows = []
        for run in report["runs"]:
            samples, digest = experiment._capture(options.out / run["file"], args.map, startup_views=[])
            if digest != run["captureSha256"]:
                raise ValueError("capture changed after experiment")
            measured = [s for s in samples if run["firstFrame"] <= s["f"] <= run["lastFrame"]]
            if reference is None:
                reference = measured
            else:
                experiment._check_match(reference, measured)
            row = {k: run["summary"][k] for k in ("frames", "p95Ms", "peakMs", "gpuSamples")}
            if args.memory_mib is not None:
                memory = _memory(measured)
                keys = [k for k in PROCESS_BYTES if k in memory]
                if len(keys) != 1 or metric not in (None, keys[0]):
                    raise ValueError("missing or inconsistent process memory source")
                metric = keys[0]
                if memory[metric]["samples"] < 3 or memory[metric]["firstBytes"] <= 0:
                    raise ValueError("need at least three process memory samples per run, increase --frames")
                row.update(memoryBytes=memory[metric]["peakBytes"], memorySamples=memory[metric]["samples"])
                result["memoryMetric"] = metric
            rows.append(row)
        status, checks = evaluate(rows, limits)
        if result["trials"] and status == "keep":
            # The ceiling failed an earlier run. A later pass is unstable.
            status = "unresolved"
        result["trials"].append(dict(level=level, status=status, checks=checks, abba=rows,
                                     report=level + "/report.json"))
        if "visual" in report:
            visual = report["visual"]
            result["trials"][-1]["visual"] = visual
            if tolerance is not None:
                result["maxChangedRatio"] = tolerance
                if status == "candidate" and max(visual["pairRatios"] + visual["controlRatios"]) > tolerance:
                    result["trials"][-1]["status"] = "visualLimit"
                    continue
        if status != "unresolved":
            selected = args.a if status == "keep" else level
            result["recommendation"] = {experiment.variable(args.setting): selected}
            break
    with (args.out / "tuning.json").open("x", encoding="utf-8") as file:
        json.dump(result, file, allow_nan=False, indent=2)
        file.write("\n")
    return result


if __name__ == "__main__":
    try:
        result = tune(parser().parse_args())
        print(json.dumps(result, allow_nan=False))
        sys.exit(0 if result["recommendation"] else 1)
    except (OSError, ValueError, subprocess.TimeoutExpired) as error:
        print(str(error) if isinstance(error, ValueError) else "PULSE input, output or client failure", file=sys.stderr)
        sys.exit(2)
