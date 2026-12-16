#!/usr/bin/env python3
"""REEL encoded-clip check (tests/video/web/encode_probe.sh and device runs): a clip of pictures handed to
ClipRecorder, with a white flash and a click at 1.0 s. Checks with ffprobe/ffmpeg: H.264 + AAC streams, picture count,
length, PSNR of every decoded picture against the handed-over RGBA (ref.rgba), and that the flash and the click line up.
Usage: encode_check.py <clip> <ref.rgba> <width> <height> <fps> [audio codecs, default aac]
(a .mov clip from a platform without an AAC encoder carries PCM: pass "aac,pcm_s16le"; "none": a picture-only clip,
no sound stream and no click to check)."""
import json
import math
import struct
import subprocess
import sys

clip, ref_path, w, h, fps = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), int(sys.argv[5])
audio_ok = (sys.argv[6] if len(sys.argv) > 6 else "aac").split(",")
fails = []
probe = json.loads(subprocess.run(["ffprobe", "-v", "error", "-show_streams", "-show_format", "-of", "json", clip],
                                  capture_output=True, text=True, check=True).stdout)
streams = {s["codec_type"]: s for s in probe["streams"]}
v, a = streams.get("video", {}), streams.get("audio", {})
print(f"  streams: video {v.get('codec_name')} {v.get('profile')} {v.get('width')}x{v.get('height')} {v.get('nb_frames')} frames, "
      f"audio {a.get('codec_name')} {a.get('sample_rate')} Hz x{a.get('channels')}, length {float(probe['format']['duration']):.3f} s")
if v.get("codec_name") != "h264": fails.append(f"video codec {v.get('codec_name')}")
silent = audio_ok == ["none"]
if a.get("codec_name") not in ([None] if silent else audio_ok): fails.append(f"audio codec {a.get('codec_name')}")
if (v.get("width"), v.get("height")) != (w, h): fails.append("size")
ref = open(ref_path, "rb").read()
frame = w * h * 4
n_ref = len(ref) // frame
raw = subprocess.run(["ffmpeg", "-v", "error", "-i", clip, "-vf", "scale=in_color_matrix=bt709:in_range=tv",
                      "-f", "rawvideo", "-pix_fmt", "rgba", "-"], capture_output=True, check=True).stdout
n = len(raw) // frame
if n != n_ref: fails.append(f"decoded {n} pictures, handed over {n_ref}")
worst, bright = 99.0, []
for i in range(min(n, n_ref)):
    d, r = raw[i * frame:(i + 1) * frame], ref[i * frame:(i + 1) * frame]
    se = sum((d[k] - r[k]) ** 2 for k in range(0, frame, 4)) + sum((d[k] - r[k]) ** 2 for k in range(1, frame, 4)) + \
        sum((d[k] - r[k]) ** 2 for k in range(2, frame, 4))
    mse = se / (w * h * 3)
    worst = min(worst, 99.0 if mse == 0 else 10 * math.log10(255 * 255 / mse))
    bright.append(sum(d[0:frame:4]) / (w * h))
flash = max(range(len(bright)), key=lambda i: bright[i]) if bright else -1
pcm = b"" if silent else subprocess.run(["ffmpeg", "-v", "error", "-i", clip, "-f", "f32le", "-ac", "1", "-ar", "48000", "-"],
                                       capture_output=True, check=True).stdout
samples = struct.unpack(f"<{len(pcm) // 4}f", pcm)
click = next((i for i, s in enumerate(samples) if abs(s) > 0.5), -1)
flash_s, click_s = flash / fps, click / 48000 if click >= 0 else -1
print(f"  min PSNR {worst:.1f} dB over {min(n, n_ref)} pictures; flash at {flash_s:.3f} s, click at {click_s:.3f} s")
if worst < 30: fails.append(f"PSNR {worst:.1f} dB (30 dB floor)")
if abs(flash_s - 1.0) > 0.001: fails.append(f"flash at {flash_s}")
# AAC encoders add priming delay; the clip's audio edit list hides it (ffmpeg honours it). 10 ms.
if not silent and (click < 0 or abs(click_s - flash_s) > 0.010): fails.append(f"click at {click_s}")
if fails:
    print("FAIL", "; ".join(fails))
    sys.exit(1)
print("PASS")
