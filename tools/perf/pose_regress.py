#!/usr/bin/env python3
"""Performance and image regression for named walk poses (native renderbench).

For every renderbench recipe with ``walk.poses`` (or the --scene files given) this runs
``aiverse_renderbench --scene <recipe> --walk --start <pose> --capture <ppm> --freeze-time <t>
--output <report>`` once per pose, then compares each still and the frame pacing with a stored
baseline of the same machine:

  image: PSNR and the share of pixels whose worst channel differs by more than 8;
  time:  GPU frame span p50 / p95 (renderbench gpuPasses, AIVERSE_GPU_PASSES=1, Metal) where the device
         has a GPU timeline, otherwise walk.framePacing p50 / p95. Wall-clock pacing is locked to the
         display refresh (8.33 ms at 120 Hz, 10.00 ms at 100 Hz), so it only serves devices without GPU
         timing; a baseline recorded with the other source is not compared (re-record it).

  python3 tools/perf/pose_regress.py --renderbench build/perf/aiverse_renderbench --out perf/current \
      --baseline perf/baseline [--update-baseline] [--scene examples/web-walk-project/scene/scene.json]

Exit codes: 0 no regression (or no baseline yet), 1 regression or a pose failed, 2 usage.
The baseline is only replaced with --update-baseline, never implicitly. Writes <out>/summary.json and,
under GitHub Actions, a table to $GITHUB_STEP_SUMMARY. Standard library only.
"""
from __future__ import annotations

import argparse
import json
import math
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SEARCH_DIRS = ("examples", "demos")


def find_recipes() -> list[Path]:
    """Recipes (scene.json) under examples/ and demos/ that name walk poses."""
    found = []
    for d in SEARCH_DIRS:
        base = ROOT / d
        if not base.is_dir():
            continue
        for p in sorted(base.rglob("scene.json")):
            try:
                data = json.loads(p.read_text(encoding="utf-8"))
            except (OSError, ValueError):
                continue
            if isinstance(data, dict) and isinstance(data.get("walk"), dict) and data["walk"].get("poses"):
                found.append(p)
    return found


def recipe_poses(recipe: Path) -> list[str]:
    data = json.loads(recipe.read_text(encoding="utf-8"))
    return list(data["walk"]["poses"].keys())


def recipe_key(recipe: Path) -> str:
    rel = recipe.resolve().relative_to(ROOT) if recipe.resolve().is_relative_to(ROOT) else Path(recipe.name)
    return str(rel.parent).replace("/", "__").replace("\\", "__")


def read_ppm(path: Path):
    b = path.read_bytes()
    fields, i = [], 0
    while len(fields) < 4:
        while chr(b[i]).isspace():
            i += 1
        if b[i] == 0x23:  # comment
            while b[i] != 0x0A:
                i += 1
            continue
        s = ""
        while not chr(b[i]).isspace():
            s += chr(b[i])
            i += 1
        fields.append(s)
    if fields[0] != "P6" or fields[3] != "255":
        raise ValueError(f"{path.name}: only 8-bit P6 PPM is supported")
    return int(fields[1]), int(fields[2]), b[i + 1:]


def compare_images(a: Path, b: Path) -> dict:
    wa, ha, da = read_ppm(a)
    wb, hb, db = read_ppm(b)
    if (wa, ha) != (wb, hb):
        return {"error": f"size {wa}x{ha} vs {wb}x{hb}"}
    n = wa * ha
    se = 0
    changed = 0
    for p in range(n):
        o = p * 3
        worst = 0
        for c in range(3):
            d = da[o + c] - db[o + c]
            se += d * d
            if abs(d) > worst:
                worst = abs(d)
        if worst > 8:
            changed += 1
    mse = se / (n * 3)
    return {"psnr": math.inf if mse == 0 else 10 * math.log10(255 * 255 / mse), "changedPixels": changed / n}


def pacing(report: dict) -> dict | None:
    gp = report.get("gpuPasses") or {}
    span = gp.get("frameSpan") if gp.get("enabled") else None
    if span and span.get("p50Ms") is not None:
        out = {k: span.get(k) for k in ("frames", "p50Ms", "p95Ms", "maxMs")}
        out["source"] = "gpu"
        return out
    fp = (report.get("walk") or {}).get("framePacing")
    if not fp:
        return None
    out = {k: fp.get(k) for k in ("frames", "p50Ms", "p95Ms", "maxMs")}
    out["source"] = "pacing"
    return out


def prepare_recipe(recipe: Path) -> None:
    """Generate a recipe's model when it is not checked in: examples keep generated geometry out of git
    (web-walk-project writes room.gltf with scene/make_room.py). Runs the folder's make_*.py scripts."""
    try:
        model = json.loads(recipe.read_text(encoding="utf-8")).get("model")
    except (OSError, ValueError):
        return
    if not isinstance(model, str) or (recipe.parent / model).is_file():
        return
    for script in sorted(recipe.parent.glob("make_*.py")):
        print(f"[perf] {recipe.parent.name}: {model} missing, running {script.name}", file=sys.stderr)
        subprocess.run([sys.executable, "-I", str(script)], cwd=recipe.parent, check=True)


def run_pose(args, recipe: Path, pose: str, out_dir: Path) -> dict:
    ppm, rep = out_dir / f"{pose}.ppm", out_dir / f"{pose}.report.json"
    for f in (ppm, rep):
        f.unlink(missing_ok=True)
    cmd = [args.renderbench, "--scene", str(recipe), "--walk", "--start", pose,
           "--capture", str(ppm), "--capture-frames", str(args.frames),
           "--freeze-time", str(args.time), "--output", str(rep)]
    if args.profile:
        cmd += ["--profile", args.profile]
    started = time.monotonic()
    entry: dict = {"errors": []}
    try:
        env = dict(os.environ, AIVERSE_GPU_PASSES="1")   # per-encoder GPU timeline where the device has one
        proc = subprocess.run(cmd, cwd=recipe.parent, capture_output=True, text=True, timeout=args.timeout, env=env)
        (out_dir / f"{pose}.log").write_text(proc.stdout + proc.stderr, encoding="utf-8")
        if proc.returncode != 0:
            entry["errors"].append(f"renderbench exit {proc.returncode}")
    except subprocess.TimeoutExpired:
        entry["errors"].append(f"timeout after {args.timeout} s")
    entry["seconds"] = round(time.monotonic() - started, 1)
    if rep.is_file():
        report = json.loads(rep.read_text(encoding="utf-8"))
        entry["framePacing"] = pacing(report)
        entry["walkPose"] = report.get("walkPose")
        if report.get("error"):
            entry["errors"].append(str(report["error"]))
    else:
        entry["errors"].append("no report")
    if not ppm.is_file():
        entry["errors"].append("no capture")
    if entry["errors"]:
        log = out_dir / f"{pose}.log"
        tail = log.read_text(encoding="utf-8", errors="replace").splitlines()[-15:] if log.is_file() else []
        for line in tail:
            print(f"[perf]   {pose}| {line}", file=sys.stderr)
    return entry


def judge(args, entry: dict, cur: Path, base: Path) -> list[str]:
    """Fill entry['image'] / entry['timing'] against the baseline and return regression messages."""
    problems = []
    bppm, bjson = base.with_suffix(".ppm"), base.with_suffix(".report.json")
    if bppm.is_file() and cur.with_suffix(".ppm").is_file():
        img = compare_images(bppm, cur.with_suffix(".ppm"))
        entry["image"] = img
        if "error" in img:
            problems.append(f"image {img['error']}")
        elif img["psnr"] < args.min_psnr or img["changedPixels"] > args.max_changed:
            problems.append(f"image changed: PSNR {img['psnr']:.1f} dB, {img['changedPixels'] * 100:.2f}% pixels")
    if bjson.is_file() and entry.get("framePacing"):
        old = pacing(json.loads(bjson.read_text(encoding="utf-8")))
        if old and old.get("source") != entry["framePacing"].get("source"):
            entry["timing"] = {"note": f"baseline timing source {old.get('source')}, current "
                                       f"{entry['framePacing'].get('source')}: not compared, re-record the baseline"}
        elif old:
            timing = {}
            for k, rel in (("p50Ms", args.max_p50), ("p95Ms", args.max_p95)):
                o, n = old.get(k), entry["framePacing"].get(k)
                if o is None or n is None:
                    continue
                timing[k] = {"baseline": o, "current": n, "delta": round(n - o, 3)}
                if n > o * (1 + rel) and n - o > args.min_ms:
                    problems.append(f"{k} {o:.2f} -> {n:.2f} ms (+{(n / o - 1) * 100:.0f}%)")
            entry["timing"] = timing
    return problems


def fmt_image(e: dict) -> str:
    img = e.get("image")
    if not img:
        return "no baseline"
    if "error" in img:
        return img["error"]
    psnr = "identical" if img["psnr"] == math.inf else f"{img['psnr']:.1f} dB"
    return f"{psnr}, {img['changedPixels'] * 100:.2f}%"


def fmt_time(e: dict) -> str:
    fp = e.get("framePacing")
    if not fp:
        return "n/a"
    s = f"{'GPU' if fp.get('source') == 'gpu' else 'pacing'} p50 {fp['p50Ms']:.2f} / p95 {fp['p95Ms']:.2f} ms"
    t = e.get("timing")
    if t and "note" in t:
        s += " (baseline from the other timing source, not compared)"
    if t and "p95Ms" in t:
        s += f" (p95 {t['p95Ms']['delta']:+.2f})"
    return s


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--renderbench", required=True)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--baseline", type=Path)
    ap.add_argument("--update-baseline", action="store_true", help="replace the baseline with this run (explicit)")
    ap.add_argument("--scene", action="append", type=Path, help="recipe(s); default: all with walk.poses")
    ap.add_argument("--profile", default="", help="render profile passed to renderbench")
    ap.add_argument("--frames", type=int, default=120)
    ap.add_argument("--time", type=float, default=0.5)
    ap.add_argument("--timeout", type=int, default=600)
    ap.add_argument("--min-psnr", type=float, default=40.0)
    ap.add_argument("--max-changed", type=float, default=0.005, help="share of changed pixels allowed")
    ap.add_argument("--max-p50", type=float, default=0.10, help="allowed relative p50 growth")
    ap.add_argument("--max-p95", type=float, default=0.20, help="allowed relative p95 growth")
    ap.add_argument("--min-ms", type=float, default=1.0, help="ignore growth smaller than this (ms)")
    ap.add_argument("--retries", type=int, default=2, help="re-measure a pose whose only regression is timing")
    args = ap.parse_args()
    # Poses run with the recipe folder as working directory: a relative binary path would break there.
    args.renderbench = str(Path(args.renderbench).resolve())
    # renderbench runs with cwd = the recipe folder, so every path handed to it must be absolute.
    args.out = args.out.resolve()
    if args.baseline:
        args.baseline = args.baseline.resolve()

    recipes = [p.resolve() for p in (args.scene or find_recipes())]
    if not recipes:
        print("[perf] no recipe with walk.poses found", file=sys.stderr)
        return 2
    args.out.mkdir(parents=True, exist_ok=True)
    summary: dict = {"commit": os.environ.get("GITHUB_SHA", ""), "recipes": {}}
    regressions, failed = [], False
    for recipe in recipes:
        key = recipe_key(recipe)
        out_dir = args.out / key
        out_dir.mkdir(parents=True, exist_ok=True)
        prepare_recipe(recipe)
        poses = {}
        for pose in recipe_poses(recipe):
            entry = run_pose(args, recipe, pose, out_dir)
            if entry["errors"]:
                failed = True
            elif args.baseline:
                problems = judge(args, entry, out_dir / pose, args.baseline / key / pose)
                # Frame times on a shared machine are noisy (the first pose of a run also pays cold caches): a
                # timing-only regression is re-measured and only a slowdown that every attempt shows counts.
                # Image differences are deterministic and are never retried.
                attempt = 0
                while problems and attempt < args.retries and all(m.startswith(("p50Ms", "p95Ms")) for m in problems):
                    attempt += 1
                    print(f"[perf] {key}/{pose}: {'; '.join(problems)}; re-measuring ({attempt}/{args.retries})",
                          file=sys.stderr)
                    again = run_pose(args, recipe, pose, out_dir)
                    if again["errors"]:
                        entry, failed = again, True
                        problems = []
                        break
                    entry = again
                    entry["attempts"] = attempt + 1
                    problems = judge(args, entry, out_dir / pose, args.baseline / key / pose)
                for msg in problems:
                    regressions.append(f"{key}/{pose}: {msg}")
                    entry.setdefault("regressions", []).append(msg)
            poses[pose] = entry
            state = "FAILED " + "; ".join(entry["errors"]) if entry["errors"] else fmt_time(entry) + ", image " + fmt_image(entry)
            print(f"[perf] {key}/{pose}: {state}")
        summary["recipes"][key] = {"recipe": str(recipe.relative_to(ROOT)) if recipe.is_relative_to(ROOT) else recipe.name,
                                   "poses": poses}
    summary["regressions"] = regressions
    has_baseline = bool(args.baseline and args.baseline.is_dir() and any(args.baseline.iterdir()))
    summary["baseline"] = "present" if has_baseline else "missing"
    (args.out / "summary.json").write_text(json.dumps(summary, indent=1, default=str), encoding="utf-8")

    lines = ["## Pose performance regression", "",
             f"Baseline: {summary['baseline']}" + ("" if has_baseline else " (dispatch with update_baseline to record one)"), "",
             "| Recipe / pose | Frame time | Image vs baseline | Result |", "|---|---|---|---|"]
    for key, r in summary["recipes"].items():
        for pose, e in r["poses"].items():
            res = "failed" if e["errors"] else ("regression" if e.get("regressions") else "ok")
            lines.append(f"| {key}/{pose} | {fmt_time(e)} | {fmt_image(e)} | {res} |")
    if os.environ.get("GITHUB_STEP_SUMMARY"):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as f:
            f.write("\n".join(lines) + "\n")

    if args.update_baseline:
        if failed:
            print("[perf] not updating the baseline: a pose failed", file=sys.stderr)
            return 1
        if args.baseline is None:
            print("[perf] --update-baseline needs --baseline", file=sys.stderr)
            return 2
        if args.baseline.exists():
            shutil.rmtree(args.baseline)
        shutil.copytree(args.out, args.baseline)
        print(f"[perf] baseline updated from commit {summary['commit'] or 'local run'}")
        return 0
    for r in regressions:
        print(f"::error::pose regression {r}" if os.environ.get("GITHUB_ACTIONS") else f"[perf] REGRESSION {r}")
    return 1 if failed or regressions else 0


if __name__ == "__main__":
    sys.exit(main())
