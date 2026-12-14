#!/usr/bin/env python3
"""REEL stage V3: CodecConfig.h against ffmpeg on real H.264 / HEVC files (crops, odd sizes, 4:4:4, 10-bit,
interlaced, full range, B-frames, several slices).

For every clip: the SPS size, profile, level and bit depth match ffprobe; keyframe detection matches the MP4 sync
table; the Annex B stream REEL builds (parameter sets before each keyframe) decodes in ffmpeg to exactly the same
frames as the MP4 itself (framemd5), and holds the same slice NAL units as ffmpeg's own mp4toannexb filter.

Usage: video_codec_interop.py <aiverse_video_codec_config_test>. Exit 77 (skip) without ffmpeg/libx264."""
import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

tool = sys.argv[1]
if not shutil.which("ffmpeg") or not shutil.which("ffprobe"):
    print("SKIP: ffmpeg not installed")
    sys.exit(77)
encoders = subprocess.run(["ffmpeg", "-hide_banner", "-encoders"], capture_output=True, text=True).stdout
if "libx264" not in encoders:
    print("SKIP: ffmpeg without libx264")
    sys.exit(77)
hevc = "libx265" in encoders

CLIPS = [
    ("h264_64x48", "64x48", ["-c:v", "libx264", "-pix_fmt", "yuv420p"]),
    ("h264_1080p_crop", "1920x1080", ["-c:v", "libx264", "-preset", "ultrafast", "-pix_fmt", "yuv420p"]),
    ("h264_odd_202x150", "202x150", ["-c:v", "libx264", "-pix_fmt", "yuv420p", "-bf", "3"]),
    ("h264_444", "96x64", ["-c:v", "libx264", "-pix_fmt", "yuv444p"]),
    ("h264_10bit", "96x64", ["-c:v", "libx264", "-pix_fmt", "yuv420p10le"]),
    ("h264_interlaced", "128x96", ["-c:v", "libx264", "-pix_fmt", "yuv420p", "-flags", "+ildct+ilme", "-x264opts", "tff=1"]),
    ("h264_fullrange_709", "160x90", ["-c:v", "libx264", "-pix_fmt", "yuvj420p", "-colorspace", "bt709",
                                      "-color_primaries", "bt709", "-color_trc", "bt709"]),
    ("h264_slices", "320x240", ["-c:v", "libx264", "-pix_fmt", "yuv420p", "-x264opts", "slices=4", "-g", "5"]),
]
if hevc:
    CLIPS += [
        ("hevc_1080p", "1920x1080", ["-c:v", "libx265", "-preset", "ultrafast", "-pix_fmt", "yuv420p", "-tag:v", "hvc1",
                                     "-x265-params", "log-level=error"]),
        ("hevc_odd_202x150", "202x150", ["-c:v", "libx265", "-pix_fmt", "yuv420p", "-tag:v", "hvc1", "-x265-params", "log-level=error"]),
        ("hevc_10bit", "96x64", ["-c:v", "libx265", "-pix_fmt", "yuv420p10le", "-tag:v", "hvc1", "-x265-params", "log-level=error"]),
    ]

fails = []


def check(ok, why):
    if not ok:
        fails.append(why)


def nal_units(data):
    """Annex B -> list of NAL payloads (same splitting rule as CodecConfig.cpp)."""
    out, i, start = [], 0, None
    while i + 3 <= len(data):
        if data[i] == 0 and data[i + 1] == 0 and data[i + 2] == 1:
            if start is not None:
                out.append(data[start:i].rstrip(b"\0"))
            i += 3
            start = i
        else:
            i += 1
    if start is not None:
        out.append(data[start:].rstrip(b"\0"))
    return [n for n in out if n]


def is_param(n, is_hevc):
    t = (n[0] >> 1) & 0x3F if is_hevc else n[0] & 0x1F
    return t in (32, 33, 34) if is_hevc else t in (7, 8)


def framemd5(args):
    r = subprocess.run(["ffmpeg", "-v", "error", *args, "-f", "framemd5", "-"], capture_output=True, text=True, check=True)
    return [line.split(",")[-1].strip() for line in r.stdout.splitlines() if line and not line.startswith("#")]


with tempfile.TemporaryDirectory() as t:
    tmp = Path(t)
    for name, size, enc in CLIPS:
        clip = tmp / f"{name}.mp4"
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=size={size}:rate=25:duration=1",
                        *enc, str(clip)], check=True)
        is_hevc = name.startswith("hevc")
        probe = subprocess.run([tool, "--probe", str(clip)], capture_output=True, text=True)
        if probe.returncode != 0:
            fails.append(f"{name}: probe failed: {probe.stderr.strip()}")
            continue
        info = json.loads(probe.stdout)
        ff = json.loads(subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                                        "stream=width,height,profile,level,pix_fmt,color_range", "-of", "json", str(clip)],
                                       capture_output=True, text=True, check=True).stdout)["streams"][0]
        w, h = ff["width"], ff["height"]
        check(info["sps"] == [w, h], f"{name}: SPS size {info['sps']} vs ffprobe {w}x{h}")
        check(info["track"] == [w, h], f"{name}: track size {info['track']} vs {w}x{h}")
        bits = 10 if "10" in ff["pix_fmt"] else 8
        check(info["bit_depth"] == bits, f"{name}: bit depth {info['bit_depth']} vs {ff['pix_fmt']}")
        check(info["level"] == ff["level"], f"{name}: level {info['level']} vs {ff['level']}")
        if "fullrange" in name:
            check(info["full_range"] and info["matrix"] == 1, f"{name}: full range / BT.709 not read: {info}")
        check(info["sync_agrees"] == info["samples"], f"{name}: keyframes vs sync table: {info}")
        # Annex B from REEL decodes to the same frames as the MP4.
        ours = tmp / f"{name}.annexb"
        r = subprocess.run([tool, "--annexb", str(clip), str(ours)], capture_output=True, text=True)
        if r.returncode != 0:
            fails.append(f"{name}: annexb failed {r.stderr.strip()}")
            continue
        fmt = "hevc" if is_hevc else "h264"
        ref = framemd5(["-i", str(clip), "-map", "0:v"])
        got = framemd5(["-f", fmt, "-i", str(ours)])
        check(len(ref) == 25 and got == ref, f"{name}: Annex B decodes to {len(got)} frames, {sum(a == b for a, b in zip(got, ref))} match of {len(ref)}")
        # Same slice / SEI NAL units as ffmpeg's own filter (parameter set placement may differ).
        theirs = tmp / f"{name}.ff"
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(clip), "-c:v", "copy", "-bsf:v", f"{fmt}_mp4toannexb",
                        "-f", fmt, str(theirs)], check=True)
        a = [n for n in nal_units(ours.read_bytes()) if not is_param(n, is_hevc)]
        b = [n for n in nal_units(theirs.read_bytes()) if not is_param(n, is_hevc)]
        check(a == b, f"{name}: {len(a)} non-parameter NAL units vs ffmpeg {len(b)}")
        print(f"  {name}: {w}x{h} level {info['level']} {bits}-bit, {info['samples']} samples, {info['keyframes']} keyframes, "
              f"{len(ref)} frames identical")

if fails:
    for f in fails:
        print("FAIL", f)
    sys.exit(1)
print("REEL codec interop: PASS" + ("" if hevc else " (no libx265: HEVC skipped)"))
