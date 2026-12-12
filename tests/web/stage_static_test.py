#!/usr/bin/env python3
"""tools/web/stage_static.py: parts reassemble to index.data with matching integrity, the entry script is
swapped for start.js, the isolation worker and host files are staged, a missing build file fails."""
import base64, hashlib, json, os, subprocess, sys, tempfile
from pathlib import Path

root = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).resolve().parents[2])
tool = root / "tools" / "web" / "stage_static.py"
with tempfile.TemporaryDirectory() as tmp:
    build, out = Path(tmp) / "build", Path(tmp) / "site"
    build.mkdir()
    data = os.urandom(5 * 1024 * 1024 + 123)
    (build / "index.data").write_bytes(data)
    (build / "index.wasm").write_bytes(b"\0asm")
    (build / "index.js").write_text("// runtime")
    (build / "index.html").write_text('<html><body><script async src="index.js"></script></body></html>')
    r = subprocess.run([sys.executable, str(tool), str(build), str(out), "--part-size", "2"], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    summary = json.loads(r.stdout)
    assert summary["parts"] == 3 and summary["dataBytes"] == len(data), summary
    manifest = json.loads((out / "startup.json").read_text())
    joined = b""
    for p in manifest["parts"]:
        chunk = (out / p["path"]).read_bytes()
        assert len(chunk) == p["length"] and p["offset"] == len(joined)
        assert p["integrity"] == "sha256-" + base64.b64encode(hashlib.sha256(chunk).digest()).decode()
        joined += chunk
    assert joined == data
    html = (out / "index.html").read_text()
    assert 'src="start.js"' in html and "index.js" not in html, html
    for name in ("start.js", "isolation.js", "index.js", "index.wasm", "_headers", ".nojekyll"):
        assert (out / name).exists(), name
    assert "Cross-Origin-Embedder-Policy" in (out / "_headers").read_text()
    (build / "index.data").unlink()
    r = subprocess.run([sys.executable, str(tool), str(build), str(out)], capture_output=True, text=True)
    assert r.returncode != 0 and "index.data" in (r.stderr + r.stdout)
print("stage_static passed")
