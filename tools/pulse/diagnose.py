#!/usr/bin/env python3
"""Explain a PULSE frame using comparable observations and matching local documents.

    python3 -I -B tools/pulse/diagnose.py --capture TRACE --project GAME --engine ENGINE

The default is the longest non-startup frame. Relative source hints require
matching game.json and map bytes. No client, game script or build tool is run.
"""
from __future__ import annotations

import hashlib
import io
import json
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import analyze
import resolve


def _safe(label):
    return bool(re.fullmatch(r"[a-zA-Z0-9_][a-zA-Z0-9_.-]{0,62}", label)) and ".." not in label


def _source(label):
    if not _safe(label):
        return False
    if ecs := resolve.ECS.fullmatch(label):
        return bool(ecs[1] or not ecs[2].startswith("id."))
    resource = resolve.TYPE.fullmatch(label)
    return bool(resolve.LUA.fullmatch(label) or resource and int(resource[1]) <= 65535)


def _identity(project, report):
    # Mirror the Studio document guard. Use only a canonical map.N index into
    # the operator's own manifest. Never use a filename supplied by the trace.
    match = re.fullmatch(r"map\.(0|[1-9][0-9]{0,4})", report.get("mapRegion", ""))
    if not match or not report.get("projectIdentity") or not report.get("mapIdentity"):
        return "unverified"
    try:
        scan = resolve._Scan(project)
        game, data = scan.document("game.json")
        if resolve._id(data) != report["projectIdentity"]:
            return "project_mismatch"
        maps = game.get("maps")
        index = int(match[1])
        if not isinstance(maps, list) or index >= len(maps):
            return "map_mismatch"
        item = maps[index]
        name = item.get("file") if isinstance(item, dict) else item
        if (not isinstance(name, str) or not name.startswith("maps/") or not name.endswith(".json")
                or not name.isprintable() or len(name.encode()) > 1024 or ":" in name or "\\" in name):
            return "unverified"
        path = scan.root
        for part in name.split("/"):
            if part in ("", ".", ".."):
                return "unverified"
            path /= part
            if not resolve._plain(path.lstat()):
                return "unverified"
        data = scan.read(path, 64 << 20)
        if not data:
            return "unverified"
        return "matched" if resolve._id(data) == report["mapIdentity"] else "map_mismatch"
    except (OSError, ValueError, RuntimeError):
        return "unverified"


def _hints(labels, report, project, engine):
    status = _identity(project, report)
    hints = {}
    limited = False
    if status == "matched" and labels:
        try:
            result = resolve.resolve(labels[:12], project, engine)
            # A local project may have changed during the scan.
            status = _identity(project, report)
            if status == "matched":
                hints = {key: items[:3] for key, items in result["candidates"].items()}
                limited = result["limited"] or len(labels) > 12 or any(
                    len(items) > 3 for items in result["candidates"].values())
        except (OSError, ValueError, RuntimeError):
            limited = True
    return {"status": status, "hintsLimited": limited}, hints


def _capture(path):
    path = Path(path)
    # Explicit caller-selected snapshot. Keep the same caps as query.py.
    scan = resolve._Scan(path.parent.resolve())
    data = scan.read(scan.root / path.name, 16 << 20)
    if not data or data.count(b"\n") + int(not data.endswith(b"\n")) > 32768:
        raise ValueError
    return data


# GPU-TWIN: exempt — bounded offline trace and local source inspection.
def diagnose(capture, project, *, engine=None, frame=None, fps=60, cell_size=16):
    if (type(fps) is not int or not 1 <= fps <= 1000
            or type(cell_size) is not int or not 1 <= cell_size <= 100000):
        raise ValueError
    raw = _capture(capture)
    budget = 1000 / fps
    if frame is None:
        # Use the analyzer's selection, including its tie-breaking rule.
        # The detailed pass below also retains contrast rows for nested
        # scopes that would fall outside the summary's five-row shortlist.
        samples, _ = analyze._read(io.BytesIO(raw))
        frame = analyze._metrics(samples, budget)["worstFrame"]
        del samples
    report = analyze.analyze(io.BytesIO(raw), view="frame", frame=frame, budget_ms=budget, cell_size=cell_size, limit=64)
    sample, peers = report["frame"], report["contrast"]
    ctx, gpu = sample["ctx"], sample["gpu"]
    probes = sample.get("diagnostics", {})
    increases = [row for row in peers["increases"] if _safe(row["label"])]
    source_growth = [row for row in increases if row["domain"] == "host" and _source(row["label"])]
    stages = [row for row in increases if row not in source_growth and row["label"] != "platform.threadCpu"]
    labels = [row["label"] for row in source_growth]
    labels += [key for key in probes if _source(key)]
    labels += [entry["id"] for entry in ctx.get("resources", []) if "resource." + entry["id"] not in labels]
    identity, hints = _hints(list(dict.fromkeys(labels)), report, project, engine)

    location = analyze._location(ctx, report["cellSize"])
    place = {key: ctx[key] for key in ("eye", "yaw") if key in ctx}
    if location:
        region, cell, yaw = location
        if region and _safe(region):
            place["region"] = region
        if cell:
            place.update(cell=list(cell), cellSize=report["cellSize"])
        if yaw is not None:
            place["yawBucketDegrees"] = yaw

    timings = {"frameMs": sample["ms"], "budgetMs": round(budget, 6),
               "overBudgetMs": round(max(0, sample["ms"] - budget), 6),
               "bodyMs": sample.get("body"), "gpuMs": gpu["ms"] if gpu else None,
               "stagesMs": analyze._top({k: v for k, v in sample["s"].items()
                                         if _safe(k) and k not in probes}, 5)}
    if gpu and gpu["p"]:
        timings["gpuPassesMs"] = analyze._top({k: v for k, v in gpu["p"].items() if _safe(k)}, 4)
    waits = {"outsideBodyMs": sample["outsideBodyMs"], "outsideBodyContrast": peers.get("outsideBody"),
             "threadCpuMs": probes.get("platform.threadCpu"), "threadOffCpuMs": sample.get("threadOffCpuMs"),
             "pacing": ctx.get("pacing"), "platformMs": {k: v for k, v in probes.items()
                if k.startswith("platform.") and k != "platform.threadCpu" and _safe(k)}}
    return {"schema": 1, "captureSha256": hashlib.sha256(raw).hexdigest(),
            "frame": frame, "tick": ctx.get("tick"), "identity": identity, "location": place,
            "events": [s for s in ctx["events"] if _safe(s)] if "events" in ctx else None,
            "timings": timings, "waits": waits, "inBudgetPeers": peers["inBudgetPeers"],
            "confidence": "association", "stageIncreases": stages[:5], "sourceIncreases": source_growth[:5],
            "sourceMs": analyze._top({k: v for k, v in probes.items() if _source(k)}, 9),
            "sourceHints": hints, "resources": ctx.get("resources", []), "streaming": ctx.get("streaming"),
            "caveats": ["overlapping_intervals", "off_cpu_reason_unknown", "source_revision_unverified"]}


def main():
    parser = resolve._Parser(prog="diagnose.py", description=__doc__, allow_abbrev=False)
    parser.add_argument("--capture", required=True, type=Path)
    parser.add_argument("--project", required=True, type=Path)
    parser.add_argument("--engine", type=Path)
    parser.add_argument("--frame", type=int)
    parser.add_argument("--fps", type=int, default=60)
    parser.add_argument("--cell-size", type=int, default=16, help="match Studio and MCP camera buckets")
    try:
        print(json.dumps(diagnose(**vars(parser.parse_args())), allow_nan=False, separators=(",", ":")))
        return 0
    except (OSError, ValueError, RuntimeError, ArithmeticError, KeyError, TypeError):
        print("PULSE diagnosis unavailable. Check capture, frame, FPS, cell size and selected roots.", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
