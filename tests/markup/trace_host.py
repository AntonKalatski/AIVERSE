"""Opt-in packed macOS Debug fixture. Only the local Bridge stdio processes see feedback."""
import base64
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def prepare(packager, template, output):
    # A disposable template, with a known script writer for the observed field.
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        project = Path(tmp) / "fixture"
        shutil.copytree(template, project)
        rules = project / "rules.json"
        source = rules.read_text()
        require('"scripts"' not in source, "expected the unscripted template")
        rules.write_text(source.replace('{', '{"scripts":["trace.lua"],', 1))
        (project / "trace.lua").write_text("""
on("tick", function(tick)
    for _, h in ipairs(game.units{}) do
        local _, maximum = game.hp(h)
        if maximum > 2 then game.set_hp(h, maximum - tick % 2) end
    end
end)
""")
        out = Path(tmp) / "out"
        job = subprocess.run([packager, "--engine", ROOT, "--project", project, "--target", "macos",
                              "--config", "Debug", "--no-atlas", "--audio", "off", "--estimate",
                              "--out", out], capture_output=True)
        require(job.returncode == 0, "could not package fixture")
        pack, = out.rglob("content.rpak")
        shutil.copyfile(pack, output)
        print("Prepared MARKUP test pack", output.stat().st_size, "bytes")


def verify_feedback(bundle, report, db):
    sys.path.insert(0, str(ROOT / "tools/agent_bridge"))
    from audit_markup import Store, connected, payload

    task = (bundle / "task.txt").read_text()
    require("MARKUP local trace fixture" in task, "missing feedback comment")
    for marker in ("causalTrace", "entityTrace", "repro.avreplay", "previousValue", "repro.json"):
        require(marker not in task, "private trace appeared in feedback")
    images = [(bundle / name).read_bytes() for name in ("original.png", "marked.png")]
    require(images[0] != images[1], "the mark did not change the image")
    store = Store(db)
    session = store.create_session("a" * 40, "b" * 64)
    key = report["frame"]
    feedback = dict(epoch=key["epoch"], serial=key["serial"], tick=report["tick"], revision=0,
                    task=task, feedback_id="1" * 32)
    with connected(db, session["device_token"]) as device:
        encoded = [base64.b64encode(image).decode("ascii") for image in images]
        args = dict(feedback, original_png_base64=encoded[0], marked_png_base64=encoded[1])
        require(payload(device.tool("device_submit_feedback", args))["duplicate"] is False, "first submission")
        require(payload(device.tool("device_submit_feedback", args))["duplicate"] is True, "retry lost identity")
    with connected(db, session["agent_token"]) as agent:
        ref = {"feedback_id": feedback.pop("feedback_id")}
        info = payload(agent.tool("markup_get_feedback", ref))
        require(info.pop("id") == ref["feedback_id"] and info.pop("created") > 0 and info == feedback,
                "unexpected Bridge feedback fields or frame")
        for i, image in enumerate(images):
            reply = agent.tool("markup_get_screenshot", dict(ref, marked=bool(i)))
            require(any(item.get("type") == "image" and base64.b64decode(item["data"]) == image
                        for item in reply["content"]), "Bridge image changed")
    print("Bridge MCP device submit, retry, exact agent task, frame and both PNGs passed")


def verify(client, pack):
    content = client.parents[1] / "Resources" / "content"
    require(not (content / "game.json").exists(), "unexpected loose content")
    def digest(path):
        with path.open("rb") as stream:
            return hashlib.file_digest(stream, "sha256").digest()

    require(digest(pack) == digest(content / "content.rpak"), "bundled pack differs")
    with tempfile.TemporaryDirectory() as tmp:
        home = Path(tmp)
        env = {k: v for k, v in os.environ.items() if not k.startswith("AIVERSE_")}
        env.update(HOME=tmp, CFFIXED_USER_HOME=tmp, AIVERSE_BACKGROUND="1", AIVERSE_AUDIO="off",
                   AIVERSE_MARKUP_TRACE_FIXTURE="1", AIVERSE_MARKUP_E2E_DELAY_FRAMES="30")
        job = subprocess.run([client, "--map", "0"], env=env, cwd=tmp, capture_output=True, timeout=150)
        for line in job.stderr.decode(errors="replace").splitlines():
            if line.startswith("[markup-e2e]"):
                print(line.split(" | ")[0])
        require(job.returncode == 0 and b"local trace saved" in job.stderr, "client did not save trace")
        manifest, = home.rglob("repro.json")
        require(not list(home.rglob("device.json")), "unexpected device session")
        report = json.loads(manifest.read_bytes())
        trace = report["causalTrace"]
        require(report["entityTrace"]["entity"] == trace["entity"], "stale entity")
        require(trace["component"] == "Unit" and trace["field"] == "hp", "unexpected field")
        require(trace["startTick"] < report["tick"] and report["frame"]["epoch"] == 2, "missing resume")
        require((manifest.parent / "repro.avreplay").stat().st_size > 0, "missing replay")
        nodes = {n["id"]: n for n in trace["nodes"]}
        changes = [n for n in nodes.values() if n["kind"] == "change" and n["before"] != n["after"]
                   and nodes[n["parent"]].get("system") == "scripts"]
        require(changes, "missing actual script write")
        print("Packed client, two pauses, same generation,", report["entityTrace"]["selection"],
              "Unit.hp script writes", len(changes), "tick", report["tick"])
        verify_feedback(manifest.parent, report, home / "bridge.sqlite")


if __name__ == "__main__":
    if sys.argv[1] == "--prepare":
        prepare(*map(Path, sys.argv[2:]))
    else:
        verify(*map(Path, sys.argv[1:]))
