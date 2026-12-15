"""Measure PULSE callback overhead with the macOS platform's 120-frame timing windows."""
from pathlib import Path
import json
import re
import statistics
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from survey import parser, flights
from experiment import client_environment, verified_flight, _capture, _fly, _check_match


def measure(args):
    if sys.platform != "darwin" or args.duration < 240 or args.rows != 1:
        raise ValueError("use one macOS route of at least 240 frames")
    route = next(flights(args))[3]
    client, project = args.client.resolve(strict=True), args.project.resolve(strict=True)
    if not client.is_file() or not (project / "game.json").is_file():
        raise ValueError("invalid project")
    ceiling = args.duration + 180
    env = client_environment(args.seed, ceiling)
    env.update(AIVERSE_CAM_FLY=route, AIVERSE_FRAME_TRACE="1")
    out = args.out.absolute()
    out.mkdir(mode=0o700, exist_ok=False)
    reference = None
    runs = []
    for i, variant in enumerate("ABBA", 1):
        trace = out / f"{i}-{variant}.jsonl"
        if variant == "B":
            env["AIVERSE_PULSE_CAPTURE"] = str(trace)
        else:
            env.pop("AIVERSE_PULSE_CAPTURE", None)
        with tempfile.TemporaryFile(dir=out) as log:
            subprocess.run([str(client), "--project", str(project), "--map", str(args.map), "--spectate",
                            "--size", args.size], cwd=out, env=env, stdin=subprocess.DEVNULL,
                           stdout=subprocess.DEVNULL, stderr=log, check=True, timeout=args.timeout)
            log.seek(0)
            values = [float(m[1]) for line in log if (m := re.search(rb"\[mac-frame\] avg/120 .*?editor=([0-9.]+) ms", line))]
        if len(values) < ceiling // 120 or (variant == "A" and trace.exists()):
            raise ValueError("incomplete platform timing windows")
        if variant == "B":
            startup = []
            samples, _ = _capture(trace, args.map, startup_views=startup)
            samples = verified_flight(samples, startup, args.map, ceiling, _fly(route, ceiling))
            if reference is not None:
                _check_match(reference, samples)
            reference = samples
        # Ignore startup and asynchronously delivered final callbacks.
        windows = values[1:ceiling // 120]
        runs.append({"variant": variant, "windowMeansMs": windows, "medianMs": statistics.median(windows)})
    def delta(a, b):
        return round(runs[b-1]["medianMs"] - runs[a-1]["medianMs"], 6)
    report = {"schema": 1, "scope": "macCallback", "order": "ABBA", "runs": runs,
              "pairedDeltaMs": [delta(1, 2), delta(4, 3)], "repeatDeltaMs": [delta(1, 4), delta(2, 3)]}
    with (out / "overhead.json").open("x", encoding="utf-8") as file:
        json.dump(report, file, allow_nan=False, indent=2)
    return report


if __name__ == "__main__":
    cli = parser()
    cli.description = __doc__
    cli.set_defaults(rows=1, duration=540)
    try:
        print(json.dumps(measure(cli.parse_args()), allow_nan=False))
    except (OSError, ValueError, subprocess.SubprocessError, ArithmeticError):
        sys.exit("PULSE overhead run incomplete. Check macOS frame trace and use a fresh output directory.")
