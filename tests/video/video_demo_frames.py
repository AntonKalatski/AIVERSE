#!/usr/bin/env python3
"""REEL stage V2 end to end in the real game client: run demos/video-screen in AiverseGame twice (frame 150 and
330), check that both in-world screens show a moving picture (their regions change between the captures) and that
the clip's sound reaches the mix (AIVERSE_AUDIO_CAPTURE). Needs a display (e.g. Xvfb) and a Vulkan driver.

Usage: video_demo_frames.py <AiverseGame> [--gfx vulkan] [--out DIR]"""
import argparse
import math
import os
import struct
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

ap = argparse.ArgumentParser()
ap.add_argument("game")
ap.add_argument("--gfx", default="vulkan")
ap.add_argument("--out")
a = ap.parse_args()
root = Path(__file__).resolve().parents[2]
if not os.environ.get("DISPLAY") and sys.platform.startswith("linux"):
    print("SKIP: no DISPLAY")
    sys.exit(77)


def ppm(path):
    data = Path(path).read_bytes()
    parts, pos = [], 0
    while len(parts) < 4:
        while data[pos:pos + 1].isspace():
            pos += 1
        end = pos
        while not data[end:end + 1].isspace():
            end += 1
        parts.append(data[pos:end])
        pos = end
    w, h = int(parts[1]), int(parts[2])
    return w, h, data[pos + 1:]


def region_mean(img, x0, y0, x1, y1):
    w, h, px = img
    s = n = 0
    for y in range(int(y0 * h), int(y1 * h), 2):
        for x in range(int(x0 * w), int(x1 * w), 2):
            i = (y * w + x) * 3
            s += px[i] + px[i + 1] * 2 + px[i + 2]
            n += 4
    return s / n


def region_change(a, b, x0, y0, x1, y1):
    """Mean absolute luma difference per pixel: a moving picture can keep its mean brightness."""
    w, h, pa = a
    pb = b[2]
    s = n = 0
    for y in range(int(y0 * h), int(y1 * h), 2):
        for x in range(int(x0 * w), int(x1 * w), 2):
            i = (y * w + x) * 3
            s += abs((pa[i] + pa[i + 1] * 2 + pa[i + 2]) - (pb[i] + pb[i + 1] * 2 + pb[i + 2]))
            n += 4
    return s / n


def run(frames, tmp, capture=None):
    env = dict(os.environ, AIVERSE_AUDIO="null", AIVERSE_SCREENSHOT=str(tmp / f"f{frames}.ppm"),
               AIVERSE_EXIT_AFTER_FRAMES=str(frames))
    for k in ("HTTPS_PROXY", "https_proxy"):
        env.pop(k, None)
    if capture:
        env["AIVERSE_AUDIO_CAPTURE"] = str(capture)
    subprocess.run([a.game, "--project", str(root / "demos" / "video-screen"), "--map", "0", "--size", "960x540",
                    "--gfx", a.gfx], env=env, check=True, timeout=900, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return ppm(tmp / f"f{frames}.ppm")


fails = []
with tempfile.TemporaryDirectory() as t:
    tmp = Path(t)
    early = run(150, tmp, tmp / "mix.wav")
    late = run(330, tmp)
    # Screen interiors in the default camera of the demo (left / right), as fractions of the frame.
    for name, box in (("left", (0.22, 0.30, 0.38, 0.44)), ("right", (0.62, 0.30, 0.78, 0.44))):
        e, l = region_mean(early, *box), region_mean(late, *box)
        d = region_change(early, late, *box)
        print(f"  {name} screen mean {e:.1f} -> {l:.1f}, per-pixel change {d:.1f}")
        if d < 2.0:
            fails.append(f"{name} screen did not change between frame 150 and 330")
        if e < 40:
            fails.append(f"{name} screen is dark (no picture bound)")
    w = wave.open(str(tmp / "mix.wav"))
    pcm = w.readframes(w.getnframes())
    s = struct.unpack("<%dh" % (len(pcm) // 2), pcm)
    rms = math.sqrt(sum(x * x for x in s[len(s) // 2:]) / max(1, len(s) // 2))
    print(f"  mix rms {rms:.0f}")
    if rms < 100:
        fails.append("the clip's sound is missing from the mix")
    if a.out:
        out = Path(a.out)
        out.mkdir(parents=True, exist_ok=True)
        for f in ("f150.ppm", "f330.ppm"):
            (out / f).write_bytes((tmp / f).read_bytes())
if fails:
    for f in fails:
        print("FAIL", f)
    sys.exit(1)
print("REEL demo frames: PASS")
