"""Agent playtest through aiverse_headless on a copied template game (docs/playtest.md): --playtest runs (frames, replay,
run record, the runner's usual Result/Player/Checksum lines), the replay verifies, observing does not change the match
(same checksum as a plain run), --playtest-report writes summary/report pages, and tools/playtest/playtest.py drives it.
Usage: playtest_headless.py HEADLESS ENGINE"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

headless, engine = sys.argv[1:3]
templates = os.environ.get("AIVERSE_TEMPLATES_DIR") or str(Path.home() / ".aiverse/packages/templates")


def run(*args, ok=(0,)):
    p = subprocess.run([headless, *map(str, args)], capture_output=True, text=True, timeout=600)
    assert p.returncode in ok, (args, p.returncode, p.stdout[-2000:], p.stderr[-2000:])
    return p.stdout


with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    game = tmp / "game"
    shutil.copytree(Path(templates) / "skirmish", game)
    out = tmp / "out"
    text = run("--project", game, "--seed", 3, "--max-seconds", 600, "--quiet", "--playtest", out, ok=(0, 1))
    plain = run("--project", game, "--seed", 3, "--max-seconds", 600, "--quiet")
    checksum = re.search(r"^Checksum: ([0-9a-f]{16})", text, re.M).group(1)
    assert checksum == re.search(r"^Checksum: ([0-9a-f]{16})", plain, re.M).group(1), "observing changed the match"
    assert re.search(r"^Player: slot=1 .* commands=[1-9]", text, re.M), text
    run_file = next((out / "runs").glob("*-s3.json"))
    r = json.loads(run_file.read_text())
    assert r["schema"] == "aiverse.playtest.run/1" and r["stuckDetection"] is True and r["deterministic"] is True, r
    assert r["seed"] == 3 and r["checksum"] == checksum and r["commands"] > 0
    assert any(f["label"] == "final" for f in r["frames"]), r["frames"]
    for f in r["frames"]:
        assert (out / f["path"]).read_bytes()[:4] == b"\x89PNG", f
    for i in r["incidents"]:
        assert not i["failure"], i
        if "frame" in i:
            assert (out / i["frame"]).is_file(), i
    replay = out / r["replay"]
    assert "Replay OK" in run("--replay", replay)
    assert not list((out / "replays").glob("*.partial.rpl"))
    rep = run("--playtest-report", out)
    assert "Playtest report:" in rep
    summary = json.loads((out / "summary.json").read_text())
    assert summary["runs"] == 1 and summary["failed"] is False and summary["slots"][0]["games"] == 1, summary
    html = (out / "report.html").read_text()
    assert "<h1>Playtest report</h1>" in html and r["replay"] in html
    assert "## Balance (bot vs bot)" in (out / "report.md").read_text()
    # the out-of-process driver over two seeds
    out2 = tmp / "out2"
    p = subprocess.run([sys.executable, str(Path(engine) / "tools/playtest/playtest.py"), "--headless", headless, "--project", str(game),
                        "--seeds", "1,2", "--max-seconds", "300", "--jobs", "2", "--out", str(out2)], capture_output=True, text=True, timeout=600)
    assert p.returncode == 0, (p.stdout, p.stderr)
    s2 = json.loads((out2 / "summary.json").read_text())
    assert s2["runs"] >= 2 and s2["runs"] % 2 == 0 and s2["failed"] is False, s2   # every map of game.json x 2 seeds
    print("playtest_headless: OK", summary["headline"], "|", s2["headline"])
