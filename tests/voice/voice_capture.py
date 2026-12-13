"""Devlog capture of voice chat (docs/voice-chat.md): runs voice_simulate over MCP (real engine DSP, Opus, relay, jitter
buffers) and draws the microphone in noise, what the suppressor sends, and what a teammate hears through 10% loss, as
waveforms and spectrograms, with the routing table. Usage: voice_capture.py <aiversemcp> <engine root> <out.png>"""
import base64
import io
import json
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont


def mcp(binary, engine, project, tool, args):
    reqs = [{"jsonrpc": "2.0", "id": 0, "method": "initialize", "params": {"protocolVersion": "2024-11-05", "capabilities": {},
             "clientInfo": {"name": "voice-capture", "version": "1"}}},
            {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": "open_game", "arguments": {"game": str(project)}}},
            {"jsonrpc": "2.0", "id": 2, "method": "tools/call", "params": {"name": tool, "arguments": args}}]
    out = subprocess.run([binary, "--engine", engine, "--no-editor", "--port", "0"], input="".join(json.dumps(r) + "\n" for r in reqs),
                         capture_output=True, text=True, check=True, timeout=300).stdout
    for line in out.splitlines():
        if line.startswith("{"):
            r = json.loads(line)
            if r.get("id") == 2:
                return json.loads(r["result"]["content"][0]["text"])
    raise RuntimeError("no reply")


def pcm(b64):
    with wave.open(io.BytesIO(base64.b64decode(b64))) as w:
        return np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float32) / 32768.0


def spectrogram(x, w, h):
    n, hop = 1024, 480
    win = np.hanning(n)
    frames = [np.abs(np.fft.rfft(x[i:i + n] * win))[:400] for i in range(0, len(x) - n, hop)]   # up to ~9.4 kHz
    s = 20 * np.log10(np.array(frames).T + 1e-6)
    s = np.clip((s + 30) / 70, 0, 1)[::-1]
    img = Image.fromarray(np.uint8(255 * s)).resize((w, h), Image.BILINEAR)
    lut = np.array([[int(20 + 230 * t ** 0.8), int(30 + 200 * t ** 1.6), int(60 + 120 * (1 - t) * t * 4)] for t in np.linspace(0, 1, 256)], np.uint8)
    return Image.fromarray(lut[np.array(img)])


def waveform(draw, x, box, color):
    x0, y0, x1, y1 = box
    w = x1 - x0
    mid = (y0 + y1) / 2
    step = max(1, len(x) // w)
    for i in range(w):
        seg = x[i * step:(i + 1) * step]
        if not len(seg):
            break
        a = float(np.max(np.abs(seg)))
        draw.line([(x0 + i, mid - a * (y1 - y0) / 2), (x0 + i, mid + a * (y1 - y0) / 2)], fill=color)


def main(binary, engine, out):
    with tempfile.TemporaryDirectory() as tmp:
        p = Path(tmp)
        (p / "maps").mkdir()
        (p / "game.json").write_text('{"module":"game","rules":"rules.json","maps":[{"file":"maps/map.json"}],"voice":{"enabled":true}}')
        (p / "rules.json").write_text('{"types":{}}')
        (p / "maps/map.json").write_text('{"size":[16,16],"entities":[]}')
        r = mcp(binary, engine, p, "voice_simulate", {"seconds": 6, "noiseDb": -40, "lossPercent": 10, "jitterMs": 40,
                                                     "channel": "team", "includeAudio": True})
    mic, sent, heard = pcm(r["micWav_base64"]), pcm(r["sentWav_base64"]), pcm(r["heardWav_base64"])
    W, H = 1600, 900
    img = Image.new("RGB", (W, H), (14, 16, 22))
    d = ImageDraw.Draw(img)
    font = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 22)
    bold = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", 30)
    small = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 18)
    d.text((40, 24), "AIVERSE voice chat: mic → noise suppression + Opus → relay → teammate", font=bold, fill=(235, 238, 245))
    rows = [("Microphone (synthetic voice in -40 dBFS noise)", mic, (230, 120, 90)),
            (f"Sent after HPF, noise suppression, VAD, AGC (noise -{r['noiseReductionDb']:.0f} dB), Opus {r['bitrateKbps']:.0f} kbps", sent, (110, 200, 140)),
            ("Heard by the teammate: jitter buffer, FEC, concealment", heard, (120, 160, 240))]
    top, rh, specw = 90, 230, 1000
    for i, (label, x, col) in enumerate(rows):
        y = top + i * (rh + 20)
        d.text((40, y), label, font=font, fill=(220, 224, 232))
        img.paste(spectrogram(x, specw, rh - 70), (40, y + 34))
        d.rectangle([40, y + 34 + rh - 70 + 4, 40 + specw, y + rh - 4], fill=(22, 25, 33))
        waveform(d, x, (40, y + rh - 32, 40 + specw, y + rh - 4), col)
    x0 = 1080
    d.text((x0, 90), "Who hears the speaker (team channel)", font=font, fill=(220, 224, 232))
    yy = 130
    for l in r["listeners"]:
        heard_it = l["id"] in r["hearsSpeaker"]
        d.text((x0, yy), f"{l['name']}", font=font, fill=(110, 200, 140) if heard_it else (150, 150, 160))
        d.text((x0 + 20, yy + 30), f"heard {l['framesHeard']} frames, FEC {l['fec']}, concealed {l['concealed']}" if heard_it else "not routed (other team)",
               font=small, fill=(180, 184, 196))
        yy += 74
    d.text((x0, yy + 20), r["summary"], font=small, fill=(180, 184, 196))
    d.multiline_text((x0, H - 90), "From voice_simulate: engine DSP, Opus, relay,\njitter buffer; 10% loss, 40 ms jitter", font=small, fill=(120, 124, 136))
    Path(out).parent.mkdir(parents=True, exist_ok=True)
    img.save(out)
    print(out, r["summary"])


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2], sys.argv[3])
