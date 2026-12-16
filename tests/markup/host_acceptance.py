"""Packaged Mac MARKUP controls and clip regression, with disposable local data."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import time


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def run(client, remap, measure, capture):
    with tempfile.TemporaryDirectory() as tmp:
        home = Path(tmp)
        env = {k: v for k, v in os.environ.items() if not k.startswith("AIVERSE_")}
        env.update(HOME=tmp, CFFIXED_USER_HOME=tmp, AIVERSE_BACKGROUND="1", AIVERSE_NO_FOCUS="1",
                   AIVERSE_AUDIO="off", AIVERSE_MARKUP_HOST_FIXTURE="1")
        if remap:
            env["AIVERSE_MARKUP_REMAP"] = "1"
            data = home / "Library" / "Application Support" / "AIVERSE"
            data.mkdir(parents=True)
            entries = [{"context": "Markup." + context, "id": i,
                        "control": {"device": "keyboard", "code": key}}
                       for i, (context, key) in enumerate(
                           [("Shortcuts", "F8"), ("Clip", "F7"), ("Modal", "F6")], 1)]
            (data / "markup-input-profile.json").write_text(json.dumps({"version": 1, "rebindings": entries}))
        if measure:
            env["AIVERSE_MARKUP_MEASURE"] = "1"
        with tempfile.TemporaryFile() as output:
            with subprocess.Popen([client, "--map", "0", "--size", "1280x760"], cwd=home, env=env,
                                  stdout=output, stderr=subprocess.STDOUT) as proc:
                peak_kib = 0
                # Allow a cold application launch on a busy removable build volume.
                deadline = time.monotonic() + (240 if measure else 180)
                try:
                    while proc.poll() is None:
                        if time.monotonic() > deadline:
                            raise TimeoutError("host fixture timeout")
                        if measure:
                            rss = subprocess.run(["ps", "-p", str(proc.pid), "-o", "rss="],
                                                 capture_output=True, timeout=5).stdout.strip()
                            if rss.isdigit():
                                peak_kib = max(peak_kib, int(rss))
                        time.sleep(.5)
                finally:
                    if proc.poll() is None:
                        proc.kill()
                    proc.wait()
                    output.seek(0)
                    log = output.read().decode(errors="replace")
                    for line in log.splitlines():
                        if line.startswith(("[host-test]", "[markup] paused refresh", "[livepatch] paused", "[markup] backend capture rejected")):
                            print(line, flush=True)
            if measure:
                require(peak_kib > 0, "missing process RSS")
                print("Sampled peak process RSS KiB", peak_kib)
        require(proc.returncode == 0 and f"[host-test] passed remap={int(remap)}" in log, "host regression")
        require("[pack] mounted" in log, "not a packed game")
        require(re.search(r"stored=[1-9]\d* .*timeouts=0 ", log), "missing clip or readback timeout")
        task, = home.rglob("task.txt")
        text = task.read_text()
        require("Clip frame: earlier presented frame" in text, "missing historical frame warning")
        require("private-term" not in text and "CPU render sections:" not in text, "historical data leakage")
        require(not list(home.rglob("repro.*")) and not list(home.rglob("device.json")), "unexpected live data")
        for name in ("marked.png", "original.png"):
            require((task.parent / name).read_bytes().startswith(b"\x89PNG"), "missing clip image")
        image, = home.rglob("markup-overlay.png")
        if capture:
            shutil.copyfile(image, capture)
        print("Verified local-only historical export, redaction and resume")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("client", type=Path)
    parser.add_argument("--measure", action="store_true")
    parser.add_argument("--capture", type=Path)
    args = parser.parse_args()
    for i in range(3 if args.measure else 2):
        run(args.client.resolve(), i == 1, args.measure, args.capture if i == 0 else None)
