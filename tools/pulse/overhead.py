"""Compare macOS callback durations in repeated PULSE-off/on/on/off blocks.

The macOS trace supplies 120-frame means. These include work and waits inside
the callback only. A runs cannot independently confirm their gameplay route.
"""
from pathlib import Path
import json
import os
import re
import statistics
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from survey import parser as survey_parser, flights, fingerprint
from experiment import client_environment, verified_flight, _capture, _digest, _fly, _check_match


def parser():
    cli = survey_parser()
    cli.description = __doc__
    cli.set_defaults(rows=1, duration=540)
    cli.add_argument("--series", type=int, default=1, help="complete ABBA blocks, 1–12 (default 1)")
    return cli


def _windows(log, ceiling):
    expected = ceiling // 120
    if log.tell() > 16 << 20:
        raise ValueError("platform log limit")
    log.seek(0)
    values = []
    for line in log:
        if line.startswith(b"[mac-frame] avg/120 "):
            match = re.search(rb"\beditor=([0-9]{1,8}(?:\.[0-9]{1,6})?) ms(?:\s|$)", line)
            if not match:
                raise ValueError("invalid timing window")
            values.append(float(match[1]))
            if len(values) == expected:
                # The first window includes startup. Ignore any later
                # callbacks during asynchronous screenshot readback.
                return values[1:]
    raise ValueError("incomplete platform timing windows")


def _summary(paired, repeats):
    # Descriptive consistency check, not a significance or causality test.
    # Require three complete blocks and compare against like-for-like repeats.
    median = statistics.median(paired)
    mad = statistics.median(abs(value - median) for value in paired)
    variation = statistics.median(abs(value) for value in repeats)
    sufficient = len(paired) >= 6
    same_direction = min(paired) > 0 or max(paired) < 0
    consistent = same_direction and abs(median) > max(mad, variation, .001)
    status = "insufficient_repeats" if not sufficient else "consistent_direction" if consistent else "noisy"
    return {"pairs": len(paired), "medianPairedDeltaMs": round(median, 6),
            "pairedMadMs": round(mad, 6), "medianAbsRepeatDeltaMs": round(variation, 6),
            "minPairedDeltaMs": min(paired), "maxPairedDeltaMs": max(paired),
            "sufficientRepeats": sufficient, "status": status, "confidence": "descriptive"}


def _publish(out, name, data):
    # Publish only a fully serialized report and never replace an existing file.
    path = out / name
    payload = json.dumps(data, allow_nan=False, indent=2) + "\n"
    file = tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=out, delete=False)
    temporary = Path(file.name)
    try:
        with file:
            file.write(payload)
        # A fresh, private output directory has a single publisher. Support
        # external Mac volumes that cannot create hard links.
        if path.exists() or path.is_symlink():
            raise FileExistsError
        temporary.replace(path)
    finally:
        temporary.unlink(missing_ok=True)


class Incomplete(ValueError):
    """Safe diagnostic without child output or local paths."""


# GPU-TWIN: exempt — bounded local process orchestration and diagnostic I/O.
def measure(args):
    series = getattr(args, "series", 1)
    if (sys.platform != "darwin" or args.duration < 240 or args.rows != 1
            or not 1 <= series <= 12 or getattr(args, "isolated_gl", False) or getattr(args, "replay", None) is not None):
        raise ValueError("use 1–12 ABBA blocks on one scripted macOS route of at least 240 frames")
    route = next(flights(args))[3]
    client, project = args.client.resolve(strict=True), args.project.resolve(strict=True)
    game = project / "game.json"
    if not client.is_file() or not os.access(client, os.X_OK) or not game.is_file():
        raise ValueError("invalid client or project")
    ceiling = args.duration + 180
    fly = _fly(route, ceiling)
    env = client_environment(args.seed, ceiling)
    env.update(AIVERSE_CAM_FLY=route, AIVERSE_FRAME_TRACE="1")
    command = [str(client), "--project", str(project), "--map", str(args.map), "--spectate", "--size", args.size]
    identity = (_digest(client), _digest(game))
    out = args.out.absolute()
    out.mkdir(mode=0o700, exist_ok=False)
    reference = route_hash = None
    runs, paired, repeats, captures = [], [], [], []
    try:
        for index, variant in enumerate("ABBA" * series, 1):
            stage = "client"
            trace = out / f"{index}-{variant}.jsonl"
            launch = dict(env)
            if variant == "B":
                launch["AIVERSE_PULSE_CAPTURE"] = str(trace)
            with tempfile.TemporaryFile(dir=out) as log:
                subprocess.run(command, cwd=out, env=launch, stdin=subprocess.DEVNULL,
                               stdout=subprocess.DEVNULL, stderr=log, check=True, timeout=args.timeout)
                stage = "timing_windows"
                windows = _windows(log, ceiling)
            run = {"variant": variant, "series": 1 + (index - 1) // 4,
                   "windowMeansMs": windows, "medianMs": statistics.median(windows)}
            if variant == "B":
                stage = "capture"
                startup = []
                samples, digest = _capture(trace, args.map, startup_views=startup)
                stage = "route_or_context"
                samples = verified_flight(samples, startup, args.map, ceiling, fly)
                levels = {(f["ctx"]["shadows"], f["ctx"]["postfx"]) for f in samples}
                if len(levels) != 1 or any("playback" in f["ctx"]["events"] for f in samples):
                    raise ValueError("unexpected workload")
                current = fingerprint(samples)
                if reference is None:
                    reference, route_hash = samples, current
                else:
                    _check_match(reference, samples)
                    if current != route_hash:
                        raise ValueError("changed workload")
                run["captureSha256"] = digest
                captures.append((trace, digest))
            elif trace.exists() or trace.is_symlink():
                stage = "unexpected_capture"
                raise ValueError("recording present in disabled run")
            runs.append(run)
            if index % 4 == 0:
                a1, b1, b2, a2 = (item["medianMs"] for item in runs[-4:])
                paired.extend((round(b1 - a1, 6), round(b2 - a2, 6)))
                repeats.extend((round(a2 - a1, 6), round(b2 - b1, 6)))

        stage = "identity"
        if identity != (_digest(client), _digest(game)) or any(
                path.is_symlink() or not path.is_file() or _digest(path) != digest for path, digest in captures):
            raise ValueError("changed input or capture")
    except (OSError, ValueError, subprocess.SubprocessError, ArithmeticError, KeyError, TypeError) as error:
        failure = {"schema": 1, "scope": "macCallback", "status": "incomplete", "stage": stage,
                   "series": series, "completedRuns": len(runs), "expectedRuns": 4 * series}
        _publish(out, "incomplete.json", failure)
        raise Incomplete(f"{stage} after {len(runs)} of {4 * series} complete runs") from error

    report = {"schema": 1, "scope": "macCallback", "order": "ABBA", "series": series, "runs": runs,
              "pairedDeltaMs": paired, "repeatDeltaMs": repeats, "summary": _summary(paired, repeats),
              "clientSha256": identity[0], "gameJsonSha256": identity[1],
              "map": args.map, "size": args.size, "seed": str(args.seed), "route": route,
              "routeCheck": {"a": "requestedOnly", "b": "matched", "bRouteSha256": route_hash}}
    _publish(out, "overhead.json", report)
    return report


if __name__ == "__main__":
    try:
        print(json.dumps(measure(parser().parse_args()), allow_nan=False))
    except Incomplete as failure:
        sys.exit(f"PULSE overhead incomplete at {failure}. Use a fresh output directory to retry.")
    except (OSError, ValueError, subprocess.SubprocessError, ArithmeticError):
        sys.exit("PULSE overhead refused. Use a fresh output directory, macOS and 1–12 scripted ABBA blocks.")
