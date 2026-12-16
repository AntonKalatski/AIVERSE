#!/usr/bin/env python3
"""Rank PULSE / renderbench JSONL traces by time lost beyond a frame budget.

    python3 tools/pulse/analyze.py walk.jsonl --view hotspots
    python3 tools/pulse/analyze.py - --frame 42
    python3 tools/pulse/analyze.py after.jsonl --baseline before.jsonl

Frame intervals include waits. Owner-thread scopes and delayed GPU spans are
separate observations; neither is added to the interval. Rankings describe
associations only. Compare like hardware, workloads, settings and cache state.
"""
from __future__ import annotations

import argparse
import json
import math
import os
import re
import sys
from collections import Counter, defaultdict
from contextlib import nullcontext

VIEWS = ("summary", "hotspots", "situations", "frame", "compare")
DEFAULT_BUDGET = 1000 / 60


def _number(value, low=0, high=1e12):
    if type(value) not in (int, float) or not low <= value <= high:
        raise ValueError("invalid measurement or option")
    return value


def _id(value):
    if type(value) is not int or not 0 <= value < 2**64:
        raise ValueError("invalid identifier")
    return value


def _label(value):
    # Keep nested scope names (scene.submit/terrain), never echo paths or control text.
    if (not isinstance(value, str) or not 1 <= len(value) <= 128 or
            not value.isprintable() or not value.strip() or "\\" in value or
            any(i == 0 or not (value[i-1].isalnum() or value[i-1] in "_-")
                for i, c in enumerate(value) if c == "/")):
        raise ValueError("invalid diagnostic label")
    return value


def _scopes(values):
    if not isinstance(values, dict) or len(values) > 1024:
        raise ValueError("invalid timing map")
    return {_label(k): _number(v) for k, v in values.items()}


def _pose(pose):
    """Allow only the observed v1 orbit camera fields in diagnostic output."""
    if (not isinstance(pose, dict) or len(pose) != 13 or _id(pose["v"]) != 1
            or type(pose["ortho"]) is not bool):
        raise ValueError("invalid pose version or projection")
    result = {"v": 1, "ortho": pose["ortho"]}
    for key, length in (("target", 3), ("shift", 2), ("size", 2)):
        values = pose[key]
        if not isinstance(values, list) or len(values) != length:
            raise ValueError("invalid pose vector")
        if key == "size":
            result[key] = [_number(_id(v), 1, 65536) for v in values]
        else:
            bound = 16 if key == "shift" else 1e8
            result[key] = [_number(v, -bound, bound) for v in values]
    # OrbitPose::valid bounds, allowing for the float rounding of C++ endpoints.
    for key, low, high in (
            ("pitch", -1.571001, 1.571001), ("yaw", -1e6, 1e6), ("distance", 0, 1e8),
            ("fovY", 0.001, 3.141001), ("near", 9.99999e-7, 1e10), ("far", 0, 1e10),
            ("halfHeight", 0, 1e8), ("aspect", 0, 128)):
        result[key] = _number(pose[key], low, high)
    if not (result["near"] < result["far"] and result["distance"] > 0):
        raise ValueError("invalid pose projection")
    return result


PROCESS_BYTES = ("rssBytes", "footprintBytes", "workingSetBytes", "wasmHeapBytes")
MEMORY_BYTES = PROCESS_BYTES + ("availableBytes", "textureBytes", "bufferBytes")
STREAM_COUNTS = ("pendingTypes", "pendingVariants", "stalls", "loadedTypes", "cachedModels", "gpuTextures")


def _counters(values, names):
    if not isinstance(values, dict):
        raise ValueError("invalid counters")
    return {key: _id(values[key]) for key in names if key in values}


def _history(source, memory):
    """Validate session aggregates separately from retained frame observations."""
    if not isinstance(source, dict):
        raise ValueError("invalid history")
    result = {}
    points = ("first", "last", "peak") if memory else ("first", "last")
    for key in points:
        result[key + "Time"] = _number(source[key + "Time"])
        result[key + "Frame"] = _id(source[key + "Frame"])
        if memory:
            result[key + "Bytes"] = _id(source[key + "Bytes"])
    count = "samples" if memory else "frames"
    result[count] = _id(source[count])
    if (result["firstTime"] > result["lastTime"]
            or not 1 <= result[count] <= result["lastFrame"] - result["firstFrame"] + 1):
        raise ValueError("inconsistent observation range")
    if memory:
        if (source["metric"] not in PROCESS_BYTES
                or result["peakBytes"] < max(result["firstBytes"], result["lastBytes"])
                or not result["firstTime"] <= result["peakTime"] <= result["lastTime"]
                or not result["firstFrame"] <= result["peakFrame"] <= result["lastFrame"]):
            raise ValueError("inconsistent memory history")
        result["metric"] = source["metric"]
    else:
        result["windowFrames"] = _id(source["windowFrames"])
        if result["windowFrames"] != 120 or result["frames"] < 2 * result["windowFrames"]:
            raise ValueError("invalid session window")
        for key in ("firstP95Ms", "lastP95Ms"):
            result[key] = _number(source[key])
    return result


def _resources(values):
    if not isinstance(values, list) or len(values) > 4:
        raise ValueError("invalid resource list")
    result, seen = [], set()
    for entry in values:
        if not isinstance(entry, dict) or entry["kind"] not in ("type_wait", "type_prepare", "type_load"):
            raise ValueError("invalid resource kind")
        key = entry["kind"], entry["id"]
        # The client emits an index within this ruleset. Never echo user asset names.
        name = entry["id"]
        if (not isinstance(name, str) or not re.fullmatch(r"type\.(?:0|[1-9][0-9]{0,4})", name)
                or int(name[5:]) > 65535 or key in seen):
            raise ValueError("invalid or duplicate resource id")
        seen.add(key)
        item = {"kind": entry["kind"], "id": name}
        if "count" in entry:
            item["count"] = _id(entry["count"])
            if not item["count"]:
                raise ValueError("invalid resource count")
        if "ms" in entry:
            item["ms"] = _number(entry["ms"])
        result.append(item)
    return result


def _context(ctx):
    if not isinstance(ctx, dict):
        raise ValueError("invalid context")
    result = {}
    if "eye" in ctx:
        eye = ctx["eye"]
        if not isinstance(eye, list) or len(eye) != 3:
            raise ValueError("invalid camera")
        result["eye"] = [_number(v, -1e12) for v in eye]
    for key in ("yaw", "pitch"):
        if key in ctx:
            result[key] = _number(ctx[key], -1e12)
    if "region" in ctx:
        result["region"] = _label(ctx["region"])
    for key in ("mapIdentity", "projectIdentity"):
        if key in ctx:
            if not isinstance(ctx[key], str) or not re.fullmatch("[0-9a-f]{16}", ctx[key]):
                raise ValueError("invalid document identity")
            result[key] = ctx[key]
    if "serialDomain" in ctx:
        if ctx["serialDomain"] != "callback":
            raise ValueError("invalid serial domain")
        result["serialDomain"] = "callback"
    if "tick" in ctx:
        result["tick"] = _id(ctx["tick"])
    if "pose" in ctx:
        result["pose"] = _pose(ctx["pose"])
        if "eye" not in result or result["pose"]["yaw"] != result.get("yaw"):
            raise ValueError("incomplete or inconsistent orbit pose")
    if "routeFrame" in ctx:
        if "pose" not in result:
            raise ValueError("missing replay pose")
        result["routeFrame"] = _id(ctx["routeFrame"])
    for key in ("shadows", "postfx"):
        if key in ctx:
            result[key] = _number(_id(ctx[key]), 0, 3)
    if "lod" in ctx:
        result["lod"] = _number(ctx["lod"], .05, 4)
    if "textures" in ctx:
        result["textures"] = _number(_id(ctx["textures"]), 1, 3)
    if "memory" in ctx:
        values = _counters(ctx["memory"], MEMORY_BYTES + ("unknownTextures", "unknownBuffers"))
        if sum(key in values for key in PROCESS_BYTES) > 1:
            raise ValueError("ambiguous process memory source")
        result["memory"] = values
    if "streaming" in ctx:
        result["streaming"] = _counters(ctx["streaming"], STREAM_COUNTS)
    if "resources" in ctx:
        result["resources"] = _resources(ctx["resources"])
    if "pacing" in ctx:
        if not isinstance(ctx["pacing"], dict):
            raise ValueError("invalid pacing")
        result["pacing"] = {key: _number(ctx["pacing"][key]) for key in ("endFrameMs", "nextFrameMs")}
    for key in ("memoryHistory", "frameHistory"):
        if key in ctx:
            result[key] = _history(ctx[key], memory=key == "memoryHistory")
    if "events" in ctx:
        events = ctx["events"]
        if not isinstance(events, list) or len(events) > 32:
            raise ValueError("invalid events")
        result["events"] = sorted(set(map(_label, events)))
    return result


def _frame(row):
    startup = row.get("startup", False)
    if type(startup) is not bool:
        raise ValueError("invalid startup flag")
    frame = {"f": _id(row["f"]), "ms": _number(row["ms"]), "startup": startup,
             "s": _scopes(row.get("s", {})), "ctx": _context(row.get("ctx", {}))}
    for key, parse in (("t", _number), ("body", _number), ("trigger", _label), ("serial", _id)):
        if key in row:
            frame[key] = parse(row[key])
    return frame


def _unique(pairs):
    result = dict(pairs)
    if len(result) != len(pairs):
        raise ValueError("duplicate key")
    return result


def _read(source, *, startup_views=None):
    frames, gpu = {}, {}
    serials, gpu_counts = Counter(), Counter()
    stream = open(source, "rb") if isinstance(source, (str, os.PathLike)) else nullcontext(source)
    with stream as lines:
        for index, line in enumerate(lines, 1):
            try:
                if not isinstance(line, (bytes, str)) or len(line) > 1024 * 1024:
                    raise ValueError("invalid line")
                if not line.strip():
                    continue
                row = json.loads(line, object_pairs_hook=_unique)
                if not isinstance(row, dict) or ("f" in row) == ("gpu" in row):
                    raise ValueError("expected a frame or GPU row")
                if "gpu" in row:
                    serial = _id(row["gpu"])
                    gpu_counts[serial] += 1
                    gpu[serial] = {"ms": _number(row["ms"]), "p": _scopes(row.get("p", {}))}
                else:
                    frame = _frame(row)
                    if frame["f"] in frames:
                        raise ValueError("duplicate frame")
                    frames[frame["f"]] = frame
                    if frame.get("serial"):
                        serials[frame["serial"]] += 1
            except (KeyError, ValueError, RecursionError, OverflowError):
                raise ValueError(f"invalid PULSE row at line {index}") from None
    if startup_views is not None:
        startup_views.extend(f for f in frames.values() if f["startup"] and "pose" in f["ctx"])
    samples = [f for f in frames.values() if not f["startup"]]
    if not samples:
        raise ValueError("trace has no measured frames after startup")

    # Serial zero is unsupported per gfx::Device. A duplicate on either side
    # makes the match ambiguous, even if one of the frames is a warm-up.
    ambiguous = 0
    for f in samples:
        serial = f.get("serial")
        f["gpu"] = None
        if serial and serial in gpu:
            if serials[serial] == gpu_counts[serial] == 1:
                f["gpu"] = gpu[serial]
            else:
                ambiguous += 1
    coverage = {
        "startupFrames": len(frames) - len(samples),
        "gpuMissing": sum(f["gpu"] is None for f in samples),
        "gpuAmbiguous": ambiguous,
        "gpuOrphans": sum(n for s, n in gpu_counts.items() if s not in serials),
        "positionedFrames": sum("eye" in f["ctx"] for f in samples),
        "eventFrames": sum(bool(f["ctx"].get("events")) for f in samples),
        "eventContextFrames": sum("events" in f["ctx"] for f in samples),
        "triggerFrames": [f["f"] for f in samples if "trigger" in f][:10],
    }
    return samples, coverage


def _metrics(frames, budget):
    # Nearest rank, same convention as app/Performance.h.
    intervals = sorted(f["ms"] for f in frames)
    gpu = sorted(f["gpu"]["ms"] for f in frames if f["gpu"] is not None)
    body = sorted(f["body"] for f in frames if "body" in f)
    worst = max(frames, key=lambda f: (f["ms"], -f["f"]))
    return {
        "frames": len(frames),
        "p50Ms": intervals[(len(intervals) - 1) // 2],
        "p95Ms": intervals[-1 - len(intervals) // 20],
        "p99Ms": intervals[-1 - len(intervals) // 100],
        "peakMs": worst["ms"],
        "worstFrame": worst["f"],
        "overBudget": sum(ms > budget for ms in intervals),
        "lostMs": round(math.fsum(ms - budget for ms in intervals if ms > budget), 6),
        "bodySamples": len(body),
        "bodyP95Ms": body[-1 - len(body) // 20] if body else None,
        "gpuSamples": len(gpu),
        "gpuP95Ms": gpu[-1 - len(gpu) // 20] if gpu else None,
    }


def _location(ctx, size):
    if "eye" not in ctx and "region" not in ctx:
        return None
    cell = tuple(math.floor(x / size) for x in ctx["eye"]) if "eye" in ctx else None
    yaw = (math.floor(math.degrees(ctx["yaw"]) / 45) % 8) * 45 if "yaw" in ctx else None
    return ctx.get("region"), cell, yaw


def _buckets(frames, size):
    locations, situations = defaultdict(list), defaultdict(list)
    for f in frames:
        ctx = f["ctx"]
        location = _location(ctx, size)
        if location is not None:
            locations[location].append(f)
        events = ctx.get("events", [])
        for event in events:
            situations[(event,)].append(f)
        # Exact combinations only, never expand a frame into all 2^N subsets.
        if len(events) > 1:
            situations[tuple(events)].append(f)
    return locations, situations


def _rank(groups, budget, limit, *, spatial):
    def priority(item):
        _, frames = item
        loss = math.fsum(f["ms"] - budget for f in frames if f["ms"] > budget)
        worst = max(f["ms"] for f in frames)
        # At equal total impact prioritize concentrated stalls, then specific combinations.
        return -loss, -worst, len(frames), -len(item[0]), repr(item[0])

    ranked = []
    for key, frames in sorted(groups.items(), key=priority)[:limit]:
        if spatial:
            region, cell, yaw = key
            group = {"region": region, "cell": list(cell) if cell else None, "yawDeg": yaw}
        else:
            group = {"events": list(key), "match": "contains" if len(key) == 1 else "exact"}
        metrics = _metrics(frames, budget)
        if spatial:
            worst = next(f for f in frames if f["f"] == metrics["worstFrame"])
            if "eye" in worst["ctx"]:
                group["worstEye"] = worst["ctx"]["eye"]
        ranked.append({**group, **metrics, "confidence": "association"})
    return ranked


def _top(scopes, limit):
    return dict(sorted(scopes.items(), key=lambda pair: (-pair[1], pair[0]))[:limit])


def _outside_body(frame):
    # Wall-clock remainder includes pacing, scheduling and work outside the
    # instrumented callback. GPU execution may overlap either part.
    if "body" not in frame or frame["body"] > frame["ms"]:
        return None
    return round(frame["ms"] - frame["body"], 6)


def _detail(frame, limit):
    result = {**frame, "outsideBodyMs": _outside_body(frame), "s": _top(frame["s"], limit), "scopeCount": len(frame["s"])}
    # Preserve the individual source probes even when broad inclusive stages
    # occupy the first few rows. They overlap and must never be summed.
    probes = {label: ms for label, ms in frame["s"].items()
              if label.startswith(("ecs.", "lua.", "resource.", "platform."))}
    if probes:
        result["diagnostics"] = _top(probes, 32)
        cpu = probes.get("platform.threadCpu")
        if cpu is not None and cpu <= frame["ms"]:
            result["threadOffCpuMs"] = round(frame["ms"] - cpu, 6)
    gpu = frame["gpu"]
    if gpu is not None:
        result["gpu"] = {**gpu, "p": _top(gpu["p"], limit), "passCount": len(gpu["p"])}
    return result


def _contrast(frame, samples, budget, size, limit):
    """Compare only with in-budget observations from the same camera bucket."""
    location = _location(frame["ctx"], size)
    peers = [other for other in samples if other["ms"] <= budget and other is not frame
             and _location(other["ctx"], size) == location
             and all(other["ctx"].get(key) == frame["ctx"].get(key)
                     for key in ("mapIdentity", "projectIdentity"))] if location is not None else []
    result = {"inBudgetPeers": len(peers), "confidence": "association", "increases": []}
    if not peers or frame["ms"] <= budget:
        return result

    gap = _outside_body(frame)
    gaps = sorted(value for peer in peers if (value := _outside_body(peer)) is not None)
    if gap is not None and gaps:
        median = gaps[(len(gaps) - 1) // 2]
        result["outsideBody"] = {"ms": gap, "referenceP50Ms": median, "samples": len(gaps),
                                 "deltaMs": round(gap - median, 6)}

    # Compare like labels, never impute a missing pass as zero. Parent and child
    # durations can overlap. Rank individual deltas without summing them.
    def observations(row):
        for label, value in row["s"].items():
            if label != "platform.threadCpu":
                yield ("host", label), value
        if row["gpu"] is not None:
            for label, value in row["gpu"]["p"].items():
                yield ("gpu", label), value

    measured = dict(observations(frame))
    values = defaultdict(list)
    for peer in peers:
        for key, ms in observations(peer):
            if key in measured:
                values[key].append(ms)
    for (domain, label), times in values.items():
        median = sorted(times)[(len(times) - 1) // 2]
        current = measured[domain, label]
        if current > median:
            result["increases"].append({"domain": domain, "label": label, "ms": current,
                "referenceP50Ms": median, "samples": len(times), "deltaMs": round(current - median, 6)})
    result["increases"].sort(key=lambda row: (-row["deltaMs"], row["domain"], row["label"]))
    del result["increases"][limit:]
    return result


def same_observed_route(left, right):
    """Compare ordered measured camera samples. Older or incomplete traces are unknown."""
    required = ("pose", "region", "eye", "yaw")
    if len(left) != len(right):
        return False
    if not left or any(key not in row["ctx"] for rows in (left, right) for row in rows for key in required):
        return None
    for a, b in zip(left, right):
        for key in ("mapIdentity", "projectIdentity"):
            if (key in a["ctx"]) != (key in b["ctx"]):
                return None
            if a["ctx"].get(key) != b["ctx"].get(key):
                return False
    return all(a["ctx"][key] == b["ctx"][key] for a, b in zip(left, right) for key in required)


def _observed_mix(frames, size):
    return Counter((_location(f["ctx"], size), "events" in f["ctx"],
                    tuple(f["ctx"].get("events", ()))) for f in frames)


def _timeline(samples, budget, metric):
    """Equal-count consecutive buckets. Each channel has an independent peak."""
    count = min(120, len(samples))
    for index in range(count):
        frames = samples[index * len(samples) // count:(index + 1) * len(samples) // count]
        worst = max(frames, key=lambda f: (f["ms"], -f["f"]))
        gpu = [f["gpu"]["ms"] for f in frames if f["gpu"] is not None]
        memory = [f["ctx"]["memory"][metric] for f in frames if metric in f["ctx"].get("memory", {})]
        yield {
            "firstFrame": frames[0]["f"], "lastFrame": frames[-1]["f"], "frames": len(frames),
            "worstFrame": worst["f"], "ms": worst["ms"],
            "overBudget": sum(f["ms"] > budget for f in frames),
            "gpuSamples": len(gpu), "gpuMs": max(gpu, default=None),
            "memorySamples": len(memory), "memoryMetric": metric, "memoryBytes": max(memory, default=None),
        }


def _memory(samples):
    # Process memory, available system memory and renderer accounting have
    # different meanings. Never total them or interpolate unsampled frames.
    observations = defaultdict(list)
    for frame in samples:
        for key, value in frame["ctx"].get("memory", {}).items():
            if key in MEMORY_BYTES:
                observations[key].append((frame["f"], value))
    result = {}
    for key, values in observations.items():
        peak_frame, peak = max(values, key=lambda item: item[1])
        first, last = values[0][1], values[-1][1]
        result[key] = {"samples": len(values), "firstBytes": first, "lastBytes": last,
                       "firstFrame": values[0][0], "lastFrame": values[-1][0],
                       "peakFrame": peak_frame, "peakBytes": peak,
                       "deltaBytes": last - first if len(values) > 1 else None}
    return result


def _resource_ranking(samples, budget):
    # A frame can be associated with multiple resources. Its excess time is
    # evidence for ranking, never an assigned cost or an additive breakdown.
    groups = defaultdict(list)
    for frame in samples:
        for item in frame["ctx"].get("resources", ()):
            groups[item["kind"], item["id"]].append((frame, item))
    results = []
    for (kind, name), entries in groups.items():
        worst = max((f for f, _ in entries), key=lambda f: (f["ms"], -f["f"]))
        measured = [r["ms"] for _, r in entries if "ms" in r]
        loss = [f["ms"] - budget for f, _ in entries if f["ms"] > budget]
        results.append({"kind": kind, "id": name, "frames": len(entries),
                        "overBudget": len(loss), "lostMs": round(math.fsum(loss), 6),
                        "peakMs": max(measured, default=None), "msSamples": len(measured),
                        "worstFrame": worst["f"], "confidence": "association"})
    results.sort(key=lambda r: (-r["lostMs"], -(r["peakMs"] or 0), r["kind"], r["id"]))
    return results


def _endurance(samples, budget, size):
    # Restrict the comparison to nonoverlapping windows, at least 30 samples
    # each. Durations are unknown when times are absent or run backwards.
    times = [f.get("t") for f in samples]
    clock = None not in times and all(a <= b for a, b in zip(times, times[1:]))
    elapsed = times[-1] - times[0] + samples[-1]["ms"] / 1000 if clock else None
    n = min(len(samples) // 2, 120) if len(samples) >= 60 else 0
    result = {"elapsedSeconds": round(elapsed, 6) if clock else None,
              "windowFrames": n, "earlyP95Ms": None, "lateP95Ms": None,
              "deltaP95Ms": None, "sameObservedMix": None, "confidence": "descriptive"}
    if n:
        first, last = samples[:n], samples[-n:]
        early = _metrics(first, budget)["p95Ms"]
        late = _metrics(last, budget)["p95Ms"]
        result.update(earlyP95Ms=early, lateP95Ms=late, deltaP95Ms=round(late - early, 6))
        if all(_location(f["ctx"], size) is not None and "events" in f["ctx"] for f in first + last):
            result["sameObservedMix"] = _observed_mix(first, size) == _observed_mix(last, size)
    return result


def _streaming(samples):
    gauges = [f["ctx"]["streaming"] for f in samples if "streaming" in f["ctx"]]
    if not gauges:
        return None
    counters = [item["stalls"] for item in gauges if "stalls" in item]
    monotonic = len(counters) > 1 and all(a <= b for a, b in zip(counters, counters[1:]))
    peaks = {key: max((g[key] for g in gauges if key in g), default=None)
             for key in STREAM_COUNTS if key != "stalls"}
    return {"samples": len(gauges), "peaks": peaks, "stallSamples": len(counters),
            "stallDelta": counters[-1] - counters[0] if monotonic else None}


def _diagnostics(samples, budget, size, limit, coverage):
    memory = _memory(samples)
    sources = [key for key in PROCESS_BYTES if key in memory]
    metric = sources[0] if len(sources) == 1 else None
    resources = _resource_ranking(samples, budget)
    coverage.update(memoryFrames=sum(bool(f["ctx"].get("memory")) for f in samples),
                    resourceFrames=sum(bool(f["ctx"].get("resources")) for f in samples),
                    resourceGroups=len(resources))
    # Session aggregates can cover evicted frames. Keep them distinct from
    # window statistics and never invent timeline entries for discarded data.
    end = samples[-1]["ctx"]
    history = end.get("memoryHistory")
    if history:
        delta = history["lastBytes"] - history["firstBytes"] if history["samples"] > 1 else None
        history = {**history, "deltaBytes": delta}
    frames = end.get("frameHistory")
    if frames:
        frames = {**frames, "deltaP95Ms": round(frames["lastP95Ms"] - frames["firstP95Ms"], 6)}
    return {"timeline": list(_timeline(samples, budget, metric)), "resources": resources[:limit],
            "memory": memory, "memoryMetric": metric, "memoryHistory": history, "frameHistory": frames,
            "streaming": _streaming(samples), "endurance": _endurance(samples, budget, size)}


def _compare(samples, summary, baseline, budget, size):
    previous, coverage = _read(baseline)
    before = _metrics(previous, budget)

    # Report composition drift. Matching observed buckets alone cannot certify
    # identical hardware, hidden state, or an improvement caused by a change.
    return {
        "baseline": before, "baselineCoverage": coverage,
        "deltaP95Ms": round(summary["p95Ms"] - before["p95Ms"], 6),
        "deltaPeakMs": round(summary["peakMs"] - before["peakMs"], 6),
        "deltaGpuP95Ms": round(summary["gpuP95Ms"] - before["gpuP95Ms"], 6)
        if before["gpuSamples"] == before["frames"] and summary["gpuSamples"] == summary["frames"] else None,
        "sameObservedMix": _observed_mix(previous, size) == _observed_mix(samples, size),
        "sameObservedRoute": same_observed_route(previous, samples),
        "confidence": "descriptive",
    }


# GPU-TWIN: exempt — offline diagnostic tool for existing JSONL captures.
def analyze(trace, *, view="summary", frame=None, baseline=None, budget_ms=DEFAULT_BUDGET,
            cell_size=16.0, limit=10):
    """Read paths or iterables of JSONL str/bytes; caller-owned streams stay open."""
    if view not in VIEWS or type(limit) is not int or not 1 <= limit <= 100:
        raise ValueError("invalid view or limit (1..100)")
    if (view == "frame") != (frame is not None) or (view == "compare") != (baseline is not None):
        raise ValueError("frame view requires a frame id, compare view requires a baseline")
    if frame is not None:
        _id(frame)
    _number(budget_ms, 1e-6)
    _number(cell_size, 1e-6)
    samples, coverage = _read(trace)
    summary = _metrics(samples, budget_ms)
    result = {"schema": 1, "view": view, "budgetMs": budget_ms, "cellSize": cell_size,
              "coverage": coverage, "summary": summary}
    identities = {(r["ctx"].get("region"), r["ctx"].get("mapIdentity"), r["ctx"].get("projectIdentity"))
                  for r in samples}
    if len(identities) == 1:
        region, map_id, project_id = next(iter(identities))
        if region and map_id and project_id:
            result.update(mapRegion=region, mapIdentity=map_id, projectIdentity=project_id)
    if view == "frame":
        match = next((f for f in samples if f["f"] == frame), None)
        if match is None:
            raise ValueError("frame not found among measured frames")
        result["frame"] = _detail(match, limit)
        result["contrast"] = _contrast(match, samples, budget_ms, cell_size, limit)
    elif view == "compare":
        result["compare"] = _compare(samples, summary, baseline, budget_ms, cell_size)
    else:
        locations, situations = _buckets(samples, cell_size)
        coverage.update(locationGroups=len(locations), situationGroups=len(situations))
        if view in ("summary", "hotspots"):
            result["hotspots"] = _rank(locations, budget_ms, limit, spatial=True)
        if view in ("summary", "situations"):
            result["situations"] = _rank(situations, budget_ms, limit, spatial=False)
        if view == "summary":
            result.update(_diagnostics(samples, budget_ms, cell_size, limit, coverage))
            worst = next(f for f in samples if f["f"] == summary["worstFrame"])
            result["worst"] = _detail(worst, min(limit, 5))
            result["contrast"] = _contrast(worst, samples, budget_ms, cell_size, min(limit, 5))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("trace", help="candidate trace path or - for stdin")
    parser.add_argument("--view", choices=VIEWS)
    selection = parser.add_mutually_exclusive_group()
    selection.add_argument("--frame", type=int)
    selection.add_argument("--baseline")
    parser.add_argument("--budget-ms", type=float, default=DEFAULT_BUDGET)
    parser.add_argument("--cell-size", type=float, default=16.0)
    parser.add_argument("--limit", type=int, default=10)
    args = parser.parse_args()
    view = args.view or ("frame" if args.frame is not None else "compare" if args.baseline else "summary")
    try:
        result = analyze(sys.stdin.buffer if args.trace == "-" else args.trace, view=view, frame=args.frame,
                         baseline=args.baseline, budget_ms=args.budget_ms, cell_size=args.cell_size, limit=args.limit)
    except OSError:
        parser.error("could not read trace or baseline")
    except ValueError as err:
        parser.error(str(err))
    print(json.dumps(result, allow_nan=False, separators=(",", ":")))


if __name__ == "__main__":
    main()
