"""neural_model_info / neural_run / neural_benchmark / neural_dataset_info through the standalone MCP server on a
copied fixture game with SYNAPSE fixture models: plan and deterministic flag of a float and a quantized model, a run
checked against the CPU reference values, a benchmark, a SYNDS1 summary, and refusals (missing file, path outside
the game, wrong input size)."""
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

server, engine = sys.argv[1:]
FIX = Path(engine) / "tests/neural/fixtures"


def call(name, **params):
    return "tools/call", {"name": name, "arguments": params}


def run(project, requests):
    requests = [("initialize", {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "neural", "version": "1"}}),
                ("tools/list", {})] + requests
    lines = [json.dumps(dict(jsonrpc="2.0", id=i, method=m, params=p)) for i, (m, p) in enumerate(requests)]
    proc = subprocess.run([server, "--no-editor", "--engine", engine, "--port", "0", "--game", str(project)],
                          input="\n".join(lines) + "\n", capture_output=True, text=True, encoding="utf-8", check=True, timeout=120)
    replies = {r["id"]: r["result"] for r in map(json.loads, proc.stdout.splitlines()) if "id" in r}
    tools = {t["name"] for t in replies[1]["tools"]}
    assert {"neural_model_list", "neural_model_info", "neural_run", "neural_benchmark", "neural_dataset_info"} <= tools, sorted(t for t in tools if "neural" in t)
    return [replies[i] for i in range(2, len(requests))]


def payload(reply):
    assert not reply.get("isError"), reply
    return json.loads(reply["content"][0]["text"])


def error(reply):
    assert reply.get("isError"), reply
    return reply["content"][0]["text"]


with tempfile.TemporaryDirectory() as tmp:
    project = Path(tmp) / "game"
    shutil.copytree(Path(engine) / "tests/checksums/games/triggerlab", project)
    (project / "models").mkdir()
    for name in ("seek_policy.onnx", "seek_policy_q.onnx", "upscale_x2.onnx", "humanoid_locomotion.onnx", "humanoid_locomotion.onnx.json"):
        shutil.copy(FIX / name, project / "models" / name)
    rows = [(t, 0, 0, 0.0, [0.25, -0.5], [1.0, -1.0]) for t in range(10)]
    with open(project / "models/seek.synds", "wb") as f:
        f.write(b"SYNDS1\0\0" + struct.pack("<II", 2, 2))
        for t, e, ep, rw, o, a in rows:
            f.write(struct.pack("<IIIf", t, e, ep, rw) + struct.pack("<2f", *o) + struct.pack("<2f", *a))
    replies = run(project, [
        call("neural_model_list"),
        call("neural_model_info", model="models/seek_policy.onnx"),
        call("neural_model_info", model="models/seek_policy_q.onnx", batch=4),
        call("neural_model_info", model="models/upscale_x2.onnx", shapes={"image": [1, 3, 16, 16]}),
        call("neural_model_info", model="models/humanoid_locomotion.onnx"),
        call("neural_run", model="models/seek_policy_q.onnx", inputs={"observation": [0.5, -0.25]}),
        call("neural_run", model="models/seek_policy.onnx", inputs={"observation": [0.5, -0.25]}),
        call("neural_benchmark", model="models/seek_policy.onnx", runs=50),
        call("neural_dataset_info", path="models/seek.synds"),
        call("neural_model_info", model="models/missing.onnx"),
        call("neural_model_info", model="../outside.onnx"),
        call("neural_run", model="models/seek_policy.onnx", inputs={"observation": [1, 2, 3]}),
    ])
    listing = payload(replies.pop(0))
    assert sorted(m["path"] for m in listing["models"]) == ["models/humanoid_locomotion.onnx", "models/seek_policy.onnx",
                                                            "models/seek_policy_q.onnx", "models/upscale_x2.onnx"], listing
    assert [d["path"] for d in listing["datasets"]] == ["models/seek.synds"], listing
    f, q, up, loco, runq, runf, bench, ds = map(payload, replies[:8])
    assert f["supported"] and not f["deterministic"] and "MatMul" in f["operators"], f
    assert f["inputs"][0]["shape"] == ["batch", 2] and f["plan"]["steps"] > 0, f
    assert q["supported"] and q["deterministic"] and "QLinearConv" in q["operators"], q
    assert q["plan"]["outputs"][0]["shape"] == [4, 2], q
    assert up["plan"]["outputs"][0]["shape"] == [1, 3, 32, 32], up
    assert loco["sidecar"]["speedScale"] == 4 and len(loco["sidecar"]["joints"]) == 22, loco
    aq, af = runq["outputs"]["action"]["values"], runf["outputs"]["action"]["values"]
    assert len(aq) == 2 and len(af) == 2 and all(abs(x - y) < 0.1 for x, y in zip(aq, af)), (aq, af)
    assert af[0] > 0.5 and af[1] < -0.5, af   # teacher would say (+1, -1) for this offset
    assert bench["runs"] == 50 and bench["cpuMs"] > 0, bench
    rows = {r["row"]: r for r in bench["profile"]}
    assert "neural.gemm" in rows and rows["neural.gemm"]["callsPerRun"] >= 1, bench
    assert abs(sum(r["share"] for r in bench["profile"]) - 1.0) < 0.01, bench
    assert ds["rows"] == 10 and ds["observation"] == 2 and ds["ticks"] == [0, 9], ds
    assert abs(ds["observationColumns"][1]["mean"] + 0.5) < 1e-6, ds
    assert "not found" in error(replies[8])
    assert "relative to the game folder" in error(replies[9])
    assert "needs 2 values" in error(replies[10])
print("neural_mcp: OK")
