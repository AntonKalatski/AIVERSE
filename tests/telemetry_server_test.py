#!/usr/bin/env python3
"""Reference telemetry server (tools/telemetry/telemetry_server.py): ingest key, schema and path rejection, interval
dedupe, summary ranking, crash grouping with the same signature as the engine, read token. Standard library only.

    python3 tests/telemetry_server_test.py
"""
import json
import sys
import tempfile
import threading
import urllib.error
import urllib.request
from http.server import ThreadingHTTPServer
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "telemetry"))
import telemetry_server as ts  # noqa: E402


def device(model, gpu="Mali-G52", platform="android"):
    return {"platform": platform, "os": "14", "model": model, "gpu": gpu, "backend": "vulkan", "cores": 8, "ramMiB": 4096}


def interval(session, seq, model, p50, p95, throttle=0.0, serious=0.0, version="1.0"):
    return {"schema": 1, "kind": "interval", "session": session, "game": "org.test", "version": version, "engine": "4.1.0",
            "build": "abc", "device": device(model), "seq": seq, "durationSec": 300.0,
            "frames": {"count": 18000, "meanMs": p50, "p50Ms": p50, "p95Ms": p95, "p99Ms": p95 * 1.2, "maxMs": p95 * 3,
                       "over33": 100 if p95 > 33 else 0, "over50": 0},
            "memory": {"known": True, "rssMiB": 700.0, "peakMiB": 812.5},
            "thermal": {"known": True, "nominalSec": 300 - serious, "fairSec": 0, "seriousSec": serious, "criticalSec": 0, "worst": "serious" if serious else "nominal"},
            "throttled": throttle > 0, "throttleSec": throttle}


def crash(session, model, frames, version="1.0"):
    return {"schema": 1, "kind": "crash", "session": session, "game": "org.test", "version": version, "engine": "4.1.0",
            "build": "abc", "device": device(model),
            "crash": {"type": "signal", "name": "SIGSEGV", "message": "", "frames": frames, "uptimeSec": 12.5}}


def main() -> int:
    failures = []

    def check(cond, what):
        if not cond:
            failures.append(what)
            print("FAIL:", what)

    # engine parity (tests/services/DeviceTelemetry.cpp uses the same vector)
    check(ts.crash_signature("signal", "SIGSEGV", ["libgame.so+0x1234 _ZN4game4tickEv", "libc.so.6+0x29d90"]) == "380c46fe185a03ca",
          "crash signature matches telemetry::crashSignature")
    check(ts.scrub_paths("open /data/user/0/a/b.bin failed") == "open b.bin failed", "scrub unix path")
    check(ts.scrub_paths("C:\\Users\\x\\g.dll") == "g.dll", "scrub windows path")
    check(not ts.has_path("40 km/h, libgame.so+0x10"), "ratios and module frames are not paths")

    with tempfile.TemporaryDirectory() as tmp:
        store = ts.Store(str(Path(tmp) / "t.sqlite"))
        server = ThreadingHTTPServer(("127.0.0.1", 0), ts.make_handler(store, {"k1"}, "secret"))
        threading.Thread(target=server.serve_forever, daemon=True).start()
        base = f"http://127.0.0.1:{server.server_address[1]}"

        def post(body, key="k1"):
            data = json.dumps(body).encode()
            req = urllib.request.Request(base + "/v1/report", data=data, method="POST",
                                         headers={"Content-Type": "application/json", "X-Aiverse-Telemetry-Key": key})
            try:
                with urllib.request.urlopen(req) as r:
                    return r.status
            except urllib.error.HTTPError as e:
                return e.code

        def get(path, token="secret"):
            req = urllib.request.Request(base + path, headers={"Authorization": f"Bearer {token}"} if token else {})
            try:
                with urllib.request.urlopen(req) as r:
                    return r.status, json.loads(r.read() or b"{}")
            except urllib.error.HTTPError as e:
                return e.code, {}

        check(post(interval("00000000000000a1", 1, "SM-A055F", 33.0, 48.0, throttle=120, serious=150)) == 204, "interval stored")
        check(post(interval("00000000000000a1", 1, "SM-A055F", 33.0, 48.0)) == 204, "resent interval accepted")
        check(post(interval("00000000000000a2", 1, "SM-A055F", 30.0, 45.0)) == 204, "second session")
        check(post(interval("00000000000000b1", 1, "Pixel 8", 16.7, 18.0)) == 204, "fast device")
        frames = ["libgame.so+0x1234 _ZN4game4tickEv", "libc.so.6+0x29d90"]
        check(post(crash("00000000000000a1", "SM-A055F", frames)) == 204, "crash stored")
        check(post(crash("00000000000000a2", "SM-A055F", frames)) == 204, "same crash, other session")
        check(post(crash("00000000000000b1", "Pixel 8", ["libgame.so+0x9999"], version="1.1")) == 204, "other crash")
        check(post(interval("00000000000000a1", 2, "SM-A055F", 33, 48), key="wrong") == 401, "wrong ingest key refused")
        bad = interval("00000000000000a1", 3, "SM-A055F", 33, 48)
        bad["device"]["gpu"] = "/home/someone/gpu"
        check(post(bad) == 400, "report carrying a path refused")
        bad = crash("00000000000000a1", "SM-A055F", ["/data/app/x/lib/arm64/libgame.so+0x10"])
        check(post(bad) == 400, "stack frame with a folder refused")
        check(post({"schema": 2, "kind": "interval"}) == 400, "unknown schema refused")
        check(post({**interval("zz", 1, "x", 1, 1)}) == 400, "non-hex session refused")

        status, s = get("/v1/summary?game=org.test")
        check(status == 200, "summary readable with token")
        check(get("/v1/summary", token="")[0] == 401, "summary needs the read token")
        check(s["totals"]["intervals"] == 3, f"resent interval counted once (got {s['totals']['intervals']})")
        check(s["totals"]["sessions"] == 3 and s["totals"]["crashes"] == 3, "totals")
        check(abs(s["totals"]["crashFreeSessions"] - 0.0) < 1e-9, "every session crashed once here")
        check(s["devices"][0]["model"] == "SM-A055F", "slowest device first")
        check(s["devices"][0]["throttledShare"] > 0 and s["devices"][0]["hotShare"] > 0, "throttling and heat per device")
        check(s["devices"][0]["peakMiB"] == 812.5, "peak memory per device")
        top = s["crashGroups"][0]
        check(top["count"] == 2 and top["sessions"] == 2 and top["signature"] == "380c46fe185a03ca", "crash grouped by signature")
        check(top["topFrame"].startswith("libgame.so+0x1234"), "top frame")
        check({v["version"] for v in s["versions"]} == {"1.0", "1.1"}, "versions")
        status, g = get("/v1/crash/380c46fe185a03ca")
        check(status == 200 and g["count"] == 2 and g["devices"][0]["device"] == "android SM-A055F", "crash group detail")
        check(get("/v1/crash/zz")[0] == 400, "bad signature refused")
        check(get("/v1/health", token="")[0] == 200, "health is public")
        dump = json.dumps(store.rows("SELECT * FROM intervals") + store.rows("SELECT * FROM crashes"))
        check("127.0.0.1" not in dump, "no client address stored")
        server.shutdown()
        server.server_close()
        store.close()   # Windows cannot delete the temp folder while the database file is open

    print("telemetry server:", "OK" if not failures else f"{len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
