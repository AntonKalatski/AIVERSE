#!/usr/bin/env python3
"""REEL video_* operations end to end through the native MCP server (headless Workspace): video_codecs,
video_info on a REEL-written clip (and an unsupported codec when ffmpeg is installed), video_frame to PNG,
video_preview (base64 PNG for the Studio Video window), video_list, camera_list / camera_grab (a clip as a camera)
and path containment errors.

Usage: video_ops.py <aiversemcp> <aiverse_video_core_test>"""
import json
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "mcp"))
import workspace_stdio  # noqa: E402

mcp, writer = sys.argv[1:3]
fails = []


def check(ok, why):
    if not ok:
        fails.append(why)


def png_size_and_pixel(path):
    data = Path(path).read_bytes()
    check(data[:8] == b"\x89PNG\r\n\x1a\n", "PNG signature")
    w, h = struct.unpack(">II", data[16:24])
    idat = b""
    pos = 8
    while pos < len(data):
        n = struct.unpack(">I", data[pos:pos + 4])[0]
        if data[pos + 4:pos + 8] == b"IDAT":
            idat += data[pos + 8:pos + 8 + n]
        pos += 12 + n
    raw = zlib.decompress(idat)
    return w, h, raw[1:5]   # filter byte, then the first RGBA pixel (filter 0 assumed for row 0 checks)


with tempfile.TemporaryDirectory() as tmp:
    project = Path(tmp)
    (project / "game.json").write_text('{"name":"Video","id":"video","maps":[]}')
    (project / "rules.json").write_text('{"types":{"object":{}}}')
    (project / "videos").mkdir()
    subprocess.run([writer, "--write", str(project / "videos" / "clip.mov"), "15", "96", "64", "90"], check=True)
    edits = [
        ("video_codecs", {}),
        ("video_info", {"path": "videos/clip.mov"}),
        ("video_frame", {"path": "videos/clip.mov", "time_us": 250000, "out": "previews/clip-250ms.png"}),
        ("video_info", {"path": "../outside.mov"}),
        ("video_frame", {"path": "videos/clip.mov", "out": "previews/x.jpg"}),
        ("video_info", {"path": "videos/missing.mov"}),
        ("video_preview", {"path": "videos/clip.mov", "time_us": 100000, "max_width": 48}),
        ("video_list", {}),
        ("camera_list", {}),
        ("camera_grab", {"device": "file:videos/clip.mov", "max_width": 48, "out": "captures/cam.png"}),
        ("camera_grab", {"device": "file:../outside.mov"}),
        ("camera_grab", {"device": "nosuch:0", "wait_ms": 100}),
    ]
    h264 = shutil.which("ffmpeg") is not None
    if h264:
        subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=64x48:rate=10:duration=1",
                        "-c:v", "libx264", str(project / "videos" / "h264.mp4")], check=True)
        edits.append(("video_info", {"path": "videos/h264.mp4"}))
    out = workspace_stdio.run(mcp, project, edits)
    codecs, info, frame, outside, badext, missing, preview, listed = out[:8]
    cams, grab, grabOutside, grabUnknown = out[8:12]
    check(cams.get("backends", [])[-1:] == ["file"] and isinstance(cams.get("cameras"), list), f"camera_list {cams}")
    for c in cams.get("cameras", []):
        check(":" in c.get("id", "") and c.get("modes"), f"camera entry {c}")
    check(grab.get("backend") == "file" and grab.get("width") == 96 and grab.get("height") == 64 and "device" not in grab,
          f"camera_grab {dict((k, v) for k, v in grab.items() if k != 'png_base64')}")
    gp = project / "grab.png"
    gp.write_bytes(__import__("base64").b64decode(grab.get("png_base64", "")))
    w, h, _ = png_size_and_pixel(gp)
    check((w, h) == (48, 32), f"camera_grab preview {w}x{h}")
    check((project / "captures" / "cam.png").exists(), "camera_grab out written")
    check("failure" in grabOutside, "camera file outside the game refused")
    check("failure" in grabUnknown, "unknown camera backend reported")
    names = [b["name"] for b in codecs.get("backends", [])]
    check(names and names[-1] == "builtin", f"backends {names}")
    builtin = codecs["backends"][-1] if names else {}
    check("mjpeg" in builtin.get("decodes", []) and "pcm_s16le" in builtin.get("encodes", []), f"builtin {builtin}")
    tracks = {t["kind"]: t for t in info.get("tracks", [])}
    v, a = tracks.get("video", {}), tracks.get("audio", {})
    check(info.get("brand") == "qt  " and info.get("duration_us") == 500000, f"info {info}")
    check(v.get("codec") == "mjpeg" and v.get("width") == 96 and v.get("rotation") == 90 and v.get("decodable") is True, f"video {v}")
    check(abs(v.get("fps", 0) - 30) < 0.01, f"fps {v.get('fps')}")
    check(a.get("codec") == "pcm_s16le" and a.get("sample_rate") == 48000 and a.get("decodable") is True, f"audio {a}")
    check(frame.get("width") == 96 and frame.get("pts_us") == 233333 and frame.get("decoder") == "builtin", f"frame {frame}")
    png = project / "previews" / "clip-250ms.png"
    check(png.exists(), "PNG written")
    if png.exists():
        w, h, _ = png_size_and_pixel(png)
        check((w, h) == (96, 64), f"PNG size {w}x{h}")
    check(preview.get("width") == 48 and preview.get("height") == 32 and preview.get("pts_us") == 100000 and
          preview.get("duration_us") == 500000, f"preview {dict((k, v) for k, v in preview.items() if k != 'png_base64')}")
    import base64
    pv = project / "preview.png"
    pv.write_bytes(base64.b64decode(preview.get("png_base64", "")))
    w, h, _ = png_size_and_pixel(pv)
    check((w, h) == (48, 32), f"preview PNG {w}x{h}")
    paths = sorted(v["path"] for v in listed.get("videos", []))
    check(paths == (["videos/clip.mov", "videos/h264.mp4"] if h264 else ["videos/clip.mov"]), f"list {paths}")
    check("failure" in outside, "path outside the game refused")
    check("failure" in badext, "non-PNG output refused")
    check("failure" in missing, "missing file reported")
    if h264:
        hv = {t["kind"]: t for t in out[12].get("tracks", [])}.get("video", {})
        # Linux build: no platform H.264 decoder (system codecs on macOS/iOS, Android, web) - reported, not crashed.
        check(hv.get("codec") == "h264" and "decodable" in hv, f"h264 info {hv}")
        print(f"  h264.mp4: decodable={hv.get('decodable')} ({hv.get('reason', 'platform decoder')})")

if fails:
    for f in fails:
        print("FAIL", f)
    sys.exit(1)
print("REEL video ops: PASS")
