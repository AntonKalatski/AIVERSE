#!/usr/bin/env python3
"""Contract for the native exception fixture preparer, no Emscripten required."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

exe = str(Path(sys.argv[1]).resolve())
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    source, dest = root / "source", root / "copy"
    (source / "maps").mkdir(parents=True)
    manifest = '// project comment\n{"name":"https://example.test/a//b","scale":1.123456789123456789,"maps":[{"file":"maps/grid.json",},],}'
    (source / "game.json").write_text(manifest, encoding="utf-8")
    (source / "maps/grid.json").write_text('// original map\n{"players":[],}', encoding="utf-8")
    result = subprocess.run([exe, str(source), str(dest)], check=True, capture_output=True, text=True)
    assert result.stdout.strip() == "1"
    output = (dest / "game.json").read_text()
    assert "1.123456789123456789" in output
    data = json.loads(output)
    assert data["name"] == "https://example.test/a//b"
    assert data["maps"][0]["file"] == "maps/grid.json"
    assert len(data["maps"]) == 2
    broken = dest / data["maps"][1]["file"]
    assert broken.read_bytes() == b"{ broken"
    try:
        json.loads(broken.read_text())
    except json.JSONDecodeError:
        pass
    else:
        raise AssertionError("broken map was repaired accidentally")
    assert (source / "game.json").read_text() == manifest
    assert (source / "maps/grid.json").read_bytes() == (dest / "maps/grid.json").read_bytes()
    assert subprocess.run([exe, str(source), str(dest)], capture_output=True).returncode != 0
print("PASS native exception fixture dialect and source preservation")
