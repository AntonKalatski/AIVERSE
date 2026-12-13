#!/usr/bin/env python3
"""Reference collection server for AIVERSE device telemetry (docs/device-telemetry.md).

Games with game.json "telemetry": {"endpoint": URL, "key": K} send, after the player opted in, two kinds of reports
(schema 1, engine/services/TelemetryReport.h):

    POST /v1/report   {"schema":1,"kind":"interval", session, game, version, engine, build, device{...},
                       seq, durationSec, frames{count,p50Ms,p95Ms,p99Ms,maxMs,over33,over50}, memory{...},
                       thermal{...}, throttled, throttleSec}
                      {"schema":1,"kind":"crash", ..., crash{type,name,message,frames[],uptimeSec}}
    204 stored, 400 malformed or carrying a file system path, 401 wrong ingest key, 413 too large

Studio's Device Telemetry window and the MCP operation studio_device_telemetry read:

    GET /v1/summary[?game=&version=&days=]   devices ranked by slow frames, crash groups, versions, totals
    GET /v1/crash/<signature>[?game=]        one crash group: example stack, devices, versions
    GET /v1/health

Privacy by construction: the server stores no IP address, no request headers and no user agent; it rejects reports
whose strings contain anything that looks like a file system path (the client scrubs them already); sessions are
random per launch. Retention: --retain-days (default 90) deletes older rows on start and hourly.

Use this script for local testing and small projects, and as the protocol reference for a production service, which
should add HTTPS termination, rate limiting and backups. Standard library only.

    python3 tools/telemetry/telemetry_server.py --db telemetry.sqlite --port 8791 --ingest-key KEY [--read-token T]
    game.json: "telemetry": {"endpoint": "http://127.0.0.1:8791/v1/report", "key": "KEY"}   (plain http: localhost only)
"""
import argparse
import json
import math
import sqlite3
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

SCHEMA = 1
MAX_BODY = 64 * 1024
MAX_FRAMES = 64

# --- privacy: same rules as telemetry::scrubPaths (engine/services/TelemetryReport.h) -----------------------------
_NOT_PATH = set(" \t\n\r\"'()<>,;[]{}")


def _path_char(c: str) -> bool:
    return c not in _NOT_PATH


def scrub_paths(s: str) -> str:
    out, i, n = [], 0, len(s)

    def marker(p: int) -> int:
        boundary = p == 0 or not _path_char(s[p - 1]) or s[p - 1] in "=:"
        if not boundary:
            return 0
        if s.startswith("file://", p):
            return 7
        if s[p] == "/" and p + 1 < n and _path_char(s[p + 1]) and s[p + 1] != "/":
            return 1
        if s[p] == "~" and p + 1 < n and s[p + 1] in "/\\":
            return 2
        if s[p] == "\\" and p + 1 < n and s[p + 1] == "\\":
            return 2
        if p + 2 < n and s[p].isascii() and s[p].isalpha() and s[p + 1] == ":" and s[p + 2] in "\\/":
            return 3
        return 0

    while i < n:
        m = marker(i)
        if not m:
            out.append(s[i])
            i += 1
            continue
        end = i + m
        while end < n and _path_char(s[end]):
            end += 1
        path = s[i:end]
        cut = max(path.rfind("/"), path.rfind("\\"))
        leaf = path if cut < 0 else path[cut + 1:]
        out.append(leaf or "<path>")
        i = end
    return "".join(out)


def has_path(s: str) -> bool:
    return scrub_paths(s) != s


def crash_signature(kind: str, name: str, frames: list, top: int = 6) -> str:
    """FNV-1a 64 over type, name and the module+offset of the first frames (telemetry::crashSignature)."""
    h = 1469598103934665603
    mask = (1 << 64) - 1

    def mix(text: str) -> None:
        nonlocal h
        for b in text.encode("utf-8"):
            h ^= b
            h = (h * 1099511628211) & mask
        h ^= 0xFF
        h = (h * 1099511628211) & mask

    mix(kind)
    mix(name)
    for f in frames[:top]:
        mix(scrub_paths(f.split(" ", 1)[0]))
    return f"{h:016x}"


# --- validation ----------------------------------------------------------------------------------------------------
class Invalid(ValueError):
    pass


def _strings(value, where="report"):
    if isinstance(value, str):
        yield where, value
    elif isinstance(value, dict):
        for k, v in value.items():
            yield from _strings(k, where)
            yield from _strings(v, f"{where}.{k}")
    elif isinstance(value, list):
        for i, v in enumerate(value):
            yield from _strings(v, f"{where}[{i}]")


def _num(obj, key, lo=0.0, hi=1e9, default=0.0):
    v = obj.get(key, default)
    if isinstance(v, bool) or not isinstance(v, (int, float)) or not math.isfinite(v) or v < lo or v > hi:
        raise Invalid(f"{key}: expected a number in [{lo}, {hi}]")
    return float(v)


def _str(obj, key, limit, required=False):
    v = obj.get(key, "")
    if not isinstance(v, str) or len(v) > limit or (required and not v):
        raise Invalid(f"{key}: expected a string of at most {limit} characters")
    return v


def validate(report) -> dict:
    if not isinstance(report, dict) or report.get("schema") != SCHEMA:
        raise Invalid("schema: expected 1")
    kind = report.get("kind")
    if kind not in ("interval", "crash"):
        raise Invalid("kind: expected interval or crash")
    for where, s in _strings(report):
        if has_path(s):
            raise Invalid(f"{where}: file system paths are not accepted")
    session = _str(report, "session", 32, required=True)
    if not all(c in "0123456789abcdef" for c in session):
        raise Invalid("session: expected hex")
    device = report.get("device")
    if not isinstance(device, dict):
        raise Invalid("device: expected an object")
    row = {
        "kind": kind, "session": session, "game": _str(report, "game", 128), "version": _str(report, "version", 32),
        "engine": _str(report, "engine", 32), "build": _str(report, "build", 64),
        "platform": _str(device, "platform", 16), "os": _str(device, "os", 32), "model": _str(device, "model", 64),
        "gpu": _str(device, "gpu", 96), "backend": _str(device, "backend", 16),
        "cores": int(_num(device, "cores", 0, 1024)), "ram_mib": int(_num(device, "ramMiB", 0, 1 << 24)),
    }
    if kind == "interval":
        f = report.get("frames")
        m = report.get("memory", {})
        t = report.get("thermal", {})
        if not isinstance(f, dict) or not isinstance(m, dict) or not isinstance(t, dict):
            raise Invalid("frames / memory / thermal: expected objects")
        row.update({
            "seq": int(_num(report, "seq", 0, 1e9)), "duration": _num(report, "durationSec", 0, 86400),
            "frames": int(_num(f, "count", 0, 1e9)), "mean_ms": _num(f, "meanMs", 0, 1e6), "p50_ms": _num(f, "p50Ms", 0, 1e6),
            "p95_ms": _num(f, "p95Ms", 0, 1e6), "p99_ms": _num(f, "p99Ms", 0, 1e6), "max_ms": _num(f, "maxMs", 0, 1e7),
            "over33": int(_num(f, "over33", 0, 1e9)), "over50": int(_num(f, "over50", 0, 1e9)),
            "mem_known": 1 if m.get("known") is True else 0, "rss_mib": _num(m, "rssMiB", 0, 1 << 24),
            "peak_mib": _num(m, "peakMiB", 0, 1 << 24), "avail_mib": _num(m, "availMiB", 0, 1 << 24, default=0),
            "thermal_known": 1 if t.get("known") is True else 0,
            "fair_s": _num(t, "fairSec", 0, 86400), "serious_s": _num(t, "seriousSec", 0, 86400),
            "critical_s": _num(t, "criticalSec", 0, 86400), "nominal_s": _num(t, "nominalSec", 0, 86400),
            "throttle_s": _num(report, "throttleSec", 0, 86400),
        })
    else:
        c = report.get("crash")
        if not isinstance(c, dict):
            raise Invalid("crash: expected an object")
        frames = c.get("frames", [])
        if not isinstance(frames, list) or len(frames) > MAX_FRAMES or not all(isinstance(x, str) and len(x) <= 200 for x in frames):
            raise Invalid("crash.frames: expected at most 64 strings")
        ctype, cname = _str(c, "type", 16, required=True), _str(c, "name", 64, required=True)
        row.update({
            "type": ctype, "name": cname, "message": _str(c, "message", 512), "frames": json.dumps(frames),
            "uptime": _num(c, "uptimeSec", 0, 1e9, default=0), "signature": crash_signature(ctype, cname, frames),
        })
    return row


# --- storage -------------------------------------------------------------------------------------------------------
DDL = """
CREATE TABLE IF NOT EXISTS intervals (
  received REAL, session TEXT, game TEXT, version TEXT, engine TEXT, build TEXT, platform TEXT, os TEXT, model TEXT,
  gpu TEXT, backend TEXT, cores INTEGER, ram_mib INTEGER, seq INTEGER, duration REAL, frames INTEGER, mean_ms REAL,
  p50_ms REAL, p95_ms REAL, p99_ms REAL, max_ms REAL, over33 INTEGER, over50 INTEGER, mem_known INTEGER, rss_mib REAL,
  peak_mib REAL, avail_mib REAL, thermal_known INTEGER, nominal_s REAL, fair_s REAL, serious_s REAL, critical_s REAL,
  throttle_s REAL, UNIQUE(session, seq));
CREATE TABLE IF NOT EXISTS crashes (
  received REAL, session TEXT, game TEXT, version TEXT, engine TEXT, build TEXT, platform TEXT, os TEXT, model TEXT,
  gpu TEXT, backend TEXT, cores INTEGER, ram_mib INTEGER, type TEXT, name TEXT, message TEXT, frames TEXT, uptime REAL,
  signature TEXT);
CREATE INDEX IF NOT EXISTS intervals_game ON intervals(game, received);
CREATE INDEX IF NOT EXISTS crashes_sig ON crashes(signature);
"""


class Store:
    def __init__(self, path: str):
        self.db = sqlite3.connect(path, check_same_thread=False)
        self.db.row_factory = sqlite3.Row
        self.lock = threading.Lock()
        with self.lock:
            self.db.executescript(DDL)

    def close(self) -> None:
        with self.lock:
            self.db.close()

    def insert(self, row: dict) -> None:
        table = "intervals" if row["kind"] == "interval" else "crashes"
        cols = [k for k in row if k != "kind"] + ["received"]
        vals = [row[k] for k in row if k != "kind"] + [time.time()]
        verb = "INSERT OR IGNORE" if table == "intervals" else "INSERT"   # an interval resent after a lost reply counts once
        with self.lock:
            self.db.execute(f"{verb} INTO {table} ({','.join(cols)}) VALUES ({','.join('?' * len(cols))})", vals)
            self.db.commit()

    def prune(self, days: float) -> None:
        cutoff = time.time() - days * 86400
        with self.lock:
            for t in ("intervals", "crashes"):
                self.db.execute(f"DELETE FROM {t} WHERE received < ?", (cutoff,))
            self.db.commit()

    def rows(self, sql: str, args=()):
        with self.lock:
            return [dict(r) for r in self.db.execute(sql, args).fetchall()]


def _weighted_percentile(pairs, q):
    """pairs: (value, weight). Value at which the cumulative weight reaches q."""
    pairs = sorted((v, w) for v, w in pairs if w > 0)
    total = sum(w for _, w in pairs)
    if not total:
        return 0.0
    seen = 0.0
    for v, w in pairs:
        seen += w
        if seen >= q * total:
            return v
    return pairs[-1][0]


def _filters(q):
    where, args = ["received >= ?"], [time.time() - float(q.get("days", ["30"])[0]) * 86400]
    for key in ("game", "version", "platform"):
        if q.get(key, [""])[0]:
            where.append(f"{key} = ?")
            args.append(q[key][0])
    return " AND ".join(where), args


def summary(store: Store, q) -> dict:
    where, args = _filters(q)
    iv = store.rows(f"SELECT * FROM intervals WHERE {where}", args)
    cr = store.rows(f"SELECT * FROM crashes WHERE {where}", args)
    sessions = {r["session"] for r in iv} | {r["session"] for r in cr}
    crashed = {r["session"] for r in cr}

    def device_key(r):
        return (r["platform"], r["model"] or "unknown", r["gpu"])

    devices = {}
    for r in iv:
        d = devices.setdefault(device_key(r), {"intervals": [], "sessions": set(), "crashes": 0, "os": set(), "ram": r["ram_mib"]})
        d["intervals"].append(r)
        d["sessions"].add(r["session"])
        d["os"].add(r["os"])
    for r in cr:
        d = devices.setdefault(device_key(r), {"intervals": [], "sessions": set(), "crashes": 0, "os": set(), "ram": r["ram_mib"]})
        d["crashes"] += 1
        d["sessions"].add(r["session"])
        d["os"].add(r["os"])
    by_device = []
    for (platform, model, gpu), d in devices.items():
        rows = d["intervals"]
        played = sum(r["duration"] for r in rows)
        thermal = sum(r["duration"] for r in rows if r["thermal_known"])
        by_device.append({
            "platform": platform, "model": model, "gpu": gpu, "os": sorted(d["os"]), "ramMiB": d["ram"],
            "sessions": len(d["sessions"]), "playedMin": round(played / 60, 1),
            "frames": sum(r["frames"] for r in rows),
            "p50Ms": round(_weighted_percentile([(r["p50_ms"], r["frames"]) for r in rows], 0.5), 2),
            "p95Ms": round(_weighted_percentile([(r["p95_ms"], r["frames"]) for r in rows], 0.5), 2),
            "slowShare": round(sum(r["over33"] for r in rows) / max(1, sum(r["frames"] for r in rows)), 4),
            "peakMiB": round(max([r["peak_mib"] for r in rows if r["mem_known"]] or [0]), 1),
            "thermalKnown": thermal > 0,
            "hotShare": round(sum(r["serious_s"] + r["critical_s"] for r in rows) / thermal, 4) if thermal else None,
            "throttledShare": round(sum(r["throttle_s"] for r in rows) / played, 4) if played else 0,
            "crashes": d["crashes"],
        })
    by_device.sort(key=lambda r: (-r["p95Ms"], -r["crashes"]))

    groups = {}
    for r in cr:
        g = groups.setdefault(r["signature"], {"signature": r["signature"], "type": r["type"], "name": r["name"], "count": 0,
                                               "sessions": set(), "devices": set(), "versions": set(), "lastSeen": 0,
                                               "frames": json.loads(r["frames"]), "message": r["message"]})
        g["count"] += 1
        g["sessions"].add(r["session"])
        g["devices"].add(r["model"] or r["platform"])
        g["versions"].add(r["version"])
        if r["received"] >= g["lastSeen"]:
            g["lastSeen"], g["frames"], g["message"] = r["received"], json.loads(r["frames"]), r["message"]
    crash_groups = []
    for g in sorted(groups.values(), key=lambda g: -g["count"]):
        crash_groups.append({**g, "sessions": len(g["sessions"]), "devices": sorted(g["devices"]), "versions": sorted(g["versions"]),
                             "lastSeen": round(g["lastSeen"]), "topFrame": g["frames"][0] if g["frames"] else "",
                             "frames": g["frames"][:12]})

    versions = {}
    for r in iv:
        versions.setdefault(r["version"], {"version": r["version"], "sessions": set(), "pairs": [], "crashes": 0})
        versions[r["version"]]["sessions"].add(r["session"])
        versions[r["version"]]["pairs"].append((r["p95_ms"], r["frames"]))
    for r in cr:
        versions.setdefault(r["version"], {"version": r["version"], "sessions": set(), "pairs": [], "crashes": 0})
        versions[r["version"]]["crashes"] += 1
        versions[r["version"]]["sessions"].add(r["session"])
    by_version = [{"version": v["version"], "sessions": len(v["sessions"]), "crashes": v["crashes"],
                   "p95Ms": round(_weighted_percentile(v["pairs"], 0.5), 2)} for v in versions.values()]
    by_version.sort(key=lambda v: v["version"], reverse=True)

    frames = [(r["p50_ms"], r["frames"]) for r in iv]
    return {
        "schema": SCHEMA, "generated": round(time.time()),
        "filters": {k: q[k][0] for k in ("game", "version", "platform", "days") if q.get(k, [""])[0]},
        "totals": {
            "sessions": len(sessions), "devices": len(devices), "intervals": len(iv), "crashes": len(cr),
            "crashFreeSessions": round(1 - len(crashed) / len(sessions), 4) if sessions else None,
            "p50Ms": round(_weighted_percentile(frames, 0.5), 2),
            "p95Ms": round(_weighted_percentile([(r["p95_ms"], r["frames"]) for r in iv], 0.5), 2),
            "throttledSessions": len({r["session"] for r in iv if r["throttle_s"] > 0}),
        },
        "devices": by_device[:50], "crashGroups": crash_groups[:50], "versions": by_version[:20],
    }


def crash_group(store: Store, signature: str, q) -> dict:
    where, args = _filters(q)
    rows = store.rows(f"SELECT * FROM crashes WHERE signature = ? AND {where} ORDER BY received DESC", [signature] + args)
    if not rows:
        return {}
    latest = rows[0]
    count = lambda key: sorted(({r[key] or "unknown" for r in rows}))
    per_device = {}
    for r in rows:
        k = f"{r['platform']} {r['model'] or 'unknown'}"
        per_device[k] = per_device.get(k, 0) + 1
    return {"signature": signature, "type": latest["type"], "name": latest["name"], "message": latest["message"],
            "count": len(rows), "sessions": len({r["session"] for r in rows}), "frames": json.loads(latest["frames"]),
            "versions": count("version"), "builds": count("build"), "os": count("os"),
            "devices": [{"device": k, "count": v} for k, v in sorted(per_device.items(), key=lambda kv: -kv[1])],
            "uptimeSec": [round(r["uptime"], 1) for r in rows[:20]], "lastSeen": round(latest["received"])}


# --- HTTP ----------------------------------------------------------------------------------------------------------
def make_handler(store: Store, ingest_keys: set, read_token: str):
    class Handler(BaseHTTPRequestHandler):
        server_version = "aiverse-telemetry/1"

        def log_message(self, fmt, *args):   # no client addresses in logs
            sys.stderr.write("[telemetry-server] " + (fmt % args) + "\n")

        def reply(self, status: int, body=None) -> None:
            data = b"" if body is None else json.dumps(body, ensure_ascii=False).encode()
            self.send_response(status)
            if body is not None:
                self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            if data:
                self.wfile.write(data)

        def do_POST(self) -> None:  # noqa: N802 (http.server API)
            if urlparse(self.path).path != "/v1/report":
                return self.reply(404, {"error": "unknown path"})
            if ingest_keys and self.headers.get("X-Aiverse-Telemetry-Key", "") not in ingest_keys:
                return self.reply(401, {"error": "unknown ingest key"})
            length = int(self.headers.get("Content-Length") or 0)
            if length <= 0 or length > MAX_BODY:
                return self.reply(413 if length > MAX_BODY else 400, {"error": "body size"})
            try:
                row = validate(json.loads(self.rfile.read(length).decode("utf-8")))
            except (ValueError, UnicodeDecodeError) as error:
                return self.reply(400, {"error": str(error)})
            store.insert(row)
            self.reply(204)

        def do_GET(self) -> None:  # noqa: N802
            url = urlparse(self.path)
            if url.path == "/v1/health":
                return self.reply(200, {"ok": True, "schema": SCHEMA})
            if read_token and self.headers.get("Authorization", "") != f"Bearer {read_token}":
                return self.reply(401, {"error": "read token required"})
            q = parse_qs(url.query)
            try:
                if url.path == "/v1/summary":
                    return self.reply(200, summary(store, q))
                if url.path.startswith("/v1/crash/"):
                    sig = url.path[len("/v1/crash/"):]
                    if len(sig) != 16 or not all(c in "0123456789abcdef" for c in sig):
                        return self.reply(400, {"error": "signature: 16 hex digits"})
                    group = crash_group(store, sig, q)
                    return self.reply(200, group) if group else self.reply(404, {"error": "no such crash group"})
            except ValueError as error:
                return self.reply(400, {"error": str(error)})
            self.reply(404, {"error": "unknown path"})

    return Handler


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--db", default="telemetry.sqlite", help="SQLite file (created if missing)")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8791)
    ap.add_argument("--ingest-key", action="append", default=[], help="accepted game key (repeatable); none = accept any")
    ap.add_argument("--read-token", default="", help="Bearer token required for GET /v1/summary and /v1/crash")
    ap.add_argument("--retain-days", type=float, default=90)
    args = ap.parse_args(argv)
    store = Store(args.db)
    store.prune(args.retain_days)

    def prune_loop():
        while True:
            time.sleep(3600)
            store.prune(args.retain_days)

    threading.Thread(target=prune_loop, daemon=True).start()
    server = ThreadingHTTPServer((args.host, args.port), make_handler(store, set(args.ingest_key), args.read_token))
    print(f"telemetry server on http://{args.host}:{server.server_address[1]}  (POST /v1/report, GET /v1/summary)", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
