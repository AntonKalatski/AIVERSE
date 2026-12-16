"""Fake external voice for tests/speech/speech_mcp.py: argv[1] = output WAV, the text on stdin. Writes 0.2 s of
silence, a tone as long as the text (60 ms per character, max 3 s), 0.2 s of silence; "FAIL" in the text fails."""
import math
import struct
import sys
import wave

text = sys.stdin.buffer.read().decode("utf-8").strip()
if "FAIL" in text:
    sys.stderr.write("refused\n")
    sys.exit(3)
rate = 22050
tone = min(3.0, 0.06 * max(1, len(text)))
pcm = [0] * int(0.2 * rate) + [int(12000 * math.sin(2 * math.pi * 180 * i / rate)) for i in range(int(tone * rate))] + [0] * int(0.2 * rate)
with wave.open(sys.argv[1], "wb") as w:
    w.setnchannels(1)
    w.setsampwidth(2)
    w.setframerate(rate)
    w.writeframes(struct.pack(f"<{len(pcm)}h", *pcm))
