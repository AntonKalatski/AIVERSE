#!/usr/bin/env python3
r"""Compare one diagnostic setting on an explicitly trusted GameClient and project.

    python3 -I -B tools/pulse/experiment.py --client "$CLIENT" --project "$PROJECT" \
      --out "$BUILD_ROOT/trial" --setting shadows --a high --b off \
      --route '9,9,24,45,0>44,40,15,28,270@310'

Use --capture instead of --route for a complete PULSE camera recording.
Matching cameras and observed events do not prove simulation or image equivalence.
"""
import argparse
import hashlib
import io
import json
import math
import os
from pathlib import Path
import re
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from analyze import _metrics, _read, same_observed_route

LEVELS = ("off", "low", "medium", "high")
DETAIL = {"lod": "AIVERSE_MODEL_LOD", "textures": "AIVERSE_MATERIALS"}
SETTINGS = ("shadows", "postfx", *DETAIL)


def variable(setting):
    return DETAIL.get(setting, "AIVERSE_" + setting.upper())


def observed(setting, level):
    if setting in DETAIL and level == "off":
        raise ValueError("LOD and texture detail support low, medium and high")
    return {"high": 1.0, "medium": .75, "low": .5}[level] if setting == "lod" else LEVELS.index(level)


def compare_frames(out, runs):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "visual"))
    from compare import compare, read_ppm, write_png

    def read(run):
        path = out / run["image"]
        if path.is_symlink() or not path.is_file() or path.stat().st_size > 64 * 1024**2:
            raise ValueError("missing or oversized control frame")
        raw = path.read_bytes()
        header = re.match(rb"P6\s+([1-9][0-9]{0,4})\s+([1-9][0-9]{0,4})\s+255\s", raw)
        if not header or header.end() + 3*int(header[1])*int(header[2]) != len(raw):
            raise ValueError("invalid control frame")
        run["imageSha256"] = hashlib.sha256(raw).hexdigest()
        return read_ppm(raw)

    images = [read(run) for run in runs]
    ratios = []
    for a, b in ((0, 1), (3, 2), (0, 3), (1, 2)):
        stats, diff = compare(images[a], images[b], 16)
        ratios.append(stats["ratio"])
        if a in (0, 3) and b in (1, 2):
            write_png(out / f"diff-{a+1}-{b+1}.png", stats["width"], stats["height"], diff)
    return dict(threshold=16, pairRatios=ratios[:2], controlRatios=ratios[2:])

MAX_BYTES = 16 * 1024 * 1024


def _digest(file):
    digest = hashlib.sha256()
    with file.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _fly(text, frames):
    # Same grammar as GameClient's programmatic AIVERSE_CAM_FLY, without
    # scanf's partial matches, non-finite floats or invalid orbit distances.
    number = r"-?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)"
    point = ",".join([number] * 5)
    if len(text) > 256 or not re.fullmatch(f"{point}>{point}@[0-9]+", text):
        raise ValueError("use x,z,distance,pitch,yaw>x,z,distance,pitch,yaw@frames")
    path, duration = text.split("@")
    poses = [tuple(map(float, part.split(","))) for part in path.split(">")]
    if (not 1 <= int(duration) < frames or poses[0] == poses[1] or
            any(not (0 < pose[2] <= 1e6 and abs(pose[3]) <= 90 and all(abs(x) <= 1e7 for x in pose))
                for pose in poses)):
        raise ValueError("invalid fly-through range, duration or distance")
    return poses, int(duration)


def _capture(path, map_index, *, startup_views=None):
    if path.is_symlink() or not path.is_file():
        raise ValueError("missing or unsafe capture")
    with path.open("rb") as stream:
        raw = stream.read(MAX_BYTES + 1)
    if len(raw) > MAX_BYTES or raw.count(b"\n") + int(not raw.endswith(b"\n")) > 32768:
        raise ValueError("capture exceeds 16 MiB or 32768 lines")
    samples, _ = _read(io.BytesIO(raw), startup_views=startup_views)
    if len(samples) > 1801:
        raise ValueError("capture exceeds the client ring capacity")
    for i, frame in enumerate(samples):
        ctx = frame["ctx"]
        if ("first_view" in ctx.get("events", ())) != (i == 0):
            raise ValueError("capture must start at a single first gameplay view")
        if (frame["f"] != samples[0]["f"] + i or ctx.get("region") != f"map.{map_index}"
                or not {"pose", "eye", "yaw", "events", "tick"} <= ctx.keys()):
            raise ValueError("incomplete frame sequence, camera or map mismatch")
    return samples, hashlib.sha256(raw).hexdigest()


def _verify_fly(samples, fly):
    poses, duration = fly
    if len(samples) <= duration:
        raise ValueError("fly-through did not finish")
    for i, frame in enumerate(samples):
        pose = frame["ctx"]["pose"]
        t = min(1.0, i / duration)
        x, z, distance, pitch, yaw = (a + (b - a) * t for a, b in zip(*poses))
        expected = (x, 0, z, distance, pitch / 57.2958, yaw / 57.2958)
        actual = (*pose["target"], pose["distance"], pose["pitch"], pose["yaw"])
        if not all(math.isclose(a, b, rel_tol=2e-6, abs_tol=1e-5) for a, b in zip(expected, actual)):
            raise ValueError(f"fly-through differs from requested pose at frame {frame['f']}")


def _check_match(reference, samples, replay=False):
    if same_observed_route(reference, samples) is not True:
        raise ValueError("measured camera route or sample count changed")
    for before, current in zip(reference, samples):
        a, b = before["ctx"], current["ctx"]
        identity = b.get("routeFrame") if replay else current["f"]
        if identity != before["f"] or a["tick"] != b["tick"] or a["events"] != b["events"]:
            raise ValueError(f"frame, tick or observed events changed at frame {current['f']}")


def _delta(runs, a, b):
    before, after = runs[a - 1]["summary"], runs[b - 1]["summary"]
    gpu = all(s["gpuSamples"] == s["frames"] for s in (before, after))
    return {"baseline": a, "candidate": b,
            "deltaP95Ms": round(after["p95Ms"] - before["p95Ms"], 6),
            "deltaGpuP95Ms": round(after["gpuP95Ms"] - before["gpuP95Ms"], 6) if gpu else None}


def client_environment(seed, frames):
    # Retain platform and driver variables, never inherit an unrelated capture,
    # debug override, scripted input or recording destination from the caller.
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith("AIVERSE_")}
    env.update(AIVERSE_SEED=str(seed), AIVERSE_NO_FOCUS="1", AIVERSE_BACKGROUND="1", AIVERSE_AUDIO="off",
               AIVERSE_SPLASH="off", AIVERSE_EXIT_AFTER_FRAMES=str(frames),
               AIVERSE_PULSE_THRESHOLD_MS="0", AIVERSE_PULSE_GPU="1",
               AIVERSE_ADAPTIVE="off", AIVERSE_PRISMA_ADAPTIVE="0")
    return env


def verified_flight(samples, startup_views, map_index, frames, fly):
    # Final capture and its asynchronous readback may add device-dependent callbacks.
    samples = [f for f in samples if f["f"] < frames]
    if not samples or samples[-1]["f"] != frames - 1:
        raise ValueError("truncated capture")
    # GameClient can draw the first scripted pose while the map is
    # still marked as starting. Validate it without charging startup
    # to the measured run. Never infer an offset from a bad pose.
    if startup_views and (len(startup_views) != 1
                          or startup_views[0]["f"] + 1 != samples[0]["f"]
                          or startup_views[0]["ctx"].get("region") != f"map.{map_index}"):
        raise ValueError("unexpected startup camera sequence")
    _verify_fly(startup_views + samples, fly)
    return samples


# GPU-TWIN: exempt — offline diagnostic process orchestration and report I/O.
def run(args):
    client = args.client.resolve(strict=True)
    project = args.project.resolve(strict=True)
    if (not client.is_file() or not os.access(client, os.X_OK) or not (project / "game.json").is_file()
            or (os.name == "nt" and client.suffix.lower() != ".exe")):
        raise ValueError("expected a trusted client executable and game project")
    if args.setting not in SETTINGS or args.a not in LEVELS or args.b not in LEVELS or args.a == args.b:
        raise ValueError("choose two different levels for one supported setting")
    observed(args.setting, args.a)
    observed(args.setting, args.b)
    frames = args.frames if args.frames is not None else (1800 if args.capture else 390)
    if (not 2 <= frames <= 1800 or not 0 <= args.warmup < frames or not 0 <= args.map <= 65535
            or not 1 <= args.seed <= (1 << 64) - 1 or not 1 <= args.timeout <= 3600 or not 1 <= args.fps <= 1000):
        raise ValueError("invalid experiment bounds")
    if not re.fullmatch(r"[1-9][0-9]{0,3}x[1-9][0-9]{0,3}", args.size):
        raise ValueError("expected a positive WxH size")

    env = client_environment(args.seed, frames)
    eager = getattr(args, "eager_loading", False)
    if eager:
        env["AIVERSE_EAGER_LOADING"] = "1"
    runs = []
    report = {"schema": 1, "seed": str(args.seed), "order": "ABBA", "confidence": "descriptive", "runs": runs,
              "clientSha256": _digest(client), "gameJsonSha256": _digest(project / "game.json"),
              "frames": frames, "size": args.size, "map": args.map, "warmup": args.warmup,
              "fps": args.fps, "setting": args.setting, "a": args.a, "b": args.b}
    report["eagerLoading"] = eager
    detail = args.setting in DETAIL
    if args.capture:
        original, report["captureSha256"] = _capture(args.capture, args.map)
        if original[-1]["f"] >= frames:
            raise ValueError("raise --frames above the final replay frame")
        # Replay stops recording when its final pose is consumed. Capture that
        # exact callback and keep readback outside the timed interval.
        if detail:
            frames = original[-1]["f"]
            env["AIVERSE_EXIT_AFTER_FRAMES"] = str(frames)
            report["frames"] = frames
        env["AIVERSE_PULSE_ROUTE"] = str(args.capture.resolve(strict=True))
    else:
        fly = _fly(args.route, frames)
        env["AIVERSE_CAM_FLY"] = report["route"] = args.route

    out = args.out.absolute()
    out.mkdir(mode=0o700, exist_ok=False)
    command = [str(client), "--project", str(project), "--map", str(args.map), "--spectate", "--size", args.size]
    control_frame = None
    reference = None
    for index, variant in enumerate(report["order"], 1):
        level = args.a if variant == "A" else args.b
        capture = out / f"{index}-{variant}.jsonl"
        env["AIVERSE_PULSE_CAPTURE"] = str(capture)
        env[variable(args.setting)] = level
        if detail:
            env["AIVERSE_SCREENSHOT"] = str(capture.with_suffix(".ppm"))
        child = subprocess.run(command, env=env, cwd=out, stdin=subprocess.DEVNULL,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=args.timeout)
        if child.returncode:
            raise ValueError(f"client failed in run {index} with status {child.returncode}")
        if not capture.is_file():
            raise ValueError(f"no completed recording from run {index}, check project, route and client support")
        startup_views = []
        samples, digest = _capture(capture, args.map, startup_views=startup_views)
        if detail:
            final = [s for s in samples if s["f"] == frames]
            if len(final) != 1:
                raise ValueError("missing telemetry for the screenshot frame")
            if control_frame:
                _check_match(control_frame, final)
            control_frame = final
            if not args.capture:
                _verify_fly(startup_views + [s for s in samples if s["f"] <= frames], fly)
        if args.capture:
            _check_match(original, samples, replay=True)
            if detail:
                if final[0] != samples[-1]:
                    raise ValueError("control frame is not the final replay pose")
                samples = samples[:-1]
        else:
            samples = verified_flight(samples, startup_views, args.map, frames, fly)
        if len(samples) - args.warmup < 30:
            raise ValueError("need at least 30 measured frames after warm-up")
        if reference is None:
            reference = samples
            required = SETTINGS if detail else SETTINGS[:2]
            report["fixedQuality"] = {key: samples[0]["ctx"].get(key) for key in SETTINGS
                                      if key != args.setting and (key in required or key in samples[0]["ctx"])}
        else:
            _check_match(reference, samples)
        for f in samples + (control_frame or []):
            if f["ctx"].get(args.setting) != observed(args.setting, level):
                raise ValueError(f"{args.setting} level not observed in run {index}, frame {f['f']}")
            for other in SETTINGS:
                if other == args.setting:
                    continue
                fixed = report["fixedQuality"]
                if (other in fixed) != (other in f["ctx"]) or f["ctx"].get(other) != fixed.get(other):
                    raise ValueError(f"uncontrolled {other} quality change in run {index}")
        measured = samples[args.warmup:]
        runs.append({"file": capture.name, "variant": variant, "captureSha256": digest,
                     "firstFrame": measured[0]["f"], "lastFrame": measured[-1]["f"],
                     "summary": _metrics(measured, 1000 / args.fps)})

        if detail:
            runs[-1]["image"] = capture.with_suffix(".ppm").name
    if detail:
        report["visual"] = compare_frames(out, runs)
    if (_digest(client) != report["clientSha256"] or _digest(project / "game.json") != report["gameJsonSha256"]
            or (args.capture and _digest(args.capture) != report["captureSha256"])):
        raise ValueError("client, project descriptor or source capture changed during experiment")
    report.update(sameObservedRoute=True, pairs=[_delta(runs, 1, 2), _delta(runs, 4, 3)],
                  control={"aDeltaP95Ms": _delta(runs, 1, 4)["deltaP95Ms"],
                           "bDeltaP95Ms": _delta(runs, 2, 3)["deltaP95Ms"]})
    for item in runs:
        path = out / item["file"]
        if path.is_symlink() or not path.is_file() or _digest(path) != item["captureSha256"]:
            raise ValueError("recording changed before report creation")
    with (out / "report.json").open("x", encoding="utf-8") as file:
        json.dump(report, file, allow_nan=False, indent=2)
        file.write("\n")
    return report


def parser():
    cli = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    cli.add_argument("--client", type=Path, required=True)
    cli.add_argument("--project", type=Path, required=True)
    cli.add_argument("--out", type=Path, required=True, help="new local directory under an existing build root")
    cli.add_argument("--setting", choices=SETTINGS, required=True)
    cli.add_argument("--a", choices=LEVELS, required=True)
    cli.add_argument("--b", choices=LEVELS, required=True)
    route = cli.add_mutually_exclusive_group(required=True)
    route.add_argument("--route", help="programmatic AIVERSE_CAM_FLY path")
    route.add_argument("--capture", type=Path, help="PULSE recording with complete v1 camera poses")
    cli.add_argument("--eager-loading", action="store_true",
                     help="load assets up front for stable startup offsets, changes the memory workload")
    cli.add_argument("--seed", type=int, default=1, help="fixed GameClient match seed, use the source seed for replay")
    cli.add_argument("--map", type=int, default=0)
    cli.add_argument("--frames", type=int, help="callback limit (390 for fly-through, 1800 for replay)")
    cli.add_argument("--warmup", type=int, default=30, help="initial gameplay samples to exclude")
    cli.add_argument("--size", default="960x540")
    cli.add_argument("--fps", type=int, default=60, help="budget for reported overages")
    cli.add_argument("--timeout", type=int, default=120, help="seconds per run")
    return cli


if __name__ == "__main__":
    args = parser().parse_args()
    try:
        print(json.dumps(run(args), allow_nan=False, separators=(",", ":")))
    except subprocess.TimeoutExpired:
        sys.exit("PULSE client timed out")
    except FileExistsError:
        sys.exit("PULSE requires a fresh output directory and report")
    except OSError:
        sys.exit("PULSE could not read inputs, launch the client or save outputs")
    except ValueError as error:
        sys.exit(str(error))
