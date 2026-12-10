#!/usr/bin/env python3
"""Exercise the actual fixture CLI with comments, trailing commas and exact numbers."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

exe = str(Path(sys.argv[1]).resolve())
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    src, dest = root / "source", root / "fixture"
    (src / "maps").mkdir(parents=True)
    manifest = '// project comment\n{"name":"http://example.test/a", "maps":[{"file":"maps/grid.json",},],}'
    map_text = '// map comment\n{"players":[{"controller":"computer","resources":123456789.123456789,},{"team":2,},],"units":[],"script":"a//b","unicode":"\\u0041\\u00e9\\u4e2d",}'
    (src / "game.json").write_text(manifest, encoding="utf-8")
    (src / "maps/grid.json").write_text(map_text, encoding="utf-8")
    (src / "rules.json").write_text('// unchanged rules\n{}', encoding="utf-8")
    result = subprocess.run([exe, str(src), str(dest)], check=True, capture_output=True, text=True)
    assert result.stdout.strip() == "1"
    m = json.loads((dest / "game.json").read_text())
    assert m["name"] == "http://example.test/a" and len(m["maps"]) == 2
    raw = (dest / m["maps"][1]["file"]).read_text()
    assert "123456789.123456789" in raw
    data = json.loads(raw)
    assert data["script"] == "a//b" and data["players"][1]["team"] == 2
    assert data["unicode"] == "Aé中"
    assert all(p["controller"] == "human" for p in data["players"])
    assert (dest / "maps/grid.json").read_text() == map_text
    assert (src / "game.json").read_text() == manifest
    assert (dest / "rules.json").read_bytes() == (src / "rules.json").read_bytes()
    assert subprocess.run([exe, str(src), str(dest)], capture_output=True).returncode != 0
    (src / "maps/grid.json").write_text('{"players":[{}],"generate":{}}')
    assert subprocess.run([exe, str(src), str(root / "bad")], capture_output=True).returncode != 0
print("PASS native JSON human-only fixture contract")
