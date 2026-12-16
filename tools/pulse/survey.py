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


def parser(*, require_bounds=True):
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--client", type=Path, required=True)
    cli.add_argument("--project", type=Path, required=True)
    cli.add_argument("--out", type=Path, required=True)
    cli.add_argument("--isolated-gl", action="store_true",
                     help="reserve the GL timer for an isolated profiling launch on Linux or Windows")
    cli.add_argument("--replay", type=Path, help="trusted local .rpl or .avreplay match, overrides match seed")
    cli.add_argument("--bounds", nargs=4, type=float, metavar=("X0", "Z0", "X1", "Z1"), required=require_bounds)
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


def verified_replay(path):
    if path is None:
        return None
    if (path.is_symlink() or not path.is_file() or not 1 <= path.stat().st_size <= 256 << 20
            or not re.fullmatch(r"[a-zA-Z0-9_-]{1,64}\.(?:rpl|avreplay)", path.name)):
        raise ValueError("invalid local match recording")
    return _digest(path)


def requested_gpu(isolated_gl):
    if type(isolated_gl) is not bool or (isolated_gl and sys.platform not in ("linux", "win32")):
        raise ValueError("isolated GL profiling requires Linux or Windows")
    return "isolated" if isolated_gl else "1"


def gpu_mode(data):
    # Older surveys always used AIVERSE_PULSE_GPU=1. This records the
    # requested mode only. Timing availability is reported by gpuSamples.
    mode = data.get("gpuMode", "1")
    if mode not in ("1", "isolated"):
        raise ValueError("unknown GPU profiling mode")
    return mode


def environment(options, frames):
    env = client_environment(int(options["seed"]), frames)
    env["AIVERSE_PULSE_GPU"] = gpu_mode(options)
    # PlatformLinux can select GLES instead of desktop GL. The extension
    # timer must be enabled before device creation, including on each replay.
    if env["AIVERSE_PULSE_GPU"] == "isolated" and sys.platform == "linux":
        env["AIVERSE_GLES_GPU_TIMING"] = "1"
    if "replaySha256" in options:
        env["AIVERSE_PULSE_REPLAY_SHA256"] = options["replaySha256"]
    return env


def launch(client, project, options, replay):
    command = [str(client), "--project", str(project), "--map", str(options["map"]),
               "--spectate", "--size", options["size"]]
    if gpu_mode(options) == "isolated":
        command.extend(["--gfx", "gl"])
    if replay:
        if replay.is_symlink():
            raise ValueError("local replay became a symlink")
        command.extend(["--pulse-replay", str(replay.resolve(strict=True))])
    return command


def check_context(samples, replay):
    levels = {(f["ctx"].get("shadows"), f["ctx"].get("postfx")) for f in samples}
    if len(levels) != 1 or None in next(iter(levels)):
        raise ValueError("missing or changing quality")
    for key in ("mapIdentity", "projectIdentity"):
        values = {f["ctx"].get(key) for f in samples}
        if len(values) != 1 or (None not in values and not re.fullmatch("[a-f0-9]{16}", next(iter(values)))):
            raise ValueError("invalid or changing map or project identity")
    for frame in samples:
        events = frame["ctx"]["events"]
        if ("playback" in events) != bool(replay) or "playback_mismatch" in events:
            raise ValueError("unexpected match playback or replay checksum mismatch")


def fingerprint(samples):
    digest = hashlib.sha256()
    for frame in samples:
        ctx = frame["ctx"]
        # Timings, loads, memory and resource waits are outcomes, not inputs.
        key = [frame["f"], ctx["region"], ctx["tick"], ctx["pose"], ctx["eye"],
               ctx["events"], ctx["shadows"], ctx["postfx"]]
        if "mapIdentity" in ctx or "projectIdentity" in ctx:
            key.extend([ctx.get("mapIdentity"), ctx.get("projectIdentity")])
        digest.update(json.dumps(key, sort_keys=True, allow_nan=False, separators=(",", ":")).encode())
    return digest.hexdigest()


def lane_metrics(samples, fps):
    memory = [f["ctx"]["memory"] for f in samples if "memory" in f["ctx"]]
    peaks = {key: max(m[key] for m in memory if key in m)
             for key in ("rssBytes", "footprintBytes", "workingSetBytes", "wasmHeapBytes")
             if any(key in m for m in memory)}
    return {"routeSha256": fingerprint(samples), "firstFrame": samples[0]["f"],
            "intervalsUs": [round(f["ms"] * 1000) for f in samples],
            "memoryPeak": peaks, **_metrics(samples, 1000 / fps)}


# GPU-TWIN: exempt — bounded offline process orchestration and diagnostic I/O.
def run(args):
    mode = requested_gpu(args.isolated_gl)
    routes = list(flights(args))
    client, project = args.client.resolve(strict=True), args.project.resolve(strict=True)
    game = project / "game.json"
    if (not client.is_file() or not os.access(client, os.X_OK) or not game.is_file()
            or (os.name == "nt" and client.suffix.lower() != ".exe")):
        raise ValueError("select a trusted client and project")
    out = args.out.absolute()
    out.mkdir(mode=0o700, exist_ok=False)
    ceiling = args.duration + 180
    replay = verified_replay(args.replay)
    report = {"schema": 1, "view": "survey", "fps": args.fps, "map": args.map, "size": args.size,
              "gpuMode": mode, "seed": str(args.seed), "gameJsonSha256": _digest(game), "clientSha256": _digest(client),
              "profileSha256": hashlib.sha256(args.device.encode()).hexdigest() if args.device else None,
              "lanes": []}
    if replay:
        report["replaySha256"] = replay
    env = environment(report, ceiling)
    command = launch(client, project, report, args.replay)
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
        check_context(captured, replay)
        report["lanes"].append({"row": row, "startX": left, "endX": right, "z": z,
                                "captureSha256": digest, **lane_metrics(samples, args.fps)})
    if replay != verified_replay(args.replay):
        raise ValueError("recording changed")
    if _digest(client) != report["clientSha256"] or _digest(game) != report["gameJsonSha256"]:
        raise ValueError("client or project changed")
    for lane in report["lanes"]:
        path = out / f"lane-{lane['row']:02d}.jsonl"
        if path.is_symlink() or _digest(path) != lane["captureSha256"]:
            raise ValueError("recording changed")
    with (out / "survey.json").open("x", encoding="utf-8") as file:
        json.dump(report, file, allow_nan=False, separators=(",", ":"))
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
    return {"schema": 1, "view": "survey", "snapshotOnly": True, "gpuMode": gpu_mode(data),
            "summary": summary, "lanes": lanes}


if __name__ == "__main__":
    try:
        print(json.dumps(snapshot(run(parser().parse_args())), allow_nan=False))
    except (OSError, subprocess.SubprocessError, ArithmeticError, ValueError, KeyError, TypeError) as error:
        sys.exit(f"Survey incomplete ({type(error).__name__}). Check client, bounds, fresh directory and captures.")
