"""Profile parallel camera flights over a selected map rectangle. Trusted local CLI only."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from analyze import _metrics
from experiment import _capture, _digest, _fly, client_environment, verified_flight


def parser():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--client", type=Path, required=True)
    cli.add_argument("--project", type=Path, required=True)
    cli.add_argument("--out", type=Path, required=True)
    cli.add_argument("--bounds", nargs=4, type=float, metavar=("X0", "Z0", "X1", "Z1"), required=True)
    cli.add_argument("--rows", type=int, default=4)
    cli.add_argument("--duration", type=int, default=300, help="frames in each flight")
    cli.add_argument("--distance", type=float, default=24)
    cli.add_argument("--pitch", type=float, default=45)
    cli.add_argument("--yaw", type=float, default=0)
    cli.add_argument("--seed", type=int, default=1)
    cli.add_argument("--map", type=int, default=0)
    cli.add_argument("--fps", type=int, default=60)
    cli.add_argument("--size", default="960x540")
    cli.add_argument("--timeout", type=int, default=120)
    cli.add_argument("--device", help="operator-defined profile for regression comparisons, never hardware identity")
    return cli


def flights(args):
    x0, z0, x1, z1 = args.bounds
    if not (all(math.isfinite(v) and abs(v) <= 1e6 for v in args.bounds)
            and x1 - x0 >= .01 and z1 - z0 >= .01 and 1 <= args.rows <= 32
            and 60 <= args.duration <= 1500 and 1 <= args.timeout <= 3600
            and 1 <= args.fps <= 1000 and 0 <= args.map <= 65535 and 1 <= args.seed < 2**64
            and 0.1 <= args.distance <= 1e5 and -89 <= args.pitch <= 89 and -360 <= args.yaw <= 360
            and re.fullmatch(r"[1-9][0-9]{0,3}x[1-9][0-9]{0,3}", args.size)
            and (args.device is None or re.fullmatch(r"[A-Za-z0-9_-]{1,48}", args.device))):
        raise ValueError("invalid survey bounds, camera, device profile or run options")
    for row in range(args.rows):
        z = z0 + (row + .5) * (z1 - z0) / args.rows
        left, right = (x1, x0) if row % 2 else (x0, x1)
        def point(x):
            return ",".join(f"{n:.8f}" for n in (x, z, args.distance, args.pitch, args.yaw))
        yield left, right, z, f"{point(left)}>{point(right)}@{args.duration}"


def fingerprint(samples):
    digest = hashlib.sha256()
    for frame in samples:
        ctx = frame["ctx"]
        # Timings, loads, memory and resource waits are outcomes, not inputs.
        key = [frame["f"], ctx["region"], ctx["tick"], ctx["pose"], ctx["eye"],
               ctx["events"], ctx["shadows"], ctx["postfx"]]
        digest.update(json.dumps(key, sort_keys=True, allow_nan=False, separators=(",", ":")).encode())
    return digest.hexdigest()


# GPU-TWIN: exempt — bounded offline process orchestration and diagnostic I/O.
def run(args):
    routes = list(flights(args))
    client, project = args.client.resolve(strict=True), args.project.resolve(strict=True)
    game = project / "game.json"
    if (not client.is_file() or not os.access(client, os.X_OK) or not game.is_file()
            or (os.name == "nt" and client.suffix.lower() != ".exe")):
        raise ValueError("select a trusted client and project")
    out = args.out.absolute()
    out.mkdir(mode=0o700, exist_ok=False)
    ceiling = args.duration + 180
    env = client_environment(args.seed, ceiling)
    command = [str(client), "--project", str(project), "--map", str(args.map), "--spectate", "--size", args.size]
    report = {"schema": 1, "view": "survey", "fps": args.fps, "map": args.map, "size": args.size,
              "seed": str(args.seed), "gameJsonSha256": _digest(game), "clientSha256": _digest(client),
              "profileSha256": hashlib.sha256(args.device.encode()).hexdigest() if args.device else None,
              "lanes": []}
    for row, (left, right, z, route) in enumerate(routes):
        path = out / f"lane-{row:02d}.jsonl"
        fly = _fly(route, ceiling)
        env.update(AIVERSE_CAM_FLY=route, AIVERSE_PULSE_CAPTURE=str(path))
        proc = subprocess.run(command, env=env, cwd=out, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL, timeout=args.timeout)
        if proc.returncode:
            raise ValueError(f"client failed on row {row}")
        startup = []
        captured, digest = _capture(path, args.map, startup_views=startup)
        complete = verified_flight(captured, startup, args.map, ceiling, fly)
        # Exclude the stationary tail and asynchronous final screen readback.
        samples = complete[:args.duration + 1 - len(startup)]
        if len(samples) < args.duration:
            raise ValueError("incomplete flight")
        levels = {(f["ctx"].get("shadows"), f["ctx"].get("postfx")) for f in samples}
        if len(levels) != 1 or None in next(iter(levels)):
            raise ValueError("missing or changing quality")
        metrics = _metrics(samples, 1000 / args.fps)
        memory = [f["ctx"]["memory"] for f in samples if "memory" in f["ctx"]]
        peaks = {key: max(m[key] for m in memory if key in m)
                 for key in ("rssBytes", "footprintBytes", "workingSetBytes", "wasmHeapBytes")
                 if any(key in m for m in memory)}
        report["lanes"].append({"row": row, "startX": left, "endX": right, "z": z,
                                "captureSha256": digest, "routeSha256": fingerprint(samples),
                                "memoryPeak": peaks, **metrics})
    if _digest(client) != report["clientSha256"] or _digest(game) != report["gameJsonSha256"]:
        raise ValueError("client or project changed")
    for lane in report["lanes"]:
        path = out / f"lane-{lane['row']:02d}.jsonl"
        if path.is_symlink() or _digest(path) != lane["captureSha256"]:
            raise ValueError("recording changed")
    with (out / "survey.json").open("x", encoding="utf-8") as file:
        json.dump(report, file, allow_nan=False, indent=2)
        file.write("\n")
    return report


def snapshot(data):
    """Whitelist the fields used in Studio. Never open a file named in a report."""
    if (type(data["schema"]) is not int or data["schema"] != 1 or data["view"] != "survey"
            or type(data["fps"]) is not int or not 1 <= data["fps"] <= 1000
            or not isinstance(data["lanes"], list) or not 1 <= len(data["lanes"]) <= 32):
        raise ValueError("invalid survey")
    lanes = []
    for index, raw in enumerate(data["lanes"]):
        lane = {k: raw[k] for k in ("row", "startX", "endX", "z", "frames", "p95Ms", "peakMs",
                                     "worstFrame", "overBudget", "lostMs", "captureSha256")}
        if (any(type(lane[k]) is not int for k in ("row", "frames", "worstFrame", "overBudget"))
                or any(type(lane[k]) not in (int, float) or not abs(lane[k]) <= 1e12
                       for k in ("startX", "endX", "z", "p95Ms", "peakMs", "lostMs"))
                or lane["row"] != index or not 60 <= lane["frames"] <= 1501
                or not 0 <= lane["overBudget"] <= lane["frames"] or not 1 <= lane["worstFrame"] <= 1800
                or not 0 <= lane["p95Ms"] <= lane["peakMs"] or lane["lostMs"] < 0
                or not re.fullmatch("[0-9a-f]{64}", lane["captureSha256"])):
            raise ValueError("invalid survey lane")
        lanes.append(lane)
    summary = {"rows": len(lanes), "frames": sum(r["frames"] for r in lanes),
               "overBudget": sum(r["overBudget"] for r in lanes), "fps": data["fps"]}
    return {"schema": 1, "view": "survey", "snapshotOnly": True, "summary": summary, "lanes": lanes}


if __name__ == "__main__":
    try:
        print(json.dumps(snapshot(run(parser().parse_args())), allow_nan=False))
    except (OSError, subprocess.SubprocessError, ArithmeticError, ValueError, KeyError, TypeError) as error:
        sys.exit(f"Survey incomplete ({type(error).__name__}). Check client, bounds, fresh directory and captures.")
