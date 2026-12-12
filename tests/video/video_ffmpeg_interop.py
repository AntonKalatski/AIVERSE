#!/usr/bin/env python3
"""REEL V1 cross-check against ffmpeg/ffprobe (exit 77 = skipped when they are not installed).

1. Files REEL writes (.mov QuickTime Motion-JPEG + PCM, .mp4 ISO Motion-JPEG + ipcm) are read by ffprobe with the
   right streams and duration, and ffmpeg decodes the pictures close to the source (PSNR > 30 dB).
2. Files ffmpeg writes (H.264 + AAC .mp4 with B-frames and a rotation tag, Motion-JPEG + PCM .mov) are parsed by
   the REEL demuxer with the same sample counts, sync samples and timestamps as ffprobe reports; the Motion-JPEG
   pictures decode through the REEL built-in codec close to ffmpeg's own decode.
"""
import json
import math
import os
import shutil
import subprocess
import sys
import tempfile


def run(cmd, **kw):
    return subprocess.run(cmd, check=True, capture_output=True, text=kw.pop("text", True), **kw)


def psnr(a: bytes, b: bytes) -> float:
    if len(a) != len(b) or not a:
        return 0.0
    se, n = 0, 0
    for i in range(0, len(a), 4):
        for c in range(3):
            d = a[i + c] - b[i + c]
            se += d * d
            n += 1
    return 99.0 if se == 0 else 10 * math.log10(255 * 255 / (se / n))


def ffprobe_streams(path):
    out = run(["ffprobe", "-v", "error", "-show_streams", "-show_format", "-count_packets", "-of", "json", path]).stdout
    return json.loads(out)


def ffprobe_packets(path, stream):
    out = run(["ffprobe", "-v", "error", "-select_streams", stream, "-show_entries", "packet=pts_time,flags",
               "-of", "json", path]).stdout
    return json.loads(out)["packets"]


def main():
    if len(sys.argv) < 2:
        print("usage: video_ffmpeg_interop.py <aiverse_video_core_test>")
        return 2
    tool = sys.argv[1]
    if not shutil.which("ffmpeg") or not shutil.which("ffprobe"):
        print("SKIP ffmpeg/ffprobe not installed")
        return 77
    fails = []
    tmp = tempfile.mkdtemp(prefix="reel-interop-")
    try:
        # ---- 1. REEL writes, ffmpeg reads
        w, h, frames = 96, 64, 15
        for name, codec_audio, rotation in (("reel.mov", "pcm_s16le", 0), ("reel.mp4", "pcm_s16le", 90)):
            path = os.path.join(tmp, name)
            run([tool, "--write", path, str(frames), str(w), str(h), str(rotation)])
            info = ffprobe_streams(path)
            kinds = {s["codec_type"]: s for s in info["streams"]}
            v, a = kinds.get("video"), kinds.get("audio")
            ff_rot = 0
            for sd in (v or {}).get("side_data_list", []):
                if "rotation" in sd:
                    ff_rot = int(sd["rotation"]) % 360   # ffmpeg reports counterclockwise degrees
            if (360 - ff_rot) % 360 != rotation:
                fails.append(f"{name}: ffprobe rotation {ff_rot} (ccw), wrote {rotation} (cw)")
            if not v or v["codec_name"] != "mjpeg" or int(v["width"]) != w or int(v["height"]) != h:
                fails.append(f"{name}: ffprobe video stream {v}")
            if not a or a["codec_name"] != codec_audio or int(a["sample_rate"]) != 48000 or int(a["channels"]) != 2:
                fails.append(f"{name}: ffprobe audio stream {a}")
            if v and int(v.get("nb_read_packets", 0)) != frames:
                fails.append(f"{name}: {v.get('nb_read_packets')} video packets, want {frames}")
            dur = float(info["format"]["duration"])
            if abs(dur - frames / 30) > 0.002:
                fails.append(f"{name}: duration {dur}, want {frames / 30}")
            for i in (0, 7, frames - 1):
                raw = run(["ffmpeg", "-v", "error", "-noautorotate", "-i", path, "-vf", f"select=eq(n\\,{i})", "-frames:v", "1",
                           "-f", "rawvideo", "-pix_fmt", "rgba", "-"], text=False).stdout
                ref = open(f"{path}.{i}.rgba", "rb").read()
                p = psnr(raw, ref)
                if p < 30:
                    fails.append(f"{name}: ffmpeg decode of frame {i} PSNR {p:.1f} dB")
            pcm = run(["ffmpeg", "-v", "error", "-i", path, "-map", "0:a", "-f", "s16le", "-"], text=False).stdout
            want = frames * 1600 * 2 * 2
            if len(pcm) != want:
                fails.append(f"{name}: ffmpeg decoded {len(pcm)} PCM bytes, want {want}")
            print(f"  {name}: ffprobe/ffmpeg read OK (rotation {rotation})" if not fails else f"  {name}: checked")

        # ---- 2. ffmpeg writes, REEL reads
        h264 = os.path.join(tmp, "x264.mp4")
        run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=160x90:rate=25:duration=2",
             "-f", "lavfi", "-i", "sine=frequency=330:sample_rate=44100:duration=2",
             "-c:v", "libx264", "-bf", "2", "-g", "12", "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest",
             h264])
        rotated = os.path.join(tmp, "rotated.mp4")
        try:   # display matrix without transposing the pictures (ffmpeg >= 6.1)
            run(["ffmpeg", "-v", "error", "-autorotate", "0", "-display_rotation:v:0", "90", "-f", "lavfi",
                 "-i", "testsrc2=size=160x90:rate=25:duration=1", "-c:v", "libx264", rotated])
        except subprocess.CalledProcessError:
            rotated = None
        mj = os.path.join(tmp, "ffmjpeg.mov")
        run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=120x80:rate=24:duration=1",
             "-f", "lavfi", "-i", "sine=frequency=500:sample_rate=48000:duration=1",
             "-c:v", "mjpeg", "-q:v", "2", "-pix_fmt", "yuvj420p", "-c:a", "pcm_s16le", "-shortest", mj])
        # Smooth content for the picture comparison: decoders differ in chroma upsampling at hard color edges.
        mjsmooth = os.path.join(tmp, "ffmjpeg-smooth.mov")
        run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "gradients=size=120x80:rate=24:duration=1",
             "-c:v", "mjpeg", "-q:v", "2", "-pix_fmt", "yuvj420p", mjsmooth])
        for path in (h264, mj):
            name = os.path.basename(path)
            probe = json.loads(run([tool, "--probe", path]).stdout)
            if "error" in probe:
                fails.append(f"{name}: REEL probe error {probe['error']}")
                continue
            info = ffprobe_streams(path)
            for s in info["streams"]:
                kind = s["codec_type"]
                ours = [t for t in probe["tracks"] if t["kind"] == kind]
                if not ours:
                    fails.append(f"{name}: REEL found no {kind} track")
                    continue
                t = ours[0]
                want_codec = {"h264": "h264", "aac": "aac", "mjpeg": "mjpeg", "pcm_s16le": "pcm_s16le"}[s["codec_name"]]
                if t["codec"] != want_codec:
                    fails.append(f"{name}: {kind} codec {t['codec']}, ffprobe {s['codec_name']}")
                packets = ffprobe_packets(path, kind[0])
                if kind == "video":
                    if t["samples"] != len(packets):
                        fails.append(f"{name}: {t['samples']} video samples, ffprobe {len(packets)}")
                    keys = sum(1 for p in packets if "K" in p["flags"])
                    if t["syncs"] != keys:
                        fails.append(f"{name}: {t['syncs']} sync samples, ffprobe {keys}")
                    pts = sorted(float(p["pts_time"]) for p in packets)
                    if abs(t["first_pts_us"] / 1e6 - pts[0]) > 0.0011 or abs(t["last_pts_us"] / 1e6 - pts[-1]) > 0.0011:
                        fails.append(f"{name}: pts range {t['first_pts_us']}..{t['last_pts_us']} us, ffprobe {pts[0]}..{pts[-1]} s")
                    if (t["width"], t["height"]) != (int(s["width"]), int(s["height"])):
                        fails.append(f"{name}: size {t['width']}x{t['height']}")
                    if s["codec_name"] == "h264" and t["config_bytes"] < 7:
                        fails.append(f"{name}: avcC missing")
                elif s["codec_name"] == "aac":
                    if t["samples"] != len(packets) or t["rate"] != 44100:
                        fails.append(f"{name}: AAC {t['samples']} samples @ {t['rate']}, ffprobe {len(packets)}")
                else:
                    if t["media_units"] != 48000:
                        fails.append(f"{name}: PCM frames {t['media_units']}, want 48000")
            print(f"  {name}: REEL demux matches ffprobe")
        if rotated:
            v = [t for t in json.loads(run([tool, "--probe", rotated]).stdout)["tracks"] if t["kind"] == "video"][0]
            if v["rotation"] != 270:   # ffmpeg display_rotation 90 is counterclockwise = 270 clockwise
                fails.append(f"rotated.mp4: REEL rotation {v['rotation']}, want 270 (clockwise)")
            else:
                print("  rotated.mp4: display rotation read")
        # Motion-JPEG from ffmpeg decodes through REEL like ffmpeg decodes it.
        for i in (0, 11, 23):
            out = os.path.join(tmp, f"reel-frame-{i}.rgba")
            run([tool, "--frame", mjsmooth, str(i), out])
            ours = open(out, "rb").read()
            ref = run(["ffmpeg", "-v", "error", "-i", mjsmooth, "-vf", f"select=eq(n\\,{i})", "-frames:v", "1",
                       "-f", "rawvideo", "-pix_fmt", "rgba", "-"], text=False).stdout
            p = psnr(ours, ref)
            if p < 30:
                fails.append(f"ffmjpeg-smooth.mov: REEL decode of frame {i} vs ffmpeg PSNR {p:.1f} dB")
            else:
                print(f"  ffmjpeg-smooth.mov frame {i}: REEL vs ffmpeg {p:.1f} dB")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if fails:
        for f in fails:
            print("FAIL", f)
        return 1
    print("REEL ffmpeg interop: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
