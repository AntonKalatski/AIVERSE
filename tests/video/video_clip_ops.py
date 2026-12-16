#!/usr/bin/env python3
"""REEL clip_record / clip_list end to end: the native MCP server runs the real game client (AiverseGame next to
aiversemcp) on a copy of demos/video-screen, records a clip of the match on game time, and lists it. Also checks
the refused path outside the game, and an instant replay (replay_seconds: only the last second is saved). Needs a display (DISPLAY on Linux); exits 77 (skipped) without one.

Usage: video_clip_ops.py <aiversemcp> <engine source dir>"""
import base64
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "mcp"))
import workspace_stdio  # noqa: E402

mcp, source = sys.argv[1:3]
if not any((Path(mcp).parent / n).exists() for n in ("AiverseGame", "AiverseGame.exe", "AiverseGame.app")):
    print("SKIP: no game client (AiverseGame) next to aiversemcp")
    sys.exit(77)
if sys.platform.startswith("linux") and not os.environ.get("DISPLAY"):
    print("SKIP: no display for the game client")
    sys.exit(77)
fails = []


def check(ok, why):
    if not ok:
        fails.append(why)


with tempfile.TemporaryDirectory() as tmp:
    project = Path(tmp) / "video-screen"
    shutil.copytree(Path(source) / "demos" / "video-screen", project)
    out = workspace_stdio.run(mcp, project, [
        ("clip_record", {"seconds": 1.5, "map": 0, "width": 480, "height": 270, "out": "captures/clips/match"}),
        ("clip_list", {}),
        ("clip_record", {"seconds": 1, "out": "../outside"}),
        ("clip_record", {"seconds": 3, "replay_seconds": 1, "map": 0, "width": 320, "height": 180, "out": "captures/clips/replay"}),
    ], timeout=540 if sys.platform == "win32" else 60)  # Two software GL runs within CTest's 600 s budget.
    rec, listed, outside, replay = out[:4]
    check("failure" not in rec, f"clip_record failed: {str(rec)[:600]}")
    path = rec.get("path", "")
    check(path in ("captures/clips/match.mov", "captures/clips/match.mp4"), f"clip path {path}")
    check(abs(rec.get("duration_us", 0) - 1500000) <= 40000, f"clip length {rec.get('duration_us')}")
    check(rec.get("width") == 480 and rec.get("height") == 270, f"clip size {rec.get('width')}x{rec.get('height')}")
    # 1.5 s at 30 fps; a platform encoder may still hold the last picture when the clip stops (Mac: 44).
    check(44 <= rec.get("frames", 0) <= 45, f"clip pictures {rec.get('frames')}")
    check(any("[clip] saved" in line for line in rec.get("log", [])), f"client log {rec.get('log')}")
    if sys.platform == "darwin":
        # A three-frame drawable queue must not turn a 30 Hz offline capture into 20 Hz.
        check(any("[clip] saved" in line and "(0 dropped, 0 slots without a game frame)" in line
                  for line in rec.get("log", [])), "Metal game-clock readback missed a frame")
    png = base64.b64decode(rec.get("png_base64", ""))
    check(png[:8] == b"\x89PNG\r\n\x1a\n", "middle picture is a PNG")
    if png[:8] == b"\x89PNG\r\n\x1a\n":
        w, h = struct.unpack(">II", png[16:24])
        check((w, h) == (480, 270), f"middle picture {w}x{h}")
    clips = listed.get("clips", [])
    check([c.get("path") for c in clips] == [path], f"clip_list {clips}")
    check("failure" in outside, "path outside the game refused")
    if shutil.which("ffprobe") and path:
        probe = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "stream=codec_name,nb_frames", "-of", "csv=p=0",
                                str(project / path)], capture_output=True, text=True)
        # Built-in Motion-JPEG on Linux, the platform H.264 elsewhere (VideoToolbox, Media Foundation).
        check(probe.returncode == 0 and any(c in probe.stdout for c in ("mjpeg", "h264")), f"ffprobe {probe.stdout} {probe.stderr}")
        print("  ffprobe:", probe.stdout.strip().replace("\n", " | "))
    # Instant replay: 3 s of match kept as the last 1 s. Built-in codec: every picture is a sync picture, so exactly
    # 1 s; a platform encoder cuts at the key picture (one a second) before it, so up to 2 s.
    check("failure" not in replay, f"replay failed: {str(replay)[:600]}")
    check(replay.get("replay") is True, "replay flag")
    limit = 1100000 if str(replay.get("path", "")).endswith(".mov") else 2100000
    check(1000000 <= replay.get("duration_us", 0) <= limit, f"replay length {replay.get('duration_us')}")
    check(any("[clip] replay saved" in line for line in replay.get("log", [])), f"replay log {replay.get('log')}")
    print(f"  {replay.get('path')}: replay of the last {replay.get('duration_us', 0) / 1e6:.3f} s, {replay.get('frames')} pictures")
    print(f"  {path}: {rec.get('frames')} pictures {rec.get('width')}x{rec.get('height')}, {rec.get('bytes')} bytes")

if fails:
    for f in fails:
        print("FAIL", f)
    sys.exit(1)
print("REEL clip ops: PASS")
