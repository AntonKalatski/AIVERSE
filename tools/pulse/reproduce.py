#!/usr/bin/env python3
"""Find a slow survey frame, repeat its route and check another client in ABBA order.

Pass either --bounds for discovery or --survey for an existing survey. With
--survey the stored map, seed, resolution and fps take precedence. An optional
--replay must always be an explicit, trusted local match file. Camera playback
alone only verifies recorded observations. This does not prove a cause or fix.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import regression
import survey
from analyze import _metrics
from experiment import _capture, _check_match, _digest


def parser():
    cli = survey.parser(require_bounds=False)
    cli.description = __doc__
    cli.formatter_class = argparse.RawDescriptionHelpFormatter
    cli.add_argument("--survey", type=Path, help="existing survey.json with sibling lane captures")
    cli.add_argument("--candidate", type=Path, help="second trusted client, defaults to --client")
    cli.add_argument("--row", type=int, help="zero-based survey row, default is row with largest peak")
    cli.add_argument("--frame", type=int, help="original f, default is worst frame on the selected row")
    return cli


def client_path(path):
    client = path.resolve(strict=True)
    if (not client.is_file() or not os.access(client, os.X_OK)
            or (os.name == "nt" and client.suffix.lower() != ".exe")):
        raise ValueError("expected trusted executable")
    return client


def source_lane(path, report, row, frame):
    lanes = report["lanes"]
    if row is None:
        if frame is not None and len(lanes) > 1:
            raise ValueError("specify row with frame")
        row = max(lanes, key=lambda lane: lane["peakMs"])["row"]
    if not 0 <= row < len(lanes):
        raise ValueError("row outside survey")
    lane = lanes[row]
    source = path.parent / f"lane-{row:02d}.jsonl"
    samples, digest = _capture(source, report["map"])
    survey.check_context(samples, report.get("replaySha256"))
    samples = samples[:lane["frames"]]
    metrics = _metrics(samples, 1000 / report["fps"])
    if (lane["captureSha256"] != digest or survey.fingerprint(samples) != lane["routeSha256"]
            or any(lane[k] != metrics[k] for k in ("frames", "peakMs", "p95Ms", "worstFrame", "overBudget"))
            or ("intervalsUs" in lane and (lane["firstFrame"] != samples[0]["f"] or
                lane["intervalsUs"] != [round(f["ms"] * 1000) for f in samples]))):
        raise ValueError("selected lane differs from capture")
    index = (lane["worstFrame"] if frame is None else frame) - samples[0]["f"]
    if not 0 <= index < len(samples):
        raise ValueError("frame outside measured lane")
    return source, lane, samples, index


def save_route(path, samples):
    # Only the camera portion of the measured flight. Discard the stationary
    # readback tail and do not forward arbitrary fields from an imported file.
    with path.open("x", encoding="utf-8") as file:
        for i, sample in enumerate(samples):
            ctx = {key: sample["ctx"][key] for key in ("region", "pose", "eye", "yaw")}
            ctx["events"] = ["first_view"] if not i else []
            row = dict(f=sample["f"], startup=False, ms=sample["ms"], ctx=ctx)
            file.write(json.dumps(row, allow_nan=False, separators=(",", ":")) + "\n")
    return _digest(path)


def verdict(summary, runs):
    a, b, c, d = (item["ms"] for item in runs)
    control = max(abs(a - d), abs(b - c))
    summary["maxControlDeltaMs"] = round(control, 6)
    budget = summary["budgetMs"]
    if summary["ms"] <= budget:
        return "withinBudget"
    if summary["sameBuild"]:
        observations = sum(run["ms"] > budget for run in runs)
        return ("notReproduced", "unstable", "unstable", "unstable", "reproduced")[observations]
    if max(a, d) <= budget:
        return "notReproduced"
    if min(a, d) <= budget:
        return "unstable"
    # Both orders must agree beyond absolute, relative and within-build variation.
    floor = max(1, .1 * max(a, d), control)
    if min(a - b, d - c) > floor:
        return "improved"
    if min(b - a, c - d) > floor:
        return "regressed"
    if max(abs(a - b), abs(d - c), control) > max(1, .1 * max(a, d)):
        return "unstable"
    return "unchanged"


# GPU-TWIN: exempt — bounded offline diagnostics and trusted process orchestration.
def run(args):
    if (bool(args.survey) == bool(args.bounds) or not args.device or not 1 <= args.timeout <= 3600):
        raise ValueError("choose a device, timeout and either survey or bounds")
    mode = survey.requested_gpu(args.isolated_gl)
    clients = {"A": client_path(args.client), "B": client_path(args.candidate or args.client)}
    project = args.project.resolve(strict=True)
    game = project / "game.json"
    hashes = {key: _digest(path) for key, path in clients.items()}
    replay = survey.verified_replay(args.replay)
    out = args.out.absolute()
    out.mkdir(mode=0o700, exist_ok=False)
    if args.survey:
        path = args.survey
        report = regression.read(path)
    else:
        discovery = out / "discovery"
        path = discovery / "survey.json"
        report = survey.run(argparse.Namespace(**{**vars(args), "out": discovery}))
    regression.validate(report)
    if (report["profileSha256"] != hashlib.sha256(args.device.encode()).hexdigest()
            or report["gameJsonSha256"] != _digest(game) or report["clientSha256"] != hashes["A"]
            or report.get("replaySha256") != replay or survey.gpu_mode(report) != mode):
        raise ValueError("device, GPU mode, game, baseline client or replay changed")

    source, lane, reference, index = source_lane(path, report, args.row, args.frame)
    target = reference[index]
    budget = 1000 / report["fps"]
    summary = dict(row=lane["row"], frame=target["f"], tick=target["ctx"]["tick"], ms=target["ms"],
                   budgetMs=budget, frames=len(reference), sameBuild=hashes["A"] == hashes["B"],
                   mode="matchAndCamera" if replay else "camera", confidence="descriptive")
    route = out / "route.jsonl"
    route_digest = save_route(route, reference)
    runs = []
    env = survey.environment(report, 1800)
    env["AIVERSE_PULSE_ROUTE"] = str(route)
    for i, variant in enumerate("ABBA", 1):
        command = survey.launch(clients[variant], project, report, args.replay)
        capture = out / f"{i}-{variant}.jsonl"
        env["AIVERSE_PULSE_CAPTURE"] = str(capture)
        child = subprocess.run(command, env=env, cwd=out, stdin=subprocess.DEVNULL,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=args.timeout)
        if child.returncode:
            raise ValueError("client failed")
        samples, digest = _capture(capture, report["map"])
        survey.check_context(samples, replay)
        _check_match(reference, samples, replay=True)
        for before, current in zip(reference, samples):
            if any(before["ctx"].get(key) != current["ctx"].get(key)
                   for key in ("shadows", "postfx", "lod", "textures", "mapIdentity", "projectIdentity")):
                raise ValueError("quality, map or project changed")
        metrics = _metrics(samples, budget)
        runs.append(dict(variant=variant, frame=samples[index]["f"], ms=samples[index]["ms"],
                         p95Ms=metrics["p95Ms"], peakMs=metrics["peakMs"], captureSha256=digest))
    for file, digest in [(out / f"{i}-{run['variant']}.jsonl", run["captureSha256"])
                         for i, run in enumerate(runs, 1)] + [(route, route_digest), (source, lane["captureSha256"])]:
        if file.is_symlink() or not file.is_file() or _digest(file) != digest:
            raise ValueError("recording changed")
    if (any(_digest(clients[key]) != hashes[key] for key in clients)
            or _digest(game) != report["gameJsonSha256"] or replay != survey.verified_replay(args.replay)):
        raise ValueError("inputs changed during experiment")
    summary.update(sameObservedRoute=True, status=verdict(summary, runs))
    pairs = [dict(baseline=a + 1, candidate=b + 1, deltaMs=round(runs[b]["ms"] - runs[a]["ms"], 6),
                  deltaP95Ms=round(runs[b]["p95Ms"] - runs[a]["p95Ms"], 6))
             for a, b in ((0, 1), (3, 2))]
    result = dict(schema=1, view="reproduction", summary=summary, runs=runs, pairs=pairs,
                  clientSha256=hashes["A"], candidateSha256=hashes["B"], routeSha256=lane["routeSha256"],
                  captureSha256=lane["captureSha256"], gameJsonSha256=report["gameJsonSha256"],
                  profileSha256=report["profileSha256"], replaySha256=replay, gpuMode=mode)
    with (out / "reproduction.json").open("x", encoding="utf-8") as file:
        json.dump(result, file, allow_nan=False, indent=2)
        file.write("\n")
    return result


if __name__ == "__main__":
    try:
        print(json.dumps(run(parser().parse_args()), allow_nan=False))
    except (OSError, subprocess.SubprocessError, ArithmeticError, ValueError, KeyError, TypeError, RecursionError):
        print(json.dumps({"schema": 1, "view": "reproduction", "status": "incomparable"}))
        sys.exit(2)
