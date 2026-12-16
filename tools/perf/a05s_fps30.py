#!/usr/bin/env python3
"""Measure existing A05s test APKs. Stdout is sanitized JSON, never logcat text."""
from __future__ import annotations

import argparse
from contextlib import contextmanager
import json
import os
import re
import shlex
import signal
import subprocess
import sys
import time

PACKAGES = {
    "castle": "com.aiverse.strataaccept",
    "spheres": "com.aiverse.strataspheres",
    "skirmish": "com.aiverse.ironandgold",
}
CANDIDATES = {scene: "com.aiverse.test.a05s." + scene for scene in PACKAGES}
RECOOKED = {"spheres": "com.aiverse.test.a05s.recook.spheres"}
KEYS = ["debug.aiverse.args"] + ["debug.aiverse.env" + str(i) for i in range(16)]
WINDOW = re.compile(
    r"\[perf\] window backend=(gles|vulkan) frames=([0-9]{1,6}) fps=([0-9]{1,4}\.[0-9]) "
    r"wall_ms avg=([0-9]{1,6}\.[0-9]{2}) p50=[0-9.]+ p95=[0-9.]+ p99=([0-9]{1,6}\.[0-9]{2}) "
)
FIRST = re.compile(r"\[loading\] first map frame in ([0-9]{1,8}\.[0-9]) ms")
EPOCH = re.compile(r"^\s*([0-9]{10}\.[0-9]+)\s")
RENDER = re.compile(r"\[gfx\] screen \d+x\d+, render (\d{2,5})x(\d{2,5})")


class ProbeError(Exception):
    """Fixed messages only. Raw Android and host output never crosses this boundary."""


def parse(lines, api):
    """PerfLog is configured for five seconds. Never mix processes or APIs."""
    windows, first_ms, first_at, render = [], None, None, None
    for line in lines:
        stamp = EPOCH.match(line)
        at = float(stamp[1]) if stamp else None
        first = FIRST.search(line)
        if first:
            if first_ms is not None:
                raise ProbeError("multiple map starts")
            first_ms, first_at = float(first[1]), at
        size = RENDER.search(line)
        if size:
            render = [int(size[1]), int(size[2])]
        if "[perf] window" not in line:
            continue
        m = WINDOW.search(line)
        if not m or m[1] != api:
            raise ProbeError("invalid or mixed PerfLog windows")
        frames, fps, avg, p99 = int(m[2]), float(m[3]), float(m[4]), float(m[5])
        if not frames or min(fps, avg, p99) <= 0:
            raise ProbeError("invalid measurement")
        # avg is rounded to hundredths of a millisecond. A complete window
        # can appear up to frames*0.005 ms shorter than the five-second target.
        elapsed = frames * avg / 1000
        if elapsed + frames * .000005 < 5 or elapsed > 60:
            raise ProbeError("incomplete or stalled five-second window")
        if abs(avg - 1000 / fps) > .006 + 50 / (fps * (fps - .05)):
            raise ProbeError("inconsistent wall and frame rates")
        windows.append((at, elapsed, [frames, fps, avg, p99]))
    # Always discard two complete windows. With epoch timestamps also reject
    # windows starting within five seconds of the first real map frame.
    steady = [w for at, sec, w in windows[2:]
              if first_at is None or (at is not None and at-sec >= first_at+5)]
    return steady, first_ms, render


def score(windows):
    """Each printed window is already a consecutive >=5s PerfLog chunk."""
    if len(windows) < 2:
        return {"fps30": "insufficient", "windows": windows}
    seconds = sum(n / fps for n, fps, _, _ in windows)
    mean = sum(w[0] for w in windows) / seconds
    slow = min(w[1] for w in windows)
    worst = max(w[3] for w in windows)
    return {"fps30": "pass" if slow >= 30 and mean >= 30 and worst <= 100 else "fail",
            "mean_fps": round(mean, 2), "min_5s_fps": slow, "worst_p99_ms": worst, "windows": windows}


def adb(*args, optional=False, timeout=12):
    try:
        p = subprocess.run([os.environ.get("ADB", "adb"), *args], stdout=subprocess.PIPE,
                           stderr=subprocess.DEVNULL, text=True, errors="replace", timeout=timeout)
    except (OSError, subprocess.TimeoutExpired):
        raise ProbeError("adb unavailable or timed out") from None
    if p.returncode and not (optional and p.returncode == 1):
        raise ProbeError("adb command failed")
    return p.stdout.rstrip("\r\n")


def shell(*args, optional=False):
    return adb("shell", shlex.join(args), optional=optional)


def condition(command):
    return adb("shell", command, optional=True)


def ready():
    if not re.fullmatch(r"SM-A057[A-Z]", shell("getprop", "ro.product.model")):
        raise ProbeError("select a Galaxy A05s with ANDROID_SERIAL")
    if (condition("dumpsys power | grep -m1 -oE 'mWakefulness=[A-Za-z]+'") != "mWakefulness=Awake"
            or condition("dumpsys window policy | grep -m1 -oE 'showing=(true|false)'") != "showing=false"):
        raise ProbeError("display asleep, locked or state unknown")


def pid(package):
    value = shell("pidof", package, optional=True)
    if value and not re.fullmatch(r"[1-9][0-9]*", value):
        raise ProbeError("ambiguous app process")
    return value


@contextmanager
def temporary(values):
    # The 16 slots are global. Never replace existing arguments, including
    # those beyond the slots we need. Only mutate a verified idle setup.
    if len(values) > len(KEYS) or any(shell("getprop", k) for k in KEYS):
        raise ProbeError("debug properties already in use")
    changed = {}
    try:
        for k, v in zip(KEYS, values):
            if shell("getprop", k):
                raise ProbeError("another benchmark started")
            changed[k] = v
            shell("setprop", k, v)
            if shell("getprop", k) != v:
                raise ProbeError("property update failed")
        yield
    finally:
        failed = False
        for k, v in reversed(list(changed.items())):
            for _ in range(3):
                try:
                    current = shell("getprop", k)
                    if current == v:
                        shell("setprop", k, "")
                    if not shell("getprop", k):
                        break
                except ProbeError:
                    pass
                time.sleep(.25)
            else:
                failed = True
        if failed:
            raise ProbeError("could not restore temporary debug settings")


def metadata(package):
    info = condition("dumpsys package " + package + " | grep -E '^ *versionCode=|^ *versionName=|^ *lastUpdateTime='")
    version = re.search(r"\bversionName=([0-9]+(?:\.[0-9]+){1,3})\s", info + "\n")
    code = re.search(r"\bversionCode=([0-9]+)\b", info)
    date = re.search(r"\blastUpdateTime=(\d{4}-\d{2}-\d{2})", info)
    if not version or not code or not date:
        raise ProbeError("test package absent or version unavailable")
    return {"installed_version": version[1], "version_code": int(code[1]), "updated": date[1]}


DIAGNOSTICS = {
    "geometry-only": "AIVERSE_GEOMETRY_ONLY=1",
    "shadows-off": "AIVERSE_SHADOWS=off",
    "render-360": "AIVERSE_RENDER_SCALE=0.333333",
}


def strata_metrics(lines):
    """Last completed STRATA window, limited to documented numeric fields."""
    last = None
    for line in lines:
        if "[strata] enabled=" not in line:
            continue
        row = dict(re.findall(
            r"\b(enabled|instances|staged|portableSources|autoStrata|autoLod|failures|"
            r"strataTris/frame|triangleTarget|errorScale|cooked|cookStale|"
            r"cameraModelTris/frame|shadowModelTris/frame|drawCalls/frame|draws/frame|fallbacks/frame)"
            r"=([0-9]{1,10}(?:\.[0-9]{1,2})?)(?=\s|$)", line))
        if {"enabled", "instances", "strataTris/frame"} <= row.keys():
            last = {key: float(value) for key, value in row.items()}
    return last


QUALITY = re.compile(
    r"\[quality\] (down|up): shadows ([0-3]) lights ([0-3]) materials (-1|[0-2]) "
    r"resolution ([01]\.\d{3}) \(window (\d{1,5}\.\d) ms,"
    r"(?: best \d{1,10}\.\d ms, previous step [+-]\d{1,8}%\) screen=(playing|results)(?=\s|$))?"
)


def quality_steps(lines):
    """Only recorded transitions. An empty list does not prove a locked governor."""
    return [dict(direction=m[1], shadows=int(m[2]), lights=int(m[3]), materials=int(m[4]),
                 scale=float(m[5]), window_ms=float(m[6]), **({"screen": m[7]} if m[7] else {}))
            for line in lines if (m := QUALITY.search(line))]


def results_step(result):
    """Regression check for the heavy post-match sphere fixture. FPS is scored separately."""
    if (result.get("first_map_ms") is None or not verified_geometry(result.get("strata"))
            or len(result.get("windows", [])) < 2):
        return "unverified"
    observed = any(step.get("screen") == "results" and step["direction"] == "down"
                   and step["window_ms"] > 0 for step in result.get("quality_steps", []))
    return "pass" if observed else "fail"


def complete_trace(lines):
    # GameView prints STRATA once per 300 rendered frames. On a slow
    # fallback path seven five-second windows can contain fewer than 100.
    # Stop waiting after one extra second at 60 fps if the trace is absent.
    return (strata_metrics(lines) is not None or
            sum(int(m[2]) for line in lines if (m := WINDOW.search(line))) >= 360)


def verified_geometry(stats):
    # Mixed stale and current sources can still draw STRATA triangles.
    return (bool(stats) and stats["enabled"] == 1 and stats["instances"] > 0
            and stats["strataTris/frame"] > 0 and stats.get("failures") == 0
            and stats.get("cookStale") == 0 and stats.get("cooked", 0) > 0
            and stats.get("fallbacks/frame") == 0)


def sample(scene, api, strata_log=False, triangle_budget=None, candidate=False, diagnostic=None,
           recooked=False, extended=False):
    if extended and (not recooked or strata_log or diagnostic or triangle_budget is not None):
        raise ProbeError("extended run requires the default recooked scene")
    required_windows = 18 if extended else 7
    if recooked and (candidate or scene not in RECOOKED):
        raise ProbeError("invalid recooked candidate")
    if (strata_log and scene == "skirmish") or (diagnostic is not None and
                                                 (scene == "skirmish" or diagnostic not in DIAGNOSTICS)):
        raise ProbeError("invalid test scene diagnostic")
    if triangle_budget is not None and (scene == "skirmish" or type(triangle_budget) is not int
                                        or not 0 <= triangle_budget <= 100_000_000):
        raise ProbeError("invalid STRATA budget")
    ready()
    package = (RECOOKED if recooked else CANDIDATES if candidate else PACKAGES)[scene]
    info = metadata(package)
    if (candidate or recooked) and (info["installed_version"] != "0.1.0.6" or info["version_code"] != 60001):
        raise ProbeError("unexpected candidate package version")
    if any(pid(p) for p in (*PACKAGES.values(), *CANDIDATES.values(), *RECOOKED.values())):
        raise ProbeError("test application already running")
    target = shell("cmd", "package", "resolve-activity", "--brief", package).splitlines()
    if not target or not re.fullmatch(re.escape(package) + r"/[.A-Za-z0-9_]+", target[-1]):
        raise ProbeError("unexpected launcher")
    gfx = "gl" if api == "gles" else "vulkan"
    values = ["--map 0 --spectate --gfx " + gfx, "AIVERSE_PERF_LOG=5",
              "AIVERSE_EXIT_AFTER_FRAMES=" + ("10000" if extended else "1900"), "AIVERSE_SEED=3", "AIVERSE_GFX=" + gfx]
    if scene != "skirmish":
        values += ["AIVERSE_STRATA=on"]
        if diagnostic:
            values.append(DIAGNOSTICS[diagnostic])
        if triangle_budget is not None:
            values.append("AIVERSE_STRATA_TRI_BUDGET=" + str(triangle_budget))
        if strata_log:
            values.append("AIVERSE_STRATA_LOG=1")
    with temporary(values):
        stamp = shell("date", "+%s")
        if not re.fullmatch(r"[0-9]{10}", stamp):
            raise ProbeError("device clock unavailable")
        ready()
        if pid(package):
            raise ProbeError("test application started elsewhere")
        process = ""
        try:
            status = shell("am", "start", "-W", "-n", target[-1])
            if "Status: ok" not in status or "Warning:" in status or "Error:" in status:
                raise ProbeError("could not launch an idle test activity")
            started = time.monotonic()
            for _ in range(30):
                process = pid(package)
                if process:
                    break
                time.sleep(.2)
            if not process:
                raise ProbeError("test process did not start")
            # No device-wide dumps. Restrict on-device to this PID, launch,
            # tag and numeric diagnostic lines. No files or screen capture.
            extra = "|\\[strata\\] enabled=" if strata_log else ""
            if strata_log or extended:
                extra += "|\\[quality\\] (down|up): shadows "
            command = ("logcat -b main -d -v epoch -T " + stamp + ".000 --pid=" + process +
                       " -s AIVERSE:I | grep -E '\\[perf\\] (window|summary)|\\[loading\\] first map frame|\\[gfx\\] screen " + extra + "'")
            while time.monotonic() - started < 190:
                time.sleep(2)
                lines = condition(command).splitlines()
                # Wait past the first possible quality recovery on extended runs.
                count = sum("[perf] window" in line for line in lines)
                if ((count >= required_windows and (not strata_log or complete_trace(lines))) or
                        any("[perf] summary" in line for line in lines)):
                    break
                if not count and time.monotonic() - started > 35:
                    raise ProbeError("no PerfLog window in 35 seconds")
                if pid(package) != process:
                    lines = condition(command).splitlines()
                    if (sum("[perf] window" in line for line in lines) < required_windows and
                            not any("[perf] summary" in line for line in lines)):
                        raise ProbeError("missing PerfLog summary")
                    break
            else:
                raise ProbeError("device run timed out")
            steady, first, render = parse(lines, api)
            result = dict(score(steady), **info, scene=scene, api=api, map=0, render=render,
                          first_map_ms=first,
                          source="recooked" if recooked else "candidate" if candidate else "installed",
                          strata_requested=scene != "skirmish", strata_log=strata_log,
                          triangle_budget=triangle_budget, diagnostic=diagnostic,
                          comparison_only=bool(diagnostic or strata_log or triangle_budget is not None))
            if extended:
                result["extended"] = True
                if len(steady) < required_windows - 2:
                    result["fps30"] = "insufficient"
            if strata_log or extended:
                result["quality_steps"] = quality_steps(lines)
            if strata_log:
                stats = result["strata"] = strata_metrics(lines)
                if not verified_geometry(stats):
                    result["fps30"] = "unverified_strata"
            if first is None:
                result["fps30"] = "unverified_map"
            return result
        finally:
            # Never stop an unrelated process or an application that was in use.
            if process and pid(package) == process:
                shell("am", "force-stop", package)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--api", choices=("gles", "vulkan"), required=True)
    src = parser.add_mutually_exclusive_group(required=True)
    src.add_argument("--scene", choices=PACKAGES)
    src.add_argument("--stdin", action="store_true", help="evaluate one existing five-second PerfLog run")
    parser.add_argument("--strata-log", action="store_true", help="diagnostic run only, excluded from acceptance")
    parser.add_argument("--triangle-budget", type=int, help="override STRATA triangle target (0 disables it)")
    build = parser.add_mutually_exclusive_group()
    build.add_argument("--candidate", action="store_true", help="select the isolated original-content package")
    build.add_argument("--recooked", action="store_true", help="select the isolated recooked sphere package")
    parser.add_argument("--extended", action="store_true",
                        help="observe 18 five-second windows on the unmodified recooked run")
    parser.add_argument("--require-results-step", action="store_true",
                        help="also require a measured quality step on the recooked results screen")
    parser.add_argument("--diagnostic", choices=DIAGNOSTICS,
                        help="triage only, excluded from the full scene acceptance")
    args = parser.parse_args()
    if args.extended and (not args.recooked or args.strata_log or args.diagnostic or
                          args.require_results_step or args.triangle_budget is not None):
        parser.error("--extended needs --recooked without diagnostics or quality overrides")
    if args.require_results_step:
        if not args.recooked or args.diagnostic or args.triangle_budget is not None:
            parser.error("--require-results-step needs --recooked without quality overrides")
        args.strata_log = True
    if args.diagnostic and args.scene not in ("castle", "spheres"):
        parser.error("--diagnostic requires --scene castle or spheres")
    if args.recooked and args.scene not in RECOOKED:
        parser.error("--recooked requires --scene spheres")
    if args.candidate and not args.scene:
        parser.error("--candidate requires --scene")
    if args.triangle_budget is not None and args.scene not in ("castle", "spheres"):
        parser.error("--triangle-budget requires --scene castle or spheres")
    if args.strata_log and args.scene not in ("castle", "spheres"):
        parser.error("--strata-log requires --scene castle or spheres")

    def interrupted(*unused):
        raise KeyboardInterrupt

    signal.signal(signal.SIGTERM, interrupted)
    try:
        if args.stdin:
            steady, _, _ = parse(sys.stdin, args.api)
            result = dict(score(steady), api=args.api, source="baseline")
        else:
            result = sample(args.scene, args.api, args.strata_log, args.triangle_budget, args.candidate,
                            args.diagnostic, args.recooked, args.extended)
    except (ProbeError, KeyboardInterrupt) as exc:
        print(json.dumps({"fps30": "error", "reason": str(exc) or "interrupted"}))
        return 2
    if args.require_results_step:
        result["results_step"] = results_step(result)
    print(json.dumps(result, sort_keys=True, allow_nan=False))
    return 0 if result["fps30"] == "pass" and result.get("results_step", "pass") == "pass" else 1


if __name__ == "__main__":
    sys.exit(main())
